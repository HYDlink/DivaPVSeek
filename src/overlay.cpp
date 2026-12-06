// DivaPVSeek：提示条与小时间轴实现。只读模型、只画图，不读写游戏内存。
#include "overlay.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <mutex>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include "i18n.h"
#include "seek_logic.h"
#include "ui_color_output.h"
#include "ui_color_profile.h"
#include "ui_theme.h"

namespace pvseek {
namespace {
namespace fs = std::filesystem;

struct ContextScope {
    ImGuiContext* previous;
    explicit ContextScope(ImGuiContext* c) : previous(ImGui::GetCurrentContext()) { ImGui::SetCurrentContext(c); }
    ~ContextScope() { ImGui::SetCurrentContext(previous); }
};

struct State {
    std::recursive_mutex mutex;
    fs::path home, game;
    OverlaySettings settings;
    std::function<void(const std::string&)> log;
    ImGuiContext* context = nullptr;
    HWND window = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* deviceContext = nullptr;
    bool initialized = false;
    float appliedScale = 0;
    bool fontsDirty = false;
    ImFont* textFont = nullptr;
    ImFont* labelFont = nullptr;
    diva::UiColorRenderer colorRenderer;
    std::string lastColorDiagnostic;
    std::future<diva::UiColorProfile> profilePending;
    diva::UiColorProfile profile;
    uint64_t nextProfileRead = 0;
    // 提示动画
    uint64_t shownSerial = 0;
    std::chrono::steady_clock::time_point toastStart{};
    bool toastLive = false;  // 本帧提示仍在显示期内
    int lastWidth = 0, lastHeight = 0;
    // 鼠标（窗口消息链只读写原子量，不取锁）
    std::atomic<WNDPROC> previous{nullptr};
    bool chainFailed = false;
    std::atomic<bool> captureMouse{false};
    std::atomic<bool> downEvent{false};
    bool swallowed[3] = {};
    bool dragging = false;
    bool prevDown = false;
    int64_t lastSentNs = -2;
    // 暂停时底部热区悬浮唤醒（无需按热键；移开后短暂延迟并快速淡出）
    bool hoverWake = false;
    bool hoverInZone = false;
    std::chrono::steady_clock::time_point hoverWakeStart{};
    std::chrono::steady_clock::time_point hoverLeaveTime{};
};

State& S() {
    static State* s = new State;  // 永不析构，避免退出时与渲染线程竞争
    return *s;
}

void Log(const std::string& text) {
    if (S().log) S().log(text);
}

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

// 按当前语言加载系统字体（与 DivaDSCTimeline 相同的候选顺序），字形范围只含实际用到的文字。
void SetupFonts(State& s, float scale) {
    auto& io = ImGui::GetIO();
    static ImVector<ImWchar> ranges;
    ranges.clear();
    ImFontGlyphRangesBuilder builder;
    builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
    builder.AddText("→←·…0123456789:.");
    for (int i = 0; i < diva::kTxCount; ++i) builder.AddText(diva::Tr(static_cast<diva::Tx>(i)));
    builder.BuildRanges(&ranges);
    wchar_t windows[MAX_PATH]{};
    GetWindowsDirectoryW(windows, MAX_PATH);
    const fs::path fonts = fs::path(windows) / "Fonts";
    const fs::path yahei = fonts / "msyh.ttc";
    const bool chinese = diva::CurrentLocale() == "zh-CN";
    const std::vector<fs::path> candidates = chinese ? std::vector<fs::path>{yahei, fonts / "YuGothM.ttc", fonts / "meiryo.ttc"}
                                                     : std::vector<fs::path>{fonts / "YuGothM.ttc", fonts / "meiryo.ttc", yahei};
    const auto primary = std::find_if(candidates.begin(), candidates.end(), [](const fs::path& p) { std::error_code ec; return fs::exists(p, ec); });
    auto add = [&](float px) -> ImFont* {
        if (primary == candidates.end()) {
            ImFontConfig c;
            c.SizePixels = px;
            return io.Fonts->AddFontDefault(&c);
        }
        ImFontConfig config;
        if (px >= 24.0f) config.OversampleH = 1;
        ImFont* font = io.Fonts->AddFontFromFileTTF(Utf8(primary->wstring()).c_str(), px, &config, ranges.Data);
        std::error_code ec;
        if (!chinese && *primary != yahei && fs::exists(yahei, ec)) {
            ImFontConfig merge;
            merge.MergeMode = true;
            if (px >= 24.0f) merge.OversampleH = 1;
            io.Fonts->AddFontFromFileTTF(Utf8(yahei.wstring()).c_str(), px, &merge, ranges.Data);
        }
        return font;
    };
    // 1080p 基准：主时间 24px、辅助提示 18px；小窗强制像素下限 20px / 16px，确保 1080p 清晰不费眼。
    s.textFont = add(std::clamp(std::round(24.0f * scale), 20.0f, 72.0f));
    s.labelFont = add(std::clamp(std::round(18.0f * scale), 16.0f, 56.0f));
    io.FontDefault = s.textFont;
}

void RebuildFonts(State& s, float scale) {
    ImGui_ImplDX11_InvalidateDeviceObjects();
    ImGui::GetIO().Fonts->Clear();
    diva::SetUiScale(scale);
    ImGui::GetStyle() = ImGuiStyle();
    diva::ApplyUiTheme(ImGui::GetStyle());
    SetupFonts(s, scale);
    s.appliedScale = scale;
    s.fontsDirty = false;
}

float ResolveScale(const State& s, float clientWidth, float clientHeight) {
    if (std::isfinite(s.settings.uiScale) && s.settings.uiScale > 0.0f) return std::clamp(s.settings.uiScale, 0.75f, 3.0f);
    if (!std::isfinite(clientWidth) || !std::isfinite(clientHeight) || clientWidth <= 0.0f || clientHeight <= 0.0f) return 1.0f;
    const float raw = std::min(clientWidth / 1920.0f, clientHeight / 1080.0f);
    // 与 DivaDSCTimeline 一致的温和非线性缩放曲线：1080p=1.00，2K≈1.25，4K≈1.70，小窗下限 0.85。
    const float curved = raw >= 1.0f ? std::pow(raw, 0.78f) : std::max(0.85f, std::pow(raw, 0.65f));
    return std::clamp(std::round(curved * 20.0f) / 20.0f, 0.85f, 2.50f);
}

// HDR 界面白：每秒在后台读 ReShade.ini，帧内只检查就绪（与 DivaDSCTimeline 相同）。
diva::UiWhiteDecision SyncUiWhite(State& s, bool knownLuma) {
    if (s.settings.whiteNits > 0 || !knownLuma) return diva::ResolveUiWhite(s.settings.whiteNits, {});
    if (s.profilePending.valid() && s.profilePending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try { s.profile = s.profilePending.get(); } catch (...) { s.profile = {}; }
    }
    const auto now = GetTickCount64();
    if (!s.profilePending.valid() && now >= s.nextProfileRead) {
        s.nextProfileRead = now + 1000;
        const auto file = s.game / "ReShade.ini";
        const HWND w = s.window;
        try { s.profilePending = std::async(std::launch::async, [file, w] { return diva::ReadUiColorProfile(file, w); }); } catch (...) {}
    }
    return diva::ResolveUiWhite(0, s.profile);
}

const char* CommandText(SeekCommand c) {
    switch (c) {
    case SeekCommand::PrevChapter: return diva::Tr(diva::Tx::command_prev_chapter);
    case SeekCommand::NextChapter: return diva::Tr(diva::Tx::command_next_chapter);
    case SeekCommand::Restart: return diva::Tr(diva::Tx::command_restart);
    case SeekCommand::Back: return diva::Tr(diva::Tx::command_back);
    case SeekCommand::Forward: return diva::Tr(diva::Tx::command_forward);
    case SeekCommand::External: return diva::Tr(diva::Tx::command_external);
    default: return "";
    }
}

ImU32 WithAlpha(ImVec4 c, float a) {
    c.w *= a;
    return ImGui::GetColorU32(c);
}

// 暂停时检测鼠标是否进入底部时间轴热区：进入则快速淡入并允许交互，移开后 0.45s 停留 + 0.20s 快速淡出。
float UpdatePauseHoverWake(State& s, const OverlayModel& m, bool& outInteractive) {
    outInteractive = false;
    if (!m.active || m.suppressed || !m.paused || m.hiddenByUser || m.pinned || m.previewMouseX >= 0 || !s.window) {
        s.hoverWake = false;
        s.hoverInZone = false;
        return 0.0f;
    }
    const auto now = std::chrono::steady_clock::now();
    bool inZone = s.dragging;
    if (!inZone) {
        RECT rc{};
        POINT pt{};
        const HWND fg = GetForegroundWindow();
        const bool focused = fg && (fg == s.window || GetAncestor(s.window, GA_ROOT) == fg);
        if (focused && GetClientRect(s.window, &rc) && rc.right > rc.left && rc.bottom > rc.top &&
            GetCursorPos(&pt) && ScreenToClient(s.window, &pt)) {
            const float cw = static_cast<float>(rc.right - rc.left);
            const float ch = static_cast<float>(rc.bottom - rc.top);
            const float scale = ResolveScale(s, cw, ch);
            const float w = std::min(cw * 0.68f, 1020.0f * scale);
            const float pad = std::round(16.0f * scale);
            const float barH = std::round(10.0f * scale);
            const float textH = s.textFont ? s.textFont->FontSize : 24.0f * scale;
            const float labelH = s.labelFont ? s.labelFont->FontSize : 18.0f * scale;
            const float h = pad + textH + std::round(10.0f * scale) + barH + std::round(8.0f * scale) + labelH + pad;
            const float x0 = (cw - w) * 0.5f;
            const float x1 = x0 + w;
            const float y0 = ch - h - 56.0f * scale - 20.0f * scale;
            inZone = pt.x >= x0 && pt.x <= x1 && pt.y >= y0 && pt.y <= ch;
        }
    }
    if (inZone) {
        if (!s.hoverWake) {
            s.hoverWake = true;
            s.hoverWakeStart = now;
        }
        s.hoverInZone = true;
        outInteractive = true;
        const float el = std::chrono::duration<float>(now - s.hoverWakeStart).count();
        return std::clamp(el / 0.12f, 0.0f, 1.0f);
    }
    if (s.hoverWake) {
        if (s.hoverInZone) {
            s.hoverInZone = false;
            s.hoverLeaveTime = now;
        }
        const float sinceLeave = std::chrono::duration<float>(now - s.hoverLeaveTime).count();
        constexpr float kHoldAfterLeave = 0.45f;
        constexpr float kFadeOut = 0.20f;
        if (sinceLeave < kHoldAfterLeave) {
            outInteractive = true;
            return 1.0f;
        }
        if (sinceLeave < kHoldAfterLeave + kFadeOut) {
            outInteractive = true;
            return 1.0f - (sinceLeave - kHoldAfterLeave) / kFadeOut;
        }
        s.hoverWake = false;
    }
    return 0.0f;
}

// 计算本帧可见度（0~1）、播放头动画进度与鼠标是否可交互；返回 false 表示无需绘制。
bool Visibility(State& s, const OverlayModel& m, float& alpha, float& moveT, bool& interactive) {
    const auto now = std::chrono::steady_clock::now();
    if (m.toastSerial != s.shownSerial) {
        s.shownSerial = m.toastSerial;
        s.toastStart = now;
    }
    const float el = m.previewElapsed >= 0 ? m.previewElapsed : std::chrono::duration<float>(now - s.toastStart).count();
    const float hold = std::max(0.3f, s.settings.toastSeconds);
    const float fade = 0.3f;
    float toastAlpha = 0;
    if (m.toastKind != ToastKind::None && m.toastSerial != 0) {
        if (el < 0.15f) toastAlpha = el / 0.15f;
        else if (el < hold) toastAlpha = 1;
        else if (el < hold + fade) toastAlpha = 1 - (el - hold) / fade;
    }
    s.toastLive = toastAlpha > 0.001f;
    bool hoverInteractive = false;
    const float hoverAlpha = UpdatePauseHoverWake(s, m, hoverInteractive);
    // 暂停中未 pinned 时，由底部热区悬浮驱动显隐（鼠标移开后快速隐藏）；pinned 或非暂停选点则常驻。
    const bool stickySelect = m.selecting && !m.hiddenByUser && (!m.paused || m.pinned);
    alpha = (m.pinned || stickySelect) ? 1.0f : std::max(toastAlpha, hoverAlpha);
    interactive = m.pinned || hoverInteractive;
    moveT = std::clamp(el / 0.35f, 0.0f, 1.0f);
    moveT = 1 - (1 - moveT) * (1 - moveT) * (1 - moveT);  // 缓出
    return alpha > 0.001f;
}

// 提示条几何（输入判定与绘制共用）。
struct Layout {
    ImVec2 p0, p1;
    float w = 0, h = 0, pad = 0, barH = 0, textH = 0, labelH = 0, y1 = 0, bx0 = 0, bx1 = 0, by = 0;
    float hitTop = 0;  // 时间轴可点击区域上沿
};

Layout ComputeLayout(const State& s, float alpha, float scale, bool interactive) {
    const ImGuiIO& io = ImGui::GetIO();
    Layout l;
    l.w = std::min(io.DisplaySize.x * 0.68f, 1020.0f * scale);
    l.pad = std::round(16 * scale);
    l.barH = std::round((interactive ? 10 : 6) * scale);
    l.textH = s.textFont ? s.textFont->FontSize : 24 * scale;
    l.labelH = s.labelFont ? s.labelFont->FontSize : 18 * scale;
    l.h = l.pad + l.textH + std::round(10 * scale) + l.barH + std::round(8 * scale) + l.labelH + l.pad;
    const float slide = (1 - alpha) * 12 * scale;
    l.p0 = ImVec2(std::round((io.DisplaySize.x - l.w) * 0.5f), std::round(io.DisplaySize.y - l.h - 56 * scale + slide));
    l.p1 = ImVec2(l.p0.x + l.w, l.p0.y + l.h);
    l.y1 = l.p0.y + l.pad;
    l.bx0 = l.p0.x + l.pad;
    l.bx1 = l.p1.x - l.pad;
    l.by = l.y1 + l.textH + std::round(10 * scale);
    l.hitTop = l.by - std::round(14 * scale);
    return l;
}

int64_t PanelEnd(const OverlayModel& m) {
    return std::max<int64_t>(m.endNs, std::max(m.nowNs, std::max(m.toastFromNs, m.toastToNs)) + 1);
}

// 鼠标 x → 目标时间：靠近锚点（1.2s 内）磁吸到锚点，其余位置支持精确落点（不超过结束前 1 秒）。
int64_t TargetAtX(const Layout& l, const OverlayModel& m, float x) {
    const float f = std::clamp((x - l.bx0) / std::max(1.0f, l.bx1 - l.bx0), 0.0f, 1.0f);
    const int64_t end = PanelEnd(m);
    const int64_t raw = static_cast<int64_t>(static_cast<double>(end) * f);
    if (!m.freeSeek && m.anchors && !m.anchors->empty()) {
        const int64_t snapped = SnapToNearestAnchor(raw, *m.anchors);
        if (std::llabs(snapped - raw) <= 1'200'000'000) return snapped;
    }
    const int64_t limit = m.endNs > 1'000'000'000 ? m.endNs - 1'000'000'000 : m.endNs;
    return std::clamp<int64_t>(raw, 0, std::max<int64_t>(0, limit));
}

struct Hover {
    bool active = false;
    int64_t ns = 0;
    ImVec2 mouse{};
    bool drawCursor = false;  // 系统光标被游戏隐藏时自绘
};

// 固定显示或暂停悬浮唤醒时处理鼠标：按下/拖动即点选；返回点选结果并设置吞消息标志。
OverlayResult HandleMouse(State& s, const OverlayModel& m, const Layout& l, Hover& hover, bool interactive) {
    OverlayResult r;
    const bool downEvent = s.downEvent.exchange(false);
    if (!interactive) {
        s.dragging = false;
        s.prevDown = false;
        s.lastSentNs = -2;
        s.captureMouse = false;
        return r;
    }
    ImVec2 mouse;
    bool down = false;
    bool pressed = false;
    if (m.previewMouseX >= 0) {
        mouse = ImVec2(l.bx0 + (l.bx1 - l.bx0) * m.previewMouseX, l.by + l.barH * 0.5f);
    } else {
        POINT pt{};
        if (!GetCursorPos(&pt) || !ScreenToClient(s.window, &pt)) {
            s.captureMouse = false;
            return r;
        }
        mouse = ImVec2(static_cast<float>(pt.x), static_cast<float>(pt.y));
        const HWND fg = GetForegroundWindow();
        const bool focused = fg && (fg == s.window || GetAncestor(s.window, GA_ROOT) == fg);
        down = focused && (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
        pressed = (down && !s.prevDown) || downEvent;
        CURSORINFO ci{sizeof(ci)};
        hover.drawCursor = GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING);
    }
    s.prevDown = down;
    const bool inPanel = mouse.x >= l.p0.x && mouse.x <= l.p1.x && mouse.y >= l.p0.y && mouse.y <= l.p1.y;
    const bool inBar = mouse.x >= l.bx0 - l.pad && mouse.x <= l.bx1 + l.pad && mouse.y >= l.hitTop && mouse.y <= l.p1.y;
    hover.mouse = mouse;
    hover.drawCursor = hover.drawCursor && inPanel;
    if (inBar || s.dragging) {
        hover.active = true;
        hover.ns = TargetAtX(l, m, mouse.x);
    }
    if (!m.paused) s.dragging = false;  // 播放中点击即跳转，不支持拖动
    if (pressed && inBar) {
        r.clicked = true;
        r.targetNs = hover.ns;
        s.lastSentNs = hover.ns;
        s.dragging = down && m.paused;
    } else if (s.dragging) {
        if (!down) s.dragging = false;
        else if (hover.ns != s.lastSentNs) {
            r.clicked = true;
            r.targetNs = hover.ns;
            s.lastSentNs = hover.ns;
        }
    }
    s.captureMouse = inPanel || s.dragging;
    return r;
}

void DrawPanel(State& s, const OverlayModel& m, const Layout& l, const Hover& hover, float alpha, float moveT, float scale,
               bool interactive) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImVec4 bg = st.Colors[ImGuiCol_WindowBg], border = st.Colors[ImGuiCol_Border], text = st.Colors[ImGuiCol_Text];
    const ImVec4 primary = st.Colors[ImGuiCol_CheckMark];
    const ImVec4 secondary = diva::Palette().secondaryText;
    const ImVec4 accent = diva::CurrentUiTheme() == diva::UiTheme::Pearl ? diva::Palette().equipBg : diva::Palette().groupLabel;
    const ImVec4 track = st.Colors[ImGuiCol_FrameBg];
    const ImVec2 p0 = l.p0, p1 = l.p1;
    const float pad = l.pad, barH = l.barH, textH = l.textH, labelH = l.labelH, w = l.w;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(p0, p1, WithAlpha(bg, 0.94f * alpha));
    dl->AddRect(p0, p1, WithAlpha(border, alpha), 0, 0, std::max(1.0f, std::round(scale)));
    dl->AddRectFilled({p0.x, p1.y - std::round(4 * scale)}, p1, WithAlpha(accent, alpha));  // 底边强调色带

    // 第一行：命令名（左）+ 时间变化（中）+ 提示（右）
    const float y1 = l.y1;
    std::string headline;
    const char* label = "";
    const char* hint = "";
    int64_t fromNs = m.toastFromNs, toNs = m.toastToNs;
    if (m.selecting) {
        fromNs = m.nowNs;
        toNs = m.selectedNs;
        label = CommandText(m.toastCommand);
        hint = diva::Tr(diva::Tx::toast_selected_hint);
        headline = diva::Trf(diva::Tx::toast_jump, {{"from", FormatPvTime(fromNs)}, {"to", FormatPvTime(toNs)}});
    } else if (interactive && !(s.toastLive && m.toastKind != ToastKind::None)) {
        hint = diva::Tr(m.paused ? diva::Tx::toast_click_hint : diva::Tx::toast_click_jump_hint);
        headline = FormatPvTime(m.nowNs);
    } else {
        switch (m.toastKind) {
        case ToastKind::Jump:
            label = CommandText(m.toastCommand);
            headline = diva::Trf(diva::Tx::toast_jump, {{"from", FormatPvTime(fromNs)}, {"to", FormatPvTime(toNs)}});
            break;
        case ToastKind::Cancelled: headline = diva::Tr(diva::Tx::toast_cancelled); break;
        case ToastKind::NoTarget: label = CommandText(m.toastCommand); headline = diva::Tr(diva::Tx::toast_no_target); break;
        case ToastKind::NoPoints: label = CommandText(m.toastCommand); headline = diva::Tr(diva::Tx::toast_no_points); break;
        default: break;
        }
    }
    if (s.labelFont && *label) {
        dl->AddText(s.labelFont, labelH, {p0.x + pad, y1 + (textH - labelH) * 0.5f}, WithAlpha(secondary, alpha), label);
    }
    if (s.textFont && !headline.empty()) {
        const ImVec2 sz = s.textFont->CalcTextSizeA(textH, FLT_MAX, 0, headline.c_str());
        const ImVec2 pos(std::round(p0.x + (w - sz.x) * 0.5f), y1);
        dl->AddText(s.textFont, textH, pos, WithAlpha(text, alpha), headline.c_str());
        dl->AddText(s.textFont, textH, {pos.x + 0.6f, pos.y}, WithAlpha(text, alpha), headline.c_str());  // 轻微加粗
    }
    if (s.labelFont && *hint) {
        const ImVec2 sz = s.labelFont->CalcTextSizeA(labelH, FLT_MAX, 0, hint);
        dl->AddText(s.labelFont, labelH, {p1.x - pad - sz.x, y1 + (textH - labelH) * 0.5f}, WithAlpha(accent, alpha), hint);
    }

    // 第二行：时间轴
    const float end = static_cast<float>(PanelEnd(m));
    const float bx0 = l.bx0, bx1 = l.bx1, by = l.by;
    auto X = [&](int64_t ns) { return bx0 + (bx1 - bx0) * std::clamp(static_cast<float>(ns) / end, 0.0f, 1.0f); };
    dl->AddRectFilled({bx0, by}, {bx1, by + barH}, WithAlpha(track, alpha));
    if (m.anchors) {
        const float tick = std::round(4 * scale);
        const float softTick = std::round(2 * scale);
        for (const Anchor& a : *m.anchors) {
            const float x = std::round(X(a.timeNs));
            const bool soft = a.kind == AnchorKind::Interval;
            const float tk = soft ? softTick : tick;
            dl->AddLine({x, by - tk}, {x, by + barH + tk}, WithAlpha(secondary, (soft ? 0.35f : 0.55f) * alpha), 1.0f);
        }
    }
    // 播放头：跳转提示时从原位置滑到新位置；暂停或交互中停在当前位置。
    const bool still = m.selecting || (interactive && !(s.toastLive && m.toastKind == ToastKind::Jump));
    const int64_t headNs = still ? m.nowNs
                         : (m.toastKind == ToastKind::Jump ? fromNs + static_cast<int64_t>((toNs - fromNs) * moveT) : m.nowNs);
    const float hx = X(headNs);
    dl->AddRectFilled({bx0, by}, {hx, by + barH}, WithAlpha(primary, alpha));
    const float stem = std::round(9 * scale);
    // 鼠标悬停：半透明落点与时间气泡
    if (hover.active) {
        const float gx = std::round(X(hover.ns));
        dl->AddLine({gx, by - stem}, {gx, by + barH + stem}, WithAlpha(text, 0.45f * alpha), std::max(2.0f, std::round(2 * scale)));
        if (s.labelFont) {
            const std::string t = FormatPvTime(hover.ns);
            const ImVec2 sz = s.labelFont->CalcTextSizeA(labelH, FLT_MAX, 0, t.c_str());
            const float bw = sz.x + std::round(12 * scale), bh = labelH + std::round(6 * scale);
            const float bxl = std::clamp(gx - bw * 0.5f, p0.x + 2, p1.x - 2 - bw);
            const float byt = p0.y - bh - std::round(6 * scale);
            dl->AddRectFilled({bxl, byt}, {bxl + bw, byt + bh}, WithAlpha(text, 0.88f * alpha), std::round(4 * scale));
            dl->AddText(s.labelFont, labelH, {std::round(bxl + (bw - sz.x) * 0.5f), std::round(byt + (bh - labelH) * 0.5f)}, WithAlpha(bg, alpha),
                        t.c_str());
        }
    }
    if (m.selecting && toNs >= 0) {
        const float tx = std::round(X(toNs));
        dl->AddLine({tx, by - stem}, {tx, by + barH + stem}, WithAlpha(accent, alpha), std::max(2.0f, std::round(2 * scale)));
        const float r = std::round(6 * scale);
        dl->AddTriangleFilled({tx - r, by - stem - r}, {tx + r, by - stem - r}, {tx, by - stem}, WithAlpha(accent, alpha));
    }
    dl->AddCircleFilled({hx, by + barH * 0.5f}, std::round(7 * scale), WithAlpha(primary, alpha));
    dl->AddCircle({hx, by + barH * 0.5f}, std::round(7 * scale), WithAlpha(bg, alpha), 0, std::max(1.0f, std::round(1.5f * scale)));

    // 第三行：开头与结束时间
    if (s.labelFont) {
        const float y3 = by + barH + std::round(8 * scale);
        dl->AddText(s.labelFont, labelH, {bx0, y3}, WithAlpha(secondary, alpha), FormatPvTime(0).c_str());
        const std::string e = FormatPvTime(m.endNs);
        const ImVec2 sz = s.labelFont->CalcTextSizeA(labelH, FLT_MAX, 0, e.c_str());
        dl->AddText(s.labelFont, labelH, {bx1 - sz.x, y3}, WithAlpha(secondary, alpha), e.c_str());
    }
    // 游戏隐藏了系统光标时自绘一个箭头
    if (hover.drawCursor) {
        const ImVec2 c = hover.mouse;
        const float k = std::round(18 * scale);
        const ImU32 white = IM_COL32(255, 255, 255, 255), black = IM_COL32(0, 0, 0, 255);
        const float lw = std::max(1.0f, scale);
        const ImVec2 head[] = {c, {c.x, c.y + k}, {c.x + k * 0.72f, c.y + k * 0.68f}};
        const ImVec2 tail[] = {{c.x + k * 0.26f, c.y + k * 0.72f}, {c.x + k * 0.48f, c.y + k * 1.12f}, {c.x + k * 0.64f, c.y + k * 1.04f},
                               {c.x + k * 0.42f, c.y + k * 0.66f}};
        dl->AddConvexPolyFilled(tail, 4, white);
        dl->AddPolyline(tail, 4, black, ImDrawFlags_Closed, lw);
        dl->AddConvexPolyFilled(head, 3, white);
        dl->AddPolyline(head, 3, black, ImDrawFlags_Closed, lw);
    }
}

bool IsButtonDown(UINT msg, int& b) {
    switch (msg) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: b = 0; return true;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: b = 1; return true;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: b = 2; return true;
    default: return false;
    }
}

bool IsButtonUp(UINT msg, int& b) {
    switch (msg) {
    case WM_LBUTTONUP: b = 0; return true;
    case WM_RBUTTONUP: b = 1; return true;
    case WM_MBUTTONUP: b = 2; return true;
    default: return false;
    }
}

// 窗口消息链：只在暂停固定显示且鼠标位于提示条上时吞掉鼠标消息，其余原样交给原窗口链。不取锁。
LRESULT CALLBACK SeekWndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM lp) {
    State& s = S();
    const WNDPROC previous = s.previous.load();
    const bool mouse = (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || msg == WM_MOUSELEAVE;
    int b = 0;
    if (mouse && s.captureMouse.load()) {
        if (IsButtonDown(msg, b)) {
            if (b == 0) s.downEvent = true;
            s.swallowed[b] = true;
            return 0;
        }
        if (IsButtonUp(msg, b) && s.swallowed[b]) { s.swallowed[b] = false; return 0; }
        if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL || msg == WM_MOUSEMOVE) return 0;
    } else if (mouse && IsButtonUp(msg, b) && s.swallowed[b]) {
        s.swallowed[b] = false;
        return 0;
    }
    if (msg == WM_KILLFOCUS) {
        for (bool& x : s.swallowed) x = false;
        s.captureMouse = false;
    }
    return previous ? CallWindowProcW(previous, hwnd, msg, w, lp) : DefWindowProcW(hwnd, msg, w, lp);
}

