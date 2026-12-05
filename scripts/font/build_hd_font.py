# Pack the upscaled SH4 glyphs into <game>\remaster\font\hd_font.bin for the remaster's HD font.
# usage: build_hd_font.py <work dir with glyphs.json + up_<model>\sheet_NN.png> <model> <out file>
# Format (little endian): "SH4F" u32 version=1, u32 scale, u32 count, then count x {u64 cell_hash, u16 w, u16 h,
# u32 offset}, sorted by hash, then the glyph data: (w*scale) x (h*scale) bytes each, 0..255 = glyph level 0..6
# (the runtime maps levels to alpha through the game's own font palette).
import json, struct, sys, os
from PIL import Image

work, model, out = sys.argv[1], sys.argv[2], sys.argv[3]
S = 4
meta = json.load(open(os.path.join(work, 'glyphs.json')))
sheets = {}
entries, blob = [], bytearray()
for hx, v in sorted(meta['glyphs'].items(), key=lambda kv: int(kv[0], 16)):
    n, x, y, w, h = v[:5]
    if n not in sheets:
        sheets[n] = Image.open(os.path.join(work, 'up_' + model, 'sheet_%02d.png' % n)).convert('L')
    g = sheets[n].crop((x * S, y * S, (x + w) * S, (y + h) * S))
    px = bytes(0 if p < 6 else p for p in g.tobytes())   # drop the faint haze the upscaler leaves around strokes
    entries.append((int(hx, 16), w, h, len(blob)))
    blob += px
os.makedirs(os.path.dirname(out), exist_ok=True)
with open(out, 'wb') as f:
    f.write(b'SH4F' + struct.pack('<III', 1, S, len(entries)))
    for hsh, w, h, off in entries:
        f.write(struct.pack('<QHHI', hsh, w, h, off))
    f.write(blob)
print('glyphs', len(entries), 'bytes', os.path.getsize(out))
