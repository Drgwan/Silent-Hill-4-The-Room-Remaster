# Build upscale input sheets from SH4 font files: every unique glyph (by its cell bitmap) that the
# European game or the Arabic translation can draw. Output: sheets/sheet_NN.png (white on black, 8 px gaps)
# + glyphs.json (hash -> sheet, x, y, w, h).
import os, sys, json, struct
sys.path.insert(0, os.path.dirname(__file__))
import fontdec as F
from PIL import Image

CELL_W, CELL_H = 26, 34
def cell_hash(w, h, rows):
    # FNV-1a 64 over the 26x34 cell, one byte (level 0..6) per pixel, glyph at the top-left, rest 0
    hsh = 0xCBF29CE484222325
    for y in range(CELL_H):
        for x in range(CELL_W):
            v = rows[y][x] if (y < h and x < w) else 0
            hsh = ((hsh ^ v) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return hsh

SRC = {}
def load(path):
    b = open(path, 'rb').read(); S = F.font_sections(b); out = {}
    for f in (0, 1):
        for code in range(0, 0x2c80 - 0xe8):
            try: g = F.glyph(b, S[f], code, f)
            except Exception: g = None
            if not g: continue
            w, h, rows = g
            if w > CELL_W or h > CELL_H or not any(any(r) for r in rows): continue
            out[(f, code)] = g; SRC[cell_hash(*g)] = (os.path.basename(os.path.dirname(os.path.dirname(path))), f, code)
    return out

G = r'D:\Silent Hill 4'
orig = load(G + r'\data\fontdata_kr.bin')
ar = load(G + r'\languages\arabic\data\fontdata_kr.bin') if os.path.exists(G + r'\languages\arabic\data\fontdata_kr.bin') else {}
pick = {}
for k, g in orig.items():
    pick[cell_hash(*g)] = g
for k, g in ar.items():
    if k[1] < 0xe0 or orig.get(k) is None or orig[k][2] != g[2]: pick[cell_hash(*g)] = g
print('orig', len(orig), 'arabic', len(ar), 'unique picked', len(pick))

out = sys.argv[1]; os.makedirs(out + r'\sheets', exist_ok=True)
SW = 1024; PAD = 8; PW, PH = CELL_W + PAD, CELL_H + PAD
per_row = SW // PW; rows_per = SW // PH; per_sheet = per_row * rows_per
meta = {}
items = sorted(pick.items())
for si in range(0, len(items), per_sheet):
    sheet = Image.new('L', (SW, SW), 0); n = si // per_sheet
    for j, (hsh, (w, h, rows)) in enumerate(items[si:si + per_sheet]):
        x = (j % per_row) * PW + PAD // 2; y = (j // per_row) * PH + PAD // 2
        for yy in range(h):
            for xx in range(w):
                v = rows[yy][xx]
                if v: sheet.putpixel((x + xx, y + yy), int(round(v * 255 / 6)))
        meta["%016x" % hsh] = [n, x, y, w, h] + list(SRC.get(hsh, ("?", 0, 0)))
    sheet.save(out + r'\sheets\sheet_%02d.png' % n)
json.dump({'cell': [CELL_W, CELL_H], 'pad': PAD, 'glyphs': meta}, open(out + r'\glyphs.json', 'w'))
print('sheets', (len(items) + per_sheet - 1) // per_sheet)
