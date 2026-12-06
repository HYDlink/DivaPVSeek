// DivaPVSeek：settings.ini 解析与热键描述（纯逻辑，可离线单测）。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pvseek {

// 热键：主键虚拟键码 + 精确修饰键组合。
struct Hotkey {
    int vk = 0;          // 0 表示禁用
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
};

// 插件设置。
struct Settings {
    bool enabled = true;
    std::vector<int> allowedGameTypes{3};  // 允许跳转的游戏类型（PV 鉴赏实机确认为 3）
    double stepSeconds = 10.0;             // 前进/后退的最小距离（目标仍是动作安全点）
    double prevGraceSeconds = 2.0;         // 上一章节宽限
    double mergeSeconds = 1.0;             // 相距不足该秒数的安全点合并
    bool autoSelftest = false;             // 自动实机自检（会自行跳转，默认关闭）
    bool freeSeek = false;                 // 实验：两段式跳转（restart 后隔几帧再快进），允许跳到任意切场点与精确秒数
    int seekDelayFrames = 2;               // 两段式跳转中 restart 与快进之间的帧数
    // 悬浮层（提示条与小时间轴）
    bool overlay = true;                   // 显示跳转提示条
    bool showOnPause = false;              // 一暂停就固定显示时间轴（默认：暂停中按过跳转键才固定）
    double toastSeconds = 1.5;             // 提示停留秒数（之后淡出收起）
    std::string theme = "pearl";           // pearl | classic
    double uiScale = 0;                    // 0 = auto（按窗口高度）
    std::string uiColorOutput = "auto";    // auto | sdr | hdr10 | scrgb
    double uiWhiteNits = 0;                // 0 = 自动（读取 Luma 配置）
    Hotkey prevChapter{0x25, true, false, false};  // Ctrl+Left
    Hotkey nextChapter{0x27, true, false, false};  // Ctrl+Right
    Hotkey restart{0x24, true, false, false};      // Ctrl+Home
    Hotkey back{0x25, true, true, false};           // Ctrl+Shift+Left
    Hotkey forward{0x27, true, true, false};        // Ctrl+Shift+Right
    Hotkey showTimeline{0x26, true, false, false};  // Ctrl+Up：手动显示时间轴
    Hotkey hideTimeline{0x28, true, false, false};  // Ctrl+Down：手动收起时间轴
    Hotkey toggleTimeline{0, false, false, false};  // 兼容旧配置：单键切换显示/收起（默认禁用）
};

// 解析热键文本（如 "Ctrl+Shift+Left"、"F7"、"none"）。失败返回 false。
bool ParseHotkey(const std::string& text, Hotkey& out);

// 从 ini 文本解析设置；未知键与非法值写入 warnings（中文），不中断。
Settings ParseSettings(const std::string& iniText, std::vector<std::string>& warnings);

// 热键的可读文本（日志用）。
std::string HotkeyText(const Hotkey& key);

}  // namespace pvseek
