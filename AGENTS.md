# DivaPVSeek — Agent 协作与开发规范

本项目为《初音未来 Project DIVA Mega Mix+》（Windows x64 / PC 1.03 / DivaModLoader）独立子项目，目标实现 **PV 检查点倒退与章节跳转**（本地开发模式，直接复用父目录 `DivaResearcher` 的共享规范、逆向资料与工具链）。

## 1. 必读起步文档（按顺序）

1. **本项目方案书**：[../shared/docs/proposals/01_PV_CHECKPOINT_SEEK.md](../shared/docs/proposals/01_PV_CHECKPOINT_SEEK.md)
2. **跨项目共用总索引**：[../shared/INDEX.md](../shared/INDEX.md)
3. **PC 1.03 逆向索引与避坑清单**：[../shared/docs/REVERSE_ENGINEERING_INDEX.md](../shared/docs/REVERSE_ENGINEERING_INDEX.md)（地址与偏移事实源：[../DivaInGameSearch/src/native_layout.h](../DivaInGameSearch/src/native_layout.h)）
4. **DSC 定义（以 ReDIVA 为准，只读）**：指令名与参数个数见 [../shared/thirdparty/ReDIVA/src/KKdLib/dsc.cpp](../shared/thirdparty/ReDIVA/src/KKdLib/dsc.cpp)（FT 表 107 个 opcode）；参数语义见 [../shared/thirdparty/ReDIVA/src/ReDIVA/pv_game/pv_game_pv_data.cpp](../shared/thirdparty/ReDIVA/src/ReDIVA/pv_game/pv_game_pv_data.cpp)（`pv_game_pv_data::dsc_ctrl`）。其中为空分支的 14 个 opcode 与未处理的 `PSE` 语义须对照 PC 1.03 反汇编自行确认；可直接复用的 C++ 解析见 [../DivaDSCTimeline/src/dsc_core/](../DivaDSCTimeline/src/dsc_core/)；`DivaPVResearch` 暂不作为参考。
5. **ReDIVA 语义参考（仅作架构对照，不照抄 RVA/枚举）**：
   - [../shared/docs/rediva_deepwiki/README.md](../shared/docs/rediva_deepwiki/README.md)（重点看 `local/2.1_pv_playback_system.md`、`local/2.2_dsc_script_system.md`）
   - 本地只读源码：[../shared/thirdparty/ReDIVA](../shared/thirdparty/ReDIVA)
6. **UI / 自测 / 构建与资产规范**：
   - UI 风格与 DX11/HDR 宿主：[../shared/docs/UI_DESIGN_AND_FRAMEWORK.md](../shared/docs/UI_DESIGN_AND_FRAMEWORK.md)
   - 实机自测与截图工具链：[../shared/docs/AGENT_SELF_TEST_AND_AUTOMATION.md](../shared/docs/AGENT_SELF_TEST_AND_AUTOMATION.md)（工具在 [../shared/tools/](../shared/tools/)）
   - 多语言与工程约定：[../shared/docs/I18N_AND_BUILD_CONVENTIONS.md](../shared/docs/I18N_AND_BUILD_CONVENTIONS.md)
   - 已解包游戏资产（只读）：[../shared/docs/EXTRACTED_ASSETS_INDEX.md](../shared/docs/EXTRACTED_ASSETS_INDEX.md)

## 2. 本项目专属工程原则

- **检查点恢复优先于“仅找天然干净帧”**：DSC 是前向命令流，天然全轨重置帧极少；应基于 `CHANGE_FIELD` / 固定间隔构造轻量状态检查点（`dsc_cursor`、音频 seek、`change_field`、角色动作帧偏移/坐标/表情、相机、后处理），实现零 I/O 精准倒退。
- **优先排查 PC 1.03 原版 Practice 模式**：逆向阶段先定位原版练习模式的起跳/重开逻辑，能复用的底层同步接口绝不重复手写。
- **妥善处理物理与粒子边界**：有 OPD 时按帧定位，无 OPD 时静默预跑 10~20 帧 `osage` 物理防止炸毛；跳转时清理旧 `Glitter` 粒子并按目标 `field` 重启。
- **不污染打歌结算与存档**：默认仅在 PV 鉴赏/观演场景启用，严禁在普通打歌结算链路中改写成绩或存档。

## 3. 通用红线

- 未经用户明确要求，禁止修改或自增版本号。
- 玩家可见文案写入 `locales/*.toml`（仅支持 `zh-CN`、`en`、`ja`），不在代码硬编码；开发者诊断日志保持中文。
- 游戏内帧回调不得阻塞等待，不在 `DllMain` 中初始化业务；保留其他 Mod 的输入与函数 hook 链。
- ReDIVA 为街机版参考，PC 1.03 的 RVA、结构体偏移与枚举数值必须经 `DivaMegaMix.exe`（`SizeOfImage=602353664`）实机/反汇编核对；注意 MSVC LTCG 易失寄存器保护。
- 自动单测、离屏 WARP 预览、静态反汇编不能冒充实际游戏通过；实机验收须保留前进/倒退跳转前后截图并开图核对，配合时间戳与字段读回。
- 键盘/界面自动化统一使用 AutoHotkey v2，逐步断言、失败即停；不得强杀游戏、自动演奏或未授权改写存档/其他 Mod/加载顺序。
- 构建与部署遵循父目录 [../AGENTS.md](../AGENTS.md)：构建并通过单测后**实时复检** `DivaMegaMix.exe`，未运行则直接执行部署脚本，运行中跳过且不强杀。
- 禁止修改 `../shared/thirdparty/ReDIVA`、已提取 CPK/FARC 资产树及 `../DivaInGameSearch` 等只读事实源。
