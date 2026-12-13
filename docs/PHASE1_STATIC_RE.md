# Phase 1：PC 1.03 静态定址结论（PV 检查点倒退与章节跳转）

> 输入：本机 `DivaMegaMix.exe`，SHA-256 `6F4DF714C28515C93B3023E7D6DAFA9095DD8835F762D54DB1726FB8BC04504D`，`TimeDateStamp=1666920875`，`SizeOfImage=602353664`。
> 地址均为 RVA（首选 VA = `0x140000000 + RVA`），结构偏移相对对应实例。
> 本文全部为**静态反汇编结论**，尚未实机验证；“推定”字样表示依据调用链与 ReDIVA 语义对照命名。
> 复现工具：[`tools/re/`](../tools/re/README.md)。

### ITMPV 道具动画读回（PV045）

以下 RVA 用本页所列 PC 1.03 文件和项目的只读反汇编工具复核。

- `restart` 在 `0x243C7C` 调 `0x2492C0`，遍历 `pv_game+0x2DD10` 起的 6 张表（步长 0x10）。每项重新绑定 PV 帧率控制器（`0x3F47F0` 返回模块基址加 `0xDB7100`）和角色编号（`0x2E17D0` 写 Scene+0x88），清空起点为 −1。
- `ITEM_ANIM` 启用时调用 `0x249470 → 0xFF712F0`，依次启用、清暂停、请求帧 0、记录起点。单独的帧请求 `0x249670 → 0x2E1300 → 0x12F9B060` 仅写 +0xC0 和 +0xC8。节点 +0x20 是索引，+0x28 是句柄，+0x30 是起点。读帧 `0x2E1380` 要求非负句柄、低 15 位小于 256，且 `0x14AC188 + 槽号 × 0xC90` 处的 Scene+4 与完整句柄相等。
- `0x2E0192` 校验 +0xC70 为 2、+8 已启用和 +0x90 为空。`0x2E0230` 消费请求，写 +0xB8，重置开始和结束标志。请求到达上限时清除 +0xC4。`0x2E0298` 在 +0xF8 未暂停时才从 +0xB0 的帧率控制器取增量。`0x2E09DE` 比较 +0x13C 与当前帧，首次到尾置暂停。暂停写入入口为 `0x2E1460 → 0x12FC43A0`。
- `0x2E0468 → 0x2D0E50 → 0x2CFB30` 依次访问层级对象、节点、节点动画帧。`0x2D0EA0` 计算节点矩阵。日志抽样首个对象的前 32 个节点，PV045 原版吉他共 6 个节点，节点 2 为琴身。哈希变化可证明至少一个采样矩阵发生变化，不能单独证明最终渲染位置正确。

## 0. 一句话结论

PC 1.03 **原生已有“任意秒数起跳”的完整实现**：练习模式（`pv_game_switch::GamePracticeArcade/Mix`）重试时调用 `pv_game::restart`，再向 `pv_game` 写入一组“挂起跳转请求”字段；下一帧 `pv_game::ctrl` 检测到请求后调用 **快进函数 `0x24F230`**，从 DSC 开头以“静默模式”重放指令直到目标时间，同时把 PV 时钟、角色动作与 OGG 音乐对齐到目标时间。

这意味着方案书 3.1 中的“纯快进重放”正是原版练习模式的做法，且已由官方处理了音乐重载、静音淡入与动作帧对齐。Phase 2 最小原型可以**直接复用这套原生链路**，而不是手写检查点恢复。

## 1. 关键实例与全局

| 名称 | RVA / 偏移 | 证据 | 来源标记 |
| --- | --- | --- | --- |
| `pv_game` 静态实例 | `0x12C2330` | 构造 `0x240080` 以 `lea` 取址；卸载路径 `0x10A6E94A` 以其为 `this` 调用 `0x240B30` | [自拟]/[ReDIVA] |
| `pv_game_pv_data`（DSC 执行器） | `pv_game + 0xC8` = `0x12C23F8` | `pv_game::ctrl` 中 `lea rcx,[rbx+0xC8]` 后调用 `0x24F230`/`0x24EB50` | [ReDIVA] |
| `pv_game_music` 实例 | `0x13044E0`（getter `0x27DDB0`） | 也存于 `pv_data + 0x2BF88` | [ReDIVA] |
| 练习上下文持有者 | `*(0xCC10400)` → `holder`，`*holder` 为练习对象 | 构造 `0xE9AE900`，工厂 `0x6407E0`：类型 0 → `GamePracticeArcade`（0x50 字节，虚表 `0xCC0F08`），类型 1 → 0x38 字节对象（构造 `0x640A60`，推定 `GamePracticeMix`） | [RTTI] |
| 游戏状态对象（含 pv_game 指针） | `*(0xCC105A0)`：`+0x0` 父时钟块（`+8` int64 curr_time，`+0x10` float delta），`+0x8` `pv_game*`，`+0x10` 状态 0/1/2 | 分发函数 `0x268100`：0→`0x268130` 初始化，1→`0x268460` 调 `pv_game::ctrl`，2→`0x2684F0` 结束 | [自拟] |

