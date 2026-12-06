# DivaPVSeek

《初音未来 Project DIVA Mega Mix+》PC 1.03 DivaModLoader 插件：在 PV 鉴赏中按章节倒退/前进、回到开头、前后跳 10 秒。
**现状与交接见 [docs/STATUS.md](docs/STATUS.md)。** 协作规范见 [AGENTS.md](AGENTS.md)，需求见 [方案书](../shared/docs/proposals/01_PV_CHECKPOINT_SEEK.md)。

## 工作原理

不手写检查点，而是复用原版**练习模式**的起跳链路（见 [Phase 1 结论](docs/PHASE1_STATIC_RE.md)）：

1. Hook `pv_game::ctrl`（`0x241DF0`），收到热键时调用原生 `pv_game::restart`（`0x2436F0`）原地重置 PV；
2. 向 `pv_game` 写入原生“挂起跳转请求”（`+0x2D2A8/+0x2D2AC/+0x2D2AD/+0x2D2B0/+0x2D2B4`）；
3. 以 `curr_time = 0` 调用原 `ctrl`，由原生快进函数 `0x24F230` 从 DSC 开头静默重放到目标时间，并按偏移重载 OGG、对齐角色动作；restart 已安排父时钟在下一帧清零，时间轴自洽；
4. 章节锚点由插件扫描内存中的 DSC 缓冲（`pv_data+0xC`）得到，只取**动作安全点**：所有在场角色都在同一时刻（0.25 秒窗口内）重新 `SET_MOTION` 的时间点，再加开头。opcode 参数长度直接读取游戏自带定义表 `0xDAC350`。
   实机发现（0.1.0）：跳到动作中途时，快进里补算的 `SET_MOTION` 不生效，角色停在待机动作；跳到安全点时该指令由正常播放执行，动作正确。
5. 跳转前记录标题图状态（`pv_game+0x2D3B0`），restart 清零后恢复，避免 PV 标题 logo 再次出现。

## 热键（默认，可在 `settings.ini` 修改）

| 热键 | 作用 |
| --- | --- |
| `Ctrl+Left` | 上一个安全点（起点后 2 秒内再按会跳到更前一个） |
| `Ctrl+Right` | 下一个安全点 |
| `Ctrl+Home` | 回到开头 |
| `Ctrl+Shift+Left` / `Ctrl+Shift+Right` | 跳到距当前至少 10 秒的上一个 / 下一个安全点 |
| `Ctrl+Up` / `Ctrl+Down` | 手动显示 / 收起时间轴 |

只在游戏窗口位于前台、PV 已加载，且**游戏类型在白名单内**时生效。

**暂停中选点**：PV 处于原生暂停（或“继续”后的倒计时）时，这些热键不会立刻跳转，只在时间轴上移动粉色“目标”标记：

- 连续按会以目标为起点继续移动（“上一章节”在选点时不再有 2 秒宽限）；
- 往回移过当前位置即**取消**，从当前位置继续；
- **鼠标点选**：暂停中按过一次跳转键后，时间轴固定显示直到继续播放（`show_on_pause = 1` 则一暂停就显示）。鼠标悬停显示吸附后的落点与时间，点击或按住拖动即设为目标，点回当前位置即取消。鼠标在提示条上时点击不会传给游戏（窗口消息链与 DivaDSCTimeline 同一做法，保留原链）；游戏隐藏系统光标时自绘箭头；
- 选择“继续”、倒计时结束后的第一帧执行跳转；若这期间 PV 时间变化超过 3 秒（例如在菜单里选了“重试”），放弃本次选点。

## 跳转提示条与小时间轴

**手动显示 / 收起（`Ctrl+Up` / `Ctrl+Down`，`[keys] show_timeline` / `hide_timeline`，仍兼容旧键 `toggle_timeline`）**：播放中按 `Ctrl+Up` 显示并常驻，播放头实时走，点击时间轴直接跳到吸附后的安全点（播放中不支持拖动，避免连续跳转）；按 `Ctrl+Down` 收起回到自动提示模式。暂停中按 `Ctrl+Up` 仅在本次暂停内展开，继续播放后自动收起；暂停中按 `Ctrl+Down` 收起本次暂停的固定时间轴（已选目标仍会在继续播放后执行），再按跳转键会重新展开。退出 PV 后无条件自动隐藏并重置状态。该状态只在本次游戏运行内有效，不写入设置。

