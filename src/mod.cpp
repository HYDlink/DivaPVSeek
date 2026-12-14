// DivaPVSeek：DivaModLoader 插件入口。
// 复用 PC 1.03 原版练习模式的“restart + 挂起跳转请求 + 原生快进”链路，实现 PV 章节跳转与回到开头。
// 开发者诊断日志保持中文，写入 Mod 目录 DivaPVSeek.log。
#include <windows.h>
#include <share.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

#include <detours.h>

#include <filesystem>

#include "dsc_scan.h"
#include "i18n.h"
#include "native_layout.h"
#include "overlay.h"
#include "seek_api.h"
#include "seek_logic.h"
#include "settings.h"

namespace {

using namespace pvseek;
namespace nl = pvseek::native;

using PvGameCtrlFn = int(__fastcall*)(uint8_t* pvGame, float delta, int64_t currTimeNs);
using PvGameRestartFn = void(__fastcall*)(uint8_t* pvGame, int64_t arg);
using AetManagerAddArgsFn = uint32_t(__fastcall*)(const uint8_t* aetArgs, uint32_t unk);
using GetInputStateFn = void*(__fastcall*)(int player);
using RobCharaReplaceMotionFn = uint8_t(__fastcall*)(void* robChara, uint32_t motionId, float frame, float blendDuration,
                                                     uint8_t blend, uint8_t unk, int32_t blendType);
using RobCharaGetFrameFn = float(__fastcall*)(void* robChara);
using RobCharaMotionSyncFn = void(__fastcall*)(void* robChara, const uint32_t* motionId, const float* dscFrame);
using RobCharaSetStepFn = void(__fastcall*)(void* robChara, float step);
using PvExpressionSetMotionFn = uint8_t(__fastcall*)(int64_t robId, uint32_t motionId);
using PvGameSetDataCamPvFn = void(__fastcall*)(uint8_t* pvGame, int32_t id, int32_t index, float frame);
using CameraSetDiscontinuityFn = void(__fastcall*)();
using PvGameGetDataItmpvTimeFn = int64_t(__fastcall*)(uint8_t* pvGame, int32_t robId, int32_t index);
using PvGameSetDataItmpvReqFrameFn = void(__fastcall*)(uint8_t* pvGame, int32_t robId, int32_t index, float frame);
using RenderGetFn = void*(__fastcall*)();
using RenderResetLockFn = void(__fastcall*)(void* rend);
using RenderSetSaturateDefaultFn = void(__fastcall*)(void* rend, int32_t index, uint8_t lock);
using RenderSetIndexDefaultFn = void(__fastcall*)(void* rend, int32_t index);
using RenderEnableDofFn = void(__fastcall*)(void* rend, uint8_t enable);

// ---------------- 全局状态（仅游戏主线程在 Hook 中访问，Init/PostInit 例外） ----------------
uintptr_t g_base = 0;
bool g_buildOk = false;
bool g_hooked = false;
bool g_aetHooked = false;
bool g_inputHooked = false;
Settings g_settings;
std::wstring g_modDir;
PvGameCtrlFn g_origCtrl = nullptr;
AetManagerAddArgsFn g_origAddAetArgs = nullptr;
GetInputStateFn g_origGetInputState = nullptr;
std::atomic<bool> g_blockGameInput{false};  // 由 HookPvGameCtrl / OnFrame 更新；HookGetInputState 只读此原子标志并尾调用，绝不触碰 R10 等易失寄存器
int g_suppressTitleAetFrames = 0;  // 非零跳转后若干帧内拦截快进补播的标题图层（如 X 曲包 tit_01 / aet_front title）
OpcodeTable g_opcodes;
bool g_opcodesOk = false;
bool g_overlayReady = false;

std::mutex g_logMutex;
FILE* g_log = nullptr;

// ---------------- 日志 ----------------
// 以 UTF-8 追加一行带时间戳的诊断日志。
void Log(const char* fmt, ...) {
    char msg[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (!g_log) return;
    std::fprintf(g_log, "%04d-%02d-%02d %02d:%02d:%02d.%03d %s\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                 st.wSecond, st.wMilliseconds, msg);
    std::fflush(g_log);
}

// 打开日志文件；超过 2 MiB 时先截断，避免无限增长。
void OpenLog() {
    const std::wstring path = g_modDir + L"\\DivaPVSeek.log";
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    const bool big = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attr) &&
                     (attr.nFileSizeHigh > 0 || attr.nFileSizeLow > 2u * 1024 * 1024);
    g_log = _wfsopen(path.c_str(), big ? L"wb" : L"ab", _SH_DENYWR);
}

// ---------------- 工具 ----------------
// 取本 DLL 所在目录。
std::wstring ModuleDirectory() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&ModuleDirectory), &self);
    wchar_t buf[MAX_PATH * 2] = {};
    GetModuleFileNameW(self, buf, static_cast<DWORD>(std::size(buf)));
    std::wstring p(buf);
    const size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}

