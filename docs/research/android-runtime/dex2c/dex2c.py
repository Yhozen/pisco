#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""dex2c: translate Dalvik bytecode to C, one C file per class (a throwaway prototype of the research spike).

  dex2c.py --out DIR [--app] [--stats FILE] [--only-classes LIST] a.dex [b.dex ...]

Registers: a 32-bit register is a C local `int32_t rN` (an int, a float's bits, or a reference: wasm32 pointers are
32-bit, so if-eqz and if-eq work on both); a wide pair is `int64_t wN` (a long or a double's bits). Clang turns them
into wasm locals. A reference is also written to the method's frame on the shadow stack (`ROOT`) every time a register
is defined with one, so a non-moving collector could find every live reference by scanning the shadow stack.
Exceptions are a pending-exception global checked after every call, with a goto to the try block's dispatch.

Without --app, every referenced class must be in the dex or in LIB below (the fixture's closed world). With --app,
classes of the class library that LIB does not know get placeholder layouts (constant vtable slots and field offsets
derived from a hash), so the code has the shape it would have if the library were translated with the app.
"""
import argparse
import hashlib
import json
import os
import struct
import sys
import time

NO_INDEX = 0xFFFFFFFF
ACC_PUBLIC, ACC_PRIVATE, ACC_PROTECTED, ACC_STATIC, ACC_FINAL = 0x1, 0x2, 0x4, 0x8, 0x10
ACC_SYNCHRONIZED, ACC_NATIVE, ACC_INTERFACE, ACC_ABSTRACT, ACC_CONSTRUCTOR = 0x20, 0x100, 0x200, 0x400, 0x10000

# --------------------------------------------------------------------------------------------------------------- dex


def uleb(d, o):
    r = s = 0
    while True:
        b = d[o]
        o += 1
        r |= (b & 0x7F) << s
        s += 7
        if b < 0x80:
            return r, o


def sleb(d, o):
    r = s = 0
    while True:
        b = d[o]
        o += 1
        r |= (b & 0x7F) << s
        s += 7
        if b < 0x80:
            if b & 0x40:
                r -= 1 << s
            return r, o


def mutf8_units(b):
    """MUTF-8 bytes -> list of UTF-16 code units (surrogates come encoded one by one)."""
    out, i, n = [], 0, len(b)
    while i < n:
        c = b[i]
        if c < 0x80:
            out.append(c)
            i += 1
        elif c & 0xE0 == 0xC0:
            out.append(((c & 0x1F) << 6) | (b[i + 1] & 0x3F))
            i += 2
        else:
            out.append(((c & 0x0F) << 12) | ((b[i + 1] & 0x3F) << 6) | (b[i + 2] & 0x3F))
            i += 3
    return out


class Code:
    __slots__ = ('regs', 'ins', 'outs', 'insns', 'tries')


class Dex:
    def __init__(self, path):
        self.path = path
        with open(path, 'rb') as f:
            self.d = d = f.read()
        if d[:4] != b'dex\n':
            raise ValueError('not a dex file: ' + path)
        (self.n_str, self.o_str, self.n_type, self.o_type, self.n_proto, self.o_proto, self.n_field, self.o_field,
         self.n_meth, self.o_meth, self.n_cdef, self.o_cdef) = struct.unpack_from('<12I', d, 0x38)
        self._str = {}
        self.types = [self.string(struct.unpack_from('<I', d, self.o_type + 4 * i)[0]) for i in range(self.n_type)]
        self.protos = []
        for i in range(self.n_proto):
            _shorty, ret, poff = struct.unpack_from('<III', d, self.o_proto + 12 * i)
            self.protos.append((self.type_list(poff), self.types[ret]))
        self.fields = []
        for i in range(self.n_field):
            c, t, n = struct.unpack_from('<HHI', d, self.o_field + 8 * i)
            self.fields.append((self.types[c], self.string(n), self.types[t]))
        self.methods = []
        for i in range(self.n_meth):
            c, p, n = struct.unpack_from('<HHI', d, self.o_meth + 8 * i)
            params, ret = self.protos[p]
            self.methods.append((self.types[c], self.string(n), params, ret))

    def string(self, i):
        s = self._str.get(i)
        if s is None:
            off = struct.unpack_from('<I', self.d, self.o_str + 4 * i)[0]
            _n, o = uleb(self.d, off)
            e = self.d.index(b'\0', o)
            units = mutf8_units(self.d[o:e])
            s = ''.join(chr(u) for u in units)  # lone surrogates survive as chars
            self._str[i] = s
        return s

    def string_units(self, i):
        return [ord(c) for c in self.string(i)]

    def type_list(self, off):
        if off == 0:
            return ()
        n = struct.unpack_from('<I', self.d, off)[0]
        return tuple(self.types[struct.unpack_from('<H', self.d, off + 4 + 2 * k)[0]] for k in range(n))

    def code(self, off):
        d = self.d
        c = Code()
        c.regs, c.ins, c.outs, ntries, _dbg, n = struct.unpack_from('<HHHHII', d, off)
        c.insns = struct.unpack_from('<%dH' % n, d, off + 16)
        c.tries = []
        if ntries:
            to = off + 16 + 2 * n
            if n & 1:
                to += 2
            ho = to + 8 * ntries
            for k in range(ntries):
                start, cnt, hoff = struct.unpack_from('<IHH', d, to + 8 * k)
                o = ho + hoff
                size, o = sleb(d, o)
                hs = []
                for _ in range(abs(size)):
                    t, o = uleb(d, o)
                    a, o = uleb(d, o)
                    hs.append((self.types[t], a))
                if size <= 0:
                    a, o = uleb(d, o)
                    hs.append((None, a))
                c.tries.append((start, start + cnt, hs))
        return c

    def encoded_array(self, off):
        d = self.d
        n, o = uleb(d, off)
        vals = []
        for _ in range(n):
            v, o = self.encoded_value(o)
            vals.append(v)
        return vals

    def encoded_value(self, o):
        d = self.d
        b = d[o]
        o += 1
        t, arg = b & 0x1F, b >> 5
        if t in (0x1E,):
            return ('null', None), o
        if t == 0x1F:
            return ('Z', arg), o
        size = arg + 1
        raw = int.from_bytes(d[o:o + size], 'little')
        o2 = o + size
        if t in (0x00, 0x02, 0x04, 0x06):  # signed
            if raw & (1 << (8 * size - 1)):
                raw -= 1 << (8 * size)
            return ({0: 'B', 2: 'S', 4: 'I', 6: 'J'}[t], raw), o2
        if t == 0x03:
            return ('C', raw), o2
        if t == 0x10:
            return ('Fbits', raw << (8 * (4 - size))), o2
        if t == 0x11:
            return ('Dbits', raw << (8 * (8 - size))), o2
        if t == 0x17:
            return ('str', raw), o2
        if t == 0x18:
            return ('type', self.types[raw]), o2
        if t == 0x1C:
            n, o = uleb(d, o)
            for _ in range(n):
                _v, o = self.encoded_value(o)
            return ('other', None), o
        if t == 0x1D:
            _ti, o = uleb(d, o)
            n, o = uleb(d, o)
            for _ in range(n):
                _ni, o = uleb(d, o)
                _v, o = self.encoded_value(o)
            return ('other', None), o
        return ('other', None), o2

    def class_defs(self):
        d = self.d
        for i in range(self.n_cdef):
            (ci, flags, sup, ioff, _src, _ann, data_off, sv_off) = struct.unpack_from('<8I', d, self.o_cdef + 32 * i)
            yield ci, flags, sup, ioff, data_off, sv_off

# ----------------------------------------------------------------------------------------------------- the world


class Field:
    __slots__ = ('cls', 'name', 'type', 'flags', 'init')

    def __init__(self, cls, name, typ, flags):
        self.cls, self.name, self.type, self.flags, self.init = cls, name, typ, flags, None


class Method:
    __slots__ = ('cls', 'name', 'params', 'ret', 'flags', 'code', 'dex', 'mid')

    def __init__(self, cls, name, params, ret, flags, code=None, dex=None, mid=None):
        self.cls, self.name, self.params, self.ret, self.flags = cls, name, params, ret, flags
        self.code, self.dex, self.mid = code, dex, mid

    @property
    def sig(self):
        return self.name + '(' + ''.join(self.params) + ')' + self.ret

    @property
    def static(self):
        return bool(self.flags & ACC_STATIC)

    @property
    def is_virtual(self):
        return not (self.flags & (ACC_STATIC | ACC_PRIVATE)) and self.name not in ('<init>', '<clinit>')


class Cls:
    def __init__(self, desc, sup, ifaces, flags, lib=False):
        self.desc, self.super, self.ifaces, self.flags, self.lib = desc, sup, list(ifaces), flags, lib
        self.sfields, self.ifields, self.methods = [], [], []
        self.lib_size = None
        self.dex = None

    @property
    def interface(self):
        return bool(self.flags & ACC_INTERFACE)


def parse_sig(sig):
    name, rest = sig.split('(', 1)
    ps, ret = rest.split(')')
    params, i = [], 0
    while i < len(ps):
        j = i
        while ps[j] == '[':
            j += 1
        if ps[j] == 'L':
            j = ps.index(';', j)
        params.append(ps[i:j + 1])
        i = j + 1
    return name, tuple(params), ret


OBJ, STR, THR = 'Ljava/lang/Object;', 'Ljava/lang/String;', 'Ljava/lang/Throwable;'
# The class library the runtime (rt.c) provides: superclass, flags, interfaces, instance size, and the virtual methods
# in vtable order. Methods of final classes and methods not listed are called directly (the runtime defines them).
LIB = {
    OBJ: (None, 0, [], 8, ['equals(Ljava/lang/Object;)Z', 'hashCode()I', 'toString()Ljava/lang/String;']),
    'Ljava/lang/Class;': (OBJ, ACC_FINAL, [], 8, []),
    STR: (OBJ, ACC_FINAL, [], 20, ['equals(Ljava/lang/Object;)Z', 'hashCode()I', 'toString()Ljava/lang/String;']),
    'Ljava/lang/StringBuilder;': (OBJ, ACC_FINAL, [], 20, ['toString()Ljava/lang/String;']),
    'Ljava/io/PrintStream;': (OBJ, ACC_FINAL, [], 12, []),
    'Ljava/lang/System;': (OBJ, ACC_FINAL, [], 8, []),
    'Ljava/lang/Float;': (OBJ, ACC_FINAL, [], 8, []),
    'Ljava/lang/Integer;': (OBJ, ACC_FINAL, [], 8, []),
    'Ljava/lang/Long;': (OBJ, ACC_FINAL, [], 8, []),
    'Ljava/lang/Double;': (OBJ, ACC_FINAL, [], 8, []),
    'Ljava/lang/reflect/Array;': (OBJ, ACC_FINAL, [], 8, []),
    'Ljava/lang/Runnable;': (None, ACC_INTERFACE | ACC_ABSTRACT, [], 0, ['run()V']),
    THR: (OBJ, 0, [], 16, ['getMessage()Ljava/lang/String;', 'getCause()Ljava/lang/Throwable;']),
}
for _e, _s in [('Exception', 'Throwable'), ('Error', 'Throwable'), ('RuntimeException', 'Exception'),
               ('ArithmeticException', 'RuntimeException'), ('IndexOutOfBoundsException', 'RuntimeException'),
               ('ArrayIndexOutOfBoundsException', 'IndexOutOfBoundsException'),
               ('NullPointerException', 'RuntimeException'), ('ClassCastException', 'RuntimeException'),
               ('NegativeArraySizeException', 'RuntimeException'), ('ArrayStoreException', 'RuntimeException'),
               ('IllegalStateException', 'RuntimeException'), ('IllegalArgumentException', 'RuntimeException'),
               ('LinkageError', 'Error'), ('ExceptionInInitializerError', 'LinkageError'),
               ('AbstractMethodError', 'LinkageError'), ('IncompatibleClassChangeError', 'LinkageError')]:
    LIB['Ljava/lang/%s;' % _e] = ('Ljava/lang/%s;' % _s, 0, [], 16, [])
LIB_STATIC_FIELDS = {('Ljava/lang/System;', 'out'): 'Ljava/io/PrintStream;', ('Ljava/lang/Integer;', 'TYPE'): 0,
                     ('Ljava/lang/Long;', 'TYPE'): 0}
PRIMS = 'ZBSCIJFD'


class World:
    def __init__(self, app):
        self.app = app
        self.classes = {}
        self.unresolved = set()
        self._vt, self._size, self._foff, self._ifaces, self._itab = {}, {}, {}, {}, {}
        for desc, (sup, flags, ifs, size, virts) in LIB.items():
            c = Cls(desc, sup, ifs, flags, lib=True)
            c.lib_size = size
            for s in virts:
                n, p, r = parse_sig(s)
                c.methods.append(Method(desc, n, p, r, ACC_PUBLIC | (ACC_ABSTRACT if flags & ACC_INTERFACE else 0)))
            self.classes[desc] = c

    def load(self, dex):
        for ci, flags, sup, ioff, data_off, sv_off in dex.class_defs():
            desc = dex.types[ci]
            if desc in self.classes and not self.classes[desc].lib:
                continue  # first definition wins, as in a class loader
            c = Cls(desc, None if sup == NO_INDEX else dex.types[sup], dex.type_list(ioff), flags)
            c.dex = dex
            if data_off:
                d = dex.d
                o = data_off
                ns, o = uleb(d, o)
                ni, o = uleb(d, o)
                nd, o = uleb(d, o)
                nv, o = uleb(d, o)
                for lst, cnt in ((c.sfields, ns), (c.ifields, ni)):
                    idx = 0
                    for _ in range(cnt):
                        di, o = uleb(d, o)
                        fl, o = uleb(d, o)
                        idx += di
                        fc, fn, ft = dex.fields[idx]
                        lst.append(Field(desc, fn, ft, fl))
                for cnt in (nd, nv):
                    idx = 0
                    for _ in range(cnt):
                        di, o = uleb(d, o)
                        fl, o = uleb(d, o)
                        co, o = uleb(d, o)
                        idx += di
                        mc, mn, mp, mr = dex.methods[idx]
                        c.methods.append(Method(desc, mn, mp, mr, fl, dex.code(co) if co else None, dex, idx))
            if sv_off:
                for f, v in zip(c.sfields, dex.encoded_array(sv_off)):
                    f.init = v
            self.classes[desc] = c

    # ---- hierarchy
    def get(self, desc):
        c = self.classes.get(desc)
        if c is None and not self.app and desc[0] == 'L':
            raise KeyError('class not in the closed world: ' + desc)
        return c

    def supers(self, desc):
        """desc and its superclasses that are known, in order."""
        out = []
        while desc:
            c = self.classes.get(desc)
            out.append(desc)
            if c is None:
                break
            desc = c.super
        return out

    def chain_known(self, desc):
        """True if every class from desc up to Object is known."""
        while desc:
            c = self.classes.get(desc)
            if c is None:
                return False
            desc = c.super
        return True

    def is_subclass(self, a, b):
        return b in self.supers(a)

    def all_ifaces(self, desc):
        r = self._ifaces.get(desc)
        if r is not None:
            return r
        out = []
        c = self.classes.get(desc)
        if c is not None:
            if c.super:
                out.extend(self.all_ifaces(c.super))
            for i in c.ifaces:
                for j in [i] + self.all_ifaces(i):
                    if j not in out:
                        out.append(j)
        self._ifaces[desc] = out
        return out

    def find_method(self, desc, name, params, ret, iface_too=True):
        """Resolve a method reference like the linker: the class, its superclasses, then its interfaces."""
        for d in self.supers(desc):
            c = self.classes.get(d)
            if c is None:
                return None
            for m in c.methods:
                if m.name == name and m.params == params and m.ret == ret:
                    return m
        if iface_too:
            for i in self.all_ifaces(desc):
                c = self.classes.get(i)
                if c is None:
                    continue
                for m in c.methods:
                    if m.name == name and m.params == params and m.ret == ret and not m.static:
                        return m
        return None

    # ---- layout
    def inst_size(self, desc):
        r = self._size.get(desc)
        if r is not None:
            return r
        c = self.classes.get(desc)
        if c is None:
            self.unresolved.add(desc)
            r = 32  # placeholder for a class of the library the model does not know
        elif c.lib_size is not None:
            r = c.lib_size
        else:
            base = self.inst_size(c.super) if c.super else 8
            offs = {}
            for size in (8, 4, 2, 1):
                for f in c.ifields:
                    if tsize(f.type) == size:
                        base = (base + size - 1) & ~(size - 1)
                        offs[(f.name, f.type)] = base
                        base += size
            self._foff[desc] = offs
            r = base
        self._size[desc] = r
        return r

    def field_offset(self, desc, name, typ):
        for d in self.supers(desc):
            c = self.classes.get(d)
            if c is None:
                break
            if c.lib:
                if d == THR and name in ('detailMessage', 'cause'):
                    return 8 if name == 'detailMessage' else 12
                continue
            self.inst_size(d)
            o = self._foff.get(d, {}).get((name, typ))
            if o is not None:
                return o, d
        self.unresolved.add(desc)
        if not self.app:
            raise KeyError('field not found: %s.%s:%s' % (desc, name, typ))
        return 8 + (hash32(desc + name + typ) % 16) * 4, None

    def static_field(self, desc, name, typ):
        for d in self.supers(desc):
            c = self.classes.get(d)
            if c is None:
                break
            for f in c.sfields:
                if f.name == name and f.type == typ:
                    return d
            for i in self.all_ifaces(d):
                ic = self.classes.get(i)
                if ic:
                    for f in ic.sfields:
                        if f.name == name and f.type == typ:
                            return i
        if (desc, name) in LIB_STATIC_FIELDS:
            return desc
        self.unresolved.add(desc)
        if not self.app:
            raise KeyError('static field not found: %s.%s:%s' % (desc, name, typ))
        return desc

    def vtable(self, desc):
        """[(sig, Method)] ; an entry's Method is None for a placeholder slot of an unknown library class."""
        r = self._vt.get(desc)
        if r is not None:
            return r
        c = self.classes.get(desc)
        if c is None:
            self.unresolved.add(desc)
            r = [('?%d' % k, None) for k in range(40)]
        elif c.interface:
            r = self.vtable(OBJ)
        else:
            r = list(self.vtable(c.super)) if c.super else []
            idx = {s: k for k, (s, _m) in enumerate(r)}
            for m in c.methods:
                if m.is_virtual:
                    k = idx.get(m.sig)
                    if k is None:
                        idx[m.sig] = len(r)
                        r.append((m.sig, m))
                    else:
                        r[k] = (m.sig, m)
            if not c.lib:
                for i in self.all_ifaces(desc):  # default and abstract interface methods get slots too (miranda)
                    ic = self.classes.get(i)
                    if ic is None:
                        continue
                    for m in ic.methods:
                        if m.is_virtual and m.sig not in idx:
                            idx[m.sig] = len(r)
                            r.append((m.sig, self.default_for(desc, m.sig) or m))
                        elif m.is_virtual and r[idx[m.sig]][1] is not None and \
                                self.classes[r[idx[m.sig]][1].cls].interface:
                            better = self.default_for(desc, m.sig)
                            if better is not None:
                                r[idx[m.sig]] = (m.sig, better)
        self._vt[desc] = r
        return r

    def default_for(self, desc, sig):
        cands = []
        for i in self.all_ifaces(desc):
            ic = self.classes.get(i)
            if ic is None:
                continue
            for m in ic.methods:
                if m.sig == sig and not (m.flags & ACC_ABSTRACT) and m.is_virtual:
                    cands.append(m)
        best = [m for m in cands if not any(o is not m and m.cls in self.all_ifaces(o.cls) for o in cands)]
        return best[0] if best else None

    def vslot(self, desc, sig):
        for k, (s, _m) in enumerate(self.vtable(desc)):
            if s == sig:
                return k
        self.unresolved.add(desc)
        if not self.app:
            raise KeyError('no vtable slot: %s.%s' % (desc, sig))
        return hash32(sig) % 40

    def iface_methods(self, desc):
        c = self.classes.get(desc)
        return [m for m in c.methods if m.is_virtual] if c else []

    def iface_slot(self, desc, sig):
        """(declaring interface, index in its method list) for an invoke-interface target."""
        for i in [desc] + self.all_ifaces(desc):
            for k, m in enumerate(self.iface_methods(i)):
                if m.sig == sig:
                    return i, k
        return None

    def needs_clinit_check(self, target, cur):
        """Whether code in class `cur` must check that `target` is initialised before using it."""
        if self.is_subclass(cur, target):
            return False  # the current class, or a superclass of it, is initialised already
        for d in self.supers(target):
            c = self.classes.get(d)
            if c is None:
                return True
            if c.lib:
                if d == 'Ljava/lang/System;':
                    return False  # the runtime initialises System.out before main
                continue
            if any(m.name == '<clinit>' for m in c.methods):
                return True
        return False


def hash32(s):
    return int.from_bytes(hashlib.sha1(s.encode('utf-8', 'surrogatepass')).digest()[:4], 'little')


def tsize(t):
    return {'Z': 1, 'B': 1, 'S': 2, 'C': 2, 'I': 4, 'F': 4, 'J': 8, 'D': 8}.get(t[0], 4)

# ------------------------------------------------------------------------------------------------------- mangling


def esc(s):
    out = []
    for ch in s:
        o = ord(ch)
        if ch.isascii() and ch.isalnum():
            out.append(ch)
        elif ch == '/':
            out.append('_')
        elif ch == '_':
            out.append('_1')
        elif ch == ';':
            out.append('_2')
        elif ch == '[':
            out.append('_3')
        elif ch == '$':
            out.append('_4')
        elif ch == '<':
            out.append('_5')
        elif ch == '>':
            out.append('_6')
        else:
            out.append('_0%04x' % o if o < 0x10000 else '_0%04x_0%04x' % (0xD800 + ((o - 0x10000) >> 10),
                                                                              0xDC00 + ((o - 0x10000) & 0x3FF)))
    return ''.join(out)


def cname(desc):
    return esc(desc[1:-1]) if desc[0] == 'L' else esc(desc)


def msym(cls, name, params, ret):
    return 'J_%s__%s__%s__%s' % (cname(cls), esc(name), esc(''.join(params)), esc(ret))


def csym(desc):
    return 'C_' + cname(desc)


def fsym(cls, name, typ):
    return 'S_%s__%s__%s' % (cname(cls), esc(name), esc(typ))


def ckind(t):
    return {'V': 'V', 'J': 'J', 'D': 'D', 'F': 'F'}.get(t[0], 'L' if t[0] in 'L[' else 'I')


CT = {'V': 'void', 'I': 'int32_t', 'J': 'int64_t', 'F': 'float', 'D': 'double', 'L': 'Object *'}
STORE_T = {'Z': 'uint8_t', 'B': 'int8_t', 'S': 'int16_t', 'C': 'uint16_t', 'I': 'int32_t', 'F': 'int32_t',
           'J': 'int64_t', 'D': 'int64_t'}


def store_t(t):
    return STORE_T.get(t, 'Object *')


def proto_c(static, params, ret, names=False):
    ps = [] if static else ['Object *' + (' a0' if names else '')]
    for k, p in enumerate(params):
        ps.append(CT[ckind(p)] + (' a%d' % (k + (0 if static else 1)) if names else ''))
    return CT[ckind(ret)], ps

# ---------------------------------------------------------------------------------------------- instruction decode


FMT = {}


def _f(fmt, *ops):
    for o in ops:
        FMT[o] = fmt


_f('10x', 0x00, 0x0E)
_f('12x', 0x01, 0x04, 0x07, 0x21, *range(0x7B, 0x90), *range(0xB0, 0xD0))
_f('22x', 0x02, 0x05, 0x08)
_f('32x', 0x03, 0x06, 0x09)
_f('11x', *range(0x0A, 0x12), 0x1D, 0x1E, 0x27)
_f('11n', 0x12)
_f('21s', 0x13, 0x16)
_f('31i', 0x14, 0x17)
_f('21h', 0x15, 0x19)
_f('51l', 0x18)
_f('21c', 0x1A, 0x1C, 0x1F, 0x22, *range(0x60, 0x6E), 0xFE, 0xFF)
_f('31c', 0x1B)
_f('22c', 0x20, 0x23, *range(0x52, 0x60))
_f('35c', 0x24, *range(0x6E, 0x73), 0xFC)
_f('3rc', 0x25, *range(0x74, 0x79), 0xFD)
_f('31t', 0x26, 0x2B, 0x2C)
_f('10t', 0x28)
_f('20t', 0x29)
_f('30t', 0x2A)
_f('23x', *range(0x2D, 0x32), *range(0x44, 0x52), *range(0x90, 0xB0))
_f('22t', *range(0x32, 0x38))
_f('21t', *range(0x38, 0x3E))
_f('22s', *range(0xD0, 0xD8))
_f('22b', *range(0xD8, 0xE3))
_f('45cc', 0xFA)
_f('4rcc', 0xFB)
FSIZE = {'10x': 1, '12x': 1, '11n': 1, '11x': 1, '10t': 1, '20t': 2, '22x': 2, '21t': 2, '21s': 2, '21h': 2,
         '21c': 2, '23x': 2, '22b': 2, '22t': 2, '22s': 2, '22c': 2, '32x': 3, '30t': 3, '31t': 3, '31i': 3,
         '31c': 3, '35c': 3, '3rc': 3, '45cc': 4, '4rcc': 4, '51l': 5}
NAMES = {0xFA: 'invoke-polymorphic', 0xFB: 'invoke-polymorphic/range', 0xFC: 'invoke-custom',
         0xFD: 'invoke-custom/range', 0xFE: 'const-method-handle', 0xFF: 'const-method-type'}


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


def s32(v):
    return v - 0x100000000 if v & 0x80000000 else v


WIDE_WRITERS = {0x04, 0x05, 0x06, 0x0B, 0x16, 0x17, 0x18, 0x19, 0x45, 0x53, 0x61, 0x7D, 0x7E, 0x80, 0x81, 0x83,
                0x85, 0x86, 0x87, 0x89, *range(0x9B, 0xA6), *range(0xAB, 0xB0), *range(0xBB, 0xC6), *range(0xCB, 0xD0)}


def writes(op, f):
    """Registers an instruction defines."""
    if (0x01 <= op <= 0x0D or 0x12 <= op <= 0x1C or 0x20 <= op <= 0x23 or 0x2D <= op <= 0x31 or 0x44 <= op <= 0x4A
            or 0x52 <= op <= 0x58 or 0x60 <= op <= 0x66 or 0x7B <= op <= 0xE2):
        return (f['a'], f['a'] + 1) if op in WIDE_WRITERS else (f['a'],)
    return ()


class Unsupported(Exception):
    pass


def decode(insns):
    """-> list of (pc, op, fields dict). Payload pseudo-instructions are skipped."""
    out, pc, n = [], 0, len(insns)
    while pc < n:
        u = insns[pc]
        op = u & 0xFF
        if op == 0 and u != 0:  # payloads
            ident = u
            if ident == 0x0100:
                pc += 4 + 2 * insns[pc + 1]
            elif ident == 0x0200:
                pc += 2 + 4 * insns[pc + 1]
            elif ident == 0x0300:
                w = insns[pc + 1]
                cnt = insns[pc + 2] | (insns[pc + 3] << 16)
                pc += 4 + (w * cnt + 1) // 2
            else:
                raise Unsupported('bad payload 0x%04x' % u)
            continue
        fmt = FMT.get(op)
        if fmt is None:
            raise Unsupported('unused opcode 0x%02x' % op)
        f = {}
        u1 = insns[pc + 1] if pc + 1 < n else 0
        u2 = insns[pc + 2] if pc + 2 < n else 0
        if fmt == '12x':
            f['a'], f['b'] = (u >> 8) & 0xF, u >> 12
        elif fmt == '11n':
            b = u >> 12
            f['a'], f['b'] = (u >> 8) & 0xF, b - 16 if b & 8 else b
        elif fmt == '11x':
            f['a'] = u >> 8
        elif fmt == '10t':
            b = u >> 8
            f['t'] = b - 256 if b & 0x80 else b
        elif fmt == '20t':
            f['t'] = s16(u1)
        elif fmt == '22x':
            f['a'], f['b'] = u >> 8, u1
        elif fmt in ('21t', '21s'):
            f['a'], f['b'] = u >> 8, s16(u1)
            f['t'] = f['b']
        elif fmt == '21h':
            f['a'], f['b'] = u >> 8, u1
        elif fmt == '21c':
            f['a'], f['b'] = u >> 8, u1
        elif fmt == '23x':
            f['a'], f['b'], f['c'] = u >> 8, u1 & 0xFF, u1 >> 8
        elif fmt == '22b':
            c = u1 >> 8
            f['a'], f['b'], f['c'] = u >> 8, u1 & 0xFF, c - 256 if c & 0x80 else c
        elif fmt in ('22t', '22s'):
            f['a'], f['b'], f['c'] = (u >> 8) & 0xF, u >> 12, s16(u1)
        elif fmt == '22c':
            f['a'], f['b'], f['c'] = (u >> 8) & 0xF, u >> 12, u1
        elif fmt == '32x':
            f['a'], f['b'] = u1, u2
        elif fmt == '30t':
            f['t'] = s32(u1 | (u2 << 16))
        elif fmt in ('31t', '31i'):
            f['a'], f['b'] = u >> 8, s32(u1 | (u2 << 16))
            f['t'] = f['b']
        elif fmt == '31c':
            f['a'], f['b'] = u >> 8, u1 | (u2 << 16)
        elif fmt in ('35c', '45cc'):
            cnt = u >> 12
            regs = [u2 & 0xF, (u2 >> 4) & 0xF, (u2 >> 8) & 0xF, u2 >> 12, (u >> 8) & 0xF]
            f['idx'], f['regs'] = u1, regs[:cnt]
        elif fmt in ('3rc', '4rcc'):
            f['idx'], f['regs'] = u1, list(range(u2, u2 + (u >> 8)))
        elif fmt == '51l':
            v = insns[pc + 1] | (insns[pc + 2] << 16) | (insns[pc + 3] << 32) | (insns[pc + 4] << 48)
            f['a'], f['b'] = u >> 8, v - (1 << 64) if v >> 63 else v
        out.append((pc, op, f))
        pc += FSIZE[fmt]
    return out

# ------------------------------------------------------------------------------------------------------ emission


def c_str_lit(s):
    return '"' + ''.join(ch if (32 <= ord(ch) < 127 and ch not in '"\\?') else '\\%03o' % ord(ch) if ord(ch) < 256
                         else '?' for ch in s) + '"'


ARR_ELEM = {0: ('int32_t', 'I'), 1: ('int64_t', 'J'), 2: ('Object *', 'L'), 3: ('uint8_t', 'I'), 4: ('int8_t', 'I'),
            5: ('uint16_t', 'I'), 6: ('int16_t', 'I')}
FLD_KIND = {0: 'I', 1: 'J', 2: 'L', 3: 'I', 4: 'I', 5: 'I', 6: 'I'}

BIN_I = ['add', 'sub', 'mul', 'div', 'rem', 'and', 'or', 'xor', 'shl', 'shr', 'ushr']
BIN_F = ['add', 'sub', 'mul', 'div', 'rem']


def int_bin(name, x, y, T):
    """C for a Java int (T=32) or long (T=64) binary operation on two C expressions (division checked elsewhere)."""
    s, u = ('int32_t', 'uint32_t') if T == 32 else ('int64_t', 'uint64_t')
    m = 31 if T == 32 else 63
    if name in ('add', 'sub', 'mul'):
        o = {'add': '+', 'sub': '-', 'mul': '*'}[name]
        return '(%s)((%s)%s %s (%s)%s)' % (s, u, x, o, u, y)
    if name in ('and', 'or', 'xor'):
        o = {'and': '&', 'or': '|', 'xor': '^'}[name]
        return '(%s & %s)' % (x, y) if o == '&' else '(%s %s %s)' % (x, o, y)
    if name == 'shl':
        return '(%s)((%s)%s << (%s & %d))' % (s, u, x, y, m)
    if name == 'shr':
        return '(%s >> (%s & %d))' % (x, y, m)
    if name == 'ushr':
        return '(%s)((%s)%s >> (%s & %d))' % (s, u, x, y, m)
    if name == 'div':
        return ('idiv' if T == 32 else 'ldiv_') + '(%s, %s)' % (x, y)
    if name == 'rem':
        return ('irem' if T == 32 else 'lrem') + '(%s, %s)' % (x, y)
    raise AssertionError(name)


class Unit:
    """One C file: its definitions and the declarations they need."""

    def __init__(self, world):
        self.w = world
        self.decls = {}      # symbol -> declaration line
        self.strings = {}    # symbol -> definition
        self.body = []

    def need_fn(self, cls, name, params, ret, static):
        sym = msym(cls, name, params, ret)
        if sym not in self.decls:
            rt, ps = proto_c(static, params, ret)
            self.decls[sym] = '%s %s(%s);' % (rt, sym, ', '.join(ps) or 'void')
        return sym

    def need_cls(self, desc):
        if desc[0] == '[':
            return None
        if desc[0] != 'L':
            sym = 'C_' + desc
        else:
            sym = csym(desc)
        if sym not in self.decls:
            self.decls[sym] = 'extern Class %s;' % sym
        return '&' + sym

    def cls_expr(self, desc):
        """An expression of type Class * for any type descriptor (arrays via rt_array_of)."""
        if desc[0] == '[':
            return 'rt_array_of(%s)' % self.cls_expr(desc[1:])
        return self.need_cls(desc)

    def need_static(self, cls, name, typ):
        sym = fsym(cls, name, typ)
        if sym not in self.decls:
            self.decls[sym] = 'extern %s %s;' % (store_t(typ), sym)
        return sym

    def need_string(self, units):
        h = hashlib.sha1(struct.pack('<%dH' % len(units), *units)).hexdigest()[:20]
        sym = 'STR_' + h
        if sym not in self.strings:
            self.need_cls(STR)
            n = len(units)
            data = ','.join(str(u) for u in units) if units else '0'
            self.strings[sym] = ('static const uint16_t %sd[%d] = { %s };\n__attribute__((weak)) String %s = '
                                 '{ { &C_java_lang_String, 0 }, %d, 0, (uint16_t *)%sd };'
                                 % (sym, max(n, 1), data, sym, n, sym))
        return '(&%s.o)' % sym

    def text(self, header):
        own = set(self.strings)
        lines = [header, '#include "dex2c.h"', '']
        lines += [v for k, v in sorted(self.decls.items()) if k not in own]
        lines.append('')
        lines += [self.strings[k] for k in sorted(self.strings)]
        lines.append('')
        lines += self.body
        return '\n'.join(lines) + '\n'


class MethodGen:
    def __init__(self, unit, cls, m):
        self.u, self.w, self.cls, self.m = unit, unit.w, cls, m
        self.dex = m.dex

    def gen(self):
        m, code, u, w = self.m, self.m.code, self.u, self.w
        insns = decode(code.insns)
        self.insns = insns
        self.code = code
        for _pc, op, _f in insns:
            if op in NAMES:
                raise Unsupported(NAMES[op])
        nregs = code.regs
        first_in = nregs - code.ins
        # registers that ever hold a reference get a slot in the frame
        refregs = set()
        k = first_in
        if not m.static:
            refregs.add(k)
            k += 1
        for p in m.params:
            if ckind(p) == 'L':
                refregs.add(k)
            k += 2 if p[0] in 'JD' else 1
        targets = set()
        for pc, op, f in insns:
            if op in (0x07, 0x08, 0x09, 0x0C, 0x0D, 0x1A, 0x1B, 0x1C, 0x1F, 0x22, 0x23, 0x46, 0x54, 0x62):
                refregs.add(f['a'])
            fmt = FMT[op]
            if fmt in ('10t', '20t', '30t', '21t'):
                targets.add(pc + f['t'])
            elif fmt == '22t':
                targets.add(pc + f['c'])
            if op in (0x2B, 0x2C):
                for _k, t in self.switch_payload(pc, f['t'], op):
                    targets.add(t)
        for (_s, _e, hs) in code.tries:
            for _t, a in hs:
                targets.add(a)
        self.slots = {r: k for k, r in enumerate(sorted(refregs))}
        self.frame = bool(self.slots)
        self.targets = targets
        self.used_r, self.used_w = set(), set()
        this = None if m.static else first_in
        self.this_kept = this is not None and not any(this in writes(op, f) for _pc, op, f in insns)
        body = []
        for pc, op, f in insns:
            if pc in targets:
                body.append('L%d:;' % pc)
            body.extend('  ' + s for s in self.insn(pc, op, f))
        # exception dispatch per try block
        disp = []
        op_at = {pc: op for pc, op, _f in insns}

        def to(a):  # a handler that does not start with move-exception drops the exception here
            return 'goto L%d;' % a if op_at.get(a) == 0x0D else '{ rt_exc = 0; goto L%d; }' % a
        for k, (s, e, hs) in enumerate(code.tries):
            disp.append('T%d:' % k)
            for t, a in hs:
                if t is None:
                    disp.append('  ' + to(a))
                    break
                disp.append('  if (rt_isinst(rt_exc, %s)) %s' % (u.cls_expr(t), to(a)))
            else:
                disp.append('  goto X;')
        # prologue: parameters land in the last `ins` registers
        pro = []
        if self.frame:
            pro.append('  FRAME(%d);' % len(self.slots))
        k = first_in
        an = 0
        if not m.static:
            pro.append('  %s = R(a0); %s' % (self.r(k), self.root(k)))
            k += 1
            an = 1
        for p in m.params:
            kd = ckind(p)
            if kd in 'JD':
                pro.append('  %s = %s;' % (self.wr(k), 'a%d' % an if kd == 'J' else 'DB(a%d)' % an))
                k += 2
            else:
                ex = {'I': 'a%d', 'F': 'FB(a%d)', 'L': 'R(a%d)'}[kd] % an
                pro.append('  %s = %s;' % (self.r(k), ex) + (' ' + self.root(k) if kd == 'L' else ''))
                k += 1
            an += 1
        rt, ps = proto_c(m.static, m.params, m.ret, names=True)
        sym = msym(self.cls.desc, m.name, m.params, m.ret)
        out = ['%s %s(%s) {' % (rt, sym, ', '.join(ps) or 'void')]
        if self.used_r:
            out.append('  int32_t %s;' % ', '.join('r%d = 0' % r for r in sorted(self.used_r)))
        if self.used_w:
            out.append('  int64_t %s;' % ', '.join('w%d = 0' % r for r in sorted(self.used_w)))
        out.append('  int32_t mr = 0; int64_t mw = 0; (void)mr; (void)mw;')
        out.extend(pro)
        out.extend(body)
        out.extend(disp)
        out.append('X:')
        out.append('  %sreturn%s;' % ('UNFRAME(); ' if self.frame else '', '' if m.ret == 'V' else ' 0'))
        out.append('}')
        return out

    def switch_payload(self, pc, off, op):
        ins = self.code.insns
        p = pc + off
        n = ins[p + 1]
        if op == 0x2B:
            first = s32(ins[p + 2] | (ins[p + 3] << 16))
            return [(first + k, pc + s32(ins[p + 4 + 2 * k] | (ins[p + 5 + 2 * k] << 16))) for k in range(n)]
        keys = [s32(ins[p + 2 + 2 * k] | (ins[p + 3 + 2 * k] << 16)) for k in range(n)]
        tg = [pc + s32(ins[p + 2 + 2 * n + 2 * k] | (ins[p + 3 + 2 * n + 2 * k] << 16)) for k in range(n)]
        return list(zip(keys, tg))

    def T(self, pc):
        for k, (s, e, _hs) in enumerate(self.code.tries):
            if s <= pc < e:
                return 'T%d' % k
        return 'X'

    def r(self, n):
        self.used_r.add(n)
        return 'r%d' % n

    def wr(self, n):
        self.used_w.add(n)
        return 'w%d' % n

    def root(self, n):
        return 'ROOT(%d, r%d);' % (self.slots[n], n)

    def null_check(self, n, pc):
        # `this` needs no check while its register still holds it
        if self.this_kept and n == self.code.regs - self.code.ins:
            return []
        return ['NULLCHK(%s, %s);' % (self.r(n), self.T(pc))]

    def ret(self):
        return 'UNFRAME(); ' if self.frame else ''

    def set_r(self, n, expr, ref=False):
        s = '%s = %s;' % (self.r(n), expr)
        return [s + (' ' + self.root(n) if ref else '')]

    def insn(self, pc, op, f):
        u, w = self.u, self.w
        a = f.get('a')
        b = f.get('b')
        c = f.get('c')
        T = self.T(pc)
        dex = self.dex
        if op == 0x00:
            return []
        if op in (0x01, 0x02, 0x03):
            return self.set_r(a, self.r(b))
        if op in (0x04, 0x05, 0x06):
            return ['%s = %s;' % (self.wr(a), self.wr(b))]
        if op in (0x07, 0x08, 0x09):
            return self.set_r(a, self.r(b), ref=True)
        if op == 0x0A:
            return self.set_r(a, 'mr')
        if op == 0x0B:
            return ['%s = mw;' % self.wr(a)]
        if op == 0x0C:
            return self.set_r(a, 'mr', ref=True)
        if op == 0x0D:
            return self.set_r(a, 'R(rt_exc)', ref=True) + ['rt_exc = 0;']
        if op == 0x0E:
            return [self.ret() + 'return;']
        if op in (0x0F, 0x11):
            kd = ckind(self.m.ret)
            ex = {'I': self.r(a), 'F': 'BF(%s)' % self.r(a), 'L': 'O(%s)' % self.r(a)}[kd]
            return [self.ret() + 'return %s;' % ex]
        if op == 0x10:
            ex = self.wr(a) if self.m.ret == 'J' else 'BD(%s)' % self.wr(a)
            return [self.ret() + 'return %s;' % ex]
        if op in (0x12, 0x13, 0x14):
            return self.set_r(a, 'INT32_C(%d)' % b if b != -2147483648 else 'INT32_MIN')
        if op == 0x15:
            return self.set_r(a, '(int32_t)0x%08xu' % (b << 16))
        if op in (0x16, 0x17, 0x18):
            return ['%s = %s;' % (self.wr(a), 'INT64_C(%d)' % b if b != -(1 << 63) else 'INT64_MIN')]
        if op == 0x19:
            return ['%s = (int64_t)UINT64_C(0x%016x);' % (self.wr(a), b << 48)]
        if op in (0x1A, 0x1B):
            return self.set_r(a, 'R(%s)' % u.need_string(dex.string_units(b)), ref=True)
        if op == 0x1C:
            return self.set_r(a, 'R(%s)' % u.cls_expr(dex.types[b]), ref=True)
        if op in (0x1D, 0x1E):
            return ['NULLCHK(%s, %s);' % (self.r(a), T)]
        if op == 0x1F:
            return ['if (%s && !rt_isinst(O(%s), %s)) { rt_throw_cce(O(%s), %s); goto %s; }'
                    % (self.r(a), self.r(a), u.cls_expr(dex.types[b]), self.r(a), u.cls_expr(dex.types[b]), T)]
        if op == 0x20:
            return self.set_r(a, '(%s != 0 && rt_isinst(O(%s), %s))' % (self.r(b), self.r(b),
                                                                         u.cls_expr(dex.types[c])))
        if op == 0x21:
            return self.null_check(b, pc) + self.set_r(a, 'ALEN(%s)' % self.r(b))
        if op == 0x22:
            t = dex.types[b]
            out = []
            if w.needs_clinit_check(t, self.cls.desc):
                out.append('CLINIT(%s, %s);' % (u.need_cls(t)[1:], T))
            return out + self.set_r(a, 'R(rt_new(%s, %d))' % (u.need_cls(t), w.inst_size(t)), ref=True)
        if op == 0x23:
            t = dex.types[c]
            return ['mr = R(rt_new_array(%s, %s)); CHK(%s);' % (u.cls_expr(t), self.r(b), T)] + \
                self.set_r(a, 'mr', ref=True)
        if op in (0x24, 0x25):
            t = dex.types[f['idx']]
            regs = f['regs']
            el = t[1:]
            out = ['mr = R(rt_new_array(%s, %d)); CHK(%s);' % (u.cls_expr(t), len(regs), T)]
            ct = 'int32_t' if el in ('I',) else 'Object *'
            if el[0] not in 'IL[':
                raise Unsupported('filled-new-array of ' + t)
            for k, r in enumerate(regs):
                out.append('ADATA(%s, mr)[%d] = %s;' % (ct, k, self.r(r) if ct == 'int32_t' else 'O(%s)' % self.r(r)))
            return out
        if op == 0x26:
            ins = self.code.insns
            p = pc + f['t']
            width = ins[p + 1]
            cnt = ins[p + 2] | (ins[p + 3] << 16)
            raw = struct.pack('<%dH' % ((width * cnt + 1) // 2), *ins[p + 4:p + 4 + (width * cnt + 1) // 2])[:width * cnt]
            name = 'fad_%d' % pc
            return ['{ static const uint8_t %s[%d] = { %s };' % (name, max(1, len(raw)), ','.join(str(x) for x in raw) or '0'),
                    '  NULLCHK(%s, %s); if ((uint32_t)ALEN(%s) < %du) { rt_throw_aioobe(%d, ALEN(%s)); goto %s; }'
                    % (self.r(a), T, self.r(a), cnt, cnt, self.r(a), T),
                    '  __builtin_memcpy(ADATA(uint8_t, %s), %s, %d); }' % (self.r(a), name, len(raw))]
        if op == 0x27:
            return ['NULLCHK(%s, %s); rt_exc = O(%s); goto %s;' % (self.r(a), T, self.r(a), T)]
        if op in (0x28, 0x29, 0x2A):
            return ['goto L%d;' % (pc + f['t'])]
        if op in (0x2B, 0x2C):
            cases = self.switch_payload(pc, f['t'], op)
            out = ['switch (%s) {' % self.r(a)]
            for k, t in cases:
                out.append('  case %s: goto L%d;' % ('INT32_MIN' if k == -2147483648 else str(k), t))
            out.append('}')
            return out
        if 0x2D <= op <= 0x31:
            if op == 0x31:
                return self.set_r(a, 'cmp_l(%s, %s)' % (self.wr(b), self.wr(c)))
            fn = ['cmpl_f', 'cmpg_f', 'cmpl_d', 'cmpg_d'][op - 0x2D]
            if op < 0x2F:
                return self.set_r(a, '%s(BF(%s), BF(%s))' % (fn, self.r(b), self.r(c)))
            return self.set_r(a, '%s(BD(%s), BD(%s))' % (fn, self.wr(b), self.wr(c)))
        if 0x32 <= op <= 0x37:
            o = ['==', '!=', '<', '>=', '>', '<='][op - 0x32]
            return ['if (%s %s %s) goto L%d;' % (self.r(a), o, self.r(b), pc + c)]
        if 0x38 <= op <= 0x3D:
            o = ['==', '!=', '<', '>=', '>', '<='][op - 0x38]
            return ['if (%s %s 0) goto L%d;' % (self.r(a), o, pc + f['t'])]
        if 0x44 <= op <= 0x51:
            k = (op - 0x44) % 7
            ct, kd = ARR_ELEM[k]
            out = self.null_check(b, pc) + ['BOUNDS(%s, %s, %s);' % (self.r(b), self.r(c), T)]
            acc = 'ADATA(%s, %s)[%s]' % (ct, self.r(b), self.r(c))
            if op < 0x4B:
                if kd == 'J':
                    return out + ['%s = %s;' % (self.wr(a), acc)]
                return out + self.set_r(a, 'R(%s)' % acc if kd == 'L' else acc, ref=(kd == 'L'))
            if kd == 'J':
                return out + ['%s = %s;' % (acc, self.wr(a))]
            if kd == 'L':
                return out + ['if (!rt_store_ok(O(%s), O(%s))) { rt_throw_ase(O(%s)); goto %s; }'
                              % (self.r(b), self.r(a), self.r(a), T), '%s = O(%s);' % (acc, self.r(a))]
            return out + ['%s = (%s)%s;' % (acc, ct, self.r(a))]
        if 0x52 <= op <= 0x5F:
            fc, fn, ft = dex.fields[c]
            off, _d = w.field_offset(fc, fn, ft)
            ct = store_t(ft)
            kd = FLD_KIND[(op - 0x52) % 7]
            out = self.null_check(b, pc)
            acc = 'FLD(%s, %s, %d)' % (ct, self.r(b), off)
            if op < 0x59:
                if kd == 'J':
                    return out + ['%s = %s;' % (self.wr(a), acc)]
                return out + self.set_r(a, 'R(%s)' % acc if kd == 'L' else acc, ref=(kd == 'L'))
            if kd == 'J':
                return out + ['%s = %s;' % (acc, self.wr(a))]
            return out + ['%s = %s;' % (acc, 'O(%s)' % self.r(a) if kd == 'L' else '(%s)%s' % (ct, self.r(a)))]
        if 0x60 <= op <= 0x6D:
            fc, fn, ft = dex.fields[b]
            decl = w.static_field(fc, fn, ft)
            out = []
            if w.needs_clinit_check(decl, self.cls.desc):
                out.append('CLINIT(%s, %s);' % (u.need_cls(decl)[1:], T))
            if decl == self.cls.desc:
                sym = fsym(decl, fn, ft)
            else:
                sym = u.need_static(decl, fn, ft)
            kd = FLD_KIND[(op - 0x60) % 7]
            if op < 0x67:
                if kd == 'J':
                    return out + ['%s = %s;' % (self.wr(a), sym)]
                return out + self.set_r(a, 'R(%s)' % sym if kd == 'L' else sym, ref=(kd == 'L'))
            if kd == 'J':
                return out + ['%s = %s;' % (sym, self.wr(a))]
            return out + ['%s = %s;' % (sym, 'O(%s)' % self.r(a) if kd == 'L' else '(%s)%s' % (store_t(ft), self.r(a)))]
        if 0x6E <= op <= 0x72 or 0x74 <= op <= 0x78:
            return self.invoke(pc, (op - 0x6E) if op <= 0x72 else (op - 0x74), f)
        if 0x7B <= op <= 0x8F:
            return self.unop(op, a, b)
        if 0x90 <= op <= 0xAF:
            return self.binop(op - 0x90, a, b, c, pc)
        if 0xB0 <= op <= 0xCF:
            return self.binop(op - 0xB0, a, a, b, pc)
        if 0xD0 <= op <= 0xE2:
            if op <= 0xD7:
                name = ['add', 'rsub', 'mul', 'div', 'rem', 'and', 'or', 'xor'][op - 0xD0]
            else:
                name = ['add', 'rsub', 'mul', 'div', 'rem', 'and', 'or', 'xor', 'shl', 'shr', 'ushr'][op - 0xD8]
            lit = c
            x = self.r(b)
            if name == 'rsub':
                return self.set_r(a, '(int32_t)((uint32_t)%d - (uint32_t)%s)' % (lit, x))
            if name in ('div', 'rem'):
                if lit == 0:
                    return ['rt_throw_arith(); goto %s;' % T]
                if lit == -1:
                    return self.set_r(a, int_bin(name, x, str(lit), 32))
                return self.set_r(a, '(%s %s %d)' % (x, '/' if name == 'div' else '%', lit))
            return self.set_r(a, int_bin(name, x, str(lit), 32))
        raise Unsupported('opcode 0x%02x' % op)

    def unop(self, op, a, b):
        r, wr = self.r, self.wr
        k = op - 0x7B
        if k == 0:
            return self.set_r(a, '(int32_t)(0u - (uint32_t)%s)' % r(b))
        if k == 1:
            return self.set_r(a, '(~%s)' % r(b))
        if k == 2:
            return ['%s = (int64_t)(0ull - (uint64_t)%s);' % (wr(a), wr(b))]
        if k == 3:
            return ['%s = ~%s;' % (wr(a), wr(b))]
        if k == 4:
            return self.set_r(a, 'FB(-BF(%s))' % r(b))
        if k == 5:
            return ['%s = DB(-BD(%s));' % (wr(a), wr(b))]
        conv = {
            6: ('w', '(int64_t)%s', 'r'), 7: ('r', 'FB((float)%s)', 'r'), 8: ('w', 'DB((double)%s)', 'r'),
            9: ('r', '(int32_t)%s', 'w'), 10: ('r', 'FB((float)%s)', 'w'), 11: ('w', 'DB((double)%s)', 'w'),
            12: ('r', 'f2i(BF(%s))', 'r'), 13: ('w', 'f2l(BF(%s))', 'r'), 14: ('w', 'DB((double)BF(%s))', 'r'),
            15: ('r', 'd2i(BD(%s))', 'w'), 16: ('w', 'd2l(BD(%s))', 'w'), 17: ('r', 'FB((float)BD(%s))', 'w'),
            18: ('r', '(int32_t)(int8_t)%s', 'r'), 19: ('r', '(int32_t)(uint16_t)%s', 'r'),
            20: ('r', '(int32_t)(int16_t)%s', 'r'),
        }[k]
        src = r(b) if conv[2] == 'r' else wr(b)
        ex = conv[1] % src
        if conv[0] == 'r':
            return self.set_r(a, ex)
        return ['%s = %s;' % (wr(a), ex)]

    def binop(self, k, a, b, c, pc):
        r, wr = self.r, self.wr
        T = self.T(pc)
        if k < 11:
            name = BIN_I[k]
            out = []
            if name in ('div', 'rem'):
                out.append('if (%s == 0) { rt_throw_arith(); goto %s; }' % (r(c), T))
            return out + self.set_r(a, int_bin(name, r(b), r(c), 32))
        if k < 22:
            name = BIN_I[k - 11]
            out = []
            if name in ('div', 'rem'):
                out.append('if (%s == 0) { rt_throw_arith(); goto %s; }' % (wr(c), T))
            if name in ('shl', 'shr', 'ushr'):
                return out + ['%s = %s;' % (wr(a), int_bin(name, wr(b), r(c), 64))]
            return out + ['%s = %s;' % (wr(a), int_bin(name, wr(b), wr(c), 64))]
        if k < 27:
            name = BIN_F[k - 22]
            x, y = 'BF(%s)' % r(b), 'BF(%s)' % r(c)
            ex = 'fmodf(%s, %s)' % (x, y) if name == 'rem' else '(%s %s %s)' % (x, {'add': '+', 'sub': '-', 'mul': '*', 'div': '/'}[name], y)
            return self.set_r(a, 'FB(%s)' % ex)
        name = BIN_F[k - 27]
        x, y = 'BD(%s)' % wr(b), 'BD(%s)' % wr(c)
        ex = 'fmod(%s, %s)' % (x, y) if name == 'rem' else '(%s %s %s)' % (x, {'add': '+', 'sub': '-', 'mul': '*', 'div': '/'}[name], y)
        return ['%s = DB(%s);' % (wr(a), ex)]

    def invoke(self, pc, kind, f):
        """kind: 0 virtual, 1 super, 2 direct, 3 static, 4 interface."""
        u, w = self.u, self.w
        T = self.T(pc)
        mc, mn, mp, mrt = self.dex.methods[f['idx']]
        if mc[0] == '[':  # methods of arrays are Object's; clone is the runtime's
            mc = OBJ
            if mn == 'clone':
                kind = 2
        regs = f['regs']
        static = kind == 3
        # argument expressions
        args, k = [], 0
        out = []
        if not static:
            args.append('O(%s)' % self.r(regs[0]))
            out += self.null_check(regs[0], pc)
            k = 1
        for p in mp:
            kd = ckind(p)
            if kd in 'JD':
                args.append(self.wr(regs[k]) if kd == 'J' else 'BD(%s)' % self.wr(regs[k]))
                k += 2
            else:
                args.append({'I': '%s', 'F': 'BF(%s)', 'L': 'O(%s)'}[kd] % self.r(regs[k]))
                k += 1
        rt, ps = proto_c(static, mp, mrt)
        ftype = '%s (*)(%s)' % (rt, ', '.join(ps))
        sig = mn + '(' + ''.join(mp) + ')' + mrt
        target = None
        if kind == 3:
            m = w.find_method(mc, mn, mp, mrt, iface_too=False) if mc in w.classes else None
            decl = m.cls if m else mc
            if m is None:
                w.unresolved.add(mc)
                if not self.w.app and mc not in w.classes:
                    raise KeyError('unresolved static ' + mc + '.' + sig)
            if w.needs_clinit_check(decl, self.cls.desc):
                out.append('CLINIT(%s, %s);' % (u.need_cls(decl)[1:], T))
            target = u.need_fn(decl, mn, mp, mrt, True)
        elif kind in (1, 2):
            if mc == OBJ and mn == '<init>':
                return out  # Object's constructor does nothing
            m = w.find_method(mc, mn, mp, mrt) if mc in w.classes else None
            if m is None:
                w.unresolved.add(mc)
            target = u.need_fn(m.cls if m else mc, mn, mp, mrt, False)
        elif kind == 0 or (kind == 4 and w.iface_slot(mc, sig) is None and w.find_method(OBJ, mn, mp, mrt)):
            if kind == 4:
                mc = OBJ
            m = w.find_method(mc, mn, mp, mrt) if mc in w.classes else None
            cm = w.classes.get(m.cls) if m else None
            if m is not None and (m.flags & (ACC_FINAL | ACC_PRIVATE) or (cm.flags & ACC_FINAL)
                                  or (cm.lib and not cm.interface and m.sig not in dict(w.vtable(m.cls)))):
                target = u.need_fn(m.cls, mn, mp, mrt, False)
            elif m is None and mc in w.classes and w.classes[mc].lib and (w.classes[mc].flags & ACC_FINAL or not self.w.app):
                target = u.need_fn(mc, mn, mp, mrt, False)  # a library method the model calls directly
            else:
                slot = w.vslot(mc, sig)
                target = '((%s)VT(%s)[%d])' % (ftype, args[0], slot)
        else:
            sl = w.iface_slot(mc, sig)
            if sl is None:
                w.unresolved.add(mc)
                if not self.w.app:
                    raise KeyError('interface method not found %s.%s' % (mc, sig))
                sl = (mc, hash32(sig) % 8)
            target = '((%s)rt_itab(%s, %s)[%d])' % (ftype, args[0], u.need_cls(sl[0]), sl[1])
        call = '%s(%s)' % (target, ', '.join(args))
        kd = ckind(mrt)
        if kd == 'V':
            out.append('%s; CHK(%s);' % (call, T))
        elif kd == 'J':
            out.append('mw = %s; CHK(%s);' % (call, T))
        elif kd == 'D':
            out.append('mw = DB(%s); CHK(%s);' % (call, T))
        elif kd == 'F':
            out.append('mr = FB(%s); CHK(%s);' % (call, T))
        elif kd == 'L':
            out.append('mr = R(%s); CHK(%s);' % (call, T))
        else:
            out.append('mr = %s; CHK(%s);' % (call, T))
        return out


def static_init(f, dex, u):
    v = f.init
    t = f.type
    if v is None or v[0] == 'other':
        return '0'
    kind, x = v
    if kind == 'null':
        return '0'
    if kind == 'str':
        return u.need_string(dex.string_units(x))
    if kind == 'type':
        return u.cls_expr(x) if x[0] != '[' else '0'
    if kind == 'Fbits':
        return '(int32_t)0x%08xu' % x
    if kind == 'Dbits':
        return '(int64_t)UINT64_C(0x%016x)' % x
    if t == 'J':
        return 'INT64_C(%d)' % x if x != -(1 << 63) else 'INT64_MIN'
    if t in ('F', 'D'):  # an int-typed encoded value for a float field cannot happen; be safe
        return '0'
    return str(x) if x != -2147483648 else 'INT32_MIN'


def emit_class(world, cls, stats):
    u = Unit(world)
    desc = cls.desc
    out = u.body
    # static fields
    for f in cls.sfields:
        out.append('%s %s = %s;' % (store_t(f.type), fsym(desc, f.name, f.type), static_init(f, cls.dex, u)))
    out.append('')
    # forward declarations of every method of this class (they may call each other)
    for m in cls.methods:
        rt, ps = proto_c(m.static, m.params, m.ret)
        u.decls[msym(desc, m.name, m.params, m.ret)] = '%s %s(%s);' % (rt, msym(desc, m.name, m.params, m.ret),
                                                                       ', '.join(ps) or 'void')
    for m in cls.methods:
        sym = msym(desc, m.name, m.params, m.ret)
        stats['methods'] += 1
        if m.code is None:
            if m.flags & ACC_NATIVE:
                stats['native'] += 1
                continue
            rt, ps = proto_c(m.static, m.params, m.ret, names=True)
            out.append('%s %s(%s) { rt_throw_abstract(); return%s; }' % (rt, sym, ', '.join(ps) or 'void',
                                                                         '' if m.ret == 'V' else ' 0'))
            stats['abstract'] += 1
            continue
        stats['with_code'] += 1
        stats['code_units'] += len(m.code.insns)
        try:
            lines = MethodGen(u, cls, m).gen()
            out.extend(lines)
            stats['translated'] += 1
            stats['translated_units'] += len(m.code.insns)
        except (Unsupported, KeyError) as e:
            reason = str(e).split(':')[0] if isinstance(e, KeyError) else str(e)
            stats['failed'] += 1
            stats['fail_reasons'][reason] = stats['fail_reasons'].get(reason, 0) + 1
            if not world.app:
                raise
            rt, ps = proto_c(m.static, m.params, m.ret, names=True)
            out.append('%s %s(%s) { rt_throw_abstract(); return%s; } /* not translated: %s */'
                       % (rt, sym, ', '.join(ps) or 'void', '' if m.ret == 'V' else ' 0', str(e).replace('*/', '')))
        out.append('')
    # class object: vtable, interface tables
    vt = world.vtable(desc) if not cls.interface else []
    itabs = []
    if not cls.interface:
        for i in world.all_ifaces(desc):
            fns = []
            vtd = {s: m for s, m in vt}
            for im in world.iface_methods(i):
                impl = vtd.get(im.sig) or im
                fns.append(impl)
            itabs.append((i, fns))
    else:
        itabs = [(i, []) for i in world.all_ifaces(desc)]
    for k, (i, fns) in enumerate(itabs):
        if fns:
            ents = []
            for m in fns:
                if m.cls != desc:
                    u.need_fn(m.cls, m.name, m.params, m.ret, False)
                ents.append('(void *)&' + msym(m.cls, m.name, m.params, m.ret))
            out.append('static void *const it_%d[] = { %s };' % (k, ', '.join(ents)))
        u.need_cls(i)
    if itabs:
        out.append('static const ITab itab[] = { %s };' % ', '.join(
            '{ %s, %s }' % (u.need_cls(i), 'it_%d' % k if fns else '0') for k, (i, fns) in enumerate(itabs)))
    vents = []
    for s, m in vt:
        if m is None:
            vents.append('0')
        else:
            if m.cls != desc:
                u.need_fn(m.cls, m.name, m.params, m.ret, False)
            vents.append('(void *)&' + msym(m.cls, m.name, m.params, m.ret))
    clinit = [m for m in cls.methods if m.name == '<clinit>']
    sup = u.need_cls(cls.super) if cls.super else '0'
    u.need_cls('Ljava/lang/Class;')
    out.append('Class %s = { { &C_java_lang_Class, 0 }, %s, %s, 0, 0, %d, %d, 0, 0, %s, %s, %d, %d, { %s } };' % (
        csym(desc), c_str_lit(desc), sup, world.inst_size(desc) if not cls.interface else 0,
        1 if cls.interface else 0,
        '&' + msym(desc, '<clinit>', (), 'V') if clinit else '0', 'itab' if itabs else '0', len(itabs), len(vt),
        ', '.join(vents) or '0'))
    return u


def emit_lib(world):
    """Class objects of the runtime's classes (their methods are in rt.c)."""
    u = Unit(world)
    for desc, c in world.classes.items():
        if not c.lib:
            continue
        vt = world.vtable(desc) if not c.interface else []
        vents = []
        for s, m in vt:
            u.need_fn(m.cls, m.name, m.params, m.ret, False)
            vents.append('(void *)&' + msym(m.cls, m.name, m.params, m.ret))
        sup = u.need_cls(c.super) if c.super else '0'
        u.body.append('Class %s = { { &C_java_lang_Class, 0 }, %s, %s, 0, 0, %d, %d, 2, 0, 0, 0, 0, %d, { %s } };' % (
            csym(desc), c_str_lit(desc), sup, c.lib_size, 1 if c.interface else 0, len(vt), ', '.join(vents) or '0'))
    u.need_cls('Ljava/lang/Class;')
    return u


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--app', action='store_true', help='placeholder layouts for library classes LIB does not model')
    ap.add_argument('--stats')
    ap.add_argument('dex', nargs='+')
    a = ap.parse_args()
    t0 = time.time()
    world = World(a.app)
    dexes = [Dex(p) for p in a.dex]
    for d in dexes:
        world.load(d)
    os.makedirs(a.out, exist_ok=True)
    stats = dict(methods=0, with_code=0, abstract=0, native=0, translated=0, failed=0, code_units=0,
                 translated_units=0, fail_reasons={}, classes=0, c_bytes=0)
    index = []
    for desc, cls in sorted(world.classes.items()):
        if cls.lib:
            continue
        u = emit_class(world, cls, stats)
        text = u.text('// generated by dex2c from %s' % c_str_lit(desc)[1:-1])
        name = 'k%05d.c' % stats['classes']
        with open(os.path.join(a.out, name), 'w') as fh:
            fh.write(text)
        cu = sum(len(m.code.insns) for m in cls.methods if m.code)
        index.append({'file': name, 'class': desc, 'code_units': cu, 'c_bytes': len(text)})
        stats['classes'] += 1
        stats['c_bytes'] += len(text)
    if not a.app:
        with open(os.path.join(a.out, 'lib.c'), 'w') as fh:
            fh.write(emit_lib(world).text('// generated by dex2c: the runtime classes\' class objects'))
    stats['unresolved_classes'] = len(world.unresolved)
    stats['seconds'] = round(time.time() - t0, 1)
    with open(os.path.join(a.out, 'index.json'), 'w') as fh:
        json.dump(index, fh)
    if a.stats:
        with open(a.stats, 'w') as fh:
            json.dump(stats, fh, indent=1)
    print(json.dumps({k: v for k, v in stats.items() if k != 'fail_reasons'}), file=sys.stderr)
    for k, v in sorted(stats['fail_reasons'].items(), key=lambda kv: -kv[1])[:20]:
        print('  fail %6d %s' % (v, k), file=sys.stderr)


if __name__ == '__main__':
    sys.exit(main())