另有一套并行分发 `0x61FB90`（状态位于 `+0x18`，1→`0x61FF10` 同样调用 `pv_game::ctrl`），推定属于 `pv_game_switch` 打歌控制；**PV 鉴赏模式走哪一套需实机确认**。

## 2. `pv_game_pv_data` 布局（与 ReDIVA 注释掉的街机原版布局一致）

| 偏移 | 类型 | 含义 | 证据 |
| --- | --- | --- | --- |
| `+0x0` | bool | 已初始化（`field_0`） | `0x24EB72 cmp byte [rcx],0` |
| `+0xC` | int32[45000] | DSC 缓冲（opcode + 参数） | 主执行器 `0x2500B6` |
| `+0x2BF2C` | int32 | DSC 游标 `dsc_buffer_counter` | `0x24F330` |
| `+0x2BF30` | int64 | 时钟基准 `field_2BF30` | `0x24F14B` |
| `+0x2BF38` | int64 | 时钟偏移 `field_2BF38` | `0x24F136` |
| `+0x2BF40` | int64 | `curr_time`（纳秒） | `0x24EC01` 暂停时直接返回该值 |
| `+0x2BF48` | float | `curr_time_float`（秒） | `0x24F2DF` |
| `+0x2BF4C` | float | `prev_time_float`（MUSIC_PLAY 时刻） | `0x24F3B5` |
| `+0x2BF68` | int64 | 歌词清除时间 | `0x24F431` |
| `+0x2BF78` | `pv_game*` | 父对象 | 多处 |
| `+0x2BF80` | ptr | ReDIVA `field_2BF80`（PC 存在） | `0x24F2AC` |
| `+0x2BF88` | `pv_game_music*` | 音乐 | `0x24FE51` |
| `+0x2BFA0/+0x2BFA4` | float/int | 飞行时间 / 拍号（BAR_TIME_SET） | DivaPVResearch |
| `+0x2BFA8` | int64 | 最近 TIME（`dsc_time`，纳秒） | `0x24F365` |
| `+0x2BFC1` | bool | `music_playing` | `0x24F3BD` |
| `+0x2BFD8` | `pv_play_data[6]`，步长 `0xA0` | 每角色播放数据 | `0x24F17D` 循环 6 次 |
| `+0x2C550` | int32 | 快进目标（DSC 单位 1/100000 s） | `0x24F298` |

时间单位：DSC TIME 参数 ×10000 = 纳秒；`curr_time` 为纳秒 int64；快进目标参数为**秒（float）**，函数内 ×100000 得 DSC 单位。

## 3. 关键函数

