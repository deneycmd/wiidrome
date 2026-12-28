/* Turns any mp3 sample rate into 48 kHz. Every in-between sample is worked out
   from the 16 real ones around it, and the position carries over from one mp3
   frame to the next. */
#define TAPS 16
#define MAX_PHASES 640          /* enough for 11025 Hz, 44100 needs 160 */

typedef struct {
    int rate, up, down, phase;
    float hist[2][TAPS + 1152];
    float tap[MAX_PHASES][TAPS];
} Resampler;

static void resample_init(Resampler *r, int rate) {
    int a = rate, b = 48000;
    while (b) { int t = a % b; a = b; b = t; }
    memset(r, 0, sizeof *r);
    r->rate = rate;
    r->up = 48000 / a;
    r->down = rate / a;
    if (r->up > MAX_PHASES) r->up = MAX_PHASES;
    for (int p = 0; p < r->up; p++) {
        float sum = 0;
        for (int i = 0; i < TAPS; i++) {
            float x = i - (TAPS / 2 - 1) - (float)p / r->up, w = x / (TAPS / 2);
            float s = fabsf(x) < 1e-6f ? 0.95f : sinf(M_PI * 0.95f * x) / (M_PI * x);
            w = fabsf(w) >= 1 ? 0 : 0.42f + 0.5f * cosf(M_PI * w) + 0.08f * cosf(2 * M_PI * w);
            sum += r->tap[p][i] = s * w;
        }
        for (int i = 0; i < TAPS; i++) r->tap[p][i] /= sum;
    }
}

static short to_short(float v) {
    return v >= 32767 ? 32767 : v <= -32768 ? -32768 : (short)(v < 0 ? v - 0.5f : v + 0.5f);
}

/* the caller puts n new samples per channel at hist[c] + TAPS first */
static void resample(Resampler *r, int n, void (*emit)(short left, short right)) {
    int at = 0;
    while (at < n) {
        const float *t = r->tap[r->phase], *l = r->hist[0] + at + 1, *q = r->hist[1] + at + 1;
        float a = 0, b = 0;
        for (int i = 0; i < TAPS; i++) { a += l[i] * t[i]; b += q[i] * t[i]; }
        emit(to_short(a), to_short(b));
        r->phase += r->down;
        while (r->phase >= r->up) { r->phase -= r->up; at++; }
    }
    /* at can only end past n when going down in rate, which mp3 never does here */
    for (int c = 0; c < 2; c++) memmove(r->hist[c], r->hist[c] + n, TAPS * sizeof(float));
}
