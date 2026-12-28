#include <gccore.h>
#include <mad.h>
#include <math.h>
#include <string.h>
#include <unistd.h>
#include "audio.h"
#include "resample.h"

#define FRAMES 1024             /* samples per block, about 21 ms */
#define BLOCKS 96               /* about 2 seconds, so short wi-fi dips are not heard */
#define ENOUGH 16               /* blocks to collect before (re)starting */
#define INPUT 16384
#define HEADROOM 0.7f           /* loud mp3s go over the limit, turned down first so the peaks survive */

static s16 pcm[BLOCKS][FRAMES * 2] ATTRIBUTE_ALIGN(32);
static s16 out[3][FRAMES * 2] ATTRIBUTE_ALIGN(32);
static float bars[BLOCKS][BARS], level[BARS];
static volatile u32 rd, wr;     /* blocks handed to the hardware / decoded so far */
static volatile int quit, done, hungry, tail, on, paused, gain = 4096;
static int fill, running;
static lwp_t thread;
static s32 (*read_more)(void *, s32);
static Resampler rs;
static u8 input[INPUT + MAD_BUFFER_GUARD];

/* called by the sound hardware each time it starts on a block, sets up the one after it */
static void feed(void) {
    static int turn;
    s16 *o = out[turn = (turn + 1) % 3];
    int play = 0;
    if (on && !paused) {
        if (hungry && (wr - rd >= ENOUGH || done)) hungry = 0;
        play = !hungry && rd != wr;
        if (!play && done) tail++;
        else if (!play) hungry = 1;
    }
    if (play) {
        const s16 *in = pcm[rd % BLOCKS];
        for (int i = 0; i < FRAMES * 2; i++) {
            int v = in[i] * gain >> 12;
            o[i] = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
        }
        rd++;
    } else memset(o, 0, sizeof out[0]);
    DCFlushRange(o, sizeof out[0]);
    AUDIO_InitDMA((u32)o, sizeof out[0]);
}

static void push_block(void) {
    memcpy(bars[wr % BLOCKS], level, sizeof level);
    DCFlushRange(pcm[wr % BLOCKS], sizeof pcm[0]);
    wr++;
    fill = 0;
    while (wr - rd > BLOCKS - 4 && !quit) usleep(5000);     /* full, the last few may still be playing */
}

static void emit(short l, short r) {
    s16 *p = pcm[wr % BLOCKS] + fill * 2;
    p[0] = l;
    p[1] = r;
    if (++fill == FRAMES) push_block();
}

/* The mp3 decoder already splits the sound into 32 bands, so the bars are
   nearly free. The lowest 4 bands get split again because that's where
   most of the music is. */
static void analyse(struct mad_frame *f) {
    static float cs[18][36], sn[18][36], freq[576];
    static int edge[BARS + 1], ready;
    int n = MAD_NSBSAMPLES(&f->header);
    if (!ready) {
        for (int k = 0; k < 18; k++)
            for (int i = 0; i < 36; i++) {
                float w = (0.5f - 0.5f * cosf(2 * M_PI * (i + 0.5f) / 36)) / 9;
                cs[k][i] = w * cosf(2 * M_PI * (k + 0.5f) * i / 36);
                sn[k][i] = w * sinf(2 * M_PI * (k + 0.5f) * i / 36);
            }
        for (int b = 1; b <= BARS; b++) {
            edge[b] = (int)powf(420, (float)b / BARS);
            if (edge[b] <= edge[b - 1]) edge[b] = edge[b - 1] + 1;
        }
        ready = 1;
    }
    if (n > 36) n = 36;
    for (int sb = 0; sb < 32; sb++) {
        float x[36], sum = 0;
        for (int i = 0; i < n; i++) {
            x[i] = f->sbsample[0][i][sb] * (1.0f / MAD_F_ONE);
            sum += x[i] * x[i];
        }
        for (int k = 0; k < 18; k++) {
            float re = 0, im = 0;
            if (sb >= 4) { freq[sb * 18 + k] = sum / n / 9; continue; }
            for (int i = 0; i < n; i++) { re += x[i] * cs[k][i]; im += x[i] * sn[k][i]; }
            freq[sb * 18 + (sb & 1 ? 17 - k : k)] = re * re + im * im;   /* odd bands are mirrored */
        }
    }
    for (int b = 0; b < BARS; b++) {
        float p = 1e-9f;
        for (int i = edge[b]; i < edge[b + 1]; i++) p += freq[i];
        /* treble is always quieter, lift it a bit so the right side moves too */
        float v = (10 * log10f(p) + 52 + b * 0.5f) / 50;
        level[b] = v < 0 ? 0 : v > 1 ? 1 : v;
    }
}

