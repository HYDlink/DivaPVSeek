// DivaPVSeek：暂停选点与外部请求的纯逻辑实现。
#include "seek_logic.h"

#include <cstdio>
#include <cstdlib>

namespace pvseek {

SelectionStep StepSelection(SeekCommand command, int64_t nowNs, bool active, int64_t selectedNs,
                            const std::vector<Anchor>& anchors, int64_t prevGraceNs, int64_t stepNs, int64_t endNs,
                            bool exactStep) {
    SelectionStep r;
    const int64_t base = active ? selectedNs : nowNs;
    const int64_t t = ComputeTarget(command, base, anchors, active ? 0 : prevGraceNs, stepNs, endNs, exactStep);
    if (t < 0) return r;
    if (active && ((selectedNs > nowNs && t <= nowNs) || (selectedNs < nowNs && t >= nowNs))) {
        r.kind = SelectionStep::Kind::Cancel;
        return r;
    }
    if (active && t == selectedNs) return r;  // 已在边界上，没有新目标
    r.kind = SelectionStep::Kind::Select;
    r.targetNs = t;
    return r;
}

int64_t SnapToNearestAnchor(int64_t targetNs, const std::vector<Anchor>& anchors) {
    int64_t best = 0;
    int64_t bestDist = -1;
    for (const Anchor& a : anchors) {
        const int64_t d = std::llabs(a.timeNs - targetNs);
        if (bestDist < 0 || d < bestDist) {
            bestDist = d;
            best = a.timeNs;
        }
    }
    return best;
}

std::string FormatPvTime(int64_t ns) {
    if (ns < 0) ns = 0;
    const int64_t tenths = ns / 100'000'000;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%lld:%02lld.%lld", static_cast<long long>(tenths / 600),
                  static_cast<long long>((tenths / 10) % 60), static_cast<long long>(tenths % 10));
    return buf;
}

}  // namespace pvseek
