# -*- coding: utf-8 -*-
"""解码快进函数 0x24F230 的 opcode 跳转表，列出每个 opcode 的处理分支。"""
import struct, sys
sys.path.insert(0, __import__('os').path.dirname(__file__))
from relib import Image
img = Image()
names = {}
for line in open('tests/data/opcode_table.txt', encoding='utf-8'):
    if line.strip() and not line.startswith('#'):
        p = line.split(); names[int(p[0])] = p[3]
byt = img.read(0x24F530, 0x53)
groups = {}
for op in range(0x53):
    idx = byt[op]
    off = struct.unpack('<I', img.read(0x24F50C + idx * 4, 4))[0]
    groups.setdefault(off, []).append(f"{op}:{names.get(op,'?')}")
for off, ops in sorted(groups.items()):
    print(f"{off:#x}: {', '.join(ops)}")
