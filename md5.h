/* MD5 for inputs under 120 bytes (password + salt); writes 32 hex chars */
static void md5hex(const char *s, char *out) {
    static const int r[16] = {7,12,17,22, 5,9,14,20, 4,11,16,23, 6,10,15,21};
    unsigned char m[128] = {0};
    uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    size_t len = strlen(s), total = len < 56 ? 64 : 128;
    memcpy(m, s, len);
    m[len] = 0x80;
    for (int i = 0; i < 4; i++) m[total - 8 + i] = (unsigned char)((len * 8) >> (8 * i));
    for (size_t off = 0; off < total; off += 64) {
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], w[16];
        for (int i = 0; i < 16; i++) {
            unsigned char *p = m + off + i * 4;
            w[i] = p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
        }
        for (int i = 0; i < 64; i++) {
            uint32_t f, g;
            if (i < 16) { f = (b & c) | (~b & d); g = i; }
            else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
            else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
            else { f = c ^ (b | ~d); g = (7 * i) & 15; }
            f += a + (uint32_t)(fabs(sin(i + 1.0)) * 4294967296.0) + w[g];
            int n = r[i / 16 * 4 + i % 4];
            a = d; d = c; c = b;
            b += f << n | f >> (32 - n);
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    }
    for (int i = 0; i < 16; i++) sprintf(out + 2 * i, "%02x", (h[i / 4] >> (8 * (i % 4))) & 255);
}
