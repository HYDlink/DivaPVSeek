# DivaPVSeek 现状与交接（2026-12-13，v0.1.2）

新对话接手时先读本文件，再读 [README](../README.md)、[VERIFICATION](VERIFICATION.md)、[PHASE1_STATIC_RE](PHASE1_STATIC_RE.md)。

## v0.1.2

- 修复 PV045《Dear》跳转后吉他停止播放的问题。在快进缓冲期继续提交道具绝对帧，避免引擎重复累加时间。15.867 秒和 104 秒两个暂停选点已经实机复测，见 [验证记录](VERIFICATION.md)。
- 修复 PV606 跳转后残留片头后处理效果的问题，防止章节热键同时触发播放列表切歌。
- 支持使用 Edit 动作的 3D PV，如 PV424。纯视频仍默认只允许回到开头。
- 离线测试通过 99 项断言，覆盖 798 份 DSC，另通过非游戏宿主 DLL 加载检查。

## v0.1.1 及更早版本的交接记录

版本号已按用户要求更新至 **`0.1.1`**，已部署到游戏 `mods\DivaPVSeek`（最新部署：`artifacts\deployment\20261207-024412`）并打包 Release ZIP（`../releases/DivaPVSeek-v0.1.1.zip`）。离线构建与测试全部通过（`通过 83，失败 0`，ctest 2/2）。**用户已实机验证通过 `PV045《Dear》`（整曲单动作长镜）、`PV262` 与 `《Hello, Worker》`（整曲长镜头）的动作与镜头同步，以及暂停底部鼠标悬浮唤醒。**

## 已实机确认（用户反馈 1，0.1.0）

- PV 鉴赏游戏类型为 3；`Ctrl+Left/Right` 能跳，时间与音乐同步（偏差约 -0.1 s）。
- PV247 / PV642 正常。PV402 跳到动作中途时角色停在待机动作，而且 PV 标题 logo 会重新出现。
- PV247 每次跳转，舞台固定位置会闪一次特效。

## 已修但未实机（0.1.1 → 当前）

| 项目 | 做法 | 关键代码 |
| --- | --- | --- |
| 待机动作 | 锚点只取“动作安全点”：在场角色都在 0.25 s 内重新 `SET_MOTION` 的时刻 | `dsc_scan.cpp` `FindMotionPoints` / `BuildAnchors` |
| 标题 logo | restart 前记下 `pv_game+0x2D3B0`，若为 2 或 3，restart 后恢复 | `mod.cpp` `ExecuteSeek` / `RunNativeSeek` |
| 实验 `free_seek` | 两段式跳转：restart 后隔 N 帧再快进，用来验证“待机动作由延迟角色重置引起”，默认关闭 | `mod.cpp` `Phase2` |
| 提示条 + 小时间轴 | 显示 `1:21.0 → 1:17.9`、命令名、安全点刻度，播放头滑动，约 1.5 s 后淡出；走 DML `D3DInit/OnFrame`，ImGui 独立上下文，HDR 色彩输出与 DivaDSCTimeline 相同 | `overlay.cpp` |
| 暂停选点（方案 A） | 暂停或“继续”倒计时中（`+0x2DBE9/0x2DBEA/0x2DBE8` 任一非 0），热键只移动目标；往回越过当前位置即取消；三个标志全为 0 的第一帧执行；若 PV 时间偏离超过 3 s（菜单“重试”）则放弃 | `seek_logic.cpp` `StepSelection`；`mod.cpp` `HandlePausedCommand` / `HookBody` |
| 暂停鼠标点选 | 暂停中按过跳转键（或 `show_on_pause = 1`）后时间轴固定显示；悬停显示吸附落点与时间气泡，点击/拖动即选点，点回当前位置取消；鼠标在提示条上时吞掉鼠标消息（窗口消息链，首次固定显示时安装，保留原链）；系统光标被隐藏时自绘箭头 | `overlay.cpp` `HandleMouse` / `SeekWndProc`；`mod.cpp` `OnFrame`、`g_pausePinned` |
| 手动显示/收起 | `Ctrl+Up` 显示 / `Ctrl+Down` 收起（兼容旧键 `toggle_timeline`，避开 DivaDSCTimeline `Ctrl+T`）；播放中展开常驻（点击直接跳转），暂停中展开仅本次暂停有效、继续播放一律自动收起；退出 PV 经 `lastCtrlTick` 250ms 心跳超时立即隐藏并重置状态 | `mod.cpp` `g_viewShown` / `g_pausePinned` / `g_wasPaused` / `IsCtrlFreshLocked`；`overlay.cpp` `HandleMouse` |
| X 曲包曲名牌拦截 | Hook 游戏原生 `aet_manager_add_aet_args`（`0x2CA220`），仅在非零跳转后 8 帧内拦截 `tit_*` / `title*` / `txt01`~`txt04` 并返回 `0`，解决 `XSongPack.dll` 未 Hook 快进导致补跑 `CREDIT_TITLE` 重播曲名背景与文字 | `native_layout.h` `kAetManagerAddAetArgs`；`mod.cpp` `HookAddAetArgs` |
| 3D 动作与长镜头同步（v0.1.1 已实机通过） | 快进后读取 `SET_MOTION` 记录表（`pv_data+0x2C560/0x2C568`）与 `DATA_CAMERA` 记录表（`+0x2C820..0x2C830`），并在缓冲帧结束（`帧+2`，PV 时间首次 > 0）时走原生 `replace_rob_motion`（`0x5082E0`）+ OPD/皮肤/步速/表情同步与 `set_data_campv`（`0x2491A0`）+ `set_discontinuity2`（`0x2FC890`）强制校准；3D PV 合并动作点与 `CHANGE_FIELD`，2D 视频 PV（`setMotions == 0`）保护仅留回到开头 | `native_layout.h`；`mod.cpp` `SyncSceneAfterSeek` / `TickVerify` |
| 暂停底部悬浮唤醒（v0.1.1） | 暂停中未 pinned 时，鼠标移入底部时间轴热区 0.12s 快速淡入并启用鼠标点选，移开后停留 0.45s 再以 0.20s 快速淡出隐藏（已选目标继续保留，继续播放生效） | `overlay.cpp` `UpdatePauseHoverWake` |
| 对外接口 v1 | `PvSeek_GetApiVersion/GetState/GetAnchors/RequestSeek/SetOverlaySuppressed`；请求吸附到最近锚点，在下一次 ctrl 执行，暂停中则转为选点 | `seek_api.h`；`mod.cpp` 末尾 |
| 多语言 | `locales/{zh-CN,en,ja}.toml` → I18nGen 内嵌；`language=auto` 时读游戏语言（`0x2C8D30`，先核对 `0x239835` 处的 call 字节） | `src/ui/i18n.*`；`mod.cpp` `ReadGameLanguage` |

