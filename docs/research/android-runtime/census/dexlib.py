# SPDX-License-Identifier: GPL-2.0-or-later
"""A small read-only dex parser for the census of an app (no third-party packages).

Parses the header, the id tables, class definitions, class data and code items, and
decodes every instruction's opcode and constant-pool reference. Reads untrusted
input: run the scripts that import it with `python3 -I`.
"""
import struct
from array import array

# Instruction formats -> size in 16-bit code units.
FMT_SIZE = {'10x': 1, '12x': 1, '11n': 1, '11x': 1, '10t': 1, '20t': 2, '22x': 2, '21t': 2,
            '21s': 2, '21h': 2, '21c': 2, '23x': 2, '22b': 2, '22t': 2, '22s': 2, '22c': 2,
            '30t': 3, '32x': 3, '31i': 3, '31t': 3, '31c': 3, '35c': 3, '3rc': 3,
            '45cc': 4, '4rcc': 4, '51l': 5}

def _ops():
    t = [None] * 256
    def s(i, name, fmt, ref=None):
        t[i] = (name, fmt, ref)
    for i, (n, f) in enumerate([('nop', '10x'), ('move', '12x'), ('move/from16', '22x'), ('move/16', '32x'),
            ('move-wide', '12x'), ('move-wide/from16', '22x'), ('move-wide/16', '32x'),
            ('move-object', '12x'), ('move-object/from16', '22x'), ('move-object/16', '32x'),
            ('move-result', '11x'), ('move-result-wide', '11x'), ('move-result-object', '11x'),
            ('move-exception', '11x'), ('return-void', '10x'), ('return', '11x'),
            ('return-wide', '11x'), ('return-object', '11x'), ('const/4', '11n'), ('const/16', '21s'),
            ('const', '31i'), ('const/high16', '21h'), ('const-wide/16', '21s'),
            ('const-wide/32', '31i'), ('const-wide', '51l'), ('const-wide/high16', '21h')]):
        s(i, n, f)
    s(0x1a, 'const-string', '21c', 'string'); s(0x1b, 'const-string/jumbo', '31c', 'string')
    s(0x1c, 'const-class', '21c', 'type'); s(0x1d, 'monitor-enter', '11x'); s(0x1e, 'monitor-exit', '11x')
    s(0x1f, 'check-cast', '21c', 'type'); s(0x20, 'instance-of', '22c', 'type')
    s(0x21, 'array-length', '12x'); s(0x22, 'new-instance', '21c', 'type')
    s(0x23, 'new-array', '22c', 'type'); s(0x24, 'filled-new-array', '35c', 'type')
    s(0x25, 'filled-new-array/range', '3rc', 'type'); s(0x26, 'fill-array-data', '31t')
    s(0x27, 'throw', '11x'); s(0x28, 'goto', '10t'); s(0x29, 'goto/16', '20t'); s(0x2a, 'goto/32', '30t')
    s(0x2b, 'packed-switch', '31t'); s(0x2c, 'sparse-switch', '31t')
    for i, n in enumerate(['cmpl-float', 'cmpg-float', 'cmpl-double', 'cmpg-double', 'cmp-long']):
        s(0x2d + i, n, '23x')
    for i, n in enumerate(['eq', 'ne', 'lt', 'ge', 'gt', 'le']):
        s(0x32 + i, 'if-' + n, '22t'); s(0x38 + i, 'if-' + n + 'z', '21t')
    kinds = ['', '-wide', '-object', '-boolean', '-byte', '-char', '-short']
    for i, k in enumerate(kinds):
        s(0x44 + i, 'aget' + k, '23x'); s(0x4b + i, 'aput' + k, '23x')
        s(0x52 + i, 'iget' + k, '22c', 'field'); s(0x59 + i, 'iput' + k, '22c', 'field')
        s(0x60 + i, 'sget' + k, '21c', 'field'); s(0x67 + i, 'sput' + k, '21c', 'field')
    for i, n in enumerate(['virtual', 'super', 'direct', 'static', 'interface']):
        s(0x6e + i, 'invoke-' + n, '35c', 'method'); s(0x74 + i, 'invoke-' + n + '/range', '3rc', 'method')
    un = ['neg-int', 'not-int', 'neg-long', 'not-long', 'neg-float', 'neg-double', 'int-to-long',
          'int-to-float', 'int-to-double', 'long-to-int', 'long-to-float', 'long-to-double',
          'float-to-int', 'float-to-long', 'float-to-double', 'double-to-int', 'double-to-long',
          'double-to-float', 'int-to-byte', 'int-to-char', 'int-to-short']
    for i, n in enumerate(un):
        s(0x7b + i, n, '12x')
    bi = ['add', 'sub', 'mul', 'div', 'rem', 'and', 'or', 'xor', 'shl', 'shr', 'ushr']
    bf = ['add', 'sub', 'mul', 'div', 'rem']
    names = [b + '-int' for b in bi] + [b + '-long' for b in bi] + [b + '-float' for b in bf] + [b + '-double' for b in bf]
    for i, n in enumerate(names):
        s(0x90 + i, n, '23x'); s(0xb0 + i, n + '/2addr', '12x')
    for i, n in enumerate(['add', 'rsub', 'mul', 'div', 'rem', 'and', 'or', 'xor']):
        s(0xd0 + i, n + '-int/lit16', '22s')
    for i, n in enumerate(['add', 'rsub', 'mul', 'div', 'rem', 'and', 'or', 'xor', 'shl', 'shr', 'ushr']):
        s(0xd8 + i, n + '-int/lit8', '22b')
    s(0xfa, 'invoke-polymorphic', '45cc', 'method'); s(0xfb, 'invoke-polymorphic/range', '4rcc', 'method')
    s(0xfc, 'invoke-custom', '35c', 'call_site'); s(0xfd, 'invoke-custom/range', '3rc', 'call_site')
    s(0xfe, 'const-method-handle', '21c', 'method_handle'); s(0xff, 'const-method-type', '21c', 'proto')
    for i in range(256):
        if t[i] is None:
            t[i] = ('unused-%02x' % i, '10x', None)
    return t

