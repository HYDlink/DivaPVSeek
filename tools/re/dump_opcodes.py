# -*- coding: utf-8 -*-
"""导出 PC 1.03 原生 DSC 定义表（0xDAC350，24 字节/项）为测试数据：编号 旧参数数 FT参数数 名称。

用法：python tools/re/dump_opcodes.py <输出文件>
"""
import sys

from relib import Image

img = Image()
TABLE = 0xDAC350
lines = []
for i in range(107):
    rec = TABLE + 24 * i
    op = img.i32(rec)
    old = img.i32(rec + 4)
    ft = img.i32(rec + 8)
    name = img.cstr(img.u64(rec + 0x10) - 0x140000000, 64)
    if op != i:
        sys.exit(f"表项 {i} 的编号为 {op}，与下标不一致")
    lines.append(f"{op} {old} {ft} {name}")
out = sys.argv[1]
with open(out, "w", encoding="utf-8", newline="\n") as f:
    f.write("# PC 1.03 DivaMegaMix.exe 原生 DSC 定义表 0xDAC350 导出：编号 旧格式参数数 FT参数数 名称\n")
    f.write("\n".join(lines) + "\n")
print("\n".join(lines))