// 首次固定显示时（所有 Mod 的 D3DInit 之后）把本插件挂到窗口链头，保留原链。
void EnsureWndProc(State& s) {
    if (s.previous.load() || s.chainFailed || !s.window) return;
    const auto current = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(s.window, GWLP_WNDPROC));
    if (!current) { s.chainFailed = true; Log("读取窗口过程失败，暂停时无法用鼠标点选"); return; }
    s.previous = current;
    SetLastError(0);
    const auto old = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(s.window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&SeekWndProc)));
    if (!old && GetLastError() != 0) {
        s.previous = nullptr;
        s.chainFailed = true;
        Log("安装窗口消息链失败（错误 " + std::to_string(GetLastError()) + "），暂停时无法用鼠标点选");
        return;
    }
    if (old && old != current) s.previous = old;
    Log("已安装窗口消息链（保留原链），暂停时可用鼠标点选时间轴");
}

void RenderDrawData(State& s, ID3D11Texture2D* buffer, const D3D11_TEXTURE2D_DESC& desc) {
    ID3D11RenderTargetView* target = nullptr;
    s.device->CreateRenderTargetView(buffer, nullptr, &target);
    if (!target) return;
    const bool knownLuma = diva::HasKnownDivaLuma();
    const auto output = diva::ResolveUiColorOutput(s.settings.colorOutput, desc.Format, knownLuma);
    const auto white = output == diva::UiColorOutput::Legacy ? diva::UiWhiteDecision{} : SyncUiWhite(s, knownLuma);
    HRESULT hr = S_OK;
    if (output == diva::UiColorOutput::Legacy) {
        s.colorRenderer.Reset();
        ID3D11RenderTargetView* prev[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        ID3D11DepthStencilView* depth = nullptr;
        s.deviceContext->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, prev, &depth);
        s.deviceContext->OMSetRenderTargets(1, &target, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        s.deviceContext->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, prev, depth);
        for (auto* rt : prev) if (rt) rt->Release();
        if (depth) depth->Release();
    } else {
        hr = s.colorRenderer.Render(s.device, s.deviceContext, buffer, target, ImGui::GetDrawData(), output, white.nits);
    }
    char hrText[16];
    std::snprintf(hrText, sizeof(hrText), "0x%08lX", static_cast<unsigned long>(hr));
    const std::string diag = std::string("界面色彩：") + diva::UiColorOutputName(output) + "；配置=" + s.settings.colorOutput +
                             "；后缓冲格式=" + std::to_string(desc.Format) + "；已知 Luma=" + (knownLuma ? "是" : "否") + "；界面白 " +
                             std::to_string(static_cast<int>(white.nits)) + " 尼特（" + white.source + "）；结果=" + hrText;
    if (diag != s.lastColorDiagnostic) {
        s.lastColorDiagnostic = diag;
        Log(diag);
    }
    target->Release();
}

}  // namespace

