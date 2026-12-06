# 第三方声明

- **Microsoft Detours 4.0.1**（MIT）：`third_party/vendor/detours-source`，许可证见其 `LICENSE.md`。
- **ReDIVA**（korenkonder，仅作结构语义参考，未复制代码）：街机版 `pv_game`/`pv_game_pv_data` 结构与调用链用于对照 PC 1.03 反汇编。
- **DivaPVResearch**（本仓库）：Dear / PV045 事件表用于交叉核对 DSC 扫描结果。
- **Dear ImGui 1.88**（MIT，Omar Cornut）：`third_party/vendor/imgui`，含 DivaInGameSearch 的 FramebufferScale 补丁；许可证见其 `LICENSE.txt`。
- **toml++ 3.1.0**（MIT，Mark Gillard）：`third_party/vendor/toml`，用于构建期语言文件生成与运行时外部语言覆盖。
- **DivaInGameSearch 共享界面代码**（AGPL-3.0-or-later，本仓库，经 DivaDSCTimeline 同步）：`src/ui/i18n.*`、`src/ui/ui_theme.*`、`src/ui/ui_color_output.*`、`src/ui/ui_color_profile.*`、`tools/i18n_gen.cpp`。
  **注意：** 链接这些文件后，`DivaPVSeek.dll` 属于 AGPL-3.0-or-later 的衍生作品；公开分发时须以 AGPL-3.0-or-later 提供完整源码。本项目尚无独立 LICENSE 文件，待作者确定。
