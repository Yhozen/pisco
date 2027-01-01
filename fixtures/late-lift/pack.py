# XOR .secret in the file, up to the end marker
import sys, struct
f = sys.argv[1]; d = bytearray(open(f, 'rb').read()); pe = struct.unpack_from('<I', d, 0x3c)[0]
n = struct.unpack_from('<H', d, pe + 6)[0]; opt = struct.unpack_from('<H', d, pe + 20)[0]
for i in range(n):
    o = pe + 24 + opt + 40 * i
    if d[o:o + 8].rstrip(b'\0') == b'.secret':
        vs, va, rs, ro = struct.unpack_from('<IIII', d, o + 8); end = d.index(b'END\0', ro)
        for k in range(ro, end): d[k] ^= 0x5A
        print('packed', end - ro, 'bytes at rva', hex(va)); break
else: sys.exit('no .secret')
open(f, 'wb').write(d)