static void *decoder(void *arg) {
    static struct mad_stream s;
    static struct mad_frame f;
    static struct mad_synth y;
    int eof = 0;
    mad_stream_init(&s);
    mad_frame_init(&f);
    mad_synth_init(&y);
    while (!quit) {
        if (!s.buffer || s.error == MAD_ERROR_BUFLEN) {
            if (eof) break;
            int left = s.next_frame ? s.bufend - s.next_frame : 0;
            if (left) memmove(input, s.next_frame, left);
            int n = read_more(input + left, INPUT - left);
            if (n <= 0) {       /* the decoder wants a few zeros after the last frame */
                eof = 1;
                n = MAD_BUFFER_GUARD;
                memset(input + left, 0, n);
            }
            mad_stream_buffer(&s, input, left + n);
            s.error = 0;
        }
        if (mad_frame_decode(&f, &s)) {
            if (s.error == MAD_ERROR_BUFLEN || MAD_RECOVERABLE(s.error)) continue;
            break;
        }
        analyse(&f);
        mad_synth_frame(&y, &f);
        if (rs.rate != y.pcm.samplerate) resample_init(&rs, y.pcm.samplerate);
        for (int c = 0; c < 2; c++) {
            const mad_fixed_t *in = y.pcm.samples[c < y.pcm.channels ? c : 0];
            for (int i = 0; i < y.pcm.length; i++) rs.hist[c][TAPS + i] = in[i] * (HEADROOM * 32768 / MAD_F_ONE);
        }
        resample(&rs, y.pcm.length, emit);
    }
    while (fill && !quit) emit(0, 0);
    mad_synth_finish(&y);
    mad_frame_finish(&f);
    mad_stream_finish(&s);
    done = 1;
    return NULL;
}

void audio_begin(void) {
    AUDIO_Init(NULL);
    AUDIO_SetDSPSampleRate(AI_SAMPLERATE_48KHZ);
    AUDIO_RegisterDMACallback(feed);
    DCFlushRange(out, sizeof out);
    AUDIO_InitDMA((u32)out[0], sizeof out[0]);
    AUDIO_StartDMA();           /* runs all the time, plays silence when there's nothing */
}

void audio_end(void) {
    audio_stop();
    AUDIO_StopDMA();
    AUDIO_RegisterDMACallback(NULL);
}

void audio_stop(void) {
    on = paused = 0;
    if (!running) return;
    quit = 1;
    LWP_JoinThread(thread, NULL);
    running = 0;
    rd = wr = 0;
}

void audio_play(s32 (*reader)(void *out, s32 size)) {
    audio_stop();
    read_more = reader;
    rd = wr = 0;
    fill = quit = done = tail = 0;
    hungry = 1;
    memset(level, 0, sizeof level);
    memset(&rs, 0, sizeof rs);
    /* just below the main thread (64), which sleeps most of every frame */
    if (LWP_CreateThread(&thread, decoder, NULL, NULL, 32768, 60) < 0) done = 1;
    else running = 1;
    on = 1;
}

void audio_pause(int p) { paused = p; }

void audio_volume(int v) { gain = v * 4096 / 255 / HEADROOM; }

int audio_finished(void) { return done && rd == wr && tail >= 2; }

int audio_ms(void) {
    u32 r = rd;
    return r > 2 ? (int)((r - 2) * (u64)FRAMES / 48) : 0;   /* the last two are still being played */
}

void audio_bars(float *out) {
    u32 r = rd;
    if (r > 2 && !hungry) memcpy(out, bars[(r - 2) % BLOCKS], sizeof bars[0]);
    else memset(out, 0, sizeof bars[0]);
}
