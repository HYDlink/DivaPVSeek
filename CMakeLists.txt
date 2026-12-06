cmake_minimum_required(VERSION 3.24)
project(DivaPVSeek LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/utf-8 /W4 /permissive- /EHsc)
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

# Detours 4.0.1（MIT），源码固定在 third_party/vendor/detours-source。
set(DETOURS_DIR third_party/vendor/detours-source/src)
add_library(detours STATIC ${DETOURS_DIR}/detours.cpp ${DETOURS_DIR}/modules.cpp
  ${DETOURS_DIR}/disasm.cpp ${DETOURS_DIR}/image.cpp ${DETOURS_DIR}/creatwth.cpp
  ${DETOURS_DIR}/disolx86.cpp ${DETOURS_DIR}/disolx64.cpp ${DETOURS_DIR}/disolia64.cpp
  ${DETOURS_DIR}/disolarm.cpp ${DETOURS_DIR}/disolarm64.cpp)
target_include_directories(detours PUBLIC ${DETOURS_DIR})
set_property(TARGET detours PROPERTY CXX_STANDARD 14)
target_compile_options(detours PRIVATE /permissive /W0)

# 纯逻辑核心：DSC 扫描、章节锚点、暂停选点、设置解析（可离线单测）。
add_library(pvseek_core STATIC src/dsc_scan.cpp src/seek_logic.cpp src/settings.cpp)
target_include_directories(pvseek_core PUBLIC src)

# 由 locales/*.toml 生成文本 ID 和内嵌语言数据；键或占位符不一致时构建失败（管线复用自 DivaInGameSearch）。
add_executable(I18nGen tools/i18n_gen.cpp)
target_include_directories(I18nGen PRIVATE third_party/vendor/toml)
file(GLOB I18N_LOCALES CONFIGURE_DEPENDS locales/*.toml)
set(I18N_OUT ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_custom_command(OUTPUT ${I18N_OUT}/i18n_keys.h ${I18N_OUT}/i18n_data.inc
  COMMAND I18nGen ${CMAKE_CURRENT_SOURCE_DIR}/locales ${I18N_OUT}
  DEPENDS I18nGen ${I18N_LOCALES})
add_custom_target(i18n_generated DEPENDS ${I18N_OUT}/i18n_keys.h ${I18N_OUT}/i18n_data.inc)

# 悬浮层：Dear ImGui 1.88 + 共享主题 / HDR 色彩输出 / 多语言（与 DivaDSCTimeline、DivaInGameSearch 同源）。
set(IMGUI_DIR third_party/vendor/imgui)
add_library(pvseek_ui STATIC src/overlay.cpp src/ui/i18n.cpp src/ui/ui_theme.cpp src/ui/ui_color_output.cpp src/ui/ui_color_profile.cpp
  ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp ${IMGUI_DIR}/imgui_widgets.cpp
  ${IMGUI_DIR}/backends/imgui_impl_win32.cpp ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp)
add_dependencies(pvseek_ui i18n_generated)
target_include_directories(pvseek_ui PUBLIC src src/ui ${I18N_OUT} ${IMGUI_DIR} ${IMGUI_DIR}/backends PRIVATE third_party/vendor/toml)
target_link_libraries(pvseek_ui PUBLIC pvseek_core d3d11 dxgi d3dcompiler dwmapi imm32)

add_library(DivaPVSeek SHARED src/mod.cpp)
target_link_libraries(DivaPVSeek PRIVATE pvseek_core pvseek_ui detours)

# 悬浮层离线预览（WARP 离屏截图，只检查布局与文案）。
add_executable(OverlayPreview tools/overlay_preview.cpp)
target_link_libraries(OverlayPreview PRIVATE pvseek_ui windowscodecs ole32)

enable_testing()
add_executable(PvSeekTests tests/scan_tests.cpp)
target_link_libraries(PvSeekTests PRIVATE pvseek_core)
add_test(NAME 核心逻辑与真实DSC扫描 COMMAND PvSeekTests "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/opcode_table.txt"
  "F:/DivaKaraOkeLyrics/main-extract/rom/script" "F:/DivaKaraOkeLyrics/main-extract/rom_ps4/rom/script"
  "F:/DivaKaraOkeLyrics/dlc00-extract/rom_steam_dlc/rom/script")

add_executable(DllCheck tests/dll_check.cpp)
add_test(NAME 非游戏宿主加载检查 COMMAND DllCheck "$<TARGET_FILE:DivaPVSeek>")
