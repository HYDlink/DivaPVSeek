# -*- coding: utf-8 -*-
"""按特征查找 DSC 并列出指定 opcode 的指令。
用法：dscfind.py find <指令数> <CHANGE_FIELD数>
      dscfind.py dump <dsc路径> <opcode名,...>
"""
import os, struct, sys
T = {}
N = {}
for line in open('tests/data/opcode_table.txt', encoding='utf-8'):
    if line.strip() and not line.startswith('#'):
        p = line.split(); T[int(p[0])] = int(p[2]); N[int(p[0])] = p[3]
DIRS = [r'F:\DivaKaraOkeLyrics\main-extract\rom\script', r'F:\DivaKaraOkeLyrics\dlc00-extract\rom_steam_dlc\rom\script']
def parse(path):
    b = open(path, 'rb').read(); w = struct.unpack(f'<{len(b)//4}i', b)
    i = 1; t = 0; out = []
    while i < len(w):
        op = w[i]
        if op == 0: break
        n = T[op]; prm = w[i+1:i+1+n]
        if op == 1: t = prm[0]
        out.append((t / 1e5, N[op], prm)); i += 1 + n
    return out
if __name__ == "__main__" and sys.argv[1] == "find":
    want, cf = int(sys.argv[2]), int(sys.argv[3])
    for d in DIRS:
        for f in os.listdir(d):
            if not f.endswith('.dsc'): continue
            c = parse(os.path.join(d, f))
            ncf = sum(1 for x in c if x[1] == 'CHANGE_FIELD')
            end = [x[0] for x in c if x[1] == 'PV_END']
            if ncf == cf and abs(len(c) - want) <= 3:
                print(os.path.join(d, f), len(c), end)
elif __name__ == "__main__":
    names = set(sys.argv[3].split(','))
    for t, n, p in parse(sys.argv[2]):
        if n in names: print(f'{t:9.3f} {n} {list(p)}')
