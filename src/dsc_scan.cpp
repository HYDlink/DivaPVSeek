// DivaPVSeek：DSC 扫描与章节锚点实现。
#include "dsc_scan.h"

#include <algorithm>
#include <array>

namespace pvseek {

namespace {
// DSC TIME 参数单位为 1/100000 秒，乘 10000 得纳秒（与原生 0x2501C0 一致）。
constexpr int64_t kDscTimeToNs = 10000;
constexpr int kMaxRob = 6;  // ROB_ID_MAX

// 扫描时记录的动作相关事件。
struct MotionEvent {
    int64_t timeNs;
    bool isMotion;  // true: SET_MOTION；false: MIKU_DISP
    int rob;
    int value;      // MIKU_DISP 的显示值
    int branch;     // 0 公共，1/2 为 PV_BRANCH_MODE 分支
};

// 计算动作安全点：时刻 t 有 SET_MOTION，且窗口 [t, t+W] 结束时所有在场角色都在窗口内重新 SET_MOTION。
// 分支内的指令按保守规则：显示取并集，SET_MOTION 只有两个分支都有才算。
std::vector<int64_t> FindMotionPoints(const std::vector<MotionEvent>& ev, int64_t windowNs, int& performers) {
    std::array<bool, kMaxRob> seen{};
    for (const MotionEvent& e : ev) seen[e.rob] = true;
    performers = 0;
    for (bool b : seen) performers += b ? 1 : 0;
    std::vector<int64_t> out;
    std::array<bool, kMaxRob> disp;
    disp.fill(true);  // pv_play_data::reset 默认 disp = true
    size_t dispPos = 0;  // 已应用到 disp 的事件位置
    int64_t lastEvaluated = -1;
    for (size_t i = 0; i < ev.size(); ++i) {
        if (!ev[i].isMotion) continue;
        const int64_t t = ev[i].timeNs;
        if (t == lastEvaluated) continue;  // 同一时刻只评估一次
        lastEvaluated = t;
        const int64_t until = t + windowNs;
        // 先把严格早于 t 的显示变化应用到持久状态，再在副本上推进到窗口末尾。
        while (dispPos < ev.size() && ev[dispPos].timeNs < t) {
            const MotionEvent& e = ev[dispPos++];
            if (e.isMotion) continue;
            if (e.branch == 0) disp[e.rob] = e.value != 0;
            else if (e.value != 0) disp[e.rob] = true;
        }
        std::array<bool, kMaxRob> d = disp;
        std::array<bool, kMaxRob> have{}, b1{}, b2{};
        for (size_t k = dispPos; k < ev.size() && ev[k].timeNs <= until; ++k) {
            const MotionEvent& e = ev[k];
            if (e.isMotion) {
                if (e.branch == 0) have[e.rob] = true;
                else if (e.branch == 1) b1[e.rob] = true;
                else b2[e.rob] = true;
            } else if (e.branch == 0) {
                d[e.rob] = e.value != 0;
            } else if (e.value != 0) {
                d[e.rob] = true;
            }
        }
        bool safe = true;
        bool any = false;
        for (int r = 0; r < kMaxRob; ++r) {
            const bool got = have[r] || (b1[r] && b2[r]);
            any = any || got;
            if (seen[r] && d[r] && !got) safe = false;
        }
        if (safe && any && t > 0) out.push_back(t);
    }
    return out;
}
}  // namespace

bool OpcodeTable::Set(int op, int oldParams, int ftParams, const std::string& name) {
    if (op < 0 || op >= kMax || oldParams < 0 || ftParams < 0 || oldParams > 64 || ftParams > 64) {
        return false;
    }
    oldCount[op] = oldParams;
    ftCount[op] = ftParams;
    count = std::max(count, op + 1);
    if (name == "END") opEnd = op;
    else if (name == "TIME") opTime = op;
    else if (name == "CHANGE_FIELD") opChangeField = op;
    else if (name == "PV_END") opPvEnd = op;
    else if (name == "PV_BRANCH_MODE") opBranchMode = op;
    else if (name == "MODE_SELECT") opModeSelect = op;
    else if (name == "MIKU_DISP") opMikuDisp = op;
    else if (name == "SET_MOTION") opSetMotion = op;
    else if (name == "SET_CHARA") opSetChara = op;
    else if (name == "EDIT_MOTION") opEditMotion = op;
    else if (name == "EDIT_MOTION_LOOP") opEditMotionLoop = op;
    else if (name == "EDIT_MOTION_F") opEditMotionF = op;
    else if (name == "EDIT_DISP") opEditDisp = op;
    else if (name == "MOVIE_PLAY") opMoviePlay = op;
    else if (name == "ITEM_ANIM") opItemAnim = op;
    else if (name == "DATA_CAMERA") opDataCamera = op;
    else if (name == "EDIT_CAMERA") opEditCamera = op;
    else if (name == "SET_CAMERA") opSetCamera = op;
    else if (name == "MOVE_CAMERA") opMoveCamera = op;
    return true;
}

bool OpcodeTable::Complete() const {
    return count > 0 && opEnd >= 0 && opTime >= 0 && opChangeField >= 0 && opPvEnd >= 0 && opModeSelect >= 0 &&
           opMikuDisp >= 0 && opSetMotion >= 0 && opBranchMode >= 0;
}

ScanResult ScanDsc(const int32_t* words, size_t capacityWords, const OpcodeTable& table, const ScanOptions& options) {
    ScanResult r;
    if (!words || capacityWords == 0) {
        r.error = "DSC 缓冲为空";
        return r;
    }
    if (!table.Complete()) {
        r.error = "opcode 表不完整";
        return r;
    }
    // 首字为签名（>= 0x10000000）时从下标 1 开始，与 ReDIVA dsc_get_start_position 一致。
    size_t i = (static_cast<uint32_t>(words[0]) >= 0x10000000u) ? 1 : 0;
    int64_t time = 0;
    int branch = 0;
    int currChara = 0;
    std::vector<MotionEvent> events;
    std::vector<int64_t> cameraTimes;
    auto hasCameraNear = [&](int64_t t) -> bool {
        if (!options.requireCameraSync || cameraTimes.empty()) return true;
        auto it = std::lower_bound(cameraTimes.begin(), cameraTimes.end(), t - options.motionWindowNs);
        return it != cameraTimes.end() && *it <= t + options.motionWindowNs;
    };
    auto finish = [&]() {
        r.motionPoints.clear();
        for (int64_t t : FindMotionPoints(events, options.motionWindowNs, r.performers)) {
            if (!hasCameraNear(t)) continue;
            Anchor a{t, AnchorKind::Motion, 0};
            for (const Anchor& c : r.changeFields) {
                if (c.timeNs == t) { a.field = c.field; break; }
            }
            r.motionPoints.push_back(a);
        }
    };
    while (i < capacityWords) {
        const int op = words[i];
        if (op < 0 || op >= table.count) {
            r.error = "未知 opcode " + std::to_string(op) + "，字下标 " + std::to_string(i);
            r.endWord = i;
            return r;
        }
        int params = options.ftFormat ? table.ftCount[op] : table.oldCount[op];
        if (op == table.opModeSelect && options.ftFormat && options.modeSelectShort) {
            params -= 1;
        }
        if (i + 1 + static_cast<size_t>(params) > capacityWords) {
            r.error = "参数越界：opcode " + std::to_string(op) + "，字下标 " + std::to_string(i);
            r.endWord = i;
            return r;
        }
        const int32_t* p = words + i + 1;
        ++r.commands;
        if (op == table.opEnd) {
            r.ok = true;
            r.endWord = i;
            r.lastTimeNs = time;
            finish();
            return r;
        }
        if (op == table.opTime) {
            const int64_t t = static_cast<int64_t>(p[0]) * kDscTimeToNs;
            // TIME 在 DSC 中应单调不减；倒退通常表示长度规则错配，按失败处理。
            if (t < time) {
                r.error = "TIME 倒退：字下标 " + std::to_string(i);
                r.endWord = i;
                return r;
            }
            time = t;
        } else if (op == table.opChangeField) {
            r.changeFields.push_back(Anchor{time, AnchorKind::ChangeField, p[0]});
        } else if (op == table.opPvEnd) {
            if (r.pvEndTimeNs < 0) r.pvEndTimeNs = time;
        } else if (op == table.opBranchMode && params >= 1) {
            branch = (p[0] == 1 || p[0] == 2) ? p[0] : 0;
        } else if ((op == table.opSetMotion || op == table.opMikuDisp) && params >= 2) {
            if (p[0] >= 0 && p[0] < kMaxRob) {
                const bool motion = op == table.opSetMotion;
                if (motion) ++r.setMotions;
                events.push_back(MotionEvent{time, motion, p[0], p[1], branch});
            }
        } else if (op == table.opSetChara && params >= 1) {
            if (p[0] >= 0 && p[0] < kMaxRob) currChara = p[0];
        } else if ((op == table.opEditMotion || op == table.opEditMotionLoop || op == table.opEditMotionF) && params >= 1) {
            if (p[0] >= 0) {
                ++r.editMotions;
                events.push_back(MotionEvent{time, true, currChara, 0, branch});
            }
        } else if (op == table.opEditDisp && params >= 1) {
            events.push_back(MotionEvent{time, false, currChara, p[0] == 1 ? 1 : 0, branch});
        } else if (op == table.opMoviePlay && params >= 1) {
            if (p[0] != 0) ++r.moviePlays;
        } else if (op == table.opItemAnim && params >= 2) {
            if (p[0] >= 0 && p[0] < kMaxRob && p[1] >= 0) {
                const bool exists = std::any_of(r.itemAnimKeys.begin(), r.itemAnimKeys.end(),
                                                [&](const ItemAnimKey& k) { return k.rob == p[0] && k.index == p[1]; });
                if (!exists) r.itemAnimKeys.push_back(ItemAnimKey{p[0], p[1]});
            }
        } else if (op == table.opDataCamera || op == table.opEditCamera || op == table.opSetCamera || op == table.opMoveCamera) {
            if (cameraTimes.empty() || cameraTimes.back() != time) cameraTimes.push_back(time);
        }
        i += 1 + static_cast<size_t>(params);
    }
    r.error = "未遇到 END 即到达缓冲末尾";
    r.endWord = i;
    return r;
}

std::vector<Anchor> BuildAnchors(const std::vector<Anchor>& motionPoints, int64_t endNs, int64_t mergeNs,
                                 int64_t maxGapNs) {
    std::vector<Anchor> base;
    base.push_back(Anchor{0, AnchorKind::Start, 0});
    for (const Anchor& a : motionPoints) {
        if (a.timeNs <= 0) continue;
        if (endNs > 0 && a.timeNs >= endNs) continue;
        if (a.timeNs - base.back().timeNs < mergeNs) continue;  // 过近丢弃（保留较早者，同样安全）
        base.push_back(a);
    }
    if (maxGapNs <= 0 || endNs <= 0) return base;
    std::vector<Anchor> out;
    out.reserve(base.size() + 16);
    const int64_t triggerGap = maxGapNs + maxGapNs / 2;  // 超过 1.5 倍步长时均匀补点
    auto fillGap = [&](int64_t a, int64_t b) {
        const int64_t span = b - a;
        if (span <= triggerGap) return;
        const int64_t segments = (span + maxGapNs - 1) / maxGapNs;
        for (int64_t k = 1; k < segments; ++k) {
            const int64_t t = a + (span * k) / segments;
            if (t > a + mergeNs && t < b - mergeNs && t < endNs) {
                out.push_back(Anchor{t, AnchorKind::Interval, 0});
            }
        }
    };
    for (size_t i = 0; i < base.size(); ++i) {
        out.push_back(base[i]);
        const int64_t nextT = (i + 1 < base.size()) ? base[i + 1].timeNs : endNs;
        fillGap(base[i].timeNs, nextT);
    }
    return out;
}

std::vector<Anchor> MergeSources(const std::vector<Anchor>& a, const std::vector<Anchor>& b) {
    std::vector<Anchor> out(a);
    out.insert(out.end(), b.begin(), b.end());
    std::stable_sort(out.begin(), out.end(), [](const Anchor& x, const Anchor& y) { return x.timeNs < y.timeNs; });
    out.erase(std::unique(out.begin(), out.end(), [](const Anchor& x, const Anchor& y) { return x.timeNs == y.timeNs; }), out.end());
    return out;
}

int64_t ComputeTarget(SeekCommand command, int64_t nowNs, const std::vector<Anchor>& anchors,
                      int64_t prevGraceNs, int64_t stepNs, int64_t endNs, bool exactStep) {
    auto clampEnd = [endNs](int64_t t) {
        if (t < 0) t = 0;
        if (endNs > 0 && t > endNs) return int64_t{-1};
        return t;
    };
    switch (command) {
    case SeekCommand::Restart:
        return 0;
    case SeekCommand::Back: {
        if (exactStep) return clampEnd(nowNs - stepNs);
        // 取不晚于“当前 - 步长”的最近锚点（至少回到 0）。
        int64_t best = 0;
        for (const Anchor& a : anchors) {
            if (a.timeNs <= nowNs - stepNs) best = a.timeNs;
        }
        return best;
    }
    case SeekCommand::Forward: {
        if (exactStep) return clampEnd(nowNs + stepNs);
        // 取不早于“当前 + 步长”的最近锚点。
        for (const Anchor& a : anchors) {
            if (a.timeNs >= nowNs + stepNs) return clampEnd(a.timeNs);
        }
        return -1;
    }
    case SeekCommand::PrevChapter: {
        int64_t best = 0;
        for (const Anchor& a : anchors) {
            if (a.timeNs < nowNs - prevGraceNs) best = a.timeNs;
        }
        return best;
    }
    case SeekCommand::NextChapter: {
        // 0.5 秒容差：刚跳到某章节起点时再按“下一章”不会停在原地。
        for (const Anchor& a : anchors) {
            if (a.timeNs > nowNs + 500'000'000) return clampEnd(a.timeNs);
        }
        return -1;
    }
    default:
        return -1;
    }
}

const char* CommandName(SeekCommand command) {
    switch (command) {
    case SeekCommand::PrevChapter: return "上一章节";
    case SeekCommand::NextChapter: return "下一章节";
    case SeekCommand::Restart: return "回到开头";
    case SeekCommand::Back: return "后退";
    case SeekCommand::Forward: return "前进";
    case SeekCommand::External: return "外部请求";
    case SeekCommand::ShowTimeline: return "显示时间轴";
    case SeekCommand::HideTimeline: return "收起时间轴";
    case SeekCommand::ToggleTimeline: return "显示/收起时间轴";
    default: return "无";
    }
}

}  // namespace pvseek
