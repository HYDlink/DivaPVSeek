// DivaPVSeek：settings.ini 解析实现。
#include "settings.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace pvseek {

namespace {

// 去除首尾空白。
std::string Trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

// 转小写（仅 ASCII）。
std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// 主键名到虚拟键码。
int KeyNameToVk(const std::string& lowerName) {
    struct Entry { const char* name; int vk; };
    static const Entry kKeys[] = {
        {"left", 0x25}, {"up", 0x26}, {"right", 0x27}, {"down", 0x28},
        {"home", 0x24}, {"end", 0x23}, {"pageup", 0x21}, {"pagedown", 0x22},
        {"insert", 0x2D}, {"delete", 0x2E}, {"space", 0x20},
        {"comma", 0xBC}, {"period", 0xBE}, {"minus", 0xBD}, {"plus", 0xBB},
        {"lbracket", 0xDB}, {"rbracket", 0xDD},
    };
    for (const Entry& e : kKeys) {
        if (lowerName == e.name) return e.vk;
    }
    if (lowerName.size() >= 2 && lowerName[0] == 'f') {
        const int n = std::atoi(lowerName.c_str() + 1);
        if (n >= 1 && n <= 12) return 0x70 + n - 1;
    }
    if (lowerName.size() == 1) {
        const char c = lowerName[0];
        if (c >= 'a' && c <= 'z') return 'A' + (c - 'a');
        if (c >= '0' && c <= '9') return c;
    }
    return 0;
}

// 解析布尔值。
bool ParseBool(const std::string& v, bool& out) {
    const std::string l = Lower(v);
    if (l == "1" || l == "true" || l == "yes" || l == "on") { out = true; return true; }
    if (l == "0" || l == "false" || l == "no" || l == "off") { out = false; return true; }
    return false;
}

// 解析正数（秒）。
bool ParsePositive(const std::string& v, double& out) {
    char* end = nullptr;
    const double d = std::strtod(v.c_str(), &end);
    if (!end || *end != '\0' || !(d > 0.0) || d > 3600.0) return false;
    out = d;
    return true;
}

}  // namespace

bool ParseHotkey(const std::string& text, Hotkey& out) {
    Hotkey k;
    const std::string t = Lower(Trim(text));
    if (t == "none" || t.empty()) {
        out = k;
        return true;
    }
    std::stringstream ss(t);
    std::string part;
    std::vector<std::string> parts;
    while (std::getline(ss, part, '+')) parts.push_back(Trim(part));
    if (parts.empty()) return false;
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        if (parts[i] == "ctrl" || parts[i] == "control") k.ctrl = true;
        else if (parts[i] == "shift") k.shift = true;
        else if (parts[i] == "alt") k.alt = true;
        else return false;
    }
    k.vk = KeyNameToVk(parts.back());
    if (k.vk == 0) return false;
    out = k;
    return true;
}

std::string HotkeyText(const Hotkey& key) {
    if (key.vk == 0) return "none";
    std::string s;
    if (key.ctrl) s += "Ctrl+";
    if (key.shift) s += "Shift+";
    if (key.alt) s += "Alt+";
    char buf[16];
    std::snprintf(buf, sizeof(buf), "VK_%02X", key.vk);
    return s + buf;
}

