# SPDX-License-Identifier: GPL-2.0-or-later
"""Static census of an app against the Android 13 boot classpath.

  python3 -I census.py OUT PACKAGE
OUT is the directory extract.sh filled (OUT/apk, OUT/boot, OUT/prof); PACKAGE is the app's own top package (its
code, apart from the libraries it ships: com.example for com.example.app.MainActivity). Writes
OUT/census.json and OUT/census.md (tables) and prints the markdown.
"""
import collections, json, os, re, struct, sys, zlib
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dexlib
from dexlib import OP_NAME, OP_REF, ACC_NATIVE, ACC_ABSTRACT, ACC_STATIC, ACC_INTERFACE, pkg, elem

OUT = sys.argv[1]
APP_PREFIX = 'L' + sys.argv[2].replace('.', '/') + '/'
APP = 'app (%s.*)' % sys.argv[2]
md = []
def P(*a):
    md.append(' '.join(str(x) for x in a))
def table(head, rows):
    P('| ' + ' | '.join(head) + ' |'); P('|' + '---|' * len(head))
    for r in rows:
        P('| ' + ' | '.join(str(x) for x in r) + ' |')
    P()

GROUPS = [(APP, (APP_PREFIX,)),
          ('androidx + android.support', ('Landroidx/', 'Landroid/support/')),
          ('kotlin', ('Lkotlin/',)), ('kotlinx (coroutines)', ('Lkotlinx/',)),
          ('ExoPlayer 2', ('Lcom/google/android/exoplayer2/',)),
          ('OkHttp/Okio', ('Lokhttp3/', 'Lokio/')),
          ('Play services/Firebase/datatransport', ('Lcom/google/android/gms/', 'Lcom/google/firebase/', 'Lcom/google/android/datatransport/')),
          ('Material', ('Lcom/google/android/material/',)),
          ('Gson', ('Lcom/google/gson/',)), ('ZXing', ('Lcom/google/zxing/',)),
          ('GIF (pl.droidsonroids)', ('Lpl/droidsonroids/',)),
          ('other named (org.httpd, orhanobut, intellij, android.*)', ('Lorg/', 'Lcom/orhanobut/', 'Landroid/')),
          ]
def group(name):
    for g, ps in GROUPS:
        if name.startswith(ps):
            return g
    if re.match(r'L[A-Za-z][0-9]?/[^/]+;$', name) or '/' not in name:
        return 'unattributed (R8-renamed top-level packages)'
    return 'other'
GROUP_ORDER = [g for g, _ in GROUPS] + ['unattributed (R8-renamed top-level packages)', 'other']

# --------------------------------------------------------------------------- load
app = dexlib.load_dexes_from_dir(os.path.join(OUT, 'apk'))
order = open(os.path.join(OUT, 'boot', 'order.txt')).read().split()
boot = [(j, dexlib.load_dexes_from_dir(os.path.join(OUT, 'boot', j[:-4]))) for j in order]

class CI:  # class info, app or boot
    __slots__ = ('name', 'side', 'jar', 'dex', 'cd', 'super', 'ifaces', 'meths', 'fields')
CLS = {}
def add_classes(dex, side, jar):
    for c in dex.classes:
        if c.name in CLS:
            continue  # first definition wins (boot classpath order)
        ci = CI(); ci.name = c.name; ci.side = side; ci.jar = jar; ci.dex = dex; ci.cd = c
        ci.super = c.super; ci.ifaces = c.interfaces
        ci.meths = {}
        for m in c.methods:
            ci.meths[(dex.method_name(m.idx), dex.method_sig(m.idx))] = m
        ci.fields = {dex.string(dex.fields[fi][2]): fl for fi, fl in c.fields}
        CLS[c.name] = ci
for j, ds in boot:
    for d in ds:
        add_classes(d, 'boot', j)
APP_DEFINED = set()
for d in app:
    for c in d.classes:
        APP_DEFINED.add(c.name)
shadow = [n for n in APP_DEFINED if n in CLS]
for d in app:  # app classes are looked up after boot ones (parent-first class loading)
    for c in d.classes:
        if c.name not in CLS:
            add_classes(d, 'app', 'apk')

def resolve_method(cname, name, sig, seen=None):
    """Declaring class of a method, walking supers then interfaces (JLS-ish)."""
    c = CLS.get(cname)
    while c is not None:
        if (name, sig) in c.meths:
            return c
        c = CLS.get(c.super) if c.super else None
    # interfaces (default/abstract), breadth-first
    q = [cname]; seen = set()
    while q:
        n = q.pop(0)
        c = CLS.get(n)
        if c is None or n in seen:
            continue
        seen.add(n)
        if (name, sig) in c.meths:
            return c
        q.extend(c.ifaces)
        if c.super:
            q.append(c.super)
    return None

def resolve_field(cname, name):
    q = [cname]; seen = set()
    while q:
        n = q.pop(0)
        c = CLS.get(n)
        if c is None or n in seen:
            continue
        seen.add(n)
        if name in c.fields:
            return c
        q.extend(c.ifaces)
        if c.super:
            q.append(c.super)
    return None

def first_external(cname):
    """First ancestor of an app class that the app does not define."""
    c = CLS.get(cname)
    while c is not None and c.side == 'app':
        if not c.super:
            return None
        cname = c.super; c = CLS.get(cname)
    return cname

# --------------------------------------------------------------------------- Q2 totals
P('## Q2. Dex totals'); P()
rows = []
by_group = collections.defaultdict(lambda: [0, 0, 0, 0, 0, 0])
for d in app:
    ncls = len(d.classes); nm = 0; nc = 0; units = 0; nat = 0
    for c in d.classes:
        g = by_group[group(c.name)]; g[0] += 1
        for m in c.methods:
            nm += 1; g[1] += 1
            if m.code_off:
                nc += 1; units += m.insns_units; g[2] += 1; g[3] += m.insns_units
            if m.flags & ACC_NATIVE:
                nat += 1; g[4] += 1
    rows.append((os.path.basename(d.label), d.version, len(open(d.label, 'rb').read()), ncls, nm, nc, nat,
                  units * 2, len(d.methods), len(d.fields), len(d.types), len(d.call_sites), len(d.method_handles)))
table(['dex', 'version', 'file bytes', 'classes', 'methods defined', 'methods with code', 'native',
       'bytecode bytes', 'method_ids', 'field_ids', 'type_ids', 'call_site_ids', 'method_handles'], rows)