| RVA | 推定名称 | 签名（推定） | 说明 |
| --- | --- | --- | --- |
| `0x241DF0` | `pv_game::ctrl` | `int(pv_game*, float delta, int64 curr_time)` | 每帧主控；见第 4 节跳转请求检查 |
| `0x24EB50` | `pv_game_pv_data::ctrl` | `int64(pv_data*, float delta, int64 curr_time, bool)` | 若 `pv_game+0x2DBEA` 非 0 直接返回 `curr_time`（**原生暂停门**） |
| `0x250000` | `pv_game_pv_data::dsc_ctrl` | `bool(pv_data*, float, int64, float*, bool*, bool, bool)` | 主执行器（DivaPVResearch 已逐槽逆向） |
| `0x24F230` | **快进到时间**（`seek`） | `void(pv_data*, float target_sec, int64 curr_time)` | 见第 5 节 |
| `0x24F130` | 设置 PV 时钟 | `int64(pv_data*, float sec, int64 curr_time)` | 改写 `+0x2BF30/+0x2BF38` 使 `curr_time = sec`；逐角色对齐动作帧（`0x509FD0/0x509FB0`）；`0x24A330` 推定同步视频（MOVIE） |
| `0x24FE40` | 快进期间的 MUSIC_PLAY | `void(pv_data*, float offset_sec)` | OGG（`pv_game+0x2CEF0`）：若偏移小于音乐长度（`0x23E5B0(music,2)`），以偏移重新载入并播放（`0x24D2A0`/`0x24D1E0`），随后音量置 0 |
| `0x2436F0` | `pv_game::restart` | `void(pv_game*, int64)` | 原地重置（无文件加载调用）；末尾若练习有效则写入跳转请求 |
| `0x240B30` | `pv_game::unload` | `void(pv_game*)` | `0x2684F0` 中模式 < 5 时调用，否则调 restart |
| `0x2453E0` | `pv_game` 字段复位 | `void(pv_game*)` | 清零跳转请求字段组 |
| `0x243F8B` 片段 | 跳转后音量淡入 | — | `+0x2D2AC` 置位期间计数 `+0x2D2A8` 至 30 帧，之后 `0x243FD9` 恢复音量 100 并清 `+0x2D2AC`、置 `+0x2D2B5` |
| `0x246500` / `0x247D00` | `change_field` 路径 | — | CHANGE_FIELD 非正 / 正索引（DivaPVResearch） |
| `0x1E7B90`（经 `0x23FC40` 跳板） | 练习是否有效 | `bool()` | `*(0xCC10400) != 0` |
| `0x1E7BA0` | 练习起点 | `int(bool)` | 经 `0x6409F0 → 0x1DCC2560 → 0x6407D0` 调练习对象（后段在保护壳节内被混淆） |

## 4. 原生“挂起跳转请求”字段（`pv_game` 内）

| 偏移 | 类型 | 写入者 | 读取者 |
| --- | --- | --- | --- |
| `+0x2D2A8` | int32 帧计数 | restart 写 1；`0x243F8B` 递增至 30；`0x243FD9` 写 1 | `pv_game::ctrl` 要求 > 0；`0x2682F0`/`0x2683F0`/`0x61FDA0`/`0x61FEA0` 判 0 |
| `+0x2D2AC` | bool 静音淡入中 | restart 以 `word 0x0101` 同时写 `+0x2D2AC/+0x2D2AD` | `0x243FB7` |
| `+0x2D2AD` | bool **跳转挂起** | restart 置 1 | `pv_game::ctrl` 检查后调用 `0x24F230`，随后清 0 |
| `+0x2D2B0` | float **目标秒数** | restart（`cvtdq2ps` 练习起点） | `pv_game::ctrl` 作为 `0x24F230` 参数 |
| `+0x2D2B4` | bool | restart 置 1 | 待查 |
| `+0x2D2B5` | bool | `0x243FD9` 置 1 | 待查 |

`pv_game::ctrl` 中的调用点（`0x24286D`–`0x2428A1`）：

```
if (pv_game[+0x2D2AD] && pv_game[+0x2D2A8] > 0) {
    int64 t = practice_active() ? curr_time : 0;   // 0x23FC40；cmove 选择
    pv_data_seek(&pv_game->pv_data, pv_game[+0x2D2B0], t);   // 0x24F230
    pv_game[+0x2D2AD] = 0;
}
pv_game->current_time(+0x2D348) = pv_data_ctrl(&pv_data, delta, curr_time, ...);   // 0x24EB50
```

## 5. 快进函数 `0x24F230` 行为

1. `+0x2C550 = (int)(target_sec × 100000)`，目标纳秒 `T = 上值 × 10000`。
2. 调 `0x24B5A0`、`0x26AD70(pv_data+0x2BF80)`、`0x24F130`（把时钟设到 `target_sec`）。
3. 若音乐已在播放（`+0x2BFC1`），以 `target - prev_time_float + 修正` 调 `0x24FE40` 重新对齐音乐。
4. 从**当前游标**循环处理 DSC（`opcode ≤ 0x52` 走本地跳表 `0x24F530/0x24F50C`）：
   - `TIME`：若 `dsc_time ≥ T` 停止，否则前进；
   - `MUSIC_PLAY`：以 `target - TIME` 偏移调 `0x24FE40`，置 `music_playing`、记录 `prev_time_float`；
   - `LYRIC`：直接计算歌词清除时间并调 `0x244CE0`；
   - 部分 opcode 交给 `0x24F590`/`0x24FA40`/`0x24FD70`（MODE_SELECT）或按原生长度跳过（`0x24DC60`）；
   - 其他 opcode 调主执行器 `0x250000`，两个布尔参数均为 1（推定为 `fade_out`/`ignore_targets` 一类静默标志）。