// 受保护的内存复制：读取失败返回 false（不抛出、不崩溃）。
bool SafeCopy(void* dst, const void* src, size_t n) {
    __try {
        std::memcpy(dst, src, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// 受保护地读取 C 字符串（用于拦截跳转期间的标题 AET 图层名）。
bool SafeReadCString(const char* src, char* dst, size_t cap) {
    if (!src || cap == 0) return false;
    __try {
        for (size_t i = 0; i + 1 < cap; ++i) {
            dst[i] = src[i];
            if (!src[i]) return true;
        }
        dst[cap - 1] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// 判断 AET 图层名是否为片头标题/曲名牌（如 X 曲包的 tit_01 与文字布局 txt01~txt04，或各 PV 的 title / title_*）。
bool IsTitleAetLayer(const char* name) {
    if (!name || !*name) return false;
    auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; };
    auto startsWithCI = [&](const char* s, const char* prefix) {
        for (; *prefix; ++s, ++prefix) {
            if (!*s || lower(*s) != *prefix) return false;
        }
        return true;
    };
    auto equalsCI = [&](const char* s, const char* target) {
        for (; *target; ++s, ++target) {
            if (!*s || lower(*s) != *target) return false;
        }
        return *s == '\0';
    };
    return startsWithCI(name, "tit_") || startsWithCI(name, "title") ||
           equalsCI(name, "txt01") || equalsCI(name, "txt02") || equalsCI(name, "txt03") || equalsCI(name, "txt04");
}

// aet_manager_add_aet_args 替身：仅在非零跳转后的极短窗口内拦截快进补播的标题图层，平时直接透传。
uint32_t __fastcall HookAddAetArgs(const uint8_t* aetArgs, uint32_t unk) {
    if (g_suppressTitleAetFrames > 0 && aetArgs) {
        uint32_t aetId = 0;
        const char* layerPtr = nullptr;
        if (SafeCopy(&aetId, aetArgs + 0x00, sizeof(aetId)) && SafeCopy(&layerPtr, aetArgs + 0x08, sizeof(layerPtr))) {
            char layer[64] = {};
            if (SafeReadCString(layerPtr, layer, sizeof(layer)) && IsTitleAetLayer(layer)) {
                Log("  跳转中拦截标题图层 AET：%s（id=%u，剩余 %d 帧）", layer, aetId, g_suppressTitleAetFrames);
                return 0;
            }
        }
    }
    return g_origAddAetArgs(aetArgs, unk);
}

// 读取 UTF-8 文件全文。
bool ReadTextFile(const std::wstring& path, std::string& out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0) f = nullptr;
    if (!f) return false;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    std::fclose(f);
    return true;
}

// 核对 DivaMegaMix.exe 构建身份（TimeDateStamp 与 SizeOfImage）。
bool CheckBuildIdentity(uintptr_t base, uint32_t& stamp, uint32_t& size) {
    IMAGE_DOS_HEADER dos{};
    if (!SafeCopy(&dos, reinterpret_cast<void*>(base), sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    IMAGE_NT_HEADERS64 nt{};
    if (!SafeCopy(&nt, reinterpret_cast<void*>(base + dos.e_lfanew), sizeof(nt)) || nt.Signature != IMAGE_NT_SIGNATURE) return false;
    stamp = nt.FileHeader.TimeDateStamp;
    size = nt.OptionalHeader.SizeOfImage;
    return stamp == nl::kExpectedTimeDateStamp && size == nl::kExpectedSizeOfImage;
}

// 从游戏内存读取原生 DSC 定义表，按名称解析关键 opcode。
bool LoadOpcodeTable(OpcodeTable& table) {
    for (size_t i = 0; i < nl::kDscOpcodeCount; ++i) {
        struct Rec { int32_t id, oldCount, ftCount, unk; uint64_t name; } rec{};
        if (!SafeCopy(&rec, reinterpret_cast<void*>(g_base + nl::kDscOpcodeTable + i * nl::kDscOpcodeRecordSize), sizeof(rec))) return false;
        if (rec.id != static_cast<int32_t>(i)) {
            Log("原生 opcode 表第 %zu 项编号为 %d，与下标不符，章节功能停用", i, rec.id);
            return false;
        }
        char name[48] = {};
        if (rec.name < g_base || rec.name >= g_base + nl::kExpectedSizeOfImage || !SafeCopy(name, reinterpret_cast<void*>(rec.name), sizeof(name) - 1)) {
            Log("原生 opcode 表第 %zu 项名称指针异常", i);
            return false;
        }
        name[sizeof(name) - 1] = 0;
        if (!table.Set(rec.id, rec.oldCount, rec.ftCount, name)) return false;
    }
    return table.Complete();
}

// 当前游戏类型。
int ReadGameType() {
    int32_t t = -1;
    SafeCopy(&t, reinterpret_cast<void*>(g_base + nl::kGameType), sizeof(t));
    return t;
}

// 练习上下文是否存在（仅日志）。
bool PracticeHolderPresent() {
    uint64_t p = 0;
    SafeCopy(&p, reinterpret_cast<void*>(g_base + nl::kPracticeHolder), sizeof(p));
    return p != 0;
}

// 当前是否处于 PV 播放列表模式（与游戏原生 0x1F1990 / 0x24B142 切歌判定一致）。
bool IsPlaylistMode() {
    uint8_t flag = 0;
    return SafeCopy(&flag, reinterpret_cast<void*>(g_base + nl::kPlaylistModeFlag), sizeof(flag)) && flag != 0;
}

template <typename T>
T Field(const uint8_t* base, size_t off) {
    T v{};
    std::memcpy(&v, base + off, sizeof(T));
    return v;
}

template <typename T>
void SetField(uint8_t* base, size_t off, T v) {
    std::memcpy(base + off, &v, sizeof(T));
}

uint8_t* PvData(uint8_t* g) { return g + nl::kPvGamePvData; }
int64_t PvCurrTimeNs(uint8_t* g) { return Field<int64_t>(PvData(g), nl::kPvDataCurrTime); }

// ---------------- 章节缓存 ----------------
struct ChapterCache {
    uint64_t hash = 0;
    uint64_t fullHash = 0;  // 整个缓冲的哈希：未变化时跳过重新扫描
    bool valid = false;
    std::vector<Anchor> anchors;
    std::vector<ItemAnimKey> itemAnimKeys;
    int64_t endNs = 0;
    std::string error;
};
ChapterCache g_chapters;
std::vector<int32_t> g_dscCopy;

// FNV-1a 哈希（用于判断 DSC 是否换曲）。
uint64_t HashWords(const int32_t* w, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= static_cast<uint32_t>(w[i]);
        h *= 1099511628211ull;
    }
    return h;
}

// 复制当前 DSC 缓冲并扫描章节；结果按哈希缓存。返回是否可用。
bool RefreshChapters(uint8_t* g, bool logDetail) {
    if (!g_opcodesOk) {
        g_chapters.valid = false;
        g_chapters.error = "原生 opcode 表不可用";
        return false;
    }
    g_dscCopy.resize(nl::kPvDataDscCapacity);
    if (!SafeCopy(g_dscCopy.data(), PvData(g) + nl::kPvDataDscBuffer, nl::kPvDataDscCapacity * sizeof(int32_t))) {
        g_chapters.valid = false;
        g_chapters.error = "读取 DSC 缓冲失败";
        return false;
    }
    const uint64_t fullHash = HashWords(g_dscCopy.data(), g_dscCopy.size());
    if (g_chapters.fullHash == fullHash && g_chapters.fullHash != 0) return g_chapters.valid;
    ScanOptions opt;
    opt.ftFormat = Field<uint8_t>(PvData(g), nl::kPvDataFormatFlag) != 0;
    opt.modeSelectShort = ReadGameType() >= nl::kModeSelectShortTypeMin;
    opt.requireCameraSync = false;  // 方案 2 由 SyncCameraAfterSeek 主动同步长镜头，无需因长镜头过滤安全点
    const ScanResult r = ScanDsc(g_dscCopy.data(), g_dscCopy.size(), g_opcodes, opt);
    const uint64_t h = HashWords(g_dscCopy.data(), std::min(r.endWord + 1, g_dscCopy.size()));
    if (g_chapters.hash == h && (g_chapters.valid || !r.ok)) {
        g_chapters.fullHash = fullHash;
        return g_chapters.valid;
    }
    g_chapters = ChapterCache{};
    g_chapters.hash = h;
    g_chapters.fullHash = fullHash;
    if (!r.ok) {
        g_chapters.error = r.error;
        Log("DSC 扫描失败：%s（FT=%d，MODE_SELECT 短=%d，已解析 %zu 条）", r.error.c_str(), opt.ftFormat, opt.modeSelectShort, r.commands);
        return false;
    }
    g_chapters.endNs = r.pvEndTimeNs > 0 ? r.pvEndTimeNs : r.lastTimeNs;
    // 方案 2 策略：3D PV（含 SET_MOTION，或不含 MOVIE_PLAY 且含 EDIT_MOTION 的 Edit 风格 3D PV 如 PV424）
    // 合并动作点与切场点，配合动作+镜头原生帧同步；
    // 纯 2D 视频 PV（如 PV265，或含 MOVIE_PLAY 与占位 EDIT_MOTION 的 PV215/PV428-431）继续保护不强切（仅保留 0:00.0），避免视频重载崩坏。
    const bool has3dMotion = r.setMotions > 0 || (r.editMotions > 0 && r.moviePlays == 0);
    const bool allowChangeFields = has3dMotion || g_settings.freeSeek;
    const std::vector<Anchor> emptyPoints;
    const std::vector<Anchor> sources =
        allowChangeFields ? MergeSources(r.motionPoints, r.changeFields) : (has3dMotion ? r.motionPoints : emptyPoints);
    g_chapters.anchors = BuildAnchors(sources, g_chapters.endNs, static_cast<int64_t>(g_settings.mergeSeconds * 1e9));
    g_chapters.itemAnimKeys = r.itemAnimKeys;
    g_chapters.valid = true;
    Log("DSC 扫描完成：%zu 条指令，CHANGE_FIELD %zu 个，SET_MOTION %zu 条，EDIT_MOTION %zu 条，MOVIE_PLAY %zu 条，角色 %d 个，安全点 %zu 个，PV 结束 %.2f s，章节锚点 %zu 个（FT=%d，MODE_SELECT 短=%d）",
        r.commands, r.changeFields.size(), r.setMotions, r.editMotions, r.moviePlays, r.performers, r.motionPoints.size(),
        g_chapters.endNs / 1e9, g_chapters.anchors.size(), opt.ftFormat, opt.modeSelectShort);
    if (g_chapters.anchors.size() <= 1) {
        Log("  %s", !has3dMotion ? "该 PV 无 3D 动作（2D 视频/纯背景），暂保护仅保留回到开头"
                                 : "该 PV 没有可用切场或安全点，只能回到开头");
    }
    if (logDetail) {
        std::string line;
        for (size_t i = 0; i < g_chapters.anchors.size(); ++i) {
            const Anchor& a = g_chapters.anchors[i];
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%s%.2f%s", i ? " " : "", a.timeNs / 1e9,
                          a.kind == AnchorKind::Start ? "^" : (a.field ? "#" : ""));
            line += buf;
            if (line.size() > 900) {
                Log("  锚点：%s", line.c_str());
                line.clear();
            }
        }
        if (!line.empty()) Log("  锚点（^ 为开头，# 为同时切场）：%s", line.c_str());
    }
    return true;
}

// ---------------- 输入 ----------------
struct KeyEdge {
    const Hotkey* key;
    SeekCommand command;
    bool down = false;
};
KeyEdge g_keys[] = {
    {&g_settings.prevChapter, SeekCommand::PrevChapter},
    {&g_settings.nextChapter, SeekCommand::NextChapter},
    {&g_settings.restart, SeekCommand::Restart},
    {&g_settings.back, SeekCommand::Back},
    {&g_settings.forward, SeekCommand::Forward},
    {&g_settings.showTimeline, SeekCommand::ShowTimeline},
    {&g_settings.hideTimeline, SeekCommand::HideTimeline},
    {&g_settings.toggleTimeline, SeekCommand::ToggleTimeline},
};

// 游戏窗口是否在前台（只在前台响应热键）。
bool GameIsForeground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

// 判断当前是否应屏蔽游戏原生按键输入（防止 Ctrl+Left/Right 等热键穿透到 PV 播放列表切歌）。
// 仅在 HookPvGameCtrl（游戏主线程）中调用并写入 g_blockGameInput，绝不在 GetInputState Hook 内调用 Win32 API（以免破坏 MSVC LTCG 跨调用保留的 R10）。
bool ComputeBlockGameInput(bool active) {
    static bool s_latched[std::size(g_keys)] = {};
    static uint64_t s_releaseUntil = 0;
    if (!active || !GameIsForeground()) {
        for (bool& b : s_latched) b = false;
        s_releaseUntil = 0;
        return false;
    }

    const uint64_t now = GetTickCount64();
    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;

    bool modMatch = false;
    bool keyBlocked = false;
    for (size_t i = 0; i < std::size(g_keys); ++i) {
        const Hotkey* k = g_keys[i].key;
        if (!k || k->vk == 0) {
            s_latched[i] = false;
            continue;
        }
        const bool vkDown = (GetAsyncKeyState(k->vk) & 0x8000) != 0;
        const bool hasMod = k->ctrl || k->shift || k->alt;
        const bool modsHeld = (!k->ctrl || ctrl) && (!k->shift || shift) && (!k->alt || alt);
        if (hasMod && modsHeld) {
            modMatch = true;
            if (vkDown) s_latched[i] = true;
        } else if (!hasMod && vkDown) {
            s_latched[i] = true;
        }
        if (s_latched[i]) {
            if (vkDown) {
                keyBlocked = true;
            } else {
                s_latched[i] = false;
                s_releaseUntil = now + 50;
            }
        }
    }
    return modMatch || keyBlocked || now < s_releaseUntil;
}

// GetInputState 替身：严格保持叶子尾调用（只读 g_blockGameInput 并 jmp 原函数），不触碰 R10/R11/R8/R9/RDX/XMM*，
// 兼容 PC 1.03 DivaMegaMix.exe+0x5A3D31 等 LTCG 跨调用保留 R10 的调用点。
void* __fastcall HookGetInputState(int player) {
    if (player == 0 && g_blockGameInput.load(std::memory_order_relaxed)) return g_origGetInputState(1);
    return g_origGetInputState(player);
}

// 轮询热键，返回本帧新按下的命令（修饰键必须精确匹配）。
SeekCommand PollKeys() {
    const bool fg = GameIsForeground();
    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    SeekCommand result = SeekCommand::None;
    for (KeyEdge& k : g_keys) {
        bool now = false;
        if (fg && k.key->vk != 0) {
            now = (GetAsyncKeyState(k.key->vk) & 0x8000) != 0 && ctrl == k.key->ctrl && shift == k.key->shift && alt == k.key->alt;
        }
        if (now && !k.down && result == SeekCommand::None) result = k.command;
        k.down = now;
    }
    return result;
}

// ---------------- 场景判定 ----------------
bool GameTypeAllowed(int type) {
    for (int t : g_settings.allowedGameTypes)
        if (t == type) return true;
    return false;
}

// PV 是否处于原生暂停（菜单打开）或“继续”后的恢复倒计时中：此时热键只做暂停选点。
bool IsPausedOrResuming(const uint8_t* g) {
    return Field<uint8_t>(g, nl::kPvGamePauseRequest) != 0 || Field<uint8_t>(g, nl::kPvGamePaused) != 0 ||
           Field<uint8_t>(g, nl::kPvGameResuming) != 0;
}

// 判断当前 PV 是否允许跳转（不含暂停判断）；不能时返回原因。
bool CanSeek(uint8_t* g, std::string& reason) {
    if (!g_settings.enabled) { reason = "设置中已停用"; return false; }
    if (reinterpret_cast<uintptr_t>(g) != g_base + nl::kPvGameInstance) { reason = "pv_game 实例地址不符"; return false; }
    if (Field<uint8_t>(g, nl::kPvGameLoaded) == 0) { reason = "PV 未加载"; return false; }
    if (Field<uint8_t>(PvData(g), nl::kPvDataInitialized) == 0) { reason = "DSC 执行器未初始化"; return false; }
    const int type = ReadGameType();
    if (!GameTypeAllowed(type)) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "游戏类型 %d 不在白名单（allowed_game_types）", type);
        reason = buf;
        return false;
    }
    return true;
}

// ---------------- 跳转后读回核对 ----------------
struct Verify {
    bool active = false;
    bool postSyncPending = false;  // 缓冲帧结束（PV 时间首次 > 0）时二次校验动作/镜头是否被冲回第 0 帧
    int64_t targetNs = 0;
    LARGE_INTEGER start{};
    int frames = 0;
    int nextLogFrame = 0;
    bool logged1s = false;
    bool logged3s = false;
};
Verify g_verify;
LARGE_INTEGER g_qpf{};

// 缓冲期间只提交道具帧请求，不重复替换角色动作和镜头。
void SyncItemsAfterSeek(uint8_t* g, int64_t targetNs, const char* stage);
void SyncSceneAfterSeek(uint8_t* g, int64_t targetNs, const char* stage, bool forceCamera);

float ReadRob0FrameRaw(uint8_t* g) {
    __try {
        uint8_t* pd = PvData(g);
        void* robChara = nullptr;
        std::memcpy(&robChara, pd + nl::kPvDataPlayData + nl::kPvPlayDataRobChara, sizeof(robChara));
        if (!robChara) return -1.0f;
        return reinterpret_cast<RobCharaGetFrameFn>(g_base + nl::kRobCharaGetFrame)(robChara);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1.0f;
    }
}

double SecondsSince(const LARGE_INTEGER& t0) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart - t0.QuadPart) / static_cast<double>(g_qpf.QuadPart);
}