tot = [sum(v[i] for v in by_group.values()) for i in range(5)]
rows = []
for g in GROUP_ORDER:
    if g in by_group:
        v = by_group[g]
        rows.append((g, v[0], '%.1f%%' % (100 * v[0] / tot[0]), v[2], v[3] * 2, '%.1f%%' % (100 * v[3] / tot[3]), v[4]))
rows.append(('**total**', tot[0], '100%', tot[2], tot[3] * 2, '100%', tot[4]))
table(['group', 'classes', '% classes', 'methods with code', 'bytecode bytes', '% bytecode', 'native'], rows)
J = {'groups': {g: by_group[g] for g in by_group}}
if shadow:
    P('Classes the app defines that the boot classpath also defines (boot wins):', len(shadow), ', '.join(sorted(shadow)[:20])); P()

# Which renamed top-level packages refer to which named libraries (a hint, not an attribution)
hint = collections.defaultdict(collections.Counter)

# --------------------------------------------------------------------------- walk all code
op_hist = collections.Counter(); op_hist_g = collections.defaultdict(collections.Counter)
awk = collections.defaultdict(collections.Counter)  # opcode-name -> group -> count
largest = []
switch_sizes = []
try_methods = 0
# external references: (kind, owner, member) -> Counter(group)
ext_refs = collections.defaultdict(collections.Counter)
ext_types = collections.defaultdict(collections.Counter)
method_refs_by_method = {}   # (dexlabel, method_idx) -> set of ext keys (for profile restriction)
loadlib_sites = []
const_strings = collections.Counter()
REFL = {
    'Ljava/lang/Class;->forName': 'Class.forName', 'Ljava/lang/Class;->getMethod': 'getMethod',
    'Ljava/lang/Class;->getDeclaredMethod': 'getDeclaredMethod', 'Ljava/lang/Class;->getDeclaredMethods': 'getDeclaredMethods',
    'Ljava/lang/Class;->getMethods': 'getMethods',
    'Ljava/lang/Class;->getField': 'getField', 'Ljava/lang/Class;->getDeclaredField': 'getDeclaredField',
    'Ljava/lang/Class;->getDeclaredFields': 'getDeclaredFields', 'Ljava/lang/Class;->getFields': 'getFields',
    'Ljava/lang/Class;->getConstructor': 'getConstructor', 'Ljava/lang/Class;->getDeclaredConstructor': 'getDeclaredConstructor',
    'Ljava/lang/Class;->getDeclaredConstructors': 'getDeclaredConstructors',
    'Ljava/lang/Class;->newInstance': 'Class.newInstance', 'Ljava/lang/reflect/Constructor;->newInstance': 'Constructor.newInstance',
    'Ljava/lang/reflect/Method;->invoke': 'Method.invoke', 'Ljava/lang/reflect/Field;->get': 'Field.get*', 'Ljava/lang/reflect/Field;->set': 'Field.set*',
    'Ljava/lang/reflect/Proxy;->newProxyInstance': 'Proxy.newProxyInstance', 'Ljava/util/ServiceLoader;->load': 'ServiceLoader.load',
    'Ldalvik/system/DexClassLoader;-><init>': 'new DexClassLoader', 'Ldalvik/system/PathClassLoader;-><init>': 'new PathClassLoader',
    'Ldalvik/system/InMemoryDexClassLoader;-><init>': 'new InMemoryDexClassLoader',
    'Ljava/lang/ClassLoader;->loadClass': 'ClassLoader.loadClass',
    'Ljava/lang/reflect/AccessibleObject;->setAccessible': 'setAccessible', 'Ljava/lang/reflect/Field;->setAccessible': 'setAccessible',
    'Ljava/lang/reflect/Method;->setAccessible': 'setAccessible', 'Ljava/lang/reflect/Constructor;->setAccessible': 'setAccessible',
    'Ljava/lang/invoke/MethodHandles': 'java.lang.invoke.*', 'Ljava/lang/Runtime;->exec': 'Runtime.exec',
    'Ljava/lang/ProcessBuilder;-><init>': 'new ProcessBuilder',
}
refl = collections.defaultdict(collections.Counter)
refl_sites = collections.defaultdict(list)
overrides = collections.defaultdict(collections.Counter)  # framework method overridden by app -> group

def ext_key_method(d, mi):
    owner = d.method_class(mi); name = d.method_name(mi); sig = d.method_sig(mi)
    o = elem(owner)
    if not o.startswith('L'):
        return None  # array clone(): not framework surface
    if o in APP_DEFINED and CLS.get(o) is not None and CLS[o].side == 'app':
        r = resolve_method(o, name, sig)
        if r is None:
            fe = first_external(o)
            return ('M', fe or o, name + sig) if fe and (fe not in APP_DEFINED) else None
        if r.side == 'app':
            return None
        return ('M', r.name, name + sig)
    r = resolve_method(o, name, sig)
    return ('M', r.name if r is not None else o, name + sig)

def ext_key_field(d, fi):
    c, t, n = d.fields[fi]
    owner = d.types[c]; name = d.string(n)
    if owner in APP_DEFINED and CLS[owner].side == 'app':
        r = resolve_field(owner, name)
        if r is None or r.side == 'app':
            return None
        return ('F', r.name, name + ':' + d.types[t])
    r = resolve_field(owner, name)
    return ('F', r.name if r is not None else owner, name + ':' + d.types[t])

def is_ext_type(t):
    e = elem(t)
    return e.startswith('L') and e not in APP_DEFINED

