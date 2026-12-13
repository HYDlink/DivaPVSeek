// DivaPVSeek：暂停选点、外部请求吸附与时间格式化（纯逻辑，可离线单测）。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "dsc_scan.h"

namespace pvseek {

// 快进后的缓冲期只固定道具帧，时钟恢复后对全场景做最后一次校验。
enum class SeekSync { None, HoldItems, AlignScene };

// 根据原生时钟判断本次回调的同步范围，兼容没有缓冲帧和多帧缓冲。
constexpr SeekSync NextSeekSync(bool pending, int64_t targetNs, int64_t currentNs) {
    if (!pending || targetNs <= 0) return SeekSync::None;
    return currentNs <= 0 ? SeekSync::HoldItems : SeekSync::AlignScene;
}

// 以原生道具启用时间为零点。未启用或尚未开始返回负值，首帧也需要抵消快进增量。
constexpr float ItemFrameAt(int64_t targetNs, int64_t startNs) {
    if (startNs < 0 || targetNs < startNs) return -1.0f;
    return static_cast<float>((targetNs - startNs) / 1e9 * 60.0);
}

// 暂停中按一次热键后的选点结果。
struct SelectionStep {
    enum class Kind { Select, Cancel, NoTarget };
    Kind kind = Kind::NoTarget;
    int64_t targetNs = -1;  // Select 时为新目标
};

// 暂停选点：未选中时以当前时间为起点，已选中时以已选目标为起点继续移动（上一章节不再使用宽限）。
// 若这一步越过了当前位置（从当前之后退回到当前或更早，或反之），视为取消选择、从当前位置继续。
SelectionStep StepSelection(SeekCommand command, int64_t nowNs, bool active, int64_t selectedNs,
                            const std::vector<Anchor>& anchors, int64_t prevGraceNs, int64_t stepNs, int64_t endNs,
                            bool exactStep);

// 外部请求：吸附到距离最近的锚点（相同距离取较早者）；没有锚点时返回 0。
int64_t SnapToNearestAnchor(int64_t targetNs, const std::vector<Anchor>& anchors);

// PV 时间文本：m:ss.s（负数按 0）。
std::string FormatPvTime(int64_t ns);

}  // namespace pvseek