每次跳转在画面下方显示 `1:21.0 → 1:17.9` 与命令名，下方是整首时间轴（灰色刻度为可跳转的安全点），播放头从原位置滑到新位置；约 `toast_seconds`（默认 1.5）秒后淡出收起。暂停选点期间常驻显示，右侧提示“继续播放后跳转”。没有目标、此 PV 没有跳转点、取消选点时也会短暂提示。

- 文案在 `locales/*.toml`（zh-CN / en / ja，构建时内嵌），`language=auto` 跟随游戏语言；
- 主题 `pearl` / `classic`、`ui_scale`、HDR 色彩输出 `ui_color_output` / `ui_white_nits` 与 DivaDSCTimeline 相同；
- `overlay = 0` 关闭提示条（日志照常）。离线预览：`build\release\OverlayPreview.exe --output x.png --state jump|select|cancel|notarget`（WARP 离屏绘制，只检查布局，不代表实机效果）。

## 对外接口（供 DivaDSCTimeline 等调用）

DLL 导出 C 接口 `PvSeek_GetApiVersion / GetState / GetAnchors / RequestSeek / SetOverlaySuppressed`，头文件 [src/seek_api.h](src/seek_api.h) 可原样复制。其他 Mod 用 `GetModuleHandleW(L"DivaPVSeek.dll")` + `GetProcAddress` 获取，DLL 不存在即视为未安装。请求默认吸附到最近的安全点，在下一次 `pv_game::ctrl` 执行；暂停中请求会变成暂停选点。宿主自己画时间轴时调用 `PvSeek_SetOverlaySuppressed(1)` 关闭本插件的提示条。白名单默认只有 `3`（PV 鉴赏，2026-12-06 实机确认），以免在普通打歌里改动进度、影响成绩。

## 构建、测试与部署

```powershell
pwsh -NoProfile -File scripts\build.ps1          # MSVC 构建 + 离线验收，产物在 artifacts\release\DivaPVSeek
pwsh -NoProfile -File scripts\deploy.ps1 -GameDirectory '<游戏目录>'   # 游戏运行中会拒绝；先备份再部署
```

部署只写 `mods\DivaPVSeek`，并在加载器 `priority` 末尾追加 `DivaPVSeek`（已存在则不改）；备份与记录在 `artifacts\deployment\<时间>`。

## 诊断日志

`mods\DivaPVSeek\DivaPVSeek.log`（中文）。重点看：

- `宿主构建 … 匹配 PC 1.03`、`安装 pv_game::ctrl Hook：成功`；
- `PV 已加载：游戏类型 N（白名单内=…）` 与章节锚点列表；
- 每次跳转的 `原生快进已执行`，以及跳转后第 1/2/10 帧、约 1 秒、约 3 秒的 `读回` 偏差。

## 已知限制（0.1.x）

- 实机验证范围见 [docs/VERIFICATION.md](docs/VERIFICATION.md)。
- 整首只用一个长动作、只在开头 `SET_MOTION` 的 PV（如 pv_001）没有安全点，默认只能回到开头。
- 【实验】`settings.ini` 的 `free_seek = 1` 改为两段式跳转（restart 后隔 `seek_delay_frames` 帧再快进），用于验证“待机动作由 restart 的延迟角色重置引起”的推测；开启后可跳到任意切场点、前进后退按精确秒数。尚未实机验证。
- 跳转后舞台上可能在固定位置出现一次闪光：快进经过的每个场景都会加载其粒子特效（`play_eff_list` → Glitter `LoadScene`），一次性特效在跳转点被同时从头播放。尚未处理。
- 暂停菜单本身是否也响应 `Ctrl+Left/Right`（移动菜单光标）尚未实机确认；若冲突，可在 `[keys]` 改用其他键。
- 提示条与暂停选点尚未实机验证。