## 请用户实机验证的清单

1. **PV402**：跳转后角色动作是否正常，logo 是否还会出现。
2. 跳转时画面下方是否出现提示条，1.5 s 左右是否收起，HDR / Luma 下颜色是否正常。日志里搜 `界面色彩`、`悬浮层`。
3. 暂停后按 `Ctrl+Left/Right`：
   - 粉色目标标记是否移动；
   - 菜单光标是否也跟着动（可能冲突）；
   - 选“继续”、倒计时结束后是否跳转；
   - 选“重试”后是否放弃选点。
4. 暂停后按一次 `Ctrl+Left`，时间轴是否固定不收起；鼠标悬停是否出现落点气泡，点击/拖动能否选点，点击是否误触暂停菜单；鼠标光标是否可见（不可见时应有自绘箭头）。与 DivaDSCTimeline 同时启用时两者的鼠标是否互相干扰。
5. `Ctrl+T`：播放中能否显示/收起；显示时点击时间轴是否立即跳转；暂停中按是否能收起固定的时间轴。
6. 可选：`free_seek = 1` 时，跳到切场点角色是否仍是待机动作。结论会决定能否开放任意位置跳转。

## 未解决 / 待决定

- **Enter 暂停与 F2 菜单的区分**：用户说明 Enter 是暂停、F2 是弹出菜单。插件用 `+0x2DBE9/0x2DBEA/0x2DBE8` 判断“暂停”，F2 菜单是否也会置这些标志尚未逆向区分。显示/收起热键保持 `Ctrl+T`（用户确认）。

- **PV247 闪光**：快进时重放的每个 CHANGE_FIELD 都会触发 Glitter `LoadScene`，一次性特效在跳转点一起重播。要修就得在快进期间拦截特效加载，尚未动手。
- **纯 2D 视频 PV（如 `PV265`）**：`pv_game::restart` 会对 `TaskMovie` 执行 `Unload` + `LoadWait` 重载视频，强切会导致黑屏/卡顿/音画错位；当前策略为 `setMotions == 0` 时保护不强切（仅保留回到开头）。后续可单独探索方案 3（不走 `restart` 的原地 `TaskMovie` Seek）。
- **许可**：`src/ui/*` 与 `tools/i18n_gen.cpp` 来自 DivaInGameSearch，许可是 AGPL-3.0-or-later，因此 DLL 也成了 AGPL 衍生作品。已写入 `THIRD_PARTY_NOTICES.md`。项目还没有 LICENSE 文件，需要作者决定。
- **与 DivaDSCTimeline 整合**：用户已决定先导出接口、暂不合并。DivaDSCTimeline 的 `src/mod` 今天 09:32 被改过，可能是别的对话改的；本项目没有动它。接入时由 Timeline 侧 `GetProcAddress` 调用，并调用 `PvSeek_SetOverlaySuppressed(1)`。

## 工作方式备忘

- 构建：`pwsh -NoProfile -File scripts\build.ps1`。会顺带跑 ctest，产物在 `artifacts\release\DivaPVSeek`。
- 部署：`scripts\deploy.ps1 -GameDirectory '<游戏目录>'`。游戏运行时会拒绝；会先备份，并保留用户的 `settings.ini`。用户的 settings.ini 仍是 0.1.1 模板，没有 overlay 等新键，缺省按默认值处理。
- 离屏预览：`build\release\OverlayPreview.exe --output <绝对路径.png> --background <截图> --state jump|select|cancel|notarget|nopoints [--language en] [--theme classic]`。
- 逆向脚本在 `tools/re/`（`q.py`、`jt.py`、`dscfind.py` 等），用项目 `.venv` 运行。
- SSH 会话处于 Session 0，**无法启动游戏自测**。实机结论只能来自用户反馈，不要把离线结果写成实机通过。
