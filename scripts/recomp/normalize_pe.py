"""Re-lay a PE32 so every section's file offset equals its RVA (FileAlignment = 0x1000).

SH3's exe already had this layout; SH4's uses 0x200 file alignment. The pipeline
(pe2xbe / seeds / fix_functions) assumes file offset == RVA, so normalise first.
Code and data bytes are unchanged; only the on-disk layout moves.
"""
import struct
import sys

ALIGN = 0x1000


def up(x, a=ALIGN):
    return (x + a - 1) & ~(a - 1)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    d = bytearray(open(src, "rb").read())
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    nsec = struct.unpack_from("<H", d, pe + 6)[0]
    optsz = struct.unpack_from("<H", d, pe + 20)[0]
    opt = pe + 24
    sh = opt + optsz
    hdr_size = struct.unpack_from("<I", d, opt + 60)[0]
    assert sh + nsec * 40 <= ALIGN, "headers do not fit in one page"

    secs = []
    for i in range(nsec):
        o = sh + i * 40
        vs, va, rs, ro = struct.unpack_from("<IIII", d, o + 8)
        secs.append((o, vs, va, rs, ro))

    end = max(va + up(min(rs, max(vs, rs))) for _, vs, va, rs, _ in secs if rs)
    out = bytearray(end)
    out[:hdr_size] = d[:hdr_size]
    for o, vs, va, rs, ro in secs:
        if rs:
            n = min(rs, up(vs) if vs else rs)
            out[va:va + n] = d[ro:ro + n]
            struct.pack_into("<II", out, o + 16, up(n), va)   # SizeOfRawData, PointerToRawData
        else:
            struct.pack_into("<II", out, o + 16, 0, 0)
    struct.pack_into("<I", out, opt + 36, ALIGN)   # FileAlignment
    struct.pack_into("<I", out, opt + 60, ALIGN)   # SizeOfHeaders
    struct.pack_into("<I", out, opt + 64, 0)       # CheckSum (no longer valid)
    open(dst, "wb").write(out)
    print(f"{dst}: {len(out)} bytes, {nsec} sections re-laid at RVA offsets")


if __name__ == "__main__":
    main()
