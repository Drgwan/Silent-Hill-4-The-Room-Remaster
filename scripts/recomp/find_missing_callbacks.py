"""Find code addresses referenced from data / code immediates that the recompiler does not know
as functions (likely callbacks reached only through pointers). Prints candidates in gaps."""
import bisect
import json
import struct
import sys
from capstone import Cs, CS_ARCH_X86, CS_MODE_32

exe = open('build/recomp/sh4_flat.exe', 'rb').read()
fs = json.load(open('build/recomp/disasm/functions.json'))
known = {int(f['start'], 16) for f in fs}
F = sorted((int(f['start'], 16), int(f['end'], 16)) for f in fs)
S = [a for a, _ in F]


def inside(va):
    i = bisect.bisect_right(S, va) - 1
    return i >= 0 and va < F[i][1]


md = Cs(CS_ARCH_X86, CS_MODE_32)
cand = {}
for off in range(0x1b7000, len(exe) - 4, 4):
    v = struct.unpack_from('<I', exe, off)[0]
    if 0x401000 <= v < 0x5b7000 and v not in known and v % 16 == 0:
        cand.setdefault(v, 'data@%x' % (off + 0x400000))
for ins in md.disasm(exe[0x1000:0x1b7000], 0x401000):
    if ins.mnemonic in ('push', 'mov'):
        for tok in ins.op_str.replace(',', ' ').replace(']', ' ').replace('[', ' ').split():
            if tok.startswith('0x'):
                v = int(tok, 16)
                if 0x401000 <= v < 0x5b7000 and v % 16 == 0 and v not in known:
                    cand.setdefault(v, 'imm@%x' % ins.address)
gap = []
for v in sorted(cand):
    if inside(v):
        continue
    first = list(md.disasm(exe[v - 0x400000:v - 0x400000 + 24], v, count=3))
    txt = '; '.join(f'{x.mnemonic} {x.op_str}' for x in first)
    if not first or first[0].mnemonic in ('int3', 'nop', 'add') and 'byte ptr [eax], al' in first[0].op_str:
        continue
    gap.append((v, cand[v], txt))
for v, src, txt in gap:
    print('0x%08X  %-14s %s' % (v, src, txt))
print('total', len(gap), file=sys.stderr)
