#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# gen-vulkan-layout.py <vk.xml> > rt/windows-x64/vulkan_layout.gen.h
# What the Vulkan front end (rt/windows-x64/vulkan*.c) reads and writes in guest memory, from Khronos' registry: the
# sizes and member offsets of the structures it names (VKS_<struct>, VKO_<struct>_<member>) as a 64-bit Windows guest
# lays them out (pointers, handles and size_t 8 bytes), and the value of every enumerant and API constant it names
# (VK_...). The names come from the sources themselves (vulkan*.c and vulkan*.h): the header has what they use. vk.xml is Apache-2.0 OR MIT;
# the header is taken under MIT (LICENSING.md).
#   python3 -I tools/gen-vulkan-layout.py /opt/homebrew/opt/vulkan-headers/share/vulkan/registry/vk.xml > rt/windows-x64/vulkan_layout.gen.h
import glob, os, re, sys
import xml.etree.ElementTree as ET

root = ET.parse(sys.argv[1]).getroot()
here = os.path.dirname(os.path.abspath(__file__))
sources = sorted(f for f in glob.glob(os.path.join(here, '..', 'rt', 'windows-x64', 'vulkan*.[ch]')) if not f.endswith('.gen.h'))
text = ''.join(open(f, encoding='utf-8').read() for f in sources)
want_structs = set(re.findall(r'\bVKS_(Vk\w+)', text)) | {m.split('_')[0] for m in re.findall(r'\bVKO_(Vk\w+)', text)}
want_enums = set(re.findall(r'\b(VK_[A-Z0-9_]+[A-Z0-9])\b', text))

def for_vulkan(e):
    api = e.get('api')
    return api is None or 'vulkan' in api.split(',')

# ---- types ----
types, alias = {}, {}
for t in root.find('types'):
    if t.tag != 'type' or not for_vulkan(t): continue
    name = t.get('name') or (t.find('name').text if t.find('name') is not None else None)
    if not name: continue
    if t.get('alias'): alias[name] = t.get('alias'); continue
    types[name] = t
def real(n):
    while n in alias: n = alias[n]
    return n
consts = {}
for e in root.iter('enums'):
    if e.get('name') == 'API Constants':
        for c in e.findall('enum'):
            if c.get('value') is not None: consts[c.get('name')] = c.get('value')
    for c in e.findall('enum'):
        if c.get('alias'): pass
for e in root.iter('enums'):
    if e.get('name') == 'API Constants':
        for c in e.findall('enum'):
            if c.get('alias'): consts[c.get('name')] = consts[c.get('alias')]
PRIM = {'char': 1, 'uint8_t': 1, 'int8_t': 1, 'uint16_t': 2, 'int16_t': 2, 'uint32_t': 4, 'int32_t': 4, 'float': 4,
        'uint64_t': 8, 'int64_t': 8, 'double': 8, 'size_t': 8, 'void': 0,
        # windows.h, as a 64-bit guest has them
        'HANDLE': 8, 'HINSTANCE': 8, 'HWND': 8, 'HMONITOR': 8, 'LPCWSTR': 8, 'DWORD': 4}
layouts = {}
def layout(n):   # (size, align, [(member, offset)])
    n = real(n)
    if n in PRIM: return (PRIM[n], max(1, PRIM[n]), [])
    if n in layouts: return layouts[n]
    t = types.get(n)
    if t is None: raise KeyError(n)
    cat = t.get('category')
    if cat in ('handle', 'funcpointer'): r = (8, 8, [])
    elif cat == 'enum': r = (4, 4, [])
    elif cat in ('basetype', 'bitmask'):
        inner = t.find('type')
        if inner is None or '*' in ''.join(t.itertext()): r = (8, 8, [])
        else: r = layout(inner.text)
    elif cat in ('struct', 'union'):
        off, size, align, mem = 0, 0, 1, []
        for m in t.findall('member'):
            if not for_vulkan(m): continue
            mname = m.find('name').text
            full = (m.text or '') + ''.join(('' if c.tag == 'comment' else ''.join(c.itertext())) + (c.tail or '') for c in m)   # (not its comment)
            tail = full.split(mname, 1)[1]
            if re.match(r'\s*:', tail): raise KeyError(f'{n}: bit fields')
            if '*' in full.split(mname, 1)[0]: s, a = 8, 8
            else: s, a, _ = layout(m.find('type').text)
            count = 1
            for d in re.findall(r'\[([^\]]+)\]', tail):
                d = d.strip(); count *= int(consts.get(d, d))
            s *= count
            if cat == 'union': mem.append((mname, 0)); size = max(size, s)
            else:
                off = (off + a - 1) // a * a; mem.append((mname, off)); off += s
            align = max(align, a)
        if cat == 'struct': size = off
        size = (size + align - 1) // align * align
        r = (size, align, mem)
    else: raise KeyError(f'{n}: {cat}')
    layouts[n] = r
    return r