for d in app:
    mk_cache = {}; fk_cache = {}
    for c in d.classes:
        g = group(c.name)
        # hierarchy references
        for t in [c.super] + c.interfaces:
            if t and is_ext_type(t):
                ext_types[t][g] += 1
        # overrides of framework methods (callbacks)
        ext_anc = []
        q = [c.name]; seen = set()
        while q:
            n = q.pop()
            ci = CLS.get(n)
            if ci is None or n in seen:
                continue
            seen.add(n)
            if ci.side == 'boot':
                ext_anc.append(ci)
            q.extend(ci.ifaces)
            if ci.super:
                q.append(ci.super)
        for m in c.methods:
            name = d.method_name(m.idx); sig = d.method_sig(m.idx)
            if m.flags & ACC_STATIC or name in ('<init>', '<clinit>'):
                pass
            else:
                for a in ext_anc:
                    bm = a.meths.get((name, sig))
                    if bm is not None and not (bm.flags & 0x2) and not (bm.flags & ACC_STATIC):
                        overrides[(a.name, name + sig)][g] += 1
                        break
            if m.flags & ACC_NATIVE:
                pass
            if not m.code_off:
                continue
            keys = set()
            if struct.unpack_from('<H', d.b, m.code_off + 6)[0]:
                try_methods += 1
                for t in d.tries_handlers_types(m.code_off):
                    if is_ext_type(d.types[t]):
                        keys.add(('T', elem(d.types[t]), ''))
            largest.append((m.insns_units * 2, d.method_full(m.idx), g))
            last_str = None
            for op, r, r2, pc in d.insns(m.code_off):
                op_hist[op] += 1; op_hist_g[g][op] += 1
                kind = OP_REF[op]
                if op in (0x1d, 0x24, 0x25, 0x26, 0x2b, 0x2c, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff):
                    awk[OP_NAME[op]][g] += 1
                if op in (0x1a, 0x1b):
                    last_str = d.string(r); const_strings[last_str] += 1
                elif kind == 'method':
                    k = mk_cache.get(r, 0)
                    if k == 0:
                        k = ext_key_method(d, r); mk_cache[r] = k
                    if k:
                        keys.add(k)
                    full = d.method_class(r) + '->' + d.method_name(r)
                    for pfx, lab in REFL.items():
                        if full.startswith(pfx):
                            refl[lab][g] += 1
                            refl_sites[lab].append(c.name + '->' + d.method_name(m.idx) + (' "%s"' % last_str if last_str and lab in ('Class.forName', 'ServiceLoader.load') else ''))
                    if full in ('Ljava/lang/System;->loadLibrary', 'Ljava/lang/System;->load',
                                'Ljava/lang/Runtime;->loadLibrary', 'Ljava/lang/Runtime;->load',
                                'Ljava/lang/Runtime;->load0', 'Ljava/lang/Runtime;->loadLibrary0'):
                        loadlib_sites.append((d.method_full(m.idx), full, last_str, g))
                    # hint for renamed packages
                    if g.startswith('unattributed'):
                        og = group(elem(d.method_class(r)))
                        if not og.startswith('unattributed') and elem(d.method_class(r)) in APP_DEFINED:
                            hint[pkg(c.name)][og] += 1
                elif kind == 'field':
                    k = fk_cache.get(r, 0)
                    if k == 0:
                        k = ext_key_field(d, r); fk_cache[r] = k
                    if k:
                        keys.add(k)
                elif kind == 'type':
                    t = d.types[r]
                    if is_ext_type(t):
                        keys.add(('T', elem(t), ''))
                elif kind == 'proto':
                    pass
                if op in (0x2b, 0x2c):
                    pass
            method_refs_by_method[(d.label, m.idx)] = keys
            for k in keys:
                if k[0] == 'T':
                    ext_types[k[1]][g] += 1
                else:
                    ext_refs[k][g] += 1

# --------------------------------------------------------------------------- Q3 opcodes
P('## Q3. Opcode census'); P()
P('Dex versions:', ', '.join('%s %s' % (os.path.basename(d.label), d.version) for d in app),
  '(035 cannot contain invoke-custom/polymorphic, const-method-handle/type; those need 038/039).'); P()
total_ins = sum(op_hist.values())
P('Instructions decoded:', total_ins, '; methods with try/catch:', try_methods); P()
rows = [(OP_NAME[o], n, '%.2f%%' % (100 * n / total_ins)) for o, n in op_hist.most_common()]
P('<details><summary>Full opcode histogram (%d distinct opcodes)</summary>' % len(rows)); P()
table(['opcode', 'count', '%'], rows); P('</details>'); P()
P('Top 25 opcodes:'); P()
table(['opcode', 'count', '%'], rows[:25])
# families
fam = collections.Counter()
for o, n in op_hist.items():
    nm = OP_NAME[o]
    f = ('invoke' if nm.startswith('invoke') else 'field get/put' if nm[:4] in ('iget', 'iput', 'sget', 'sput') else
         'array get/put' if nm[:4] in ('aget', 'aput') else 'move' if nm.startswith('move') else
         'const' if nm.startswith('const') else 'branch' if nm.startswith(('if-', 'goto')) else
         'return' if nm.startswith('return') else 'arith/convert' if re.match(r'(add|sub|mul|div|rem|and|or|xor|shl|shr|ushr|rsub|neg|not|int-|long-|float-|double-|cmp)', nm) else
         'object/type' if nm in ('new-instance', 'new-array', 'check-cast', 'instance-of', 'array-length', 'throw') else nm)
    fam[f] += n
table(['family', 'count', '%'], [(f, n, '%.1f%%' % (100 * n / total_ins)) for f, n in fam.most_common()])
P('Awkward-for-AOT opcodes by group:'); P()
names = ['invoke-custom', 'invoke-custom/range', 'invoke-polymorphic', 'invoke-polymorphic/range', 'const-method-handle',
         'const-method-type', 'monitor-enter', 'filled-new-array', 'filled-new-array/range', 'fill-array-data', 'packed-switch', 'sparse-switch']
rows = []
for n in names:
    rows.append((n, sum(awk[n].values()), ', '.join('%s %d' % (g, v) for g, v in awk[n].most_common(4)) or '-'))
table(['opcode', 'count', 'top groups'], rows)
largest.sort(reverse=True)
P('Largest methods (bytecode bytes):'); P()
table(['bytes', 'method', 'group'], [(b, '`%s`' % m, g) for b, m, g in largest[:20]])
sizes = sorted(b for b, _, _ in largest)
def pct(p):
    return sizes[min(len(sizes) - 1, int(p * len(sizes)))]
P('Method size distribution (bytes): median %d, p90 %d, p99 %d, max %d; methods over 4 KB: %d, over 16 KB: %d' % (
    pct(.5), pct(.9), pct(.99), sizes[-1], sum(1 for s in sizes if s > 4096), sum(1 for s in sizes if s > 16384))); P()

