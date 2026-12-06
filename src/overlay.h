// DivaPVSeek：游戏内提示条与小时间轴（ImGui，独立上下文；绘制走 DML 的 D3DInit/OnFrame）。
#pragma once

#include <d3d11.h>
#include <dxgi.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "dsc_scan.h"

namespace pvseek {

// 提示类型。
enum class ToastKind { None, Jump, Cancelled, NoTarget, NoPoints };

// 每帧交给悬浮层的只读模型（由 pv_game::ctrl 线程发布的快照复制而来）。
struct OverlayModel {
    bool active = false;             // PV 已加载且允许跳转（否则什么都不画）
    bool suppressed = false;         // 外部宿主接管显示
    int64_t nowNs = 0;
    int64_t endNs = 0;
    const std::vector<Anchor>* anchors = nullptr;
    uint64_t toastSerial = 0;        // 每次新提示自增
    ToastKind toastKind = ToastKind::None;
    SeekCommand toastCommand = SeekCommand::None;
    int64_t toastFromNs = 0;
    int64_t toastToNs = 0;
    bool selecting = false;          // 暂停选点中（常驻显示）
    int64_t selectedNs = -1;
    bool pinned = false;             // 固定显示（暂停固定或手动显示），可用鼠标点选
    bool paused = false;             // PV 暂停中：点击/拖动只选点；播放中点击直接跳转（不拖动）
    bool hiddenByUser = false;       // 本次暂停被手动收起：暂停选点也不强制显示
    bool freeSeek = false;           // 实验 free_seek：点选不吸附到锚点
    float previewElapsed = -1;       // 仅离线预览：固定提示已显示的秒数（< 0 表示按真实时间）
    float previewMouseX = -1;        // 仅离线预览：模拟鼠标位于时间轴的比例（0~1，< 0 表示读真实鼠标）
};

// 本帧鼠标操作结果：clicked 时 targetNs 为点选（已吸附）的目标。
struct OverlayResult {
    bool clicked = false;
    int64_t targetNs = -1;
};

// 悬浮层设置。
struct OverlaySettings {
    bool enabled = true;
    float toastSeconds = 1.5f;
    std::string theme = "pearl";
    float uiScale = 0;               // 0 = 按窗口高度自动
    std::string colorOutput = "auto";
    float whiteNits = 0;
};

// 初始化 ImGui 上下文（Init 中调用，不建字体）。log 为中文诊断输出。
void OverlayInit(const std::filesystem::path& home, const std::filesystem::path& game, const OverlaySettings& settings,
                 std::function<void(const std::string&)> log);
// DML 图形初始化。
void OverlayD3DInit(IDXGISwapChain* chain, ID3D11Device* device, ID3D11DeviceContext* context);
// DML 每帧回调：按模型绘制（无可见内容时不开 ImGui 帧）。
// 返回鼠标点选结果；固定显示时安装窗口消息链（保留原链），只在鼠标位于提示条上时吞掉鼠标消息。
OverlayResult OverlayFrame(IDXGISwapChain* chain, const OverlayModel& model);
// 界面语言变化后在下一帧重建字体。
void OverlayRequestFontRebuild();

}  // namespace pvseek