void OverlayInit(const fs::path& home, const fs::path& game, const OverlaySettings& settings,
                 std::function<void(const std::string&)> log) {
    State& s = S();
    std::lock_guard lock(s.mutex);
    s.home = home;
    s.game = game;
    s.settings = settings;
    s.log = std::move(log);
    if (const auto theme = diva::ParseUiTheme(settings.theme)) diva::SetUiTheme(*theme);
    ImGuiContext* old = ImGui::GetCurrentContext();
    s.context = ImGui::CreateContext();
    ImGui::SetCurrentContext(s.context);
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange | ImGuiConfigFlags_NoMouse;
    ImGui::SetCurrentContext(old);
}

void OverlayD3DInit(IDXGISwapChain* chain, ID3D11Device* device, ID3D11DeviceContext* context) {
    State& s = S();
    std::lock_guard lock(s.mutex);
    if (!s.context || !chain || s.initialized || !s.settings.enabled) return;
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(chain->GetDesc(&desc))) { Log("读取交换链描述失败，悬浮层停用"); return; }
    ContextScope scope(s.context);
    s.window = desc.OutputWindow;
    s.device = device;
    s.deviceContext = context;
    if (!ImGui_ImplWin32_Init(s.window)) { Log("ImGui Win32 后端初始化失败，悬浮层停用"); return; }
    if (!ImGui_ImplDX11_Init(device, context)) { ImGui_ImplWin32_Shutdown(); Log("ImGui DX11 后端初始化失败，悬浮层停用"); return; }
    s.initialized = true;
    RECT rc{};
    const bool hasRect = GetClientRect(s.window, &rc) && rc.right > rc.left && rc.bottom > rc.top;
    const float clientW = hasRect ? static_cast<float>(rc.right - rc.left) : static_cast<float>(desc.BufferDesc.Width);
    const float clientH = hasRect ? static_cast<float>(rc.bottom - rc.top) : static_cast<float>(desc.BufferDesc.Height);
    RebuildFonts(s, ResolveScale(s, clientW, clientH));
    Log("悬浮层图形初始化完成：后缓冲 " + std::to_string(desc.BufferDesc.Width) + "x" + std::to_string(desc.BufferDesc.Height) +
        "，格式 " + std::to_string(desc.BufferDesc.Format) + "，语言 " + diva::CurrentLocale() + "，主题 " + s.settings.theme);
}

