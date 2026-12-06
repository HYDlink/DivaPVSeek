# tools/re：PC 1.03 静态逆向查询工具（只读）

只读映射 `DivaMegaMix.exe`，启动时核对 `SizeOfImage` 与 `TimeDateStamp`，不符即退出。所有地址为 RVA。

## 环境

```powershell
# 在 DivaPVSeek 目录下创建项目内虚拟环境（不影响系统 Python）
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install capstone pefile numpy
```

## 用法

```powershell
.\.venv\Scripts\python.exe tools\re\q.py <命令> [参数] [; <命令> [参数] ...]
```

| 命令 | 作用 |
| --- | --- |
| `sections` | 列出节（注意节名被混淆：主代码在名为 `.bss` 的可执行节，`.code` 为保护壳重定位节） |
| `dis <rva> [条数] [all]` | 线性反汇编；`all` 表示遇到 `ret` 不停 |
| `func <rva> [nodis]` | 按 `.pdata` 找函数边界并整段反汇编 |
| `callers <rva>` | 扫描 `E8/E9 rel32` 直接调用/跳转 |
| `xref <rva> [上界]` | RIP 相对数据引用（结果以反汇编核实） |
| `disp <位移> [all]` | 访问 `[reg+位移]` 的指令，用于找结构体字段读写者 |
| `str <文本> [noref]` | 搜索 ASCII 字符串及其引用 |
| `rtti <虚表rva> [槽数]` | 读取 MSVC RTTI 类名与虚表槽 |
| `ptr <rva>` | 搜索指向该 RVA 的 64 位绝对指针（找虚表槽） |
| `u32/u64/f32 <rva> [个数]` | 读取常量 |

示例：

```powershell
.\.venv\Scripts\python.exe tools\re\q.py func 0x24F230 ; disp 0x2D2B0 ; rtti 0xCC0F08
```
