# -*- coding: utf-8 -*-
"""扫描 0x27DD90（游戏类型对象 getter）调用点之后对类型字段的写入与比较，辅助推断 PC 1.03 游戏类型编号。"""
from relib import Image

img = Image()
GETTER = 0x27DD90
for c in img.find_rel32(GETTER, opcodes=(0xE8,)):
    ins = img.disasm(c + 5, 6, stop_at_ret=True)
    out = []
    for i in ins:
        t = f"{i.mnemonic} {i.op_str}"
        out.append(t)
    s = " | ".join(out)
    # 中文注释：只保留对 [rax] 的写入或紧随的类型比较
    if "dword ptr [rax], " in s or "cmp dword ptr [rax]" in s or "0x164470" in s:
        r = img.func_start(c)
        print(f"{c:#x} [func {r[0]:#x}]" if r else f"{c:#x}", s[:220])
