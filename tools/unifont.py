#!/usr/bin/env python3
"""Makes unifont.bin: Chinese, Japanese, Korean and everything else letters.h
doesn't have. The font is GNU Unifont (GPL-2.0-or-later with font exception, or
OFL-1.1) from https://unifoundry.com/unifont/
Run: python3 tools/unifont.py unifont-18.0.02.hex.gz"""
import gzip, re, struct, sys

have = {int(c) for c in re.findall(r"\{(\d+),\d+\}", open("letters.h").read().split("letter_bits")[0])}

def common(c):
    if c < 0x3000 or 0xA000 <= c < 0xA4D0: return True
    for enc in ("gb2312", "big5", "shift_jis", "euc_kr"):   # what these languages use day to day
        try:
            if len(chr(c).encode(enc)) <= 2: return True
        except UnicodeEncodeError: pass
    return False

sets = {16: [], 32: []}     # bytes per letter: 8 and 16 pixels wide
for l in gzip.open(sys.argv[1], "rt"):
    c, bits = l.strip().split(":")
    c, bits = int(c, 16), bytes.fromhex(bits)
    if 0xA0 <= c < 0xFFFF and not 0xE000 <= c < 0xF900 and c not in have and common(c): sets[len(bits)].append((c, bits))

with open("unifont.bin", "wb") as f:
    f.write(struct.pack(">HH", len(sets[16]), len(sets[32])))
    for s in sets.values(): f.write(b"".join(struct.pack(">H", c) for c, _ in sorted(s)))
    for s in sets.values(): f.write(b"".join(b for _, b in sorted(s)))
print({k: len(v) for k, v in sets.items()})