# --------------------------------------------------------------------------- Q4 framework surface
def fw_pkg_group(owner):
    p = pkg(owner)
    for pre in ('android.view', 'android.widget', 'android.graphics', 'android.media', 'android.os', 'android.content',
                'android.net', 'android.webkit', 'android.app', 'android.text', 'android.util', 'android.database',
                'android.animation', 'android.provider', 'android.telephony', 'android.hardware', 'android.opengl',
                'android.security', 'android.accounts', 'android.accessibilityservice', 'android.icu', 'android.system',
                'android.tv', 'android.print', 'android.transition', 'android.renderscript', 'android.bluetooth',
                'android.location', 'android.service', 'android.window'):
        if p == pre or p.startswith(pre + '.'):
            return pre + '.*'
    for pre in ('java.lang.reflect', 'java.lang.invoke', 'java.lang', 'java.util.concurrent', 'java.util.zip', 'java.util.regex', 'java.util',
                'java.io', 'java.nio', 'java.net', 'java.security', 'java.text', 'java.math', 'java.time', 'java.sql', 'java.beans', 'java.awt'):
        if p == pre or p.startswith(pre + '.'):
            return pre + '.*'
    for pre in ('javax.net.ssl', 'javax.net', 'javax.crypto', 'javax.security', 'javax.microedition', 'javax.xml', 'javax.inject', 'javax.annotation', 'javax',
                'dalvik', 'libcore', 'sun', 'org.json', 'org.xml', 'org.w3c', 'org.xmlpull', 'org.apache', 'org.chromium', 'com.android', 'android'):
        if p == pre or p.startswith(pre + '.'):
            return pre + '.*'
    return p

all_ext_classes = collections.defaultdict(lambda: {'members': set(), 'groups': collections.Counter()})
for k, gs in ext_refs.items():
    o = elem(k[1])
    all_ext_classes[o]['members'].add(k)
    all_ext_classes[o]['groups'].update(gs)
for t, gs in ext_types.items():
    all_ext_classes[elem(t)]['groups'].update(gs)
missing = sorted(c for c in all_ext_classes if c not in CLS)
P('## Q4. Framework surface (static, all code)'); P()
def surface(classes, label):
    bypkg = collections.defaultdict(lambda: [set(), 0, 0, 0])
    for c, v in classes.items():
        r = bypkg[fw_pkg_group(c)]
        r[0].add(c)
        r[1] += sum(1 for k in v['members'] if k[0] == 'M')
        r[2] += sum(1 for k in v['members'] if k[0] == 'F')
    rows = sorted(((p, len(v[0]), v[1], v[2]) for p, v in bypkg.items()), key=lambda r: -(r[1] * 3 + r[2] + r[3]))
    tot = (len(classes), sum(r[2] for r in rows), sum(r[3] for r in rows))
    P('%s: **%d classes, %d methods, %d fields** referenced but not defined by the app.' % ((label,) + tot)); P()
    table(['package', 'classes', 'methods', 'fields'], rows)
    return tot, rows
tot4, rows4 = surface(all_ext_classes, 'All code')
P('Not on the Android 13 boot classpath (newer-SDK API guarded by version checks, or optional classes):', len(missing)); P()
P(', '.join('`%s`' % m for m in missing[:120]) + (' …' if len(missing) > 120 else '')); P()
top = sorted(all_ext_classes.items(), key=lambda kv: -len(kv[1]['members']))[:40]
P('Top classes by members used (all code):'); P()
table(['class', 'members', 'methods', 'fields', 'used by (groups, ref sites)'],
      [(c, len(v['members']), sum(1 for k in v['members'] if k[0] == 'M'), sum(1 for k in v['members'] if k[0] == 'F'),
        ', '.join('%s %d' % (g.split(' ')[0], n) for g, n in v['groups'].most_common(3))) for c, v in top])
# app-only surface
app_only = collections.defaultdict(lambda: {'members': set(), 'groups': collections.Counter()})
for k, gs in ext_refs.items():
    if gs.get(APP):
        app_only[elem(k[1])]['members'].add(k)
for t, gs in ext_types.items():
    if gs.get(APP):
        app_only[elem(t)]
P('### Surface used by the app\'s own code only'); P()
surface(app_only, 'the app\'s own code')
# Android-only (android.*, dalvik, org.json...) vs java.*
def is_android(c):
    return not c.startswith(('Ljava/', 'Ljavax/'))
for lab, sel in (('android.* and other non-java/javax', is_android), ('java.* and javax.*', lambda c: not is_android(c))):
    cs = [c for c in all_ext_classes if sel(c)]
    P('- %s: %d classes, %d members' % (lab, len(cs), sum(len(all_ext_classes[c]['members']) for c in cs)))
P()
P('Callbacks: framework methods the app (all groups) overrides:', len(overrides), '; by the app\'s own code:',
  sum(1 for k, v in overrides.items() if v.get(APP))); P()
ov_cls = collections.Counter(elem(k[0]) for k in overrides)
table(['framework class/interface', 'overridden methods'], ov_cls.most_common(25))

