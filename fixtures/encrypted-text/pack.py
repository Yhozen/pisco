# XOR what is between the two marks, and print the range's addresses (the exe is linked at a fixed base)
import sys, struct
f = sys.argv[1]; d = bytearray(open(f, 'rb').read()); pe = struct.unpack_from('<I', d, 0x3c)[0]
n = struct.unpack_from('<H', d, pe + 6)[0]; opt = struct.unpack_from('<H', d, pe + 20)[0]; base = struct.unpack_from('<I', d, pe + 52)[0]
a, b = d.index(b'<secret>') + 8, d.index(b'</secret')
for i in range(n):
    vs, va, rs, ro = struct.unpack_from('<IIII', d, pe + 24 + opt + 40 * i + 8)
    if ro <= a < ro + rs: print('%x-%x' % (base + va + a - ro, base + va + b - ro))
for k in range(a, b): d[k] ^= 0x5A
open(f, 'wb').write(d)