Settings ParseSettings(const std::string& iniText, std::vector<std::string>& warnings) {
    Settings s;
    std::stringstream ss(iniText);
    std::string line;
    std::string section;
    int lineNo = 0;
    while (std::getline(ss, line)) {
        ++lineNo;
        if (lineNo == 1 && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line = line.substr(3);  // UTF-8 BOM
        std::string t = Trim(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t.front() == '[' && t.back() == ']') {
            section = Lower(Trim(t.substr(1, t.size() - 2)));
            continue;
        }
        const size_t eq = t.find('=');
        if (eq == std::string::npos) {
            warnings.push_back("第 " + std::to_string(lineNo) + " 行缺少 =，已忽略");
            continue;
        }
        const std::string key = Lower(Trim(t.substr(0, eq)));
        std::string value = Trim(t.substr(eq + 1));
        const size_t comment = value.find_first_of(";#");
        if (comment != std::string::npos) value = Trim(value.substr(0, comment));
        bool ok = true;
        if (section == "general") {
            if (key == "enabled") ok = ParseBool(value, s.enabled);
            else if (key == "auto_selftest") ok = ParseBool(value, s.autoSelftest);
            else if (key == "step_seconds") ok = ParsePositive(value, s.stepSeconds);
            else if (key == "prev_grace_seconds") ok = ParsePositive(value, s.prevGraceSeconds);
            else if (key == "merge_seconds") ok = ParsePositive(value, s.mergeSeconds);
            else if (key == "free_seek") ok = ParseBool(value, s.freeSeek);
            else if (key == "language") continue;  // 由 i18n 模块读取（language=auto|zh-CN|en|ja）
            else if (key == "overlay") ok = ParseBool(value, s.overlay);
            else if (key == "show_on_pause") ok = ParseBool(value, s.showOnPause);
            else if (key == "toast_seconds") ok = ParsePositive(value, s.toastSeconds) && s.toastSeconds <= 30;
            else if (key == "theme") {
                const std::string l = Lower(value);
                ok = l == "pearl" || l == "classic";
                if (ok) s.theme = l;
            } else if (key == "ui_scale") {
                const std::string l = Lower(value);
                if (l == "auto" || l == "0") s.uiScale = 0;
                else ok = ParsePositive(value, s.uiScale) && s.uiScale >= 0.5 && s.uiScale <= 4;
            } else if (key == "ui_color_output") {
                const std::string l = Lower(value);
                ok = l == "auto" || l == "sdr" || l == "hdr10" || l == "scrgb";
                if (ok) s.uiColorOutput = l;
            } else if (key == "ui_white_nits") {
                char* end = nullptr;
                const double d = std::strtod(value.c_str(), &end);
                ok = end && *end == '\0' && d >= 0 && d <= 10000;
                if (ok) s.uiWhiteNits = d;
            }
            else if (key == "seek_delay_frames") {
                char* end = nullptr;
                const long n = std::strtol(value.c_str(), &end, 10);
                ok = end && *end == '\0' && n >= 1 && n <= 30;
                if (ok) s.seekDelayFrames = static_cast<int>(n);
            }
            else if (key == "max_gap_seconds" || key == "filler_step_seconds") continue;  // 0.1.0 旧键：虚拟锚点已取消，静默忽略
            else if (key == "allowed_game_types") {
                std::vector<int> types;
                std::stringstream vs(value);
                std::string item;
                while (std::getline(vs, item, ',')) {
                    item = Trim(item);
                    if (item.empty()) continue;
                    char* end = nullptr;
                    const long n = std::strtol(item.c_str(), &end, 10);
                    if (!end || *end != '\0' || n < 0 || n > 64) { ok = false; break; }
                    types.push_back(static_cast<int>(n));
                }
                if (ok) s.allowedGameTypes = types;
            } else {
                warnings.push_back("未知设置 general." + key);
                continue;
            }
        } else if (section == "keys") {
            Hotkey* target = nullptr;
            if (key == "prev_chapter") target = &s.prevChapter;
            else if (key == "next_chapter") target = &s.nextChapter;
            else if (key == "restart") target = &s.restart;
            else if (key == "back") target = &s.back;
            else if (key == "forward") target = &s.forward;
            else if (key == "show_timeline") target = &s.showTimeline;
            else if (key == "hide_timeline") target = &s.hideTimeline;
            else if (key == "toggle_timeline") target = &s.toggleTimeline;
            if (!target) {
                warnings.push_back("未知设置 keys." + key);
                continue;
            }
            ok = ParseHotkey(value, *target);
        } else {
            warnings.push_back("未知分节 [" + section + "]");
            continue;
        }
        if (!ok) warnings.push_back("设置 " + section + "." + key + " 的值非法：" + value + "，保留默认");
    }
    return s;
}

}  // namespace pvseek