# feature probes
FEATURES = [
    ('WebView', r'^Landroid/webkit/'),
    ('MediaCodec', r'^Landroid/media/MediaCodec'), ('MediaDrm / Widevine', r'^Landroid/media/(MediaDrm|MediaCrypto|DeniedByServerException|NotProvisionedException|UnsupportedSchemeException)'),
    ('AudioTrack', r'^Landroid/media/AudioTrack'), ('MediaPlayer', r'^Landroid/media/MediaPlayer'),
    ('AudioManager / audio focus', r'^Landroid/media/(AudioManager|AudioFocusRequest|AudioAttributes)'),
    ('MediaSession (framework)', r'^Landroid/media/session/'),
    ('MediaRouter (framework)', r'^Landroid/media/MediaRouter'),
    ('OpenGL ES / EGL', r'^(Landroid/opengl/|Ljavax/microedition/khronos/)'),
    ('SurfaceView', r'^Landroid/view/SurfaceView'), ('TextureView', r'^Landroid/view/TextureView'),
    ('Surface / SurfaceHolder / SurfaceTexture', r'^(Landroid/view/Surface;|Landroid/view/SurfaceHolder|Landroid/graphics/SurfaceTexture)'),
    ('SQLite', r'^Landroid/database/sqlite/'), ('Cursor / ContentResolver', r'^(Landroid/database/Cursor|Landroid/content/ContentResolver)'),
    ('KeyStore (java.security)', r'^Ljava/security/KeyStore'), ('Android keystore', r'^Landroid/security/keystore/'),
    ('Service', r'^Landroid/app/Service;'), ('JobScheduler', r'^Landroid/app/job/'), ('AlarmManager', r'^Landroid/app/AlarmManager'),
    ('WorkManager', r'^Landroidx/work/'), ('Notifications', r'^Landroid/app/Notification'),
    ('Settings.Secure', r'^Landroid/provider/Settings\$Secure'), ('Settings.System/Global', r'^Landroid/provider/Settings\$(System|Global)'),
    ('Build', r'^Landroid/os/Build'), ('TelephonyManager', r'^Landroid/telephony/'), ('AccountManager', r'^Landroid/accounts/'),
    ('PackageManager', r'^Landroid/content/pm/PackageManager'), ('PackageInstaller', r'^Landroid/content/pm/PackageInstaller'),
    ('ConnectivityManager', r'^Landroid/net/ConnectivityManager'), ('WifiManager', r'^Landroid/net/wifi/'), ('NSD', r'^Landroid/net/nsd/'),
    ('TV provider (TvContract)', r'^Landroid/media/tv/'), ('Bluetooth', r'^Landroid/bluetooth/'), ('Location', r'^Landroid/location/'),
    ('RenderScript', r'^Landroid/renderscript/'), ('Choreographer', r'^Landroid/view/Choreographer'),
    ('Canvas', r'^Landroid/graphics/Canvas;'), ('Bitmap / BitmapFactory', r'^Landroid/graphics/Bitmap'),
    ('Typeface (fonts from assets)', r'^Landroid/graphics/Typeface'), ('Text layout (StaticLayout etc.)', r'^Landroid/text/(StaticLayout|Layout|DynamicLayout|BoringLayout)'),
    ('Animator', r'^Landroid/animation/'), ('Accessibility', r'^Landroid/view/accessibility/'),
    ('InputMethodManager', r'^Landroid/view/inputmethod/'), ('KeyEvent', r'^Landroid/view/KeyEvent'),
    ('Clipboard', r'^Landroid/content/ClipboardManager'), ('DownloadManager', r'^Landroid/app/DownloadManager'),
    ('PowerManager / WakeLock', r'^Landroid/os/PowerManager'), ('UiModeManager', r'^Landroid/app/UiModeManager'),
    ('SharedPreferences', r'^Landroid/content/SharedPreferences'), ('Handler / Looper', r'^Landroid/os/(Handler|Looper|MessageQueue)'),
    ('Binder / Parcel / IInterface', r'^Landroid/os/(Binder|Parcel|IInterface|IBinder)'), ('bindService / ServiceConnection', r'^Landroid/content/ServiceConnection'),
    ('BroadcastReceiver', r'^Landroid/content/BroadcastReceiver'), ('ContentProvider', r'^Landroid/content/ContentProvider'),
    ('Resources / AssetManager', r'^Landroid/content/res/'), ('LayoutInflater', r'^Landroid/view/LayoutInflater'),
    ('Fragment (framework)', r'^Landroid/app/Fragment'), ('Dialogs (framework AlertDialog)', r'^Landroid/app/(AlertDialog|Dialog)'),
    ('StrictMode', r'^Landroid/os/StrictMode'), ('SystemProperties (hidden)', r'^Landroid/os/SystemProperties'),
    ('java.net.Socket / ServerSocket', r'^Ljava/net/(Socket|ServerSocket)'), ('DatagramSocket', r'^Ljava/net/(DatagramSocket|MulticastSocket)'),
    ('HttpURLConnection', r'^(Ljava/net/HttpURLConnection|Ljavax/net/ssl/HttpsURLConnection|Ljava/net/URLConnection)'),
    ('SSL (javax.net.ssl)', r'^Ljavax/net/ssl/'), ('Crypto (javax.crypto)', r'^Ljavax/crypto/'),
    ('MessageDigest', r'^Ljava/security/MessageDigest'), ('XML pull parser', r'^Lorg/xmlpull/'), ('SAX/DOM XML', r'^(Lorg/xml/|Lorg/w3c/|Ljavax/xml/)'),
    ('org.json', r'^Lorg/json/'), ('java.util.zip', r'^Ljava/util/zip/'), ('java.nio.channels', r'^Ljava/nio/channels/'),
    ('Thread / Executors', r'^(Ljava/lang/Thread;|Ljava/util/concurrent/Executor)'), ('sun.misc.Unsafe', r'^Lsun/misc/Unsafe'),
    ('dalvik.system', r'^Ldalvik/system/'), ('Runtime.exec / ProcessBuilder', r'^Ljava/lang/(Process|ProcessBuilder)'),
]
P('### Feature probes (references to the API, by calling group)'); P()
rows = []
feat_json = {}
for name, rx in FEATURES:
    cr = re.compile(rx)
    cs = [c for c in all_ext_classes if cr.match(c)]
    gs = collections.Counter()
    for c in cs:
        gs.update(all_ext_classes[c]['groups'])
    mem = sum(len(all_ext_classes[c]['members']) for c in cs)
    appn = gs.get(APP, 0)
    feat_json[name] = {'classes': cs, 'groups': dict(gs), 'members': mem}
    rows.append((name, 'yes' if cs else 'no', len(cs), mem, appn,
                 ', '.join('%s %d' % (g.split(' (')[0], n) for g, n in gs.most_common(4)) or '-'))
table(['API', 'referenced', 'classes', 'members', 'sites in the app\'s own code', 'sites by group (top 4)'], rows)
# Build / Settings fields
P('Identity fields and strings:'); P()
for k in sorted(ext_refs):
    if k[1] in ('Landroid/os/Build;', 'Landroid/os/Build$VERSION;', 'Landroid/provider/Settings$Secure;', 'Landroid/telephony/TelephonyManager;', 'Landroid/net/wifi/WifiInfo;'):
        P('- `%s->%s` (%s)' % (k[1], k[2], ', '.join('%s %d' % (g.split(' (')[0], n) for g, n in ext_refs[k].most_common())))
P('- const-string "android_id": %d sites' % const_strings.get('android_id', 0)); P()

# --------------------------------------------------------------------------- Q5 natives
P('## Q5. Native methods declared in the dex'); P()
nrows = []
for d in app:
    for c in d.classes:
        for m in c.methods:
            if m.flags & ACC_NATIVE:
                nrows.append((c.name, d.method_name(m.idx), d.method_sig(m.idx), group(c.name)))
table(['class', 'method', 'signature', 'group'], nrows)
P('System.loadLibrary / System.load call sites:'); P()
table(['caller', 'call', 'last const-string before the call', 'group'], loadlib_sites)

# --------------------------------------------------------------------------- Q6 reflection
P('## Q6. Reflection and dynamic code (call sites)'); P()
table(['API', 'sites', 'by group'], [(k, sum(v.values()), ', '.join('%s %d' % (g.split(' (')[0], n) for g, n in v.most_common(5)))
                                     for k, v in sorted(refl.items(), key=lambda kv: -sum(kv[1].values()))])
P('Class.forName sites in the app\'s own code and their string constants:'); P()
for s in refl_sites.get('Class.forName', []):
    if s.startswith(APP_PREFIX):
        P('- `%s`' % s)
