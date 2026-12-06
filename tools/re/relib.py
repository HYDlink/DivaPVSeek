# -*- coding: utf-8 -*-
"""DivaPVSeek 静态逆向小工具库：只读加载 DivaMegaMix.exe（PC 1.03），提供反汇编与交叉引用扫描。

所有地址参数与返回值均为 RVA（相对模块基址 0x140000000）。
"""
import mmap
import struct
import sys

import numpy as np
import pefile
from capstone import CS_ARCH_X86, CS_MODE_64, Cs
from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_REG_RIP

GAME_EXE = r"E:\SteamLibrary\steamapps\common\Hatsune Miku Project DIVA Mega Mix Plus\DivaMegaMix.exe"
IMAGE_BASE = 0x140000000
EXPECTED_SIZE_OF_IMAGE = 602353664
EXPECTED_TIMESTAMP = 1666920875


class Image:
    """只读映射的 PE 映像，按节提供 RVA 读取、反汇编与引用扫描。"""

    def __init__(self, path=GAME_EXE):
        # 中文注释：以只读方式映射文件，并核对构建身份
        self.f = open(path, "rb")
        self.mm = mmap.mmap(self.f.fileno(), 0, access=mmap.ACCESS_READ)
        self.pe = pefile.PE(data=self.mm, fast_load=True)
        oh = self.pe.OPTIONAL_HEADER
        fh = self.pe.FILE_HEADER
        if oh.SizeOfImage != EXPECTED_SIZE_OF_IMAGE or fh.TimeDateStamp != EXPECTED_TIMESTAMP:
            sys.exit(f"构建身份不符: SizeOfImage={oh.SizeOfImage} TimeDateStamp={fh.TimeDateStamp}")
        self.sections = []
        for s in self.pe.sections:
            name = s.Name.rstrip(b"\0").decode(errors="replace")
            self.sections.append((name, s.VirtualAddress, s.Misc_VirtualSize, s.PointerToRawData, s.SizeOfRawData, s.Characteristics))
        self.cs = Cs(CS_ARCH_X86, CS_MODE_64)
        self.cs.detail = True
        self._np = {}

    def section_of(self, rva):
        """返回包含 rva 的节元组，找不到返回 None。"""
        for sec in self.sections:
            if sec[1] <= rva < sec[1] + max(sec[2], sec[4]):
                return sec
        return None

    def off(self, rva):
        """RVA 转文件偏移；落在未初始化区返回 None。"""
        sec = self.section_of(rva)
        if not sec:
            return None
        d = rva - sec[1]
        if d >= sec[4]:
            return None
        return sec[3] + d

    def read(self, rva, n):
        """读取 n 字节。"""
        o = self.off(rva)
        if o is None:
            return None
        return bytes(self.mm[o:o + n])

    def u32(self, rva):
        return struct.unpack("<I", self.read(rva, 4))[0]

    def i32(self, rva):
        return struct.unpack("<i", self.read(rva, 4))[0]

    def u64(self, rva):
        return struct.unpack("<Q", self.read(rva, 8))[0]

    def f32(self, rva):
        return struct.unpack("<f", self.read(rva, 4))[0]

    def cstr(self, rva, maxlen=256):
        """读取以 0 结尾的字符串。"""
        b = self.read(rva, maxlen) or b""
        return b.split(b"\0", 1)[0].decode("utf-8", errors="replace")

    def exec_sections(self):
        """可执行节列表。"""
        return [s for s in self.sections if s[5] & 0x20000000]

    def chunks(self, overlap=8, size=1 << 25):
        """按块迭代可执行节：产出 (起始 RVA, numpy uint8 视图)，块间重叠 overlap 字节。"""
        for sec in self.exec_sections():
            total = sec[4]
            start = 0
            while start < total:
                n = min(size + overlap, total - start)
                yield sec[1] + start, np.frombuffer(self.mm, dtype=np.uint8, count=n, offset=sec[3] + start)
                start += size

    def sec_array(self, sec):
        """返回节原始数据的 numpy uint8 视图（缓存）。"""
        key = sec[0] + hex(sec[1])
        if key not in self._np:
            self._np[key] = np.frombuffer(self.mm, dtype=np.uint8, count=sec[4], offset=sec[3])
        return self._np[key]

    # ---------- 反汇编 ----------
    def disasm(self, rva, count=200, stop_at_ret=True, max_bytes=0x4000):
        """从 rva 开始线性反汇编，返回 capstone 指令列表（address 为 RVA）。"""
        code = self.read(rva, max_bytes)
        out = []
        for ins in self.cs.disasm(code, rva):
            out.append(ins)
            if len(out) >= count:
                break
            if stop_at_ret and ins.mnemonic in ("ret", "int3"):
                break
        return out

    def fmt(self, ins):
        """格式化单条指令，并附加 RIP 相对目标与调用目标注释。"""
        s = f"{ins.address:08X}: {ins.mnemonic:<7} {ins.op_str}"
        tgt = self.ins_target(ins)
        if tgt is not None:
            s += f"    ; -> {tgt:#x}"
            name = self.describe(tgt)
            if name:
                s += f" {name}"
        return s

    def ins_target(self, ins):
        """返回指令的直接分支目标或 RIP 相对内存目标（RVA）。"""
        for op in ins.operands:
            if op.type == X86_OP_MEM and op.mem.base == X86_REG_RIP:
                return ins.address + ins.size + op.mem.disp
            if op.type == X86_OP_IMM and (ins.group(1) or ins.group(2) or ins.group(7)):  # jump/call/branch_relative
                return op.imm
        return None

    def describe(self, rva):
        """为目标地址给出简单描述：字符串或节名。"""
        sec = self.section_of(rva)
        if not sec:
            return ""
        if sec[5] & 0x20000000:
            return ""
        b = self.read(rva, 64)
        if b:
            s = b.split(b"\0", 1)[0]
            if len(s) >= 4 and all(32 <= c < 127 for c in s):
                return f'"{s.decode()}"'
        return f"[{sec[0]}]"

    def dump(self, rva, count=200, stop_at_ret=True):
        """打印反汇编。"""
        for ins in self.disasm(rva, count, stop_at_ret):
            print(self.fmt(ins))

    # ---------- 交叉引用 ----------
    def find_rel32(self, target, opcodes=(0xE8, 0xE9)):
        """扫描可执行节中 E8/E9 rel32 指向 target 的位置，返回指令 RVA 列表。"""
        res = set()
        for base, a in self.chunks():
            n = len(a) - 5
            if n <= 0:
                continue
            rel = a[1:n + 1].astype(np.int64) | (a[2:n + 2].astype(np.int64) << 8) | (a[3:n + 3].astype(np.int64) << 16) | (a[4:n + 4].astype(np.int64) << 24)
            rel = np.where(rel >= 1 << 31, rel - (1 << 32), rel)
            pos = np.arange(n, dtype=np.int64) + base
            dest = pos + 5 + rel
            hit = dest == target
            mask = np.zeros(n, dtype=bool)
            for op in opcodes:
                mask |= a[:n] == op
            for i in np.nonzero(hit & mask)[0]:
                res.add(int(pos[i]))
        return sorted(res)

    def riprel_xrefs(self, target, lo=None, hi=None):
        """返回真正以 RIP 相对方式引用 [target, hi) 范围的指令（核实后）。"""
        if hi is None:
            hi = target + 1
        found = {}
        for base, a in self.chunks():
            n = len(a) - 4
            d = a[0:n].astype(np.int64) | (a[1:n + 1].astype(np.int64) << 8) | (a[2:n + 2].astype(np.int64) << 16) | (a[3:n + 3].astype(np.int64) << 24)
            d = np.where(d >= 1 << 31, d - (1 << 32), d)
            pos = np.arange(n, dtype=np.int64) + base
            for t in (0, 1, 2, 4):
                dst = pos + 4 + t + d
                for i in np.nonzero((dst >= target) & (dst < hi))[0]:
                    p = int(pos[i])
                    # 中文注释：尝试从 disp 前 2~7 字节处解码，找到 disp 恰好位于该位置的指令
                    for back in range(2, 9):
                        start = p - back
                        code = self.read(start, 16)
                        ins = next(self.cs.disasm(code, start, 1), None)
                        if ins is None or start + ins.size <= p:
                            continue
                        tg = self.ins_target(ins)
                        if tg is not None and target <= tg < hi and ins.address + ins.size == p + 4 + t:
                            found[ins.address] = ins
                            break
        return [found[k] for k in sorted(found)]

    def disp_xrefs(self, disp, main_only=True):
        """扫描以 disp 作为内存位移的指令（如 [reg+0x2d2ad]），返回核实后的指令列表。

        main_only=True 时只扫描第一个可执行节（主代码），速度快。
        """
        pat = struct.pack("<i", disp)
        secs = self.exec_sections()[:1] if main_only else self.exec_sections()
        found = {}
        for sec in secs:
            o, sz = sec[3], sec[4]
            start = o
            while True:
                i = self.mm.find(pat, start, o + sz)
                if i < 0:
                    break
                start = i + 1
                p = sec[1] + (i - o)
                ins = self.ins_covering(p)
                if ins is not None and any(op.type == X86_OP_MEM and op.mem.disp == disp for op in ins.operands):
                    found[ins.address] = ins
        return [found[k] for k in sorted(found)]

    def ins_covering(self, p):
        """用 .pdata 函数起点线性解码，返回覆盖地址 p 的指令；无 pdata 时退回逐字节回溯。"""
        if not hasattr(self, "_fcache"):
            self._fcache = {}
        r = self.func_start(p)
        if r:
            if r not in self._fcache:
                self._fcache[r] = list(self.cs.disasm(self.read(r[0], r[1] - r[0]), r[0]))
            for ins in self._fcache[r]:
                if ins.address <= p < ins.address + ins.size:
                    return ins
            return None
        for back in range(9, 0, -1):
            st = p - back
            ins = next(self.cs.disasm(self.read(st, 16), st, 1), None)
            if ins is not None and st + ins.size >= p + 4:
                return ins
        return None

    def func_start(self, rva, limit=0x20000):
        """依据 .pdata 异常目录查找包含 rva 的函数起点（RUNTIME_FUNCTION）。"""
        if not hasattr(self, "_pdata"):
            self.pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXCEPTION"]])
            rf = []
            for e in getattr(self.pe, "DIRECTORY_ENTRY_EXCEPTION", []):
                rf.append((e.struct.BeginAddress, e.struct.EndAddress))
            rf.sort()
            self._pdata = rf
            self._pdata_begin = np.array([r[0] for r in rf], dtype=np.int64)
        i = int(np.searchsorted(self._pdata_begin, rva, side="right")) - 1
        if i >= 0 and self._pdata[i][0] <= rva < self._pdata[i][1]:
            return self._pdata[i]
        return None

    def find_bytes(self, pattern, exec_only=False):
        """在节内搜索字节串，返回 RVA 列表。"""
        res = []
        secs = self.exec_sections() if exec_only else self.sections
        for sec in secs:
            o, sz = sec[3], sec[4]
            start = o
            while True:
                i = self.mm.find(pattern, start, o + sz)
                if i < 0:
                    break
                res.append(sec[1] + (i - o))
                start = i + 1
        return res


def h(x):
    """十六进制字符串或整数转整数。"""
    return int(x, 16) if isinstance(x, str) else x
