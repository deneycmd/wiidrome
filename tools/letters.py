#!/usr/bin/env python3
"""Makes letters.h: the non-English letters, taken from the 8x16 linux console
fonts (kbd package, GPL-2.0-or-later). Run: python3 tools/letters.py > letters.h"""
import gzip, struct, unicodedata

DIR = "/usr/share/kbd/consolefonts/"
FONTS = ["latarcyrheb-sun16", "LatGrkCyr-8x16", "eurlatgr"]    # first one wins

def load(name):
    d = gzip.open(DIR + name + ".psfu.gz").read()
    assert d[:2] == b"\x36\x04" and d[3] == 16
    n = 512 if d[2] & 1 else 256
    u = struct.unpack("<%dH" % ((len(d) - 4 - n * 16) // 2), d[4 + n * 16:])
    out, g, seq = {}, 0, False
    for c in u:
        if c == 0xFFFF: g, seq = g + 1, False
        elif c == 0xFFFE: seq = True        # letter combinations, not needed
        elif not seq: out.setdefault(c, d[4 + g * 16:20 + g * 16])
    return out

glyphs = {}
for f in FONTS:
    for c, bits in load(f).items():
        if 0xA0 <= c < 0xE000 and any(bits): glyphs.setdefault(c, bits)

cells, table = [], []       # table: letter -> place in the font, below 256 = plain ascii
for c, bits in glyphs.items():
    if bits not in cells: cells.append(bits)
    table.append((c, 256 + cells.index(bits)))

# letters no font has: the plain letter without the accent is better than a ?
extra = {0x2010: "-", 0x2011: "-", 0x2012: "-", 0x2015: "-", 0x2032: "'", 0x2033: '"', 0x2044: "/", 0x2212: "-",
         0x200A: " ", 0x2009: " ", 0x202F: " ", 0x3000: " ", 0xA0: " "}
for c in [*range(0xA0, 0x250), *range(0x370, 0x530), *range(0x1E00, 0x2190)]:
    if c in glyphs: continue
    k = unicodedata.normalize("NFKD", chr(c))[0]
    if c in extra: table.append((c, ord(extra[c])))
    elif 32 < ord(k) < 127: table.append((c, ord(k)))
    elif ord(k) in glyphs: table.append((c, dict(table)[ord(k)]))
table = sorted(set(table) | {(c, ord(a)) for c, a in extra.items() if c not in glyphs})
assert len({c for c, _ in table}) == len(table) and len(cells) <= 768

print("/* made by tools/letters.py, glyphs from the linux console fonts (kbd, GPL-2.0-or-later) */")
print("static const struct { u16 letter, cell; } letters[] = {")
for i in range(0, len(table), 10): print("".join("{%d,%d}," % t for t in table[i:i + 10]))
print("};\nstatic const u8 letter_bits[][16] = {")
for b in cells: print("{" + ",".join(map(str, b)) + "},")
print("};")