# ---- enumerants ----
values = {}
def put(name, v):
    if name not in values: values[name] = v
for e in root.iter('enums'):
    if e.get('name') == 'API Constants': continue
    for c in e.findall('enum'):
        if not for_vulkan(c): continue
        if c.get('value') is not None: put(c.get('name'), c.get('value'))
        elif c.get('bitpos') is not None: put(c.get('name'), hex(1 << int(c.get('bitpos'))))
def ext_enum(c, number):
    if c.get('value') is not None: return c.get('value')
    if c.get('bitpos') is not None: return hex(1 << int(c.get('bitpos')))
    if c.get('offset') is not None:
        v = 1000000000 + (int(c.get('extnumber') or number) - 1) * 1000 + int(c.get('offset'))
        return str(-v if c.get('dir') == '-' else v)
    return None
later = []
for f in list(root.findall('feature')) + list(root.find('extensions')):
    if f.tag == 'extension' and 'vulkan' not in (f.get('supported') or '').split(','): continue
    if f.tag == 'feature' and not for_vulkan(f): continue
    for req in f.findall('require'):
        if not for_vulkan(req): continue
        for c in req.findall('enum'):
            if not for_vulkan(c) or c.get('extends') is None and c.get('value') is None and c.get('alias') is None: continue
            if c.get('alias'): later.append((c.get('name'), c.get('alias'))); continue
            v = ext_enum(c, f.get('number'))
            if v is not None and (c.get('extends') or c.get('name').startswith('VK_')): put(c.get('name'), v)
for e in root.iter('enums'):
    for c in e.findall('enum'):
        if c.get('alias') and for_vulkan(c): later.append((c.get('name'), c.get('alias')))
for _ in range(4):
    for n, a in later:
        if n not in values and a in values: put(n, values[a])
for k, v in consts.items(): put(k, v)

# ---- the header ----
version = re.search(r'VK_HEADER_VERSION</name> (\d+)', ET.tostring(root, encoding='unicode')).group(1)
# REUSE-IgnoreStart (the generated header's own licence line, not this script's)
out = ['// SPDX-License-Identifier: MIT',
       f'// @generated by tools/gen-vulkan-layout.py from vk.xml (Khronos Vulkan-Headers, header version {version}; Apache-2.0 OR MIT, taken as MIT). Do not edit.',
       '// Sizes (VKS_) and member offsets (VKO_) of the structures rt/windows-x64/vulkan*.c names, as a 64-bit Windows guest',
       '// lays them out; the enumerants and API constants it names.',
       '#pragma once']
# REUSE-IgnoreEnd
missing = []
for s in sorted(want_structs):
    try: size, align, mem = layout(s)
    except KeyError as e: missing.append(f'{s} ({e})'); continue
    out.append(f'#define VKS_{s} {size}')
    for m, o in mem: out.append(f'#define VKO_{s}_{m} {o}')
for n in sorted(want_enums):
    if n in values: v = values[n]; out.append(f'#define {n} {"(" + v + ")" if v.startswith("-") else v}')
    else: missing.append(n)
if missing: print('gen-vulkan-layout: not in vk.xml: ' + ', '.join(missing), file=sys.stderr)
print('\n'.join(out))
