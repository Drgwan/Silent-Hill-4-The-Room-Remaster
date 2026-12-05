# SH4 fontdata*.bin glyph decoder (port of 0x00556BC0). Glyph pixels are levels 0..6 (alpha ramp).
import struct, sys, os
HEIGHTS = [32, 26, 32, 26]          # short at 0x006999B6 + font*4
CJK_W   = [25, 20, 25, 20]          # short at 0x006999BC + font*4 (codes >= 0xE0)

class Bits:
    def __init__(s, b, pos): s.b, s.p, s.cnt, s.acc = b, pos, 0x20, 0
    # emulate the 3-bit reader of the original exactly
    def get3(s):
        hi = 0
        if s.cnt > 0x1d:
            w = struct.unpack_from('<I', s.b, s.p)[0] if s.p + 4 <= len(s.b) else 0
            s.p += 4
            hi = (w >> ((s.cnt - 0x1d) & 31)) & 0xe0000000
            s.acc = ((w << ((0x20 - s.cnt) & 31)) & 0xffffffff) | s.acc
            s.cnt -= 0x20
        v = s.acc & 7
        s.cnt += 3
        s.acc = (s.acc >> 3) | hi
        return v

def font_sections(b):
    cnt = struct.unpack_from('<I', b, 0)[0]
    return list(struct.unpack_from('<%dI' % cnt, b, 4))

_lim = {}
def code_limit(b, base):
    """number of valid codes: the offset table ends where the first glyph's data starts"""
    k = (len(b), base, bytes(b[base:base + 64]), bytes(b[-64:]))
    if k not in _lim:
        mn = len(b); n = 0
        for c in range(0x2c80 - 0xe8):
            pos = base + (c + 0xe8) * 2
            if pos + 2 > mn: break
            o = struct.unpack_from('<H', b, pos)[0]
            if o: mn = min(mn, base + o * 4)
            n = c + 1
        _lim[k] = n
    return _lim[k]

def glyph(b, base, code, font):
    """returns (w, h, rows[list of lists of 0..6]) or None"""
    if code >= code_limit(b, base): return None
    ranges = []
    i = base
    while True:
        v = struct.unpack_from('<H', b, i)[0]; i += 2
        if v == 0: break
        ranges.append(v)
    hi = sum(1 for r in ranges if r <= code)
    off = struct.unpack_from('<H', b, base + (code + 0xe8) * 2)[0]
    if off == 0: return None
    w = b[base + 0x10 + code] if code < 0xe0 else CJK_W[font]
    if w == 0: return None
    h = HEIGHTS[font]
    bits = Bits(b, base + (hi * 0x10000 + off) * 4)
    rows = []
    run = 0
    for y in range(h):
        row = []
        for x in range(w):
            if run == 0:
                v = bits.get3()
                if v == 7:
                    v = 0
                    n = bits.get3()
                    if n == 0:
                        n = bits.get3() + 7
                        if n == 7:
                            n = bits.get3() + 14
                            if n == 14:
                                a = bits.get3(); c = bits.get3()
                                n = a + 0x15 + c * 8
                                if n == 0x15:
                                    a = bits.get3(); c = bits.get3(); e = bits.get3()
                                    n = a + 0x54 + c * 8 + e * 0x40
                    run = n
                    # this pixel is a zero; 'run' more zeros follow
            else:
                v = 0; run -= 1
            row.append(v)
        rows.append(row)
    return w, h, rows

if __name__ == '__main__':
    from PIL import Image
    src, outdir = sys.argv[1], sys.argv[2]
    b = open(src, 'rb').read()
    os.makedirs(outdir, exist_ok=True)
    tot = 0
    for f, base in enumerate(font_sections(b)):
        for code in range(0, 0x2c80 - 0xe8):
            try: g = glyph(b, base, code, f)
            except Exception: g = None
            if not g: continue
            w, h, rows = g
            if not any(any(r) for r in rows): continue
            im = Image.new('LA', (w, h))
            im.putdata([(255, int(v * 255 / 6)) for r in rows for v in r])
            im.save(os.path.join(outdir, 'f%d_%04x.png' % (f, code))); tot += 1
            if code >= 0x100 and f >= 0: pass
    print('glyphs', tot)
