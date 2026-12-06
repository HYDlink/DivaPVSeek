// DivaPVSeek 非游戏宿主加载检查：在普通进程中加载 DLL，确认导出存在，
// 且因构建身份不符而停用（不安装 Hook、不读写原生地址），不崩溃。
// 用法：DllCheck <DivaPVSeek.dll 路径>
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "../src/seek_api.h"

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::printf("用法：DllCheck <DivaPVSeek.dll>\n");
        return 2;
    }
    std::wstring dll = argv[1];
    std::wstring dir = dll.substr(0, dll.find_last_of(L"\\/"));
    std::wstring log = dir + L"\\DivaPVSeek.log";
    DeleteFileW(log.c_str());
    HMODULE m = LoadLibraryW(dll.c_str());
    if (!m) {
        std::printf("加载失败，错误码 %lu\n", GetLastError());
        return 1;
    }
    auto init = reinterpret_cast<void (*)()>(GetProcAddress(m, "Init"));
    auto post = reinterpret_cast<void (*)()>(GetProcAddress(m, "PostInit"));
    if (!init || !post) {
        std::printf("缺少导出 Init/PostInit\n");
        return 1;
    }
    init();
    post();
    // 悬浮层与对外接口导出：非游戏宿主中应全部可调用且报告“不可用”。
    const bool renderExports = GetProcAddress(m, "D3DInit") && GetProcAddress(m, "OnFrame") && GetProcAddress(m, "OnResize");
    auto ver = reinterpret_cast<PvSeek_GetApiVersion_t>(GetProcAddress(m, "PvSeek_GetApiVersion"));
    auto st = reinterpret_cast<PvSeek_GetState_t>(GetProcAddress(m, "PvSeek_GetState"));
    auto an = reinterpret_cast<PvSeek_GetAnchors_t>(GetProcAddress(m, "PvSeek_GetAnchors"));
    auto rq = reinterpret_cast<PvSeek_RequestSeek_t>(GetProcAddress(m, "PvSeek_RequestSeek"));
    auto sp = reinterpret_cast<PvSeek_SetOverlaySuppressed_t>(GetProcAddress(m, "PvSeek_SetOverlaySuppressed"));
    bool apiOk = renderExports && ver && st && an && rq && sp;
    if (apiOk) {
        PvSeekState state{};
        state.size = sizeof(state);
        PvSeekState bad{};
        bad.size = 4;
        int64_t times[4] = {};
        apiOk = ver() == PVSEEK_API_VERSION && st(&state) == 1 && state.available == 0 && st(&bad) == 0 &&
                an(times, nullptr, 4) == 0 && rq(1'000'000'000, PVSEEK_REQUEST_SNAP) == PVSEEK_ERR_UNAVAILABLE &&
                rq(-1, PVSEEK_REQUEST_SNAP) == PVSEEK_ERR_BAD_ARG;
        sp(1);
        sp(0);
    }
    std::printf("渲染导出=%d；对外接口=%d\n", renderExports, apiOk);
    std::ifstream f(log, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string text = ss.str();
    const bool refused = text.find("不匹配，插件停用") != std::string::npos;
    const bool hooked = text.find("安装 pv_game::ctrl Hook") != std::string::npos;
    std::printf("日志 %zu 字节；构建不符已停用=%d；尝试安装 Hook=%d\n", text.size(), refused, hooked);
    return (refused && !hooked && apiOk) ? 0 : 1;
}
