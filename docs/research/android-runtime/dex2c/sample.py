#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile a fixed-seed random sample of dex2c's per-class C files to wasm objects and extrapolate size and time.

  sample.py --c DIR --dex-bytes N [--n 400] [--seed 1] [--opts=-O2,-Oz] [--jobs 2] --out FILE.json

DIR is dex2c.py's output (with index.json). For each option it records each class's wasm code-section bytes and
clang's wall time, then extrapolates to all classes by the sample's ratio to bytecode, with a bootstrap interval.
"""
import argparse
import json
import os
import random
import statistics
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
SDK = os.environ.get('WASI_SDK', os.path.expanduser('~/tools/wasi-sdk-34.0-x86_64-linux'))
FLAGS = ['--target=wasm32-wasip1-threads', '-matomics', '-mbulk-memory', '-msimd128', '-mnontrapping-fptoint',
         '-msign-ext', '-I' + os.path.join(HERE, 'rt'), '-Wno-unused-label', '-w']


def leb(b, o):
    r = s = 0
    while True:
        x = b[o]
        o += 1
        r |= (x & 0x7F) << s
        s += 7
        if x < 0x80:
            return r, o


def code_bytes(path):
    """Size of the code section (id 10) of a wasm object, and the size of the whole object."""
    b = open(path, 'rb').read()
    o, code = 8, 0
    while o < len(b):
        sid = b[o]
        n, o = leb(b, o + 1)
        if sid == 10:
            code = n
        o += n
    return code, len(b)


def compile_one(args):
    src, opt, tmp = args
    out = os.path.join(tmp, os.path.basename(src) + opt + '.o')
    t0 = time.perf_counter()
    r = subprocess.run([os.path.join(SDK, 'bin', 'clang')] + FLAGS + [opt, '-c', src, '-o', out],
                       capture_output=True, text=True)
    dt = time.perf_counter() - t0
    if r.returncode:
        return None, dt, r.stderr[:2000]
    cb, ob = code_bytes(out)
    os.unlink(out)
    return (cb, ob), dt, ''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--c', required=True)
    ap.add_argument('--dex-bytes', type=int, required=True, help='bytes of the dex files translated')
    ap.add_argument('--n', type=int, default=400)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--opts', default='-O2,-Oz')
    ap.add_argument('--jobs', type=int, default=2)
    ap.add_argument('--extra', default='', help='more clang flags, e.g. -DDEX2C_NO_ROOTS')
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    FLAGS.extend(a.extra.split())
    # clang's fixed cost per file (start-up, the header), measured, so the per-MB rate can be given without it
    with tempfile.TemporaryDirectory() as tmp:
        e = os.path.join(tmp, 'e.c')
        open(e, 'w').write('#include "dex2c.h"\n')
        ts = [compile_one((e, '-O2', tmp))[1] for _ in range(10)]
    startup = statistics.median(ts)
    index = json.load(open(os.path.join(a.c, 'index.json')))
    rng = random.Random(a.seed)
    sample = rng.sample(index, min(a.n, len(index)))
    total_units = sum(e['code_units'] for e in index)
    total_c = sum(e['c_bytes'] for e in index)
    s_units = sum(e['code_units'] for e in sample)
    res = {'extra_flags': a.extra, 'classes': len(index), 'sample_classes': len(sample), 'seed': a.seed, 'dex_bytes': a.dex_bytes,
           'bytecode_bytes': 2 * total_units, 'sample_bytecode_bytes': 2 * s_units,
           'sample_share_of_bytecode': s_units / total_units, 'c_bytes': total_c,
           'sample_c_bytes': sum(e['c_bytes'] for e in sample), 'opts': {}}
    with tempfile.TemporaryDirectory() as tmp:
        for opt in a.opts.split(','):
            jobs = [(os.path.join(a.c, e['file']), opt, tmp) for e in sample]
            t0 = time.perf_counter()
            with ThreadPoolExecutor(a.jobs) as ex:
                outs = list(ex.map(compile_one, jobs))
            wall = time.perf_counter() - t0
            rows, errors = [], []
            for e, (sz, dt, err) in zip(sample, outs):
                if sz is None:
                    errors.append((e['class'], err))
                    continue
                rows.append(dict(cls=e['class'], units=e['code_units'], c=e['c_bytes'], code=sz[0], obj=sz[1], t=dt))
            ok_units = sum(r['units'] for r in rows)
            code = sum(r['code'] for r in rows)
            t = sum(r['t'] for r in rows)
            ratio = code / (2 * ok_units)              # wasm code bytes per byte of bytecode
            tps = t / (2 * ok_units)                   # clang seconds per byte of bytecode
            tps_net = (t - startup * len(rows)) / (2 * ok_units)
            # bootstrap over classes for the extrapolated totals
            boot_code, boot_t = [], []
            brng = random.Random(a.seed + 1)
            for _ in range(1000):
                bs = [rows[brng.randrange(len(rows))] for _ in rows]
                u = sum(r['units'] for r in bs) or 1
                boot_code.append(sum(r['code'] for r in bs) / (2 * u) * res['bytecode_bytes'])
                boot_t.append(sum(r['t'] for r in bs) / (2 * u) * res['bytecode_bytes'])
            boot_code.sort()
            boot_t.sort()
            per_class = sorted(r['code'] / max(1, 2 * r['units']) for r in rows if r['units'] > 0)
            q = lambda xs, p: xs[min(len(xs) - 1, int(p * len(xs)))]
            res['opts'][opt] = {
                'compiled': len(rows), 'errors': len(errors), 'first_errors': errors[:3],
                'sample_code_bytes': code, 'sample_clang_seconds': round(t, 2), 'wall_seconds_2_jobs': round(wall, 2),
                'code_per_bytecode_byte': round(ratio, 3),
                'code_per_dex_byte': round(ratio * res['bytecode_bytes'] / a.dex_bytes, 3),
                'est_total_code_bytes': int(ratio * res['bytecode_bytes']),
                'est_total_code_bytes_95': [int(q(boot_code, 0.025)), int(q(boot_code, 0.975))],
                'clang_s_per_MB_dex': round(tps * res['bytecode_bytes'] / a.dex_bytes * 1e6, 2),
                'est_total_clang_seconds': round(tps * res['bytecode_bytes'], 1),
                'clang_startup_s': round(startup, 4),
                'clang_s_per_MB_dex_without_startup': round(tps_net * res['bytecode_bytes'] / a.dex_bytes * 1e6, 2),
                'est_total_clang_seconds_95': [round(q(boot_t, 0.025), 1), round(q(boot_t, 0.975), 1)],
                'per_class_ratio_p10_p50_p90': [round(q(per_class, p), 2) for p in (0.1, 0.5, 0.9)],
                'per_class_seconds_p50_p90_max': [round(q(sorted(r['t'] for r in rows), p), 3) for p in (0.5, 0.9, 0.999)],
            }
            print(opt, json.dumps(res['opts'][opt]), file=sys.stderr)
    json.dump(res, open(a.out, 'w'), indent=1)


if __name__ == '__main__':
    main()