5. 结束后调用 `0x27AEB0(pv_game+0x2C900)`（受 `0x27DD90()+0x26` 门控）。

**推论**：快进从当前游标开始，因此**前跳**可能无需 restart；**后跳**需先 restart（游标回到开头、状态复位）再快进。

## 6. 对 Phase 2 原型的建议路线

1. Hook `pv_game::ctrl`（`0x241DF0`，在 `PostInit` 安装并保留跳板），在原函数前处理插件命令：
   - **后跳 / 回到开头**：调用 `pv_game::restart(0x12C2330, curr_time)`，然后仿照练习模式写入 `+0x2D2B0 = T`、`+0x2D2A8 = 1`、`word +0x2D2AC = 0x0101`、`+0x2D2B4 = 1`，交给原函数在同帧执行快进。
   - **前跳**：先试只写请求字段、不 restart。
   - **暂停**：研究 `pv_game+0x2DBEA` 与原生 `GameEventFunctionPause/Unpause`（需同时暂停父时钟与音乐），优先复用原生暂停事件。
2. 章节锚点由插件离线扫描 `pv_data+0xC` 的 DSC 缓冲得到（复用 DivaPVResearch 解析逻辑），只在 PV 鉴赏场景启用。
3. 风险与待核：
   - restart 中调用 `GetSaveData 0x1D6510` 与 `0x1D60C0`，**必须确认只读**，避免污染存档；
   - restart 会复位计分与 HUD，限定在 PV 鉴赏模式使用；
   - Glitter 粒子、osage 物理、MOVIE 在快进后的表现需实机观察；
   - 非 OGG 音乐分支（`0x24FF54` 之后）未读。

## 7. 待实机确认清单

1. 进入 PV 鉴赏时，`*(0xCC105A0)` 与 `0x61FB90` 两套分发谁在运行；`pv_game(0x12C2330)+0x2D2A8` 等字段的实际值。
2. 练习模式选起点后重试：读回 `+0x2D2B0` 的单位（秒）与 `0x1E7BA0(1)` 返回值。
3. 在 PV 鉴赏中手动写请求字段（不 restart）能否前跳；restart + 请求能否后跳；连续多次跳转的音画同步。
4. `pv_game+0x2DBEA` 是否为原生暂停标志，以及原生暂停时父时钟和音乐的处理。

## 8. 补充结论（实现原型时追加）