OPS = _ops()
OP_SIZE = [FMT_SIZE[f] for (_, f, _) in OPS]
OP_REF = [r for (_, _, r) in OPS]
OP_NAME = [n for (n, _, _) in OPS]

ACC_STATIC, ACC_NATIVE, ACC_ABSTRACT, ACC_INTERFACE = 0x8, 0x100, 0x400, 0x200


def uleb(b, o):
    r = 0; sh = 0
    while True:
        x = b[o]; o += 1
        r |= (x & 0x7f) << sh
        if x < 0x80:
            return r, o
        sh += 7


class Method:
    __slots__ = ('idx', 'flags', 'code_off', 'insns_units', 'cls')


class ClassDef:
    __slots__ = ('type_idx', 'name', 'flags', 'super', 'interfaces', 'methods', 'fields', 'source')


class Dex:
    def __init__(self, data, label=''):
        self.b = b = data
        self.label = label
        if b[:4] != b'dex\n':
            raise ValueError('not a dex: ' + label)
        self.version = b[4:7].decode()
        (self.file_size, hdr, endian, link_size, link_off, map_off, sid_n, sid_off, tid_n, tid_off,
         pid_n, pid_off, fid_n, fid_off, mid_n, mid_off, cd_n, cd_off, data_size, data_off) = \
            struct.unpack_from('<20I', b, 0x20)
        self._sid = struct.unpack_from('<%dI' % sid_n, b, sid_off)
        self._strings = [None] * sid_n
        self.type_str = list(struct.unpack_from('<%dI' % tid_n, b, tid_off))
        self.types = [self.string(i) for i in self.type_str]
        self.protos = []
        for i in range(pid_n):
            shorty, ret, poff = struct.unpack_from('<3I', b, pid_off + 12 * i)
            params = self._typelist(poff)
            self.protos.append((ret, params))
        self.fields = []
        for i in range(fid_n):
            c, t, n = struct.unpack_from('<HHI', b, fid_off + 8 * i)
            self.fields.append((c, t, n))
        self.methods = []
        for i in range(mid_n):
            c, p, n = struct.unpack_from('<HHI', b, mid_off + 8 * i)
            self.methods.append((c, p, n))
        self.call_sites = []
        self.method_handles = []
        if map_off:
            (n,) = struct.unpack_from('<I', b, map_off)
            for i in range(n):
                typ, _, size, off = struct.unpack_from('<HHII', b, map_off + 4 + 12 * i)
                if typ == 0x0007:
                    self.call_sites = list(struct.unpack_from('<%dI' % size, b, off))
                elif typ == 0x0008:
                    self.method_handles = [struct.unpack_from('<HHHH', b, off + 8 * k) for k in range(size)]
        self.classes = []
        for i in range(cd_n):
            (ct, fl, sup, ioff, src, aoff, cdoff, svoff) = struct.unpack_from('<8I', b, cd_off + 32 * i)
            c = ClassDef()
            c.type_idx = ct; c.name = self.types[ct]; c.flags = fl
            c.super = self.types[sup] if sup != 0xffffffff else None
            c.interfaces = [self.types[t] for t in self._typelist(ioff)]
            c.source = self.string(src) if src != 0xffffffff else None
            c.methods = []; c.fields = []
            if cdoff:
                self._class_data(c, cdoff)
            self.classes.append(c)

    def _typelist(self, off):
        if not off:
            return []
        (n,) = struct.unpack_from('<I', self.b, off)
        return list(struct.unpack_from('<%dH' % n, self.b, off + 4))

    def string(self, i):
        s = self._strings[i]
        if s is None:
            o = self._sid[i]
            _, o = uleb(self.b, o)
            e = self.b.index(b'\0', o)
            s = self.b[o:e].decode('utf-8', 'replace')  # MUTF-8; good enough for names
            self._strings[i] = s
        return s

    def _class_data(self, c, o):
        b = self.b
        sf, o = uleb(b, o); inf, o = uleb(b, o); dm, o = uleb(b, o); vm, o = uleb(b, o)
        for n in (sf, inf):
            idx = 0
            for _ in range(n):
                d, o = uleb(b, o); fl, o = uleb(b, o)
                idx += d
                c.fields.append((idx, fl))
        for n in (dm, vm):
            idx = 0
            for _ in range(n):
                d, o = uleb(b, o); fl, o = uleb(b, o); co, o = uleb(b, o)
                idx += d
                m = Method(); m.idx = idx; m.flags = fl; m.code_off = co; m.cls = c
                m.insns_units = struct.unpack_from('<I', b, co + 12)[0] if co else 0
                c.methods.append(m)

    # ---- names -------------------------------------------------------------
    def method_class(self, mi):
        return self.types[self.methods[mi][0]]

    def method_name(self, mi):
        return self.string(self.methods[mi][2])

    def proto_sig(self, pi):
        ret, params = self.protos[pi]
        return '(' + ''.join(self.types[p] for p in params) + ')' + self.types[ret]

    def method_sig(self, mi):
        c, p, n = self.methods[mi]
        return self.proto_sig(p)

    def method_full(self, mi):
        c, p, n = self.methods[mi]
        return '%s->%s%s' % (self.types[c], self.string(n), self.proto_sig(p))

    def field_full(self, fi):
        c, t, n = self.fields[fi]
        return '%s->%s:%s' % (self.types[c], self.string(n), self.types[t])

    # ---- code ---------------------------------------------------------------
    def insns(self, code_off):
        """Yield (opcode, ref_index_or_None, second_ref_or_None, unit_offset) for one code item."""
        b = self.b
        n = struct.unpack_from('<I', b, code_off + 12)[0]
        u = array('H'); u.frombytes(b[code_off + 16: code_off + 16 + 2 * n])
        pc = 0
        while pc < n:
            w = u[pc]; op = w & 0xff
            if op == 0 and w != 0:  # payload pseudo-instructions
                if w == 0x0100:
                    pc += u[pc + 1] * 2 + 4
                elif w == 0x0200:
                    pc += u[pc + 1] * 4 + 2
                elif w == 0x0300:
                    width = u[pc + 1]; size = u[pc + 2] | (u[pc + 3] << 16)
                    pc += (size * width + 1) // 2 + 4
                else:
                    pc += 1
                continue
            r = OP_REF[op]
            if r is None:
                yield op, None, None, pc
            elif op == 0x1b:
                yield op, u[pc + 1] | (u[pc + 2] << 16), None, pc
            elif op >= 0xfa and op <= 0xfb:
                yield op, u[pc + 1], u[pc + 3], pc
            else:
                yield op, u[pc + 1], None, pc
            pc += OP_SIZE[op]

    def tries_handlers_types(self, code_off):
        """Types caught by the code item's handlers."""
        b = self.b
        regs, ins, outs, tries, dbg, n = struct.unpack_from('<4HII', b, code_off)
        if not tries:
            return []
        o = code_off + 16 + 2 * n
        if n % 2:
            o += 2
        o += 8 * tries
        out = []
        size, o = uleb(b, o)
        for _ in range(size):
            # sleb128
            r = 0; sh = 0
            while True:
                x = b[o]; o += 1
                r |= (x & 0x7f) << sh; sh += 7
                if x < 0x80:
                    break
            if x & 0x40:
                r -= 1 << sh
            for _ in range(abs(r)):
                t, o = uleb(b, o); _, o = uleb(b, o)
                out.append(t)
            if r <= 0:
                _, o = uleb(b, o)
        return out


def load_dexes_from_dir(d):
    import os, re
    fs = sorted([f for f in os.listdir(d) if re.match(r'classes\d*\.dex$', f)],
                key=lambda f: int(re.findall(r'\d+', f)[0]) if re.findall(r'\d+', f) else 1)
    return [Dex(open(os.path.join(d, f), 'rb').read(), os.path.join(d, f)) for f in fs]


def pkg(desc):
    """Java package of a type descriptor Lfoo/bar/Baz; -> foo.bar"""
    d = desc.lstrip('[')
    if not d.startswith('L'):
        return '<primitive>'
    s = d[1:-1]
    return s.rsplit('/', 1)[0].replace('/', '.') if '/' in s else '<default>'


def elem(desc):
    return desc.lstrip('[')