P()
P('ServiceLoader.load sites:', '; '.join('`%s`' % s for s in refl_sites.get('ServiceLoader.load', []))); P()
kc = sum(1 for n in APP_DEFINED if n.startswith('Lkotlinx/coroutines/'))
P('Kotlin coroutines: %d classes under kotlinx.coroutines; Kotlin stdlib classes: %d' % (kc, sum(1 for n in APP_DEFINED if n.startswith('Lkotlin/')))); P()

# --------------------------------------------------------------------------- unattributed hints
P('## Unattributed (renamed) packages: which named library they call into (hint only)'); P()
agg = collections.Counter()
for p, cnt in hint.items():
    if cnt:
        agg[cnt.most_common(1)[0][0]] += 1
table(['named group most called by the renamed package', 'renamed packages'], agg.most_common())

# --------------------------------------------------------------------------- Q7 profile
P('## Q7. The ART profile (primary.prof)'); P()
pb = open(os.path.join(OUT, 'prof', 'primary.prof'), 'rb').read()
assert pb[:4] == b'pro\0', 'bad magic'
ver = pb[4:8].rstrip(b'\0').decode()
(nsec,) = struct.unpack_from('<I', pb, 8)
secs = {}
for i in range(nsec):
    typ, off, size, infl = struct.unpack_from('<4I', pb, 12 + 16 * i)
    raw = pb[off:off + size]
    secs[typ] = zlib.decompress(raw) if infl else raw
b = secs[0]; o = 0
(ndex,) = struct.unpack_from('<H', b, o); o += 2
pdex = []
for i in range(ndex):
    ck, nt, nm = struct.unpack_from('<3I', b, o); o += 12
    (kl,) = struct.unpack_from('<H', b, o); o += 2
    key = b[o:o + kl].decode(); o += kl
    pdex.append({'key': key, 'checksum': ck, 'num_type_ids': nt, 'num_method_ids': nm, 'classes': [], 'hot': set(), 'startup': set(), 'post': set()})
extra = []
if 1 in secs:
    b = secs[1]; (n,) = struct.unpack_from('<H', b, 0); o = 2
    for _ in range(n):
        (l,) = struct.unpack_from('<H', b, o); o += 2
        extra.append(b[o:o + l].decode()); o += l
if 2 in secs:
    b = secs[2]; o = 0
    while o < len(b):
        pi, n = struct.unpack_from('<HH', b, o); o += 4
        t = 0
        for _ in range(n):
            (dlt,) = struct.unpack_from('<H', b, o); o += 2
            t += dlt; pdex[pi]['classes'].append(t)