// 只读抽样首个层级对象的前 32 个节点，区分场景时钟在走与骨骼实际在动。
uint64_t ItemPoseHash(const uint8_t* scene, float& nodeFrame) {
    __try {
        const auto hrc = Field<const uint8_t*>(scene, nl::kSceneHrcBegin);
        if (!hrc || hrc == Field<const uint8_t*>(scene, nl::kSceneHrcEnd)) return 0;
        const auto first = Field<uintptr_t>(hrc, nl::kHrcNodesBegin);
        const auto end = Field<uintptr_t>(hrc, nl::kHrcNodesEnd);
        if (!first || end <= first || (end - first) % nl::kNodeStride) return 0;
        const size_t count = std::min<size_t>(32, (end - first) / nl::kNodeStride);
        int32_t matrices[32 * 16];
        const auto nodes = reinterpret_cast<const uint8_t*>(first);
        nodeFrame = Field<float>(nodes, nl::kNodeFrame);
        for (size_t i = 0; i < count; ++i)
            std::memcpy(matrices + i * 16, nodes + i * nl::kNodeStride + nl::kNodeMatrix, 16 * sizeof(int32_t));
        return HashWords(matrices, count * 16);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// 每次从原生红黑树重新定位道具并核对完整句柄，避免跨重试持有失效节点。
void LogItemStateRaw(const uint8_t* g, const ItemAnimKey& key, const char* stage, int frame) {
    __try {
        if (key.rob < 0 || key.rob >= 6) return;
        const auto head = Field<const uint8_t*>(g, nl::kItemMaps + key.rob * nl::kItemMapStride);
        if (!head) return;
        auto node = Field<const uint8_t*>(head, nl::kTreeRoot);
        for (int depth = 0; node && depth < 64 && !Field<uint8_t>(node, nl::kTreeNil); ++depth) {
            const int index = Field<int32_t>(node, nl::kItemKey);
            if (key.index != index) {
                node = Field<const uint8_t*>(node, key.index < index ? nl::kTreeLeft : nl::kTreeRight);
                continue;
            }
            const int32_t id = Field<int32_t>(node, nl::kItemHandle);
            const size_t slot = id & nl::kSceneMask;
            const auto scene = reinterpret_cast<const uint8_t*>(g_base + nl::kScenePool + slot * nl::kSceneStride);
            if (id < 0 || slot >= nl::kSceneCount || Field<int32_t>(scene, nl::kSceneId) != id) {
                Log("  道具读回：角色 %d 索引 %d 句柄 %d 已失效", key.rob, index, id);
                return;
            }
            using GetFrame = float(__fastcall*)(const uint8_t*);
            const float actual = reinterpret_cast<GetFrame>(g_base + nl::kAuthGetFrame)(node + nl::kItemHandle);
            float nodeFrame = -1.0f;
            const auto pose = ItemPoseHash(scene, nodeFrame);
            const int64_t start = Field<int64_t>(node, nl::kItemStart);
            Log("  道具读回[%s+%d] 角色 %d 索引 %d 句柄 %d 起点 %.3f 实际 %.2f 请求 %.2f 待处理 %d "
                "上限 %.2f 长度 %.2f 暂停 %d 启用 %d 结束 %d 加载 %d 父场景 %d 帧控 %p 节点帧 %.2f 矩阵 %016llX 全局暂停 %d",
                stage, frame, key.rob, index, id, start < 0 ? -1.0 : start / 1e9, actual,
                Field<float>(scene, nl::kSceneRequest), Field<uint8_t>(scene, nl::kScenePending),
                Field<float>(scene, nl::kSceneMax), Field<float>(scene, nl::kSceneSize), Field<uint8_t>(scene, nl::kScenePaused),
                Field<uint8_t>(scene, nl::kSceneEnabled), Field<uint8_t>(scene, nl::kSceneFinished),
                Field<int32_t>(scene, nl::kSceneLoad), Field<uintptr_t>(scene, nl::kSceneParent) != 0,
                Field<void*>(scene, nl::kSceneFrc), nodeFrame, pose, IsPausedOrResuming(g));
            return;
        }
        Log("  道具读回：未找到角色 %d 索引 %d", key.rob, key.index);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("  道具读回异常：角色 %d 索引 %d", key.rob, key.index);
    }
}

// 仅在跳转的关键阶段采样，限制多道具曲目的日志开销。
void LogItemStates(const uint8_t* g, const char* stage, int frame = 0) {
    if (!g_chapters.valid) return;
    for (size_t i = 0; i < std::min<size_t>(g_chapters.itemAnimKeys.size(), 6); ++i)
        LogItemStateRaw(g, g_chapters.itemAnimKeys[i], stage, frame);
}

// 第 1、2、3、10、60 帧与约 1 秒、3 秒处读回；在二次同步之前保留第一次请求的消费结果。
void TickVerify(uint8_t* g) {
    if (!g_verify.active) return;
    ++g_verify.frames;
    const double el = SecondsSince(g_verify.start);
    const int64_t curNs = PvCurrTimeNs(g);
    const int frame = g_verify.frames;
    bool log = frame <= 3 || frame == 10 || frame == 60;
    if (!g_verify.logged1s && el >= 1.0) { log = true; g_verify.logged1s = true; }
    if (!g_verify.logged3s && el >= 3.0) { log = true; g_verify.logged3s = true; g_verify.active = false; }
    const auto sync = NextSeekSync(g_verify.postSyncPending, g_verify.targetNs, curNs);
    if (log || sync == SeekSync::AlignScene) LogItemStates(g, "校验", frame);
    if (sync == SeekSync::HoldItems) {
        // 此时 PV 时钟仍为 0，下一次 Scene::ctrl 会收到整段快进增量。
        // 让它消费绝对帧请求，跳过增量分支，避免提前触发片尾自动暂停（PV045）。
        SyncItemsAfterSeek(g, g_verify.targetNs, nullptr);
    } else if (sync == SeekSync::AlignScene) {
        g_verify.postSyncPending = false;
        SyncSceneAfterSeek(g, curNs, "缓冲帧后校验", true);
    }
    const double cur = curNs / 1e9;
    const double expect = g_verify.targetNs / 1e9 + el;
    if (log) {
        Log("  读回 帧+%d 实耗 %.3f s：PV 时间 %.3f s，期望约 %.3f s，偏差 %+.3f s，游标 %d，静音淡入 %d/%d，角色0帧 %.1f",
            g_verify.frames, el, cur, expect, cur - expect, Field<int32_t>(PvData(g), nl::kPvDataCursor),
            Field<uint8_t>(g, nl::kSeekMuteFade), Field<int32_t>(g, nl::kSeekFrameCounter), ReadRob0FrameRaw(g));
    }
}

// ---------------- 与悬浮层/对外接口共享的状态 ----------------
// pv_game::ctrl 每帧发布；OnFrame 与对外接口只读快照或排队请求。锁内只做拷贝。
struct Shared {
    std::mutex m;
    bool active = false;
    bool paused = false;
    bool busy = false;
    int64_t nowNs = 0;
    int64_t endNs = 0;
    uint64_t hash = 0;
    std::vector<Anchor> anchors;
    bool selecting = false;
    int64_t selectedNs = -1;
    SeekCommand selectCommand = SeekCommand::None;
    uint64_t toastSerial = 0;
    ToastKind toastKind = ToastKind::None;
    SeekCommand toastCommand = SeekCommand::None;
    int64_t toastFromNs = 0;
    int64_t toastToNs = 0;
    bool requestPending = false;
    int64_t requestNs = 0;
    bool suppressed = false;
    bool pinned = false;  // 时间轴固定显示（暂停固定或手动显示，可鼠标点选）
    bool hiddenByUser = false;
    uint64_t lastCtrlTick = 0;  // 最后一次 pv_game::ctrl 回调的 GetTickCount64；退出 PV 后 ctrl 停跑，用来自动隐藏
};
Shared g_shared;

constexpr uint64_t kCtrlStaleMs = 250;
bool IsCtrlFreshLocked() {
    return g_shared.lastCtrlTick != 0 && (GetTickCount64() - g_shared.lastCtrlTick) <= kCtrlStaleMs;
}

// 发布一条提示（悬浮层显示 toast_seconds 秒后收起）。
void PostToast(ToastKind kind, SeekCommand cmd, int64_t fromNs, int64_t toNs) {
    std::lock_guard<std::mutex> lock(g_shared.m);
    ++g_shared.toastSerial;
    g_shared.toastKind = kind;
    g_shared.toastCommand = cmd;
    g_shared.toastFromNs = fromNs;
    g_shared.toastToNs = toNs;
}

// 暂停选点（只在 ctrl 线程读写）。
struct Selection {
    bool active = false;
    int64_t targetNs = -1;
    SeekCommand cmd = SeekCommand::None;
    int64_t baseNs = 0;  // 选点时的 PV 时间；继续播放时若偏离过大（例如菜单里选了“重试”）则放弃
};
Selection g_sel;
bool g_viewShown = false;      // 播放中手动显示：常驻直到收起、暂停后恢复播放或退出 PV
bool g_userCollapsed = false;  // 本次暂停中被手动收起
bool g_pausePinned = false;    // 本次暂停中固定显示（按过跳转键/外部请求/暂停中手动显示），继续播放后自动收起
bool g_wasPaused = false;      // 上一帧是否处于暂停态（用于检测暂停→继续播放的边沿）
uint64_t g_lastCtrlTick = 0;   // 主线程记录的上次 ctrl 时间戳（用于检测退出 PV 后再次进入）

// ---------------- 执行跳转 ----------------
// 两段式跳转的第二阶段（实验 free_seek）：restart 后隔几帧再写挂起请求，让 restart 引发的延迟角色重置先完成。
struct Phase2 {
    bool active = false;
    int framesLeft = 0;
    SeekCommand cmd = SeekCommand::None;
    int64_t targetNs = 0;
    int32_t titleBefore = 0;
};
Phase2 g_phase2;

// SEH 保护：走引擎原生 replace_rob_motion 完整链路重设单角色动作（含 OPD、皮肤、步速、表情）。
// 返回：0 无需修改，1 已重设，-1 异常。
int ReplaceSingleRobMotionRaw(int rob, void* robChara, uint32_t motionId, float wantFrame, float frameSpeed,
                              float& outBefore, float& outAfter) {
    outBefore = 0.0f;
    outAfter = 0.0f;
    __try {
        auto getFrame = reinterpret_cast<RobCharaGetFrameFn>(g_base + nl::kRobCharaGetFrame);
        auto replaceMot = reinterpret_cast<RobCharaReplaceMotionFn>(g_base + nl::kRobCharaReplaceMotion);
        auto resetData = reinterpret_cast<RobCharaMotionSyncFn>(g_base + nl::kRobCharaSetMotionResetData);
        auto skinParam = reinterpret_cast<RobCharaMotionSyncFn>(g_base + nl::kRobCharaSetMotionSkinParam);
        auto setStep = reinterpret_cast<RobCharaSetStepFn>(g_base + nl::kRobCharaSetMotionStep);
        auto setExpr = reinterpret_cast<PvExpressionSetMotionFn>(g_base + nl::kPvExpressionSetMotion);
        outBefore = getFrame(robChara);
        if (wantFrame <= 2.0f || outBefore + 2.0f >= wantFrame) {
            outAfter = outBefore;
            return 0;
        }
        const uint8_t set = replaceMot(robChara, motionId, wantFrame, 0.0f, 1, 0, 2);
        resetData(robChara, &motionId, &wantFrame);
        skinParam(robChara, &motionId, &wantFrame);
        setStep(robChara, frameSpeed);
        if (set) setExpr(static_cast<int64_t>(rob), motionId);
        outAfter = getFrame(robChara);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// SEH 保护：调用原生 set_data_campv + set_discontinuity2 同步长镜头帧（解决 Hello, Worker 等长镜头重头播）。
bool SyncCameraRaw(uint8_t* g, int32_t id, int32_t index, float wantFrame) {
    __try {
        auto setCam = reinterpret_cast<PvGameSetDataCamPvFn>(g_base + nl::kPvGameSetDataCamPv);
        auto setDisc = reinterpret_cast<CameraSetDiscontinuityFn>(g_base + nl::kCameraSetDiscontinuity);
        setCam(g, id, index, wantFrame);
        setDisc();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// SEH 保护：查询单个 ITMPV 道具动画的启用时间并同步到目标帧（解决 PV045 Dear 吉他等道具与角色动作脱节）。
// 返回：1 已同步，0 未启用或无需同步，-1 异常。
int SyncItemAnimRaw(uint8_t* g, int32_t robId, int32_t index, int64_t targetNs, int64_t& outStartNs, float& outFrame) {
    outStartNs = -1;
    outFrame = 0.0f;
    __try {
        auto getTime = reinterpret_cast<PvGameGetDataItmpvTimeFn>(g_base + nl::kPvGameGetDataItmpvTime);
        auto setFrame = reinterpret_cast<PvGameSetDataItmpvReqFrameFn>(g_base + nl::kPvGameSetDataItmpvReqFrame);
        outStartNs = getTime(g, robId, index);
        outFrame = ItemFrameAt(targetNs, outStartNs);
        if (outFrame < 0.0f) return 0;
        setFrame(g, robId, index, outFrame);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// 方案 2 核心：原生快进（0x24F230）中 SET_MOTION 与 DATA_CAMERA 在 dsc_time == motion/cam.time 时都会把 frame 置 0。
// 此处读取它们留下的最近记录表（pv_data+0x2C560/0x2C568 与 +0x2C820..0x2C830），走原生 replace_rob_motion 与
// set_data_campv 完整链路把落后动作与长镜头精准定位到目标时间对应帧。
void SyncSceneAfterSeek(uint8_t* g, int64_t targetNs, const char* stage, bool forceCamera) {
    if (targetNs <= 0) return;
    uint8_t* pd = PvData(g);
    for (int rob = 0; rob < 6; ++rob) {
        uint8_t hasMotion = 0;
        if (!SafeCopy(&hasMotion, pd + nl::kPvDataLastMotionFlag + rob, sizeof(hasMotion)) || hasMotion == 0) continue;
        const uint8_t* play = pd + nl::kPvDataPlayData + static_cast<size_t>(rob) * nl::kPvPlayDataSize;
        void* robChara = nullptr;
        uint8_t disp = 0;
        if (!SafeCopy(&robChara, play + nl::kPvPlayDataRobChara, sizeof(robChara)) || !robChara) continue;
        if (!SafeCopy(&disp, play + nl::kPvPlayDataDisp, sizeof(disp)) || disp == 0) continue;
        uint8_t* rec = pd + nl::kPvDataLastMotionTable + static_cast<size_t>(rob) * nl::kPvLastMotionEntrySize;
        float frameSpeed = 0.0f;
        uint32_t motionId = 0;
        int64_t dscTimeNs = 0;
        if (!SafeCopy(&frameSpeed, rec + nl::kPvLastMotionFrameSpeed, sizeof(frameSpeed)) ||
            !SafeCopy(&motionId, rec + nl::kPvLastMotionId, sizeof(motionId)) ||
            !SafeCopy(&dscTimeNs, rec + nl::kPvLastMotionDscTime, sizeof(dscTimeNs))) {
            continue;
        }
        if (frameSpeed <= 0.0f || targetNs <= dscTimeNs) continue;
        const float wantFrame =
            static_cast<float>((static_cast<double>(targetNs - dscTimeNs) / 1e9) * 60.0 * static_cast<double>(frameSpeed));
        float before = 0.0f, after = 0.0f;
        const int rc = ReplaceSingleRobMotionRaw(rob, robChara, motionId, wantFrame, frameSpeed, before, after);
        if (rc == 1) {
            SetField<float>(rec, nl::kPvLastMotionFrame, after);
            Log("  [%s] 动作重设：角色 %d motion=%u dsc=%.2fs speed=%.3f 帧 %.1f → %.1f（目标 %.1f）", stage, rob, motionId,
                dscTimeNs / 1e9, frameSpeed, before, after, wantFrame);
        } else if (rc < 0) {
            Log("  [%s] 动作重设异常：角色 %d motion=%u（已安全捕获）", stage, rob, motionId);
        }
    }
    uint8_t camEnable = 0;
    int32_t camId = 0, camIndex = 0;
    float camFrame = 0.0f;
    int64_t camDscTime = 0;
    if (SafeCopy(&camEnable, pd + nl::kPvDataLastCamFlag, sizeof(camEnable)) && camEnable != 0 &&
        SafeCopy(&camId, pd + nl::kPvDataLastCamId, sizeof(camId)) &&
        SafeCopy(&camIndex, pd + nl::kPvDataLastCamIndex, sizeof(camIndex)) &&
        SafeCopy(&camFrame, pd + nl::kPvDataLastCamFrame, sizeof(camFrame)) &&
        SafeCopy(&camDscTime, pd + nl::kPvDataLastCamDscTime, sizeof(camDscTime)) &&
        targetNs > camDscTime) {
        const float wantCamFrame = static_cast<float>((static_cast<double>(targetNs - camDscTime) / 1e9) * 60.0);
        if (wantCamFrame > 2.0f && (forceCamera || camFrame + 2.0f < wantCamFrame)) {
            if (SyncCameraRaw(g, camId, camIndex, wantCamFrame)) {
                SetField<float>(pd, nl::kPvDataLastCamFrame, wantCamFrame);
                Log("  [%s] 镜头同步：id=%d index=%d dsc=%.2fs 帧 %.1f → %.1f（强制=%d）", stage, camId, camIndex,
                    camDscTime / 1e9, camFrame, wantCamFrame, forceCamera ? 1 : 0);
            } else {
                Log("  [%s] 镜头同步异常：id=%d index=%d（已安全捕获）", stage, camId, camIndex);
            }
        }
    }
    SyncItemsAfterSeek(g, targetNs, stage);
}

// 只同步当前 DSC 启用的道具。缓冲期不逐帧刷写成功日志，避免干扰游戏主线程。
void SyncItemsAfterSeek(uint8_t* g, int64_t targetNs, const char* stage) {
    if (!g_chapters.valid) return;
    for (const ItemAnimKey& item : g_chapters.itemAnimKeys) {
        int64_t startNs = -1;
        float wantItemFrame = 0.0f;
        const int rc = SyncItemAnimRaw(g, item.rob, item.index, targetNs, startNs, wantItemFrame);
        if (rc == 1 && stage) {
            Log("  [%s] 道具动画同步：角色 %d index=%d dsc=%.2fs → 帧 %.1f", stage, item.rob, item.index,
                startNs / 1e9, wantItemFrame);
        } else if (rc < 0) {
            Log("  [%s] 道具动画同步异常：角色 %d index=%d（已安全捕获）", stage ? stage : "缓冲中", item.rob, item.index);
        }
    }
    if (stage) LogItemStates(g, stage);
}

// SEH 保护：复位 rndr::Render 槽位 0 后处理（auth_3d CameraAuxiliary.saturate / PostProcess.Specular / tone_trans / DOF）。
// 复刻 0x2448D5-0x2448F1 链路，但以 lock=0 解锁，保证快进重放或目标 field 的后处理仍可正常生效。
bool ResetRenderPostProcessRaw() {
    __try {
        auto getRender = reinterpret_cast<RenderGetFn>(g_base + nl::kRenderGet);
        void* rend = getRender();
        if (!rend) return false;
        reinterpret_cast<RenderResetLockFn>(g_base + nl::kRenderResetSaturateLock)(rend);
        reinterpret_cast<RenderSetSaturateDefaultFn>(g_base + nl::kRenderSetSaturateCoefDefault)(rend, 0, 0);
        reinterpret_cast<RenderEnableDofFn>(g_base + nl::kRenderEnableDofSet)(rend, 0);
        reinterpret_cast<RenderSetIndexDefaultFn>(g_base + nl::kRenderSetFadeColorDefault)(rend, 0);
        reinterpret_cast<RenderSetIndexDefaultFn>(g_base + nl::kRenderSetToneTransDefault)(rend, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// 写入原生挂起跳转请求并调用原 ctrl，记录结果并开始读回。
int RunNativeSeek(uint8_t* g, float delta, int64_t currTimeNs, int64_t targetNs, int32_t titleBefore) {
    if (targetNs > 0 && (titleBefore == 2 || titleBefore == 3)) {
        // restart 把标题图状态清零，原 ctrl 本帧就会因“时间已过”重新显示。已显示过的保持原状态：
        // 3 = 不再显示；2 = 仍由 title_image_ctrl 在结束时间负责释放（restart 若已释放，重复释放是空操作）。
        SetField<int32_t>(g, nl::kPvGameTitleImageState, titleBefore);
    }
    if (targetNs > 0) {
        // 两段式跳转第一阶段在 0s 播放的若干帧可能再次触发片头 light auth_3d，快进前再清一次槽位 0。
        ResetRenderPostProcessRaw();
        SetField<float>(g, nl::kSeekTargetSec, static_cast<float>(targetNs / 1e9));
        SetField<int32_t>(g, nl::kSeekFrameCounter, 1);
        SetField<uint8_t>(g, nl::kSeekMuteFade, 1);
        SetField<uint8_t>(g, nl::kSeekPending, 1);
        SetField<uint8_t>(g, nl::kSeekFlag2B4, 1);
        // 非零跳转后 8 帧内拦截快进补播的标题图层（X 曲包 CREDIT_TITLE 等在 ctrl 帧补跑时生成）。
        g_suppressTitleAetFrames = 8;
    } else {
        // 回到开头：不保留可能由练习路径写入的旧请求，也不拦截片头标题。
        SetField<uint8_t>(g, nl::kSeekPending, 0);
        g_suppressTitleAetFrames = 0;
    }
    const int ret = g_origCtrl(g, delta, currTimeNs);
    const bool consumed = Field<uint8_t>(g, nl::kSeekPending) == 0;
    if (targetNs > 0 && consumed) SyncSceneAfterSeek(g, targetNs, "快进后", false);
    Log("  原生快进%s；PV 时间 %.3f s，游标 %d，时钟基准 %lld，偏移 %lld，ctrl 返回 %d，标题图状态 %d→%d",
        targetNs > 0 ? (consumed ? "已执行（挂起标志已清）" : "未执行（挂起标志仍为 1）") : "不需要",
        PvCurrTimeNs(g) / 1e9, Field<int32_t>(PvData(g), nl::kPvDataCursor),
        static_cast<long long>(Field<int64_t>(PvData(g), nl::kPvDataClockBase)),
        static_cast<long long>(Field<int64_t>(PvData(g), nl::kPvDataClockOffset)), ret, titleBefore,
        Field<int32_t>(g, nl::kPvGameTitleImageState));
    g_verify = Verify{};
    g_verify.active = true;
    g_verify.postSyncPending = targetNs > 0 && consumed;
    g_verify.targetNs = targetNs;
    QueryPerformanceCounter(&g_verify.start);
    return ret;
}

// 复刻暂停菜单“重试”：restart → 写挂起请求 → 以 curr_time=0 调原 ctrl（restart 已安排父时钟下一帧清零）。
// free_seek 时改为两段式：本帧只 restart 并按 0 秒正常播放，seek_delay_frames 帧后再快进。
int ExecuteSeek(uint8_t* g, float delta, SeekCommand cmd, int64_t nowNs, int64_t targetNs) {
    auto restart = reinterpret_cast<PvGameRestartFn>(g_base + nl::kPvGameRestart);
    const bool twoPhase = g_settings.freeSeek && targetNs > 0;
    Log("执行%s：当前 %.3f s → 目标 %.3f s（游戏类型 %d，练习上下文 %d，%s）", CommandName(cmd), nowNs / 1e9, targetNs / 1e9,
        ReadGameType(), PracticeHolderPresent(), twoPhase ? "两段式" : "单段式");
    const int32_t titleBefore = Field<int32_t>(g, nl::kPvGameTitleImageState);
    PostToast(ToastKind::Jump, cmd, nowNs, targetNs);
    LogItemStates(g, "重试前");
    restart(g, 0);
    if (!ResetRenderPostProcessRaw()) Log("  警告：复位 Render 槽位 0 后处理失败");
    if (!twoPhase) return RunNativeSeek(g, delta, 0, targetNs, titleBefore);
    SetField<uint8_t>(g, nl::kSeekPending, 0);
    // 第一阶段按 0 秒播放一帧：若标题图时间为 0，这一帧就会初始化标题图，因此同样先恢复状态。
    if (titleBefore == 2 || titleBefore == 3) SetField<int32_t>(g, nl::kPvGameTitleImageState, titleBefore);
    const int ret = g_origCtrl(g, delta, 0);
    g_phase2 = Phase2{true, g_settings.seekDelayFrames, cmd, targetNs, titleBefore};
    Log("  第一阶段完成（restart），%d 帧后快进；PV 时间 %.3f s，游标 %d", g_settings.seekDelayFrames, PvCurrTimeNs(g) / 1e9,
        Field<int32_t>(PvData(g), nl::kPvDataCursor));
    return ret;
}

// ---------------- 自动自检（默认关闭） ----------------
struct Selftest {
    int step = 0;          // 0 等待起点，1..3 各步骤等待中，4 完成
    LARGE_INTEGER t0{};
    int64_t targetNs = 0;
    int passed = 0;
    int failed = 0;
};
Selftest g_selftest;

// 按步骤发出自检命令；每步跳转后等待 3 秒，用 PV 时间读回判定。
SeekCommand SelftestNext(uint8_t* g) {
    if (!g_settings.autoSelftest || g_selftest.step >= 4) return SeekCommand::None;
    const int64_t now = PvCurrTimeNs(g);
    if (g_selftest.step == 0) {
        if (now < 45'000'000'000) return SeekCommand::None;
        Log("自检开始（auto_selftest=1）");
        return SeekCommand::Back;
    }
    const double el = SecondsSince(g_selftest.t0);
    if (el < 3.0) return SeekCommand::None;
    const double cur = now / 1e9;
    const double expect = g_selftest.targetNs / 1e9 + el;
    const bool ok = std::fabs(cur - expect) < 0.35;
    (ok ? g_selftest.passed : g_selftest.failed)++;
    Log("自检步骤 %d %s：目标 %.3f s，%.2f s 后 PV 时间 %.3f s，期望 %.3f s，偏差 %+.3f s", g_selftest.step, ok ? "通过" : "失败",
        g_selftest.targetNs / 1e9, el, cur, expect, cur - expect);
    if (g_selftest.step == 1) return SeekCommand::NextChapter;
    if (g_selftest.step == 2) return SeekCommand::Forward;
    g_selftest.step = 4;
    Log("自检结束：通过 %d，失败 %d", g_selftest.passed, g_selftest.failed);
    return SeekCommand::None;
}

// ---------------- Hook ----------------
bool g_wasLoaded = false;
bool g_languageApplied = false;
uint64_t g_frame = 0;

// 受保护地调用游戏语言目录获取器，结果写入 out（含结尾 0）；不含 C++ 对象，便于使用 SEH。
bool ReadLanguageDirectoryRaw(char* out, size_t cap) {
    __try {
        if (std::memcmp(reinterpret_cast<const void*>(g_base + nl::kGetLanguageDirectoryCall), nl::kGetLanguageDirectoryCallBytes,
                        sizeof(nl::kGetLanguageDirectoryCallBytes)) != 0)
            return false;
        const char* dir = reinterpret_cast<const char*(__fastcall*)()>(g_base + nl::kGetLanguageDirectory)();
        if (!dir) return false;
        for (size_t i = 0; i + 1 < cap; ++i) {
            out[i] = dir[i];
            if (!dir[i]) return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// 读取游戏语言代码（与 DML / DivaInGameSearch 相同入口，先核对调用点字节）；失败返回空。
std::string ReadGameLanguage() {
    char out[32] = {};
    if (!ReadLanguageDirectoryRaw(out, sizeof(out))) return {};
    const std::string path(out);
    const size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return {};
    const std::string code = path.substr(slash + 1);
    for (const char* valid : {"jp", "en", "cn", "tw", "kr", "fr", "ge", "it", "sp"})
        if (code == valid) return code;
    return {};
}

// 每帧把状态发布给悬浮层与对外接口。
void Publish(uint8_t* g, bool loaded) {
    std::string why;
    const bool active = loaded && CanSeek(g, why);
    std::lock_guard<std::mutex> lock(g_shared.m);
    g_shared.active = active;
    g_shared.paused = loaded && IsPausedOrResuming(g);
    g_shared.busy = g_phase2.active;
    g_shared.nowNs = loaded ? PvCurrTimeNs(g) : 0;
    g_shared.endNs = g_chapters.valid ? g_chapters.endNs : 0;
    const uint64_t hash = g_chapters.valid ? g_chapters.hash : 0;
    if (hash != g_shared.hash) {
        g_shared.hash = hash;
        g_shared.anchors = g_chapters.valid ? g_chapters.anchors : std::vector<Anchor>{};
    }
    g_shared.selecting = g_sel.active;
    g_shared.selectedNs = g_sel.active ? g_sel.targetNs : -1;
    g_shared.selectCommand = g_sel.cmd;
    g_shared.pinned = active && (g_viewShown || (g_shared.paused && !g_userCollapsed && (g_pausePinned || g_settings.showOnPause)));
    g_shared.hiddenByUser = g_userCollapsed;
    g_shared.lastCtrlTick = GetTickCount64();
    g_blockGameInput.store(ComputeBlockGameInput(active && IsPlaylistMode()), std::memory_order_relaxed);
    if (!active) {
        g_shared.requestPending = false;
        g_shared.toastKind = ToastKind::None;
    }
}

// 暂停中的热键：只移动目标标记，继续播放后再跳转。
void HandlePausedCommand(uint8_t* g, SeekCommand cmd) {
    const int64_t now = PvCurrTimeNs(g);
    const bool chaptersOk = RefreshChapters(g, false);
    if (!chaptersOk && cmd != SeekCommand::Restart) {
        Log("暂停选点忽略%s：章节不可用（%s）", CommandName(cmd), g_chapters.error.c_str());
        PostToast(ToastKind::NoPoints, cmd, now, now);
        return;
    }
    const int64_t endLimit = g_chapters.valid ? g_chapters.endNs - 1'000'000'000 : 0;
    const SelectionStep step = StepSelection(cmd, now, g_sel.active, g_sel.targetNs,
                                             g_chapters.valid ? g_chapters.anchors : std::vector<Anchor>{},
                                             static_cast<int64_t>(g_settings.prevGraceSeconds * 1e9),
                                             static_cast<int64_t>(g_settings.stepSeconds * 1e9), endLimit, g_settings.freeSeek);
    switch (step.kind) {
    case SelectionStep::Kind::Select:
        g_sel = Selection{true, step.targetNs, cmd, now};
        Log("暂停选点：%s，当前 %.3f s → 目标 %.3f s（继续播放后执行）", CommandName(cmd), now / 1e9, step.targetNs / 1e9);
        break;
    case SelectionStep::Kind::Cancel:
        g_sel = Selection{};
        Log("暂停选点：%s 越过当前位置，已取消", CommandName(cmd));
        PostToast(ToastKind::Cancelled, cmd, now, now);
        break;
    default:
        Log("暂停选点：%s 没有新目标（当前 %.3f s）", CommandName(cmd), now / 1e9);
        PostToast(ToastKind::NoTarget, cmd, now, now);
        break;
    }
}

// pv_game::ctrl 主体：处理热键、暂停选点、外部请求与自检命令，其余直接转发原函数。
int HookBody(uint8_t* g, float delta, int64_t currTimeNs, bool loaded) {
    if (loaded && !g_wasLoaded) {
        Log("PV 已加载：游戏类型 %d（白名单内=%d），播放列表 %d，练习上下文 %d，FT 标志 %d", ReadGameType(), GameTypeAllowed(ReadGameType()),
            IsPlaylistMode() ? 1 : 0, PracticeHolderPresent(), Field<uint8_t>(PvData(g), nl::kPvDataFormatFlag));
        RefreshChapters(g, true);
        g_selftest = Selftest{};
        g_verify = Verify{};
        g_sel = Selection{};
        g_phase2 = Phase2{};
        g_viewShown = false;
        g_pausePinned = false;
        g_userCollapsed = false;
        g_wasPaused = false;
        g_suppressTitleAetFrames = 0;
        if (!g_languageApplied) {
            g_languageApplied = true;
            const std::string lang = ReadGameLanguage();
            const bool changed = diva::ApplyGameLanguage(std::filesystem::path(g_modDir), lang);
            Log("游戏语言目录：%s；界面语言 %s%s", lang.empty() ? "（读取失败）" : lang.c_str(), diva::CurrentLocale().c_str(),
                changed ? "（已切换）" : "");
            if (changed) OverlayRequestFontRebuild();
        }
    }
    if (!loaded && g_wasLoaded) Log("PV 已卸载或未加载");
    g_wasLoaded = loaded;
    if (!loaded) {
        g_phase2 = Phase2{};
        g_sel = Selection{};
        g_viewShown = false;
        g_pausePinned = false;
        g_userCollapsed = false;
        g_wasPaused = false;
        g_suppressTitleAetFrames = 0;
        return g_origCtrl(g, delta, currTimeNs);
    }
    if (g_phase2.active) {
        if (--g_phase2.framesLeft <= 0) {
            const Phase2 p = g_phase2;
            g_phase2 = Phase2{};
            Log("  第二阶段：%s 快进到 %.3f s（传入时钟 %.3f s）", CommandName(p.cmd), p.targetNs / 1e9, currTimeNs / 1e9);
            return RunNativeSeek(g, delta, currTimeNs, p.targetNs, p.titleBefore);
        }
        PollKeys();  // 两段之间丢弃按键，保持边沿状态
        return g_origCtrl(g, delta, currTimeNs);
    }

    // 每 30 帧核对一次 DSC（整缓冲哈希，未变化时不重扫），换曲后悬浮层与对外接口能及时拿到新锚点。
    if (g_frame % 30 == 0) RefreshChapters(g, false);

    SeekCommand cmd = PollKeys();
    bool external = false;
    int64_t externalNs = 0;
    {
        std::lock_guard<std::mutex> lock(g_shared.m);
        if (g_shared.requestPending) {
            g_shared.requestPending = false;
            external = true;
            externalNs = g_shared.requestNs;
        }
    }
    std::string why;
    const bool allowed = CanSeek(g, why);
    const bool paused = IsPausedOrResuming(g);
    if (!allowed) {
        g_viewShown = false;
        g_pausePinned = false;
        g_userCollapsed = false;
        g_wasPaused = false;
    } else if (!paused) {
        // 暂停 → 继续播放：一律自动收起时间轴（包含暂停前/暂停中手动展开的状态）。
        if (g_wasPaused) g_viewShown = false;
        g_pausePinned = false;
        g_userCollapsed = false;
    }
    g_wasPaused = allowed && paused;
    if (cmd == SeekCommand::ShowTimeline || cmd == SeekCommand::HideTimeline || cmd == SeekCommand::ToggleTimeline) {
        const SeekCommand uiCmd = cmd;
        cmd = SeekCommand::None;
        if (allowed) {
            const bool visible = g_viewShown || (!g_userCollapsed && (g_sel.active || (paused && (g_pausePinned || g_settings.showOnPause))));
            const bool wantShow = uiCmd == SeekCommand::ShowTimeline ? true : (uiCmd == SeekCommand::HideTimeline ? false : !visible);
            if (wantShow) {
                if (paused) g_pausePinned = true;
                else g_viewShown = true;
                g_userCollapsed = false;
                if (!visible) Log("时间轴：手动显示（%s）", paused ? "暂停中，继续播放后自动收起" : "播放中常驻");
            } else {
                g_viewShown = false;
                g_pausePinned = false;
                g_userCollapsed = paused;
                if (visible) Log("时间轴：手动收起");
            }
        }
    }
    if (allowed && paused && cmd != SeekCommand::None) {
        g_pausePinned = true;
        g_userCollapsed = false;
    }
    if (!allowed) {
        if (cmd != SeekCommand::None) Log("忽略%s：%s", CommandName(cmd), why.c_str());
        if (external) Log("忽略外部请求：%s", why.c_str());
        g_sel = Selection{};
    } else if (external) {
        const int64_t now = PvCurrTimeNs(g);
        if (paused && std::llabs(externalNs - now) < 50'000'000) {
            if (g_sel.active) Log("暂停选点：选回当前位置 %.3f s，已取消", now / 1e9);
            g_sel = Selection{};
        } else if (paused) {
            g_sel = Selection{true, externalNs, SeekCommand::External, now};
            Log("时间轴点选（暂停中）：当前 %.3f s → 目标 %.3f s，继续播放后执行", now / 1e9, externalNs / 1e9);
        } else {
            g_sel = Selection{};
            return ExecuteSeek(g, delta, SeekCommand::External, now, externalNs);
        }
    } else if (cmd != SeekCommand::None && paused) {
        HandlePausedCommand(g, cmd);
    } else if (cmd == SeekCommand::None && !paused && g_sel.active) {
        const Selection sel = g_sel;
        g_sel = Selection{};
        const int64_t now = PvCurrTimeNs(g);
        if (std::llabs(now - sel.baseNs) > 3'000'000'000) {
            Log("继续播放：PV 时间已从 %.3f s 变为 %.3f s（可能选了重试），放弃暂停选点", sel.baseNs / 1e9, now / 1e9);
            PostToast(ToastKind::Cancelled, sel.cmd, now, now);
        } else {
            Log("继续播放：执行暂停选点（%s）", CommandName(sel.cmd));
            return ExecuteSeek(g, delta, sel.cmd, now, sel.targetNs);
        }
    } else if (!paused) {
        bool fromSelftest = false;
        if (cmd == SeekCommand::None && !g_verify.active) {
            cmd = SelftestNext(g);
            fromSelftest = cmd != SeekCommand::None;
        }
        if (cmd != SeekCommand::None) {
            g_sel = Selection{};
            const int64_t now = PvCurrTimeNs(g);
            int64_t target = -1;
            const bool chaptersOk = RefreshChapters(g, false);
            // 只有回到开头不依赖章节；其余命令都只能落在动作安全点上。
            if (chaptersOk || cmd == SeekCommand::Restart) {
                const int64_t endLimit = g_chapters.valid ? g_chapters.endNs - 1'000'000'000 : 0;
                target = ComputeTarget(cmd, now, g_chapters.valid ? g_chapters.anchors : std::vector<Anchor>{},
                                       static_cast<int64_t>(g_settings.prevGraceSeconds * 1e9),
                                       static_cast<int64_t>(g_settings.stepSeconds * 1e9), endLimit, g_settings.freeSeek);
            } else {
                Log("忽略%s：章节不可用（%s）", CommandName(cmd), g_chapters.error.c_str());
                PostToast(ToastKind::NoPoints, cmd, now, now);
            }
            if (target >= 0) {
                if (fromSelftest) {
                    g_selftest.step++;
                    g_selftest.targetNs = target;
                    QueryPerformanceCounter(&g_selftest.t0);
                }
                return ExecuteSeek(g, delta, cmd, now, target);
            } else if (chaptersOk) {
                Log("忽略%s：没有可跳转的目标（当前 %.3f s）", CommandName(cmd), now / 1e9);
                if (!fromSelftest) PostToast(ToastKind::NoTarget, cmd, now, now);
            }
            if (fromSelftest) {
                Log("自检无法继续：步骤 %d 没有目标", g_selftest.step);
                g_selftest.step = 4;
            }
        }
    }
    const int ret = g_origCtrl(g, delta, currTimeNs);
    TickVerify(g);
    return ret;
}

// pv_game::ctrl 替身。
int __fastcall HookPvGameCtrl(uint8_t* g, float delta, int64_t currTimeNs) {
    ++g_frame;
    const uint64_t nowTick = GetTickCount64();
    if (g_lastCtrlTick != 0 && (nowTick - g_lastCtrlTick) > 500) {
        // 超过 500ms 未回调说明曾退出 PV：重置加载边沿，确保新进 PV 时清空所有手动显示/选点状态。
        g_wasLoaded = false;
    }
    g_lastCtrlTick = nowTick;
    const bool loaded = g && Field<uint8_t>(g, nl::kPvGameLoaded) != 0;
    const int ret = HookBody(g, delta, currTimeNs, loaded);
    if (g_suppressTitleAetFrames > 0) --g_suppressTitleAetFrames;
    if (g) Publish(g, loaded && Field<uint8_t>(g, nl::kPvGameLoaded) != 0);
    return ret;
}

// 检查函数入口字节：允许原始序言或其他 Mod 已写入的 E9 跳转。
bool PrologueLooksSane(uintptr_t rva, const uint8_t* expected, size_t n) {
    uint8_t buf[16] = {};
    if (!SafeCopy(buf, reinterpret_cast<void*>(g_base + rva), n)) return false;
    if (buf[0] == 0xE9) return true;
    return std::memcmp(buf, expected, n) == 0;
}

}  // namespace

extern "C" {

// DML 初始化：只做日志、设置与构建身份核对，不安装 Hook。
__declspec(dllexport) void Init() {
    g_modDir = ModuleDirectory();
    OpenLog();
    QueryPerformanceFrequency(&g_qpf);
    Log("==== DivaPVSeek 初始化（目录 %ls）====", g_modDir.c_str());
    std::string ini;
    std::vector<std::string> warnings;
    if (ReadTextFile(g_modDir + L"\\settings.ini", ini)) {
        g_settings = ParseSettings(ini, warnings);
    } else {
        Log("未找到 settings.ini，使用默认设置");
    }
    for (const std::string& w : warnings) Log("设置警告：%s", w.c_str());
    diva::InitLocale(std::filesystem::path(g_modDir));
    for (const std::string& line : diva::LocaleDiagnostics()) Log("语言：%s", line.c_str());
    std::string types;
    for (int t : g_settings.allowedGameTypes) types += (types.empty() ? "" : ",") + std::to_string(t);
    Log("设置：enabled=%d allowed_game_types=[%s] step=%.1fs merge=%.1fs free_seek=%d（延迟 %d 帧） auto_selftest=%d 热键 上一章=%s 下一章=%s 开头=%s 后退=%s 前进=%s 显示=%s 收起=%s 切换=%s",
        g_settings.enabled, types.c_str(), g_settings.stepSeconds, g_settings.mergeSeconds, g_settings.freeSeek,
        g_settings.seekDelayFrames, g_settings.autoSelftest,
        HotkeyText(g_settings.prevChapter).c_str(), HotkeyText(g_settings.nextChapter).c_str(), HotkeyText(g_settings.restart).c_str(),
        HotkeyText(g_settings.back).c_str(), HotkeyText(g_settings.forward).c_str(), HotkeyText(g_settings.showTimeline).c_str(),
        HotkeyText(g_settings.hideTimeline).c_str(), HotkeyText(g_settings.toggleTimeline).c_str());

    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    uint32_t stamp = 0, size = 0;
    g_buildOk = CheckBuildIdentity(g_base, stamp, size);
    Log("宿主构建：TimeDateStamp=%u SizeOfImage=%u → %s", stamp, size, g_buildOk ? "匹配 PC 1.03" : "不匹配，插件停用");
    if (!g_buildOk) return;
    g_opcodesOk = LoadOpcodeTable(g_opcodes);
    Log("原生 DSC 定义表：%s（%d 项）", g_opcodesOk ? "已读取" : "不可用，章节跳转停用", g_opcodes.count);
    if (g_settings.enabled && g_settings.overlay) {
        OverlaySettings os;
        os.toastSeconds = static_cast<float>(g_settings.toastSeconds);
        os.theme = g_settings.theme;
        os.uiScale = static_cast<float>(g_settings.uiScale);
        os.colorOutput = g_settings.uiColorOutput;
        os.whiteNits = static_cast<float>(g_settings.uiWhiteNits);
        wchar_t exe[MAX_PATH * 2] = {};
        GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
        OverlayInit(std::filesystem::path(g_modDir), std::filesystem::path(exe).parent_path(), os,
                    [](const std::string& line) { Log("%s", line.c_str()); });
        g_overlayReady = true;
    }
}

// DML 后初始化：此时才安装 Hook，避免破坏其他 Mod 的特征扫描。
__declspec(dllexport) void PostInit() {
    if (!g_buildOk || !g_settings.enabled || g_hooked) return;
    static const uint8_t kCtrlPrologue[] = {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x20};      // mov rax,rsp; mov [rax+20h],rbx
    static const uint8_t kRestartPrologue[] = {0x48, 0x89, 0x5C, 0x24, 0x10};              // mov [rsp+10h],rbx
    if (!PrologueLooksSane(nl::kPvGameCtrl, kCtrlPrologue, sizeof(kCtrlPrologue)) ||
        !PrologueLooksSane(nl::kPvGameRestart, kRestartPrologue, sizeof(kRestartPrologue))) {
        Log("函数入口字节与预期不符，放弃安装 Hook");
        return;
    }
    g_origCtrl = reinterpret_cast<PvGameCtrlFn>(g_base + nl::kPvGameCtrl);
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(reinterpret_cast<PVOID*>(&g_origCtrl), reinterpret_cast<PVOID>(&HookPvGameCtrl));
    const LONG err = DetourTransactionCommit();
    g_hooked = err == NO_ERROR;
    Log("安装 pv_game::ctrl Hook：%s（错误码 %ld）", g_hooked ? "成功" : "失败", err);

    static const uint8_t kAddAetPrologue[] = {0x40, 0x53, 0x48, 0x81, 0xEC, 0x90, 0x01, 0x00, 0x00};  // push rbx; sub rsp, 190h
    if (g_hooked && PrologueLooksSane(nl::kAetManagerAddAetArgs, kAddAetPrologue, sizeof(kAddAetPrologue))) {
        g_origAddAetArgs = reinterpret_cast<AetManagerAddArgsFn>(g_base + nl::kAetManagerAddAetArgs);
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(reinterpret_cast<PVOID*>(&g_origAddAetArgs), reinterpret_cast<PVOID>(&HookAddAetArgs));
        const LONG aetErr = DetourTransactionCommit();
        g_aetHooked = aetErr == NO_ERROR;
        Log("安装 aet_manager_add_aet_args Hook（拦截跳转补播标题图层）：%s（错误码 %ld）", g_aetHooked ? "成功" : "失败", aetErr);
    } else if (g_hooked) {
        Log("aet_manager_add_aet_args 入口字节与预期不符，跳过标题图层拦截 Hook");
    }

    uint8_t inputSig[sizeof(nl::kGetInputStateSigBytes)] = {};
    if (g_hooked && SafeCopy(inputSig, reinterpret_cast<void*>(g_base + nl::kGetInputState + nl::kGetInputStateSigOffset), sizeof(inputSig)) &&
        std::memcmp(inputSig, nl::kGetInputStateSigBytes, sizeof(inputSig)) == 0) {
        g_origGetInputState = reinterpret_cast<GetInputStateFn>(g_base + nl::kGetInputState);
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(reinterpret_cast<PVOID*>(&g_origGetInputState), reinterpret_cast<PVOID>(&HookGetInputState));
        const LONG inErr = DetourTransactionCommit();
        g_inputHooked = inErr == NO_ERROR;
        Log("安装 GetInputState Hook（仅 PV 播放列表热键期间屏蔽游戏原生输入）：%s（错误码 %ld）", g_inputHooked ? "成功" : "失败", inErr);
    } else if (g_hooked) {
        Log("GetInputState 特征字节与预期不符，跳过热键输入屏蔽 Hook");
    }
}

// DML 图形初始化：绑定加载器提供的 DX11 设备（悬浮层）。
__declspec(dllexport) void D3DInit(IDXGISwapChain* chain, ID3D11Device* device, ID3D11DeviceContext* context) {
    if (!g_overlayReady) return;
    OverlayD3DInit(chain, device, context);
}

// DML 每帧回调：复制共享快照后绘制；不读写游戏内存、不阻塞。
__declspec(dllexport) void OnFrame(IDXGISwapChain* chain) {
    if (!g_overlayReady || !g_hooked) return;
    static std::vector<Anchor> anchors;
    static uint64_t anchorHash = ~0ull;
    OverlayModel m;
    {
        std::lock_guard<std::mutex> lock(g_shared.m);
        const bool live = g_shared.active && IsCtrlFreshLocked();
        if (!live) g_blockGameInput.store(false, std::memory_order_relaxed);
        m.active = live;
        m.suppressed = g_shared.suppressed;
        m.nowNs = g_shared.nowNs;
        m.endNs = g_shared.endNs;
        m.toastSerial = g_shared.toastSerial;
        m.toastKind = g_shared.toastKind;
        m.toastCommand = g_shared.selecting ? g_shared.selectCommand : g_shared.toastCommand;
        m.toastFromNs = g_shared.toastFromNs;
        m.toastToNs = g_shared.toastToNs;
        m.selecting = g_shared.selecting;
        m.selectedNs = g_shared.selectedNs;
        m.pinned = live && g_shared.pinned;
        m.paused = g_shared.paused;
        m.hiddenByUser = g_shared.hiddenByUser;
        m.freeSeek = g_settings.freeSeek;
        if (anchorHash != g_shared.hash) {
            anchorHash = g_shared.hash;
            anchors = g_shared.anchors;
        }
    }
    m.anchors = &anchors;
    const OverlayResult r = OverlayFrame(chain, m);
    if (r.clicked && r.targetNs >= 0) {
        // 交给下一次 pv_game::ctrl：暂停中（含鼠标悬浮唤醒）按暂停选点处理，播放中（手动显示）直接跳转。
        std::lock_guard<std::mutex> lock(g_shared.m);
        if (g_shared.active && IsCtrlFreshLocked() && (g_shared.pinned || g_shared.paused)) {
            g_shared.requestPending = true;
            g_shared.requestNs = r.targetNs;
        }
    }
}

// DML 尺寸回调：悬浮层不持有后缓冲引用。
__declspec(dllexport) void OnResize(IDXGISwapChain*) {}

// ---- 对外接口（见 seek_api.h） ----
__declspec(dllexport) uint32_t PvSeek_GetApiVersion() { return PVSEEK_API_VERSION; }

__declspec(dllexport) int32_t PvSeek_GetState(PvSeekState* out) {
    if (!out || out->size != sizeof(PvSeekState)) return 0;
    std::lock_guard<std::mutex> lock(g_shared.m);
    out->available = (g_hooked && g_shared.active && IsCtrlFreshLocked()) ? 1 : 0;
    out->paused = g_shared.paused ? 1 : 0;
    out->busy = g_shared.busy ? 1 : 0;
    out->nowNs = g_shared.nowNs;
    out->endNs = g_shared.endNs;
    out->selectedNs = g_shared.selecting ? g_shared.selectedNs : -1;
    out->dscHash = g_shared.hash;
    out->anchorCount = static_cast<int32_t>(g_shared.anchors.size());
    out->freeSeek = g_settings.freeSeek ? 1 : 0;
    return 1;
}

__declspec(dllexport) int32_t PvSeek_GetAnchors(int64_t* timesNs, int32_t* kinds, int32_t capacity) {
    std::lock_guard<std::mutex> lock(g_shared.m);
    const int32_t n = static_cast<int32_t>(g_shared.anchors.size());
    for (int32_t i = 0; timesNs && i < n && i < capacity; ++i) {
        timesNs[i] = g_shared.anchors[i].timeNs;
        if (kinds) {
            const AnchorKind k = g_shared.anchors[i].kind;
            kinds[i] = k == AnchorKind::Start ? PVSEEK_ANCHOR_START : (k == AnchorKind::Motion ? PVSEEK_ANCHOR_MOTION : PVSEEK_ANCHOR_CHANGE_FIELD);
        }
    }
    return n;
}

__declspec(dllexport) int32_t PvSeek_RequestSeek(int64_t targetNs, uint32_t flags) {
    if (targetNs < 0) return PVSEEK_ERR_BAD_ARG;
    std::lock_guard<std::mutex> lock(g_shared.m);
    if (!g_hooked || !g_shared.active || !IsCtrlFreshLocked()) return PVSEEK_ERR_UNAVAILABLE;
    if (g_shared.anchors.empty()) return PVSEEK_ERR_NO_TARGET;
    int64_t t = SnapToNearestAnchor(targetNs, g_shared.anchors);
    if ((flags & PVSEEK_REQUEST_EXACT) && g_settings.freeSeek) {
        t = targetNs;
        if (g_shared.endNs > 0) t = std::min(t, g_shared.endNs - 1'000'000'000);
        t = std::max<int64_t>(t, 0);
    }
    g_shared.requestPending = true;
    g_shared.requestNs = t;
    return g_shared.paused ? PVSEEK_QUEUED_UNTIL_RESUME : PVSEEK_OK;
}

__declspec(dllexport) void PvSeek_SetOverlaySuppressed(int32_t suppressed) {
    std::lock_guard<std::mutex> lock(g_shared.m);
    g_shared.suppressed = suppressed != 0;
}

}  // extern "C"

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID) { return TRUE; }
