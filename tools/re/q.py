# -*- coding: utf-8 -*-
"""DivaPVSeek 静态逆向查询入口（只读）。

用法示例（Windows，项目根目录）：
  .venv\\Scripts\\python.exe tools\\re\\q.py sections
  .venv\\Scripts\\python.exe tools\\re\\q.py dis 0x250000 80
  .venv\\Scripts\\python.exe tools\\re\\q.py callers 0x250000
  .venv\\Scripts\\python.exe tools\\re\\q.py xref 0xCC61078
  .venv\\Scripts\\python.exe tools\\re\\q.py str "practice"
多条命令可用 ' ; ' 分隔一次执行。
"""
import sys

from relib import Image, h


def run(img, argv):
    """执行单条查询命令。"""
    cmd, args = argv[0], argv[1:]
    if cmd == "sections":
        # 中文注释：列出节信息
        for s in img.sections:
            print(f"{s[0]:<10} rva={s[1]:#010x} vsize={s[2]:#010x} raw={s[3]:#010x} rawsize={s[4]:#010x} ch={s[5]:#010x}")
    elif cmd == "dis":
        # 中文注释：反汇编，第三参数为条数，第四参数 all 表示不在 ret 处停止
        cnt = int(args[1]) if len(args) > 1 else 120
        img.dump(h(args[0]), cnt, stop_at_ret=not (len(args) > 2 and args[2] == "all"))
    elif cmd == "func":
        # 中文注释：按 .pdata 找函数边界并整段反汇编
        r = img.func_start(h(args[0]))
        print(f"func {r[0]:#x}-{r[1]:#x}" if r else "无 pdata 记录")
        if r and (len(args) < 2 or args[1] != "nodis"):
            for ins in img.disasm(r[0], 100000, stop_at_ret=False, max_bytes=r[1] - r[0]):
                print(img.fmt(ins))
    elif cmd == "callers":
        # 中文注释：直接 call/jmp 调用者，并附函数起点
        for c in img.find_rel32(h(args[0])):
            r = img.func_start(c)
            op = "call" if img.read(c, 1)[0] == 0xE8 else "jmp "
            print(f"{op} @ {c:#x}   in func {r[0]:#x}" if r else f"{op} @ {c:#x}   (no pdata)")
    elif cmd == "xref":
        # 中文注释：RIP 相对数据引用，可给范围上界
        lo = h(args[0])
        hi = h(args[1]) if len(args) > 1 else lo + 1
        for ins in img.riprel_xrefs(lo, hi=hi):
            r = img.func_start(ins.address)
            print(f"{img.fmt(ins)}    [func {r[0]:#x}]" if r else img.fmt(ins))
    elif cmd == "str":
        # 中文注释：搜索 ASCII 字符串并列出引用位置
        for a in img.find_bytes(args[0].encode()):
            full = img.cstr(a - 0, 200)
            # 回溯到字符串开头
            st = a
            while st > 0 and (img.read(st - 1, 1) or b"\0")[0] not in (0,):
                st -= 1
                if a - st > 200:
                    break
            print(f"{st:#x}: {img.cstr(st, 200)!r}")
            if len(args) < 2 or args[1] != "noref":
                for ins in img.riprel_xrefs(st):
                    r = img.func_start(ins.address)
                    print(f"     ref {img.fmt(ins)}    [func {r[0]:#x}]" if r else f"     ref {img.fmt(ins)}")
    elif cmd == "disp":
        # 中文注释：按结构体位移扫描访问指令；第二参数 all 表示连保护壳节一起扫
        for ins in img.disp_xrefs(h(args[0]), main_only=not (len(args) > 1 and args[1] == "all")):
            r = img.func_start(ins.address)
            print(f"{img.fmt(ins)}    [func {r[0]:#x}]" if r else img.fmt(ins))
    elif cmd == "rtti":
        # 中文注释：由虚表 RVA 读取 MSVC RTTI 类名（vtable[-1] -> COL -> TypeDescriptor）
        vt = h(args[0])
        col = img.u64(vt - 8) - 0x140000000
        td = img.u32(col + 0xC)
        print(f"vtable {vt:#x} COL {col:#x} TD {td:#x} name {img.cstr(td + 0x10)}")
        for i in range(int(args[1]) if len(args) > 1 else 8):
            print(f"  [{i}] +{i*8:#x}: {img.u64(vt + 8*i) - 0x140000000:#x}")
    elif cmd == "ptr":
        # 中文注释：在数据中搜索指向某 RVA 的 64 位绝对指针（找虚表槽），并尝试给出所属虚表 RTTI
        import struct as _st
        for a in img.find_bytes(_st.pack("<Q", h(args[0]) + 0x140000000)):
            line = f"{a:#x}"
            # 向前找虚表起点：上一个槽为 COL 指针（指向 .rdata 中签名为 1 的 COL）
            for k in range(0, 64):
                vt = a - 8 * k
                try:
                    col = img.u64(vt - 8) - 0x140000000
                    if 0 < col < 0x24000000 and img.u32(col) == 1:
                        td = img.u32(col + 0xC)
                        nm = img.cstr(td + 0x10)
                        if nm.startswith(".?A"):
                            line += f"  slot[{k}] of vtable {vt:#x} {nm}"
                            break
                except Exception:
                    pass
            print(line)
    elif cmd == "u32":
        for i in range(int(args[1]) if len(args) > 1 else 1):
            a = h(args[0]) + 4 * i
            print(f"{a:#x}: {img.u32(a):#010x}")
    elif cmd == "u64":
        for i in range(int(args[1]) if len(args) > 1 else 1):
            a = h(args[0]) + 8 * i
            v = img.u64(a)
            print(f"{a:#x}: {v:#018x}  rva={v - 0x140000000:#x}")
    elif cmd == "f32":
        for i in range(int(args[1]) if len(args) > 1 else 1):
            a = h(args[0]) + 4 * i
            print(f"{a:#x}: {img.f32(a)}")
    else:
        print("未知命令", cmd)


def main():
    img = Image()
    argv = sys.argv[1:]
    groups, cur = [], []
    for a in argv:
        if a == ";":
            groups.append(cur)
            cur = []
        else:
            cur.append(a)
    if cur:
        groups.append(cur)
    for g in groups:
        print(f"===== {' '.join(g)}")
        run(img, g)


if __name__ == "__main__":
    main()
