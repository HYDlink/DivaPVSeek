# -*- coding: utf-8 -*-
"""列出没有动作安全点的 DSC，并统计原因（只有开头 SET_MOTION / 多角色不同步 等）。"""
import os, struct, sys, collections
sys.path.insert(0, os.path.dirname(__file__))
from dscfind import parse, DIRS
DIRS = DIRS + [r'F:\DivaKaraOkeLyrics\main-extract\rom_ps4\rom\script']
stat = collections.Counter(); ex = collections.defaultdict(list)
for d in DIRS:
    for f in sorted(os.listdir(d)):
        if not f.endswith('.dsc'): continue
        c = parse(os.path.join(d, f))
        mot = [(t, p[0]) for t, n, p in c if n == 'SET_MOTION']
        robs = sorted({r for _, r in mot})
        times = sorted({t for t, _ in mot if t > 0})
        kind = 'non-pv' if not f.startswith('pv_') or not any(x in f for x in ('easy', 'normal', 'hard', 'extreme', 'encore')) else 'pv'
        key = f"{kind} 角色{len(robs)} SET_MOTION时刻(>0){'0' if not times else ('<=3' if len(times) <= 3 else '>3')}"
        stat[key] += 1
        if len(ex[key]) < 4: ex[key].append(f)
for k, v in sorted(stat.items()): print(v, k, ex[k])