void OverlayRequestFontRebuild() {
    State& s = S();
    std::lock_guard lock(s.mutex);
    s.fontsDirty = true;
}

OverlayResult OverlayFrame(IDXGISwapChain* chain, const OverlayModel& m) {
    State& s = S();
    std::lock_guard lock(s.mutex);
    OverlayResult none;
    float alpha = 0, moveT = 1;
    bool interactive = false;
    if (!s.initialized || !chain || !m.active || m.suppressed || !Visibility(s, m, alpha, moveT, interactive)) {
        s.captureMouse = false;
        s.dragging = false;
        s.downEvent = false;
        return none;
    }
    if (interactive && m.previewMouseX < 0) EnsureWndProc(s);
    ContextScope scope(s.context);
    ID3D11Texture2D* buffer = nullptr;
    if (FAILED(chain->GetBuffer(0, IID_PPV_ARGS(&buffer)))) return none;
    D3D11_TEXTURE2D_DESC desc{};
    buffer->GetDesc(&desc);
    RECT rc{};
    if (!GetClientRect(s.window, &rc) || rc.right <= rc.left || rc.bottom <= rc.top || !desc.Width || !desc.Height) {
        buffer->Release();
        return none;
    }
    const float scale = ResolveScale(s, static_cast<float>(rc.right - rc.left), static_cast<float>(rc.bottom - rc.top));
    if (s.fontsDirty || std::abs(scale - s.appliedScale) >= 0.005f) RebuildFonts(s, scale);
    if (static_cast<int>(desc.Width) != s.lastWidth || static_cast<int>(desc.Height) != s.lastHeight) {
        s.lastWidth = desc.Width;
        s.lastHeight = desc.Height;
        Log("悬浮层分辨率：客户区 " + std::to_string(rc.right - rc.left) + "x" + std::to_string(rc.bottom - rc.top) + "，后缓冲 " +
            std::to_string(desc.Width) + "x" + std::to_string(desc.Height) + "，缩放 " + std::to_string(scale));
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    auto& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) {
        buffer->Release();
        return none;
    }
    io.DisplayFramebufferScale = {desc.Width / io.DisplaySize.x, desc.Height / io.DisplaySize.y};
    ImGui::NewFrame();
    const Layout layout = ComputeLayout(s, alpha, scale, interactive);
    Hover hover;
    const OverlayResult result = HandleMouse(s, m, layout, hover, interactive);
    DrawPanel(s, m, layout, hover, alpha, moveT, scale, interactive);
    ImGui::Render();
    RenderDrawData(s, buffer, desc);
    buffer->Release();
    return result;
}

}  // namespace pvseek