| 主题 | 结论 | 证据 |
| --- | --- | --- |
| 父时钟 | 两个静态 `pv_game_time`：`0xCC60620`（当前时间）、`0xCC60650`（帧间隔）。方法：`0x27D9C0` start、`0x27D9E0` pause、`0x27DA30` restart（清零并启动）、`0x27DA60` calc；`0x27DD30`/`0x27DD50` 同时 start / pause 两个时钟 | `0x27DAF0` 起 |
| `init_time` 标志 | `0x1133C07`；`0x27DD70` 置 1（restart `0x243CC6` 与 `pv_data::ctrl` 调用），父 tick（`0x266420` / `0x61F740`）检测到后清零并 restart 两个时钟，再计算 `curr_time` | 同上 |
| ctrl 中的 `cmove` | 练习有效时快进的基准时间传 0，因为 restart 已安排时钟清零；插件在跳转帧以 `curr_time = 0` 调原 ctrl，与之同构 | `0x24287E`–`0x24289C` |
| `0x24F130` 坑 | “外部时钟 − 目标” ≥ 0 时不清 `+0x2BF38`，仅在偏移为 0 时正确 → 每次跳转都先 restart | `0x24F136`–`0x24F173` |
| 原生暂停 | `pv_game+0x2DBE9` 每帧复制到 `+0x2DBEA`；后者非 0 时 `pv_data::ctrl` 直接返回 | `0x241F6A`、`0x24EBF8` |
| 结束分支 | `+0x2D17D` 非 0 时 ctrl 走结束分支（不处理跳转请求）；restart 以 `word +0x2D17C = 0` 清除 | `0x24202E`、`0x243A6C` |
| 跳转后音量 | 快进重载 OGG 后音量置 0；`ctrl_end`（`0x243F70`，ctrl 主路径每帧 `0x2435E5` 调用）在 `+0x2D2AC` 置位期间计数 30 帧后恢复 100 | `0x243F8B`–`0x24403F` |
| 游戏类型 | `*(int32)0xDAE930`（getter `0x27DD90`）。PC ≥ 5 对应 ReDIVA ≥ 4（歌词清除、MODE_SELECT 判定）；ReDIVA 观赏模式类型为 2，PC 推定相同，**待实机确认** | `0x25007B`、`0x103B04CE` |
| DSC 长度规则 | 定义表 `0xDAC350` 每项 24 字节，编号 = 下标（107 项已核对）；`count = rec[格式?FT:旧]`，MODE_SELECT 在 FT 且类型 ≥ 5 时减 1 | `0x24DC60`；`tests/data/opcode_table.txt` |
| 两套 ctrl 宿主 | `*(0xCC105A0)` 分发 `0x268100`（父块 `0x12F0230`）与 `0x61FB90`（switch 版）都以 `pv_game*` 调 `0x241DF0`；Hook 入口即可覆盖两者 | `0x2684C9`、`0x61FF5E` |
| 快进 opcode 分派 | `0x24F230` 跳转表（`0x24F530`/`0x24F50C`）：TIME、MUSIC_PLAY、MOVE/EDIT_CAMERA、EDIT_MOVE、EDIT_LYRIC、MODE_SELECT 特殊处理，EDIT_TARGET 跳过，其余（含 SET_MOTION、SET_PLAYDATA、CHANGE_FIELD）走正常 `dsc_ctrl 0x250000`（curr_time = 目标） | `tools/re/jt.py` |
| 快进停止条件 | 遇到 `TIME >= 目标` 即停，**等于目标时刻的指令留给正常播放执行** → 跳到 SET_MOTION 时刻时动作由正常路径设置 | `0x24F37E` |
| 暂停菜单重试 | ctrl 内 `0x2426A9` 调 restart，同一次 ctrl 内随后处理挂起跳转（`0x24286D`）——单段式与原生一致 | `0x242681`–`0x2428A1` |
| 标题图状态 | `pv_game+0x2D3B0`（int32）：restart `0x2438D6` 写 0；`title_image_ctrl`（`0x24A409` 起）写 2/3 | `q.py disp 0x2D3B0` |
| 待机动作根因（实机证实） | `0x24F230` 在重放 DSC 前调 `0x24F130`，重放 `SET_MOTION`（`0x2506F7`）与 `DATA_CAMERA`（`0x250D10`/`0x250F75`）时，遇到 `dsc_time == start_time`（或无 `SET_PLAYDATA`）会把 `frame` 置 `0.0f`；且 `restart` 产生的 `pv_data+0x2BFC4` 缓冲帧（`帧+1` PV 时间仍为 `0.000 s`）会在 `帧+2` 把 `帧+0` 单独写入的动作帧/镜头冲回开头。在 `帧+2` 缓冲帧结束时读取 `pv_data+0x2C560/0x2C568`（动作记录表）与 `+0x2C820..0x2C830`（镜头记录表），调用 `replace_rob_motion`（`0x5082E0`）+ `0x509EB0/0x509EC0/0x509F10/0x4C6110` 与 `set_data_campv`（`0x2491A0`）+ `set_discontinuity2`（`0x2FC890`）已实机根治（PV045、PV262、《Hello, Worker》通过） | `0x25081E`、`0x250AB2`、`0x250F87`、`0x24EC0A` |
| 练习模式差异 | `practice_active`（`0x23FC40`/`0x1E7B90`）在 `change_field`（`0x247D90`）与 `DATA_CAMERA`（`0x250D32`/`0x250F87`）中直接跳过正常舞台与镜头；原生快进未考虑完整 3D 观演或 2D 视频 | `callers 0x23fc40` / `0x1e7b90` |
| 2D 视频重载限制 | `pv_game::restart` 对 `TaskMovie` 执行 `Unload` + 同步 `LoadWait` 重载视频，紧接着快进 `MOVIE_PLAY`（`0x25368D`）调 `0x4551F0`/`0x455400` 强行跳时间会导致解码器黑屏/音画脱节；纯 2D 视频 PV 当前保护不强切 | `0x2437E8`、`0x25368D` |