ic_count = 0
if 3 in secs:
    b = secs[3]; o = 0
    while o < len(b):
        (pi,) = struct.unpack_from('<H', b, o); o += 2
        (fsz,) = struct.unpack_from('<I', b, o); o += 4
        end = o + fsz
        (flags,) = struct.unpack_from('<H', b, o); o += 2
        D = pdex[pi]; nm = D['num_method_ids']
        bitflags = [f for f in range(1, 16) if flags & (1 << f)]
        nbits = len(bitflags) * nm
        bm = b[o:o + (nbits + 7) // 8]; o += (nbits + 7) // 8
        for slot, f in enumerate(bitflags):
            tgt = {1: 'startup', 2: 'post'}.get(f)
            for mi in range(nm):
                bit = slot * nm + mi
                if bm[bit >> 3] >> (bit & 7) & 1:
                    D.setdefault(tgt or 'flag%d' % f, set()).add(mi)
        mi = 0
        while o < end:
            (dlt,) = struct.unpack_from('<H', b, o); o += 2
            mi += dlt; D['hot'].add(mi)
            (nic,) = struct.unpack_from('<H', b, o); o += 2
            for _ in range(nic):
                o += 2
                (cnt,) = struct.unpack_from('<B', b, o); o += 1
                ic_count += 1
                if cnt not in (6, 7):
                    o += 2 * cnt
        assert o == end, 'methods section misparsed'
P('Format version %s, %d sections, %d dex files, %d extra descriptors, %d inline-cache entries.' % (ver, nsec, ndex, len(extra), ic_count)); P()
by_label = {}
for D in pdex:
    k = D['key']
    fname = k.split('!')[1] if '!' in k else 'classes.dex'
    dx = [d for d in app if os.path.basename(d.label) == fname][0]
    crc = zlib.crc32(dx.b)  # ART's location checksum is the zip entry's CRC-32
    D['dex'] = dx; D['match'] = (crc == D['checksum'] and len(dx.methods) == D['num_method_ids'] and len(dx.types) == D['num_type_ids'])
prof_methods = set()  # (label, method idx)
rows = []
grp_prof = collections.defaultdict(lambda: [0, 0])
for D in pdex:
    dx = D['dex']
    code = {}
    for c in dx.classes:
        for m in c.methods:
            if m.code_off:
                code[m.idx] = (m.insns_units, c.name)
    allm = D['hot'] | D['startup'] | D['post']
    with_code = [mi for mi in allm if mi in code]
    units = sum(code[mi][0] for mi in with_code)
    tot_units = sum(u for u, _ in code.values())
    for mi in with_code:
        prof_methods.add((dx.label, mi))
        gg = grp_prof[group(code[mi][1])]; gg[0] += 1; gg[1] += code[mi][0]
    nocode = [mi for mi in allm if mi not in code]
    if nocode:
        defined = {m.idx: m for c in dx.classes for m in c.methods}
        P('%s: %d profiled method ids without code: %s' % (D['key'], len(nocode), '; '.join(
            '`%s` (%s)' % (dx.method_full(mi), ('defined, flags 0x%x' % defined[mi].flags) if mi in defined else 'not defined in this dex')
            for mi in sorted(nocode)[:8]))); P()
    rows.append((D['key'], 'yes' if D['match'] else 'NO', len(D['classes']), len(D['hot']), len(D['startup']), len(D['post']),
                 len(allm), len(with_code), '%.1f%%' % (100 * len(with_code) / len(code)), units * 2, '%.1f%%' % (100 * units / tot_units)))
table(['profile key', 'checksum/ids match apk', 'classes', 'hot', 'startup', 'post-startup', 'union', 'union with code',
       '% of methods with code', 'bytecode bytes', '% of bytecode'], rows)
table(['group', 'profiled methods', 'bytecode bytes', '% of the group\'s bytecode'],
      [(g, v[0], v[1] * 2, '%.1f%%' % (100 * v[1] / by_group[g][3])) for g, v in sorted(grp_prof.items(), key=lambda kv: -kv[1][1])])
prof_cls = collections.Counter()
for D in pdex:
    for t in D['classes']:
        n = D['dex'].types[t] if t < len(D['dex'].types) else extra[t - len(D['dex'].types)]
        prof_cls[group(n)] += 1
P('Profile classes by group:', ', '.join('%s %d' % kv for kv in prof_cls.most_common())); P()
xt = sorted('%s%s%s %s %s' % ('H' if mi in D['hot'] else '-', 'S' if mi in D['startup'] else '-', 'P' if mi in D['post'] else '-',
            D['key'], D['dex'].method_full(mi)) for D in pdex for mi in (D['hot'] | D['startup'] | D['post']))
open(os.path.join(OUT, 'profile-methods.txt'), 'w').write('\n'.join(xt) + '\n')
# restricted surface
prof_ext = collections.defaultdict(lambda: {'members': set(), 'groups': collections.Counter()})
for key in prof_methods:
    for k in method_refs_by_method.get(key, ()):
        if k[0] == 'T':
            prof_ext[k[1]]
        else:
            prof_ext[elem(k[1])]['members'].add(k)
P('### Q4 restricted to the profiled methods (lower bound)'); P()
tot7, rows7 = surface(prof_ext, 'Profiled methods')
top = sorted(prof_ext.items(), key=lambda kv: -len(kv[1]['members']))[:30]
table(['class', 'members used by profiled methods'], [(c, len(v['members'])) for c, v in top])
rows = []
for name, rx in FEATURES:
    cr = re.compile(rx)
    cs = [c for c in prof_ext if cr.match(c)]
    if cs:
        rows.append((name, len(cs), sum(len(prof_ext[c]['members']) for c in cs)))
P('Feature probes reached by profiled methods:'); P()
table(['API', 'classes', 'members'], rows)

# --------------------------------------------------------------------------- Q8 framework size
P('## Q8. The real framework\'s size (Android 13 boot classpath)'); P()
rows = []; T = [0] * 6
for j, ds in boot:
    nc = sum(len(d.classes) for d in ds)
    nm = sum(len(c.methods) for d in ds for c in d.classes)
    ncode = sum(1 for d in ds for c in d.classes for m in c.methods if m.code_off)
    units = sum(m.insns_units for d in ds for c in d.classes for m in c.methods)
    nat = sum(1 for d in ds for c in d.classes for m in c.methods if m.flags & ACC_NATIVE)
    v = (len(ds), nc, nm, ncode, units * 2, nat)
    T = [a + b for a, b in zip(T, v)]
    rows.append((j,) + v)
rows.append(('**total**',) + tuple(T))
table(['jar', 'dex files', 'classes', 'methods', 'methods with code', 'bytecode bytes', 'native methods'], rows)
# (a)
direct = set(c for c in all_ext_classes if c in CLS and CLS[c].side == 'boot')
nat_a = [(c, n) for c in direct for (n, s), m in CLS[c].meths.items() if m.flags & ACC_NATIVE]
called_natives = [k for k in ext_refs if k[0] == 'M' and k[1] in CLS and CLS[k[1]].side == 'boot'
                  and any((nm + sg) == k[2] and m.flags & ACC_NATIVE for (nm, sg), m in CLS[k[1]].meths.items())]
P('(a) Boot classes the app references directly: %d; native methods declared in them: %d (in %d classes); native methods the app calls directly: %d.' % (
    len(direct), len(nat_a), len(set(c for c, _ in nat_a)), len(called_natives))); P()
nat_by_cls = collections.Counter(c for c, _ in nat_a)
table(['class', 'natives'], nat_by_cls.most_common(25))
P('Natives the app calls directly:', ', '.join('`%s->%s`' % (k[1], k[2]) for k in sorted(called_natives))); P()
# (b) class-level closure
def class_deps(ci):
    d = ci.dex; c = ci.cd; out = set()
    if c.super: out.add(c.super)
    out.update(c.interfaces)
    for fi, fl in c.fields:
        out.add(elem(d.types[d.fields[fi][1]]))
    for m in c.methods:
        ret, params = d.protos[d.methods[m.idx][1]]
        out.add(elem(d.types[ret])); out.update(elem(d.types[p]) for p in params)
        if m.code_off:
            for t in d.tries_handlers_types(m.code_off):
                out.add(elem(d.types[t]))
            for op, r, r2, pc in d.insns(m.code_off):
                k = OP_REF[op]
                if k == 'type':
                    out.add(elem(d.types[r]))
                elif k == 'method':
                    cc, p, n = d.methods[r]
                    out.add(elem(d.types[cc]))
                    ret, params = d.protos[p]
                    out.add(elem(d.types[ret])); out.update(elem(d.types[x]) for x in params)
                elif k == 'field':
                    cc, t, n = d.fields[r]
                    out.add(elem(d.types[cc])); out.add(elem(d.types[t]))
    return {x for x in out if x.startswith('L')}
seen = set(); work = list(direct); unresolved = set()
while work:
    n = work.pop()
    if n in seen:
        continue
    ci = CLS.get(n)
    if ci is None or ci.side != 'boot':
        if ci is None:
            unresolved.add(n)
        continue
    seen.add(n)
    for x in class_deps(ci):
        if x not in seen:
            work.append(x)
cl_m = sum(len(CLS[n].meths) for n in seen)
cl_u = sum(m.insns_units for n in seen for m in CLS[n].meths.values())
cl_nat = sum(1 for n in seen for m in CLS[n].meths.values() if m.flags & ACC_NATIVE)
by_jar = collections.Counter(CLS[n].jar for n in seen)
P('(b) Class-level transitive closure from the %d directly referenced boot classes: **%d classes, %d methods, %d bytecode bytes, %d native methods** (of %d / %d / %d / %d on the whole boot classpath). Loose upper bound: every method of every class reached is counted.' % (
    len(direct), len(seen), cl_m, cl_u * 2, cl_nat, T[1], T[2], T[4], T[5])); P()
table(['jar', 'classes in closure'], by_jar.most_common())
nat_pkg = collections.Counter(fw_pkg_group(CLS[n].name) for n in seen for m in CLS[n].meths.values() if m.flags & ACC_NATIVE)
P('Closure natives by package:'); P()
table(['package', 'natives'], nat_pkg.most_common(25))

# (c) method-level CHA reachability (tighter, still an over-approximation)
sub = collections.defaultdict(set)
for n, ci in CLS.items():
    if ci.side != 'boot':
        continue
    for p in ([ci.super] if ci.super else []) + ci.ifaces:
        sub[p].add(n)
def subtypes(n, memo={}):
    if n in memo:
        return memo[n]
    out = set(); st = [n]
    while st:
        x = st.pop()
        for y in sub.get(x, ()):
            if y not in out:
                out.add(y); st.append(y)
    memo[n] = out
    return out
mreach = set(); mwork = []
def add_m(cn, key):
    t = (cn, key)
    if t not in mreach:
        mreach.add(t); mwork.append(t)
clinit_done = set()
def touch_class(cn):
    if cn in clinit_done:
        return
    clinit_done.add(cn)
    ci = CLS.get(cn)
    while ci is not None and ci.side == 'boot':
        if ('<clinit>', '()V') in ci.meths:
            add_m(ci.name, ('<clinit>', '()V'))
        ci = CLS.get(ci.super) if ci.super else None
disp_done = set()
def dispatch(owner, name, sig, virtual):
    kk = (owner, name, sig, virtual)
    if kk in disp_done:
        return
    disp_done.add(kk)
    r = resolve_method(owner, name, sig)
    if r is None or r.side != 'boot':
        return
    add_m(r.name, (name, sig)); touch_class(r.name)
    if virtual and name != '<init>':
        for s in subtypes(r.name):
            if (name, sig) in CLS[s].meths:
                add_m(s, (name, sig))
# roots: framework methods the app calls, framework callbacks the app overrides are entered from the framework
for k in ext_refs:
    if k[0] == 'M' and k[1] in CLS and CLS[k[1]].side == 'boot':
        nm, sg = k[2].split('(', 1); sg = '(' + sg
        dispatch(k[1], nm, sg, True)
    elif k[0] == 'F' and k[1] in CLS:
        touch_class(k[1])
for c in direct:
    touch_class(c)
while mwork:
    cn, (nm, sg) = mwork.pop()
    ci = CLS[cn]; m = ci.meths.get((nm, sg))
    if m is None or not m.code_off:
        continue
    d = ci.dex
    for op, r, r2, pc in d.insns(m.code_off):
        k = OP_REF[op]
        if k == 'method':
            cc, p, n = d.methods[r]
            on = elem(d.types[cc])
            if on.startswith('L'):
                dispatch(on, d.string(n), d.proto_sig(p), op in (0x6e, 0x72, 0x74, 0x78, 0xfa, 0xfb))
        elif k == 'field' or (k == 'type' and op == 0x22):
            cc = d.fields[r][0] if k == 'field' else r
            on = elem(d.types[cc])
            if op in (0x22,) or 0x60 <= op <= 0x6d:
                touch_class(on)
mr_units = sum(CLS[c].meths[k].insns_units for c, k in mreach if k in CLS[c].meths)
mr_nat = sum(1 for c, k in mreach if k in CLS[c].meths and CLS[c].meths[k].flags & ACC_NATIVE)
mr_cls = len(set(c for c, _ in mreach))
P('(c) For comparison, method-level reachability by class-hierarchy analysis (roots: the framework methods the app calls; a virtual call reaches every override in every subclass of the resolved class; <clinit> of touched classes): **%d methods in %d classes, %d bytecode bytes, %d native methods**. This is *not* tighter than (b): dispatch through Object, Runnable, Handler and other wide interfaces fans out to most of the boot classpath, and the walk is not confined to (b)\'s classes. A useful method-level number would need rapid type analysis (only instantiated classes) or a trace.' % (
    len(mreach), mr_cls, mr_units * 2, mr_nat)); P()
nat_pkg = collections.Counter(fw_pkg_group(c) for c, k in mreach if k in CLS[c].meths and CLS[c].meths[k].flags & ACC_NATIVE)
table(['package', 'reachable natives'], nat_pkg.most_common(25))
open(os.path.join(OUT, 'reachable-natives.txt'), 'w').write('\n'.join(sorted('%s->%s%s' % (c, k[0], k[1]) for c, k in mreach if k in CLS[c].meths and CLS[c].meths[k].flags & ACC_NATIVE)) + '\n')

# --------------------------------------------------------------------------- Q9 playback/network
P('## Q9. Playback and network path (class presence)'); P()
def present(rx):
    r = re.compile(rx)
    return sorted(n for n in APP_DEFINED if r.search(n))
def short(ns):
    return ', '.join(n.rsplit('/', 1)[-1].rstrip(';') for n in ns)
for lab, rx in [('Renderers', r'^Lcom/google/android/exoplayer2/.*Renderer;$'),
                ('Extractors', r'^Lcom/google/android/exoplayer2/extractor/.*Extractor;$'),
                ('Media sources', r'^Lcom/google/android/exoplayer2/source/.*MediaSource;$'),
                ('Data sources', r'^Lcom/google/android/exoplayer2/upstream/.*DataSource;$'),
                ('ExoPlayer extensions (ext.*)', r'^Lcom/google/android/exoplayer2/ext/'),
                ('DRM', r'^Lcom/google/android/exoplayer2/drm/[^$]*;$'),
                ('Decoders (video)', r'^Lcom/google/android/exoplayer2/video/[^$]*;$'),
                ('Text/subtitles', r'^Lcom/google/android/exoplayer2/text/[^/$]*;$')]:
    ns = present(rx)
    P('- %s (%d): %s' % (lab, len(ns), short(ns)))
P()
vs = sorted(s for s in const_strings if re.search(r'(ExoPlayerLib|okhttp/|NanoHttpd|User-Agent)', s, re.I))
P('Version-like strings:', '; '.join('`%s`' % s for s in vs[:40])); P()
for name in ('HttpURLConnection', 'java.net.Socket / ServerSocket', 'DatagramSocket', 'SSL (javax.net.ssl)'):
    P('- %s: %s' % (name, feat_json[name]['groups']))
ws = present(r'(WebSocket|websocket)')
P('- WebSocket classes defined:', short(ws)[:600]); P()

json.dump({'groups': J['groups'], 'opcodes': {OP_NAME[o]: n for o, n in op_hist.items()},
           'awkward': {k: dict(v) for k, v in awk.items()},
           'surface_total': tot4, 'surface_profile': tot7,
           'features': feat_json, 'natives': nrows, 'loadlib': loadlib_sites,
           'reflection': {k: dict(v) for k, v in refl.items()},
           'closure': {'classes': len(seen), 'methods': cl_m, 'bytes': cl_u * 2, 'natives': cl_nat},
           'cha': {'methods': len(mreach), 'classes': mr_cls, 'bytes': mr_units * 2, 'natives': mr_nat}},
          open(os.path.join(OUT, 'census.json'), 'w'), indent=1, default=list)
open(os.path.join(OUT, 'census.md'), 'w').write('\n'.join(md) + '\n')
print('\n'.join(md))
