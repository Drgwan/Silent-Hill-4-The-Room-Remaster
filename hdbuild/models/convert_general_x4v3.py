"""Write realesr-general-x4v3 as an ncnn model in exactly the layout of the official
realesr-animevideov3-x4 files (same SRVGGNetCompact architecture, 32 body convs instead of 16)."""
import struct, numpy as np, torch, os
sd = torch.load(r'C:\Users\azuzs\Tools\upscale\models\realesr-general-x4v3.pth', map_location='cpu')['params']
OUT = r'C:\Users\azuzs\Tools\realesrgan-ncnn\models'
n_conv = 32
layers, binp = [], bytearray()
blob = 'data'
layers.append(('Input', 'input.1', 0, 1, ['data'], [], ''))
layers.append(('Split', 'splitncnn_input0', 1, 2, ['data'], ['in_a', 'in_b'], ''))
cur = 'in_b'; k = 0
def conv(idx, cin, cout):
    global cur, k
    w = sd['body.%d.weight' % idx].numpy().astype(np.float16); b = sd['body.%d.bias' % idx].numpy().astype(np.float32)
    binp.extend(struct.pack('<I', 0x01306B47)); binp.extend(w.tobytes()); binp.extend(b.tobytes())
    o = 'c%d' % k; k += 1
    layers.append(('Convolution', 'Conv_%d' % idx, 1, 1, [cur], [o], '0=%d 1=3 4=1 5=1 6=%d' % (cout, w.size)))
    cur = o
def prelu(idx):
    global cur, k
    s = sd['body.%d.weight' % idx].numpy().astype(np.float32)
    binp.extend(s.tobytes())
    o = 'p%d' % k; k += 1
    layers.append(('PReLU', 'PRelu_%d' % idx, 1, 1, [cur], [o], '0=%d' % s.size))
    cur = o
conv(0, 3, 64); prelu(1)
for i in range(n_conv):
    conv(2 + 2 * i, 64, 64); prelu(3 + 2 * i)
last = 2 + 2 * n_conv
conv(last, 64, 48)
layers.append(('PixelShuffle', 'DepthToSpace', 1, 1, [cur], ['ps'], '0=4'))
layers.append(('Interp', 'Resize', 1, 1, ['in_a'], ['up'], '0=1 1=4.000000e+00 2=4.000000e+00'))
layers.append(('BinaryOp', 'Add', 2, 1, ['ps', 'up'], ['output'], ''))
nblobs = len({b for l in layers for b in l[5]} | {'data'})
with open(os.path.join(OUT, 'realesr-general-x4v3.param'), 'w', newline='\n') as f:
    f.write('7767517\n%d %d\n' % (len(layers), nblobs))
    for t, n, ni, no, ins, outs, p in layers:
        outs = outs or ins
        if t == 'Input': ins_s, outs = '', ['data']
        else: ins_s = ' '.join(ins)
        f.write(('%-24s %-24s %d %d %s %s %s' % (t, n, ni, no, ins_s, ' '.join(outs), p)).replace('  ', ' ').rstrip() + '\n')
open(os.path.join(OUT, 'realesr-general-x4v3.bin'), 'wb').write(binp)
print(len(layers), nblobs, len(binp))
