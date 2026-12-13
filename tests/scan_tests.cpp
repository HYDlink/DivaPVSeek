// DivaPVSeek 离线单测：设置解析、锚点与目标计算、DSC 扫描（合成用例 + 全量真实 DSC）。
// 用法：PvSeekTests <opcode_table.txt> [DSC 目录 ...]
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <iterator>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "dsc_scan.h"
#include "seek_logic.h"
#include "settings.h"

using namespace pvseek;

namespace {
int g_fail = 0;
int g_pass = 0;

// 断言：失败时打印位置与说明但继续执行。
void Check(bool cond, const char* what, int line) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("失败 第 %d 行：%s\n", line, what);
    }
}
#define CHECK(c) Check((c), #c, __LINE__)

// 读取导出的原生 opcode 表文本。
bool LoadTable(const char* path, OpcodeTable& t) {
    std::ifstream f(path);
    if (!f) return false;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        int op, oldc, ftc;
        std::string name;
        if (!(ss >> op >> oldc >> ftc >> name)) return false;
        if (!t.Set(op, oldc, ftc, name)) return false;
    }
    return t.Complete();
}

// 读取 DSC 文件为 int32 数组。
bool LoadDsc(const std::filesystem::path& p, std::vector<int32_t>& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.size() % 4) return false;
    out.resize(bytes.size() / 4);
    std::memcpy(out.data(), bytes.data(), bytes.size());
    return true;
}

// 设置与热键解析。
void TestSettings() {
    Hotkey k;
    CHECK(ParseHotkey("Ctrl+Shift+Left", k) && k.vk == 0x25 && k.ctrl && k.shift && !k.alt);
    CHECK(ParseHotkey("F7", k) && k.vk == 0x76 && !k.ctrl);
    CHECK(ParseHotkey("none", k) && k.vk == 0);
    CHECK(!ParseHotkey("Ctrl+Nope", k));
    CHECK(!ParseHotkey("Hyper+Left", k));
    std::vector<std::string> warn;
    const Settings s = ParseSettings(
        "\xEF\xBB\xBF; 注释\n[general]\nenabled = 0\nallowed_game_types = 2, 6\nstep_seconds = 5 ; 行尾注释\nbogus = 1\n"
        "max_gap_seconds = 20\nfree_seek = 1\nseek_delay_frames = 3\nlanguage=ja\ntheme = Classic\nui_scale = auto\n"
        "toast_seconds = 2.5\nui_color_output = hdr10\nui_white_nits = 203\noverlay = 0\nshow_on_pause = 1\n[keys]\nshow_timeline = Alt+Up\nhide_timeline = Alt+Down\ntoggle_timeline = Alt+F2\n"
        "[keys]\nnext_chapter = Alt+PageDown\nrestart = what\n",
        warn);
    CHECK(!s.enabled);
    CHECK(s.allowedGameTypes.size() == 2 && s.allowedGameTypes[1] == 6);
    CHECK(s.stepSeconds == 5.0);
    CHECK(s.nextChapter.vk == 0x22 && s.nextChapter.alt && !s.nextChapter.ctrl);
    CHECK(s.restart.vk == 0x24 && s.restart.ctrl);  // 非法值保留默认
    CHECK(warn.size() == 2);  // bogus 与 restart=what；旧键 max_gap_seconds 静默忽略
    CHECK(s.freeSeek && s.seekDelayFrames == 3);
    CHECK(s.theme == "classic" && s.uiScale == 0 && s.toastSeconds == 2.5 && s.uiColorOutput == "hdr10" && s.uiWhiteNits == 203 && !s.overlay && s.showOnPause);
    CHECK(s.showTimeline.vk == 0x26 && s.showTimeline.alt && !s.showTimeline.ctrl);
    CHECK(s.hideTimeline.vk == 0x28 && s.hideTimeline.alt && !s.hideTimeline.ctrl);
    CHECK(s.toggleTimeline.vk == 0x71 && s.toggleTimeline.alt && !s.toggleTimeline.ctrl);
    const Settings def{};
    CHECK(def.allowedGameTypes == std::vector<int>{3});
    CHECK(def.showTimeline.vk == 0x26 && def.showTimeline.ctrl && !def.showTimeline.shift && !def.showTimeline.alt);
    CHECK(def.hideTimeline.vk == 0x28 && def.hideTimeline.ctrl && !def.hideTimeline.shift && !def.hideTimeline.alt);
    CHECK(def.toggleTimeline.vk == 0);
}

// 锚点生成与跳转目标（目标只能是锚点）。
void TestAnchors() {
    const int64_t S = 1'000'000'000;
    std::vector<Anchor> mp = {{10 * S, AnchorKind::Motion, 1}, {10 * S + S / 2, AnchorKind::Motion, 0},
                              {30 * S, AnchorKind::Motion, 0}, {80 * S, AnchorKind::Motion, 4}, {120 * S, AnchorKind::Motion, 0}};
    const auto a = BuildAnchors(mp, 100 * S, S);
    std::vector<int64_t> times;
    for (auto& x : a) times.push_back(x.timeNs / S);
    const std::vector<int64_t> expect = {0, 10, 30, 80};  // 10.5 合并；120 超出结束；不补虚拟锚点
    CHECK(times == expect);
    CHECK(a[0].kind == AnchorKind::Start && a[3].field == 4);
    CHECK(ComputeTarget(SeekCommand::PrevChapter, 31 * S, a, 2 * S, 10 * S, 99 * S) == 10 * S);  // 刚过 30 s 起点
    CHECK(ComputeTarget(SeekCommand::PrevChapter, 33 * S, a, 2 * S, 10 * S, 99 * S) == 30 * S);
    CHECK(ComputeTarget(SeekCommand::PrevChapter, 1 * S, a, 2 * S, 10 * S, 99 * S) == 0);
    CHECK(ComputeTarget(SeekCommand::NextChapter, 30 * S, a, 2 * S, 10 * S, 99 * S) == 80 * S);
    CHECK(ComputeTarget(SeekCommand::NextChapter, 81 * S, a, 2 * S, 10 * S, 99 * S) == -1);
    CHECK(ComputeTarget(SeekCommand::Back, 5 * S, a, 2 * S, 10 * S, 99 * S) == 0);
    CHECK(ComputeTarget(SeekCommand::Back, 45 * S, a, 2 * S, 10 * S, 99 * S) == 30 * S);   // <= 35 的最近锚点
    CHECK(ComputeTarget(SeekCommand::Back, 39 * S, a, 2 * S, 10 * S, 99 * S) == 10 * S);   // 30 > 29，取 10
    CHECK(ComputeTarget(SeekCommand::Forward, 15 * S, a, 2 * S, 10 * S, 99 * S) == 30 * S); // >= 25 的最近锚点
    CHECK(ComputeTarget(SeekCommand::Forward, 25 * S, a, 2 * S, 10 * S, 99 * S) == 80 * S);
    CHECK(ComputeTarget(SeekCommand::Forward, 75 * S, a, 2 * S, 10 * S, 99 * S) == -1);
    CHECK(ComputeTarget(SeekCommand::Restart, 50 * S, a, 2 * S, 10 * S, 99 * S) == 0);
    // 实验 free_seek：前进/后退按精确秒数。
    CHECK(ComputeTarget(SeekCommand::Back, 45 * S, a, 2 * S, 10 * S, 99 * S, true) == 35 * S);
    CHECK(ComputeTarget(SeekCommand::Forward, 95 * S, a, 2 * S, 10 * S, 99 * S, true) == -1);
    const auto m = MergeSources({{10 * S, AnchorKind::Motion, 0}, {30 * S, AnchorKind::Motion, 0}},
                                {{10 * S, AnchorKind::ChangeField, 2}, {20 * S, AnchorKind::ChangeField, 3}});
    CHECK(m.size() == 3 && m[1].timeNs == 20 * S);
}

// 暂停选点、外部吸附与时间格式化。
void TestSelection() {
    const int64_t S = 1'000'000'000;
    const std::vector<Anchor> a = {{0, AnchorKind::Start, 0}, {10 * S, AnchorKind::Motion, 0}, {30 * S, AnchorKind::Motion, 0},
                                   {50 * S, AnchorKind::Motion, 0}, {80 * S, AnchorKind::Motion, 0}};
    using K = SelectionStep::Kind;
    // 当前 40 s：上一章节 → 30；再上一章节（以 30 为起点、无宽限）→ 10
    auto r = StepSelection(SeekCommand::PrevChapter, 40 * S, false, -1, a, 2 * S, 10 * S, 99 * S, false);
    CHECK(r.kind == K::Select && r.targetNs == 30 * S);
    r = StepSelection(SeekCommand::PrevChapter, 40 * S, true, 30 * S, a, 2 * S, 10 * S, 99 * S, false);
    CHECK(r.kind == K::Select && r.targetNs == 10 * S);
    // 已选 30（在当前之前）后按下一章节 → 50 越过当前 40 → 取消
    r = StepSelection(SeekCommand::NextChapter, 40 * S, true, 30 * S, a, 2 * S, 10 * S, 99 * S, false);
    CHECK(r.kind == K::Cancel);
    // 当前 40 下一章节 → 50；再按 → 80；再按 → 无目标
    r = StepSelection(SeekCommand::NextChapter, 40 * S, false, -1, a, 2 * S, 10 * S, 99 * S, false);
    CHECK(r.kind == K::Select && r.targetNs == 50 * S);
    r = StepSelection(SeekCommand::NextChapter, 40 * S, true, 80 * S, a, 2 * S, 10 * S, 99 * S, false);
    CHECK(r.kind == K::NoTarget);
    // 已选 80（在当前之后）按后退 → 50 > 40 仍在之后，继续选；已选 50 再后退 → 30 越过 → 取消
    r = StepSelection(SeekCommand::Back, 40 * S, true, 80 * S, a, 2 * S, 10 * S, 99 * S, false);
    CHECK(r.kind == K::Select && r.targetNs == 50 * S);
    r = StepSelection(SeekCommand::Back, 40 * S, true, 50 * S, a, 2 * S, 10 * S, 99 * S, false);
    CHECK(r.kind == K::Cancel);
    // 回到开头
    r = StepSelection(SeekCommand::Restart, 40 * S, false, -1, a, 2 * S, 10 * S, 99 * S, false);
    CHECK(r.kind == K::Select && r.targetNs == 0);
    CHECK(SnapToNearestAnchor(19 * S, a) == 10 * S);
    CHECK(SnapToNearestAnchor(21 * S, a) == 30 * S);
    CHECK(SnapToNearestAnchor(20 * S, a) == 10 * S);  // 等距取较早者
    CHECK(SnapToNearestAnchor(5 * S, {}) == 0);
    CHECK(FormatPvTime(0) == "0:00.0");
    CHECK(FormatPvTime(83'450'000'000) == "1:23.4");
    CHECK(FormatPvTime(-5) == "0:00.0");
    CHECK(FormatPvTime(3'600'000'000'000) == "60:00.0");
}

// 合成 DSC：校验失败路径与 MODE_SELECT 规则。
void TestSynthetic(const OpcodeTable& t) {
    const int END = t.opEnd, TIME = t.opTime, CF = t.opChangeField, MS = t.opModeSelect;
    std::vector<int32_t> ok = {0x15021718, TIME, 100000, CF, 3, MS, 1, 2, TIME, 200000, CF, 4, END};
    ScanOptions o;
    auto r = ScanDsc(ok.data(), ok.size(), t, o);
    CHECK(r.ok && r.changeFields.size() == 2 && r.changeFields[1].timeNs == 2'000'000'000 && r.changeFields[1].field == 4);
    // 类型 >= 5 时 MODE_SELECT 少一个参数：同一缓冲应在 TIME 位置错位而失败或解析出不同结果。
    std::vector<int32_t> shortMs = {0x15021718, MS, 1, TIME, 300000, END};
    o.modeSelectShort = true;
    r = ScanDsc(shortMs.data(), shortMs.size(), t, o);
    CHECK(r.ok && r.lastTimeNs == 3'000'000'000);
    o.modeSelectShort = false;
    std::vector<int32_t> unknown = {0x15021718, TIME, 1, 999, END};
    CHECK(!ScanDsc(unknown.data(), unknown.size(), t, o).ok);
    std::vector<int32_t> trunc = {0x15021718, TIME};
    CHECK(!ScanDsc(trunc.data(), trunc.size(), t, o).ok);
    std::vector<int32_t> back = {0x15021718, TIME, 5, TIME, 4, END};
    CHECK(!ScanDsc(back.data(), back.size(), t, o).ok);
    std::vector<int32_t> noEnd = {0x15021718, TIME, 5};
    CHECK(!ScanDsc(noEnd.data(), noEnd.size(), t, o).ok);

    // 动作安全点：两个角色在场时，只有两人都在 0.25 秒窗口内 SET_MOTION 的时刻才安全。
    const int DISP = t.opMikuDisp, MOT = t.opSetMotion, BR = t.opBranchMode;
    std::vector<int32_t> duo = {0x15021718,
        TIME, 0, DISP, 0, 1, DISP, 1, 1, MOT, 0, 1, -1, 1000, MOT, 1, 1, -1, 1000,
        TIME, 500000, MOT, 0, 2, -1, 1000,                       // 5 s：只有角色 0 → 不安全
        TIME, 1000000, MOT, 0, 3, -1, 1000, TIME, 1010000, MOT, 1, 3, -1, 1000,  // 10 s / 10.1 s → 安全于 10 s
        TIME, 1500000, DISP, 1, 0, MOT, 0, 4, -1, 1000,           // 15 s：角色 1 隐藏 → 安全
        TIME, 2000000, DISP, 1, 1, MOT, 0, 5, -1, 1000,           // 20 s：角色 1 重新显示但没动作 → 不安全
        TIME, 2500000, BR, 1, MOT, 0, 6, -1, 1000, MOT, 1, 6, -1, 1000,
        BR, 2, MOT, 0, 6, -1, 1000, BR, 0,                        // 25 s：角色 1 只在失败分支有动作 → 不安全
        TIME, 3000000, BR, 1, MOT, 0, 7, -1, 1000, MOT, 1, 7, -1, 1000,
        BR, 2, MOT, 0, 7, -1, 1000, MOT, 1, 7, -1, 1000, BR, 0,   // 30 s：两分支都有 → 安全
        END};
    r = ScanDsc(duo.data(), duo.size(), t, o);
    std::vector<int64_t> mt;
    for (auto& m : r.motionPoints) mt.push_back(m.timeNs / 100'000'000);
    const std::vector<int64_t> expectMt = {100, 150, 300};
    CHECK(r.ok && r.performers == 2 && r.setMotions == 14);
    CHECK(mt == expectMt);
}

// 扫描目录下全部 DSC：必须全部以 END 正常结束。打印 pv_045_normal 的 CHANGE_FIELD 供交叉核对。
void TestRealDir(const OpcodeTable& t, const char* dir) {
    namespace fs = std::filesystem;
    if (!fs::is_directory(dir)) {
        std::printf("跳过（目录不存在）：%s\n", dir);
        return;
    }
    int files = 0, bad = 0, noPoint = 0;
    size_t maxWords = 0, points = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().extension() != ".dsc") continue;
        std::vector<int32_t> w;
        if (!LoadDsc(e.path(), w)) {
            ++bad;
            std::printf("  读取失败 %s\n", e.path().filename().string().c_str());
            continue;
        }
        ++files;
        maxWords = std::max(maxWords, w.size());
        ScanOptions o;
        const auto r = ScanDsc(w.data(), w.size(), t, o);
        if (!r.ok) {
            ++bad;
            std::printf("  扫描失败 %s：%s\n", e.path().filename().string().c_str(), r.error.c_str());
            continue;
        }
        points += r.motionPoints.size();
        if (r.motionPoints.empty()) ++noPoint;
        const std::string fn = e.path().filename().string();
        if (fn == "pv_402_hard.dsc" || fn == "pv_247_hard.dsc" || fn == "pv_642_hard.dsc") {
            const auto an = BuildAnchors(r.motionPoints, r.pvEndTimeNs, 1'000'000'000);
            std::printf("  %s：动作安全点 %zu 个，章节锚点 %zu 个，前几个:", fn.c_str(), r.motionPoints.size(), an.size());
            for (size_t k = 0; k < an.size() && k < 12; ++k) std::printf(" %.3f", an[k].timeNs / 1e9);
            std::printf("\n");
        }
        if (e.path().filename() == "pv_045_normal.dsc") {
            CHECK(r.itemAnimKeys.size() == 1);
            CHECK(!r.itemAnimKeys.empty() && r.itemAnimKeys[0].rob == 0 && r.itemAnimKeys[0].index == 1);
            std::printf("  pv_045_normal：%zu 条指令，CHANGE_FIELD %zu 个，PV_END %.3f s\n  CF:", r.commands, r.changeFields.size(),
                        r.pvEndTimeNs / 1e9);
            for (auto& c : r.changeFields) std::printf(" %.5f/%d", c.timeNs / 1e9, c.field);
            std::printf("\n");
        }
    }
    std::printf("目录 %s：%d 个 DSC，失败 %d，最大 %zu 字（缓冲上限 45000）；动作安全点平均 %.1f 个，无安全点 %d 个\n", dir, files, bad,
                maxWords, files ? static_cast<double>(points) / files : 0.0, noPoint);
    CHECK(files > 0);
    CHECK(bad == 0);
    CHECK(maxWords <= 45000);
}
void TestGapFillAnd2D() {
    // 1. 纯 2D 视频 PV：无动作、无切场，180 秒按 15 秒均匀补出 Interval 刻度。
    const auto a2d = BuildAnchors({}, 180'000'000'000, 1'000'000'000, 15'000'000'000);
    CHECK(a2d.size() == 12);  // 0, 15, 30, ..., 165
    CHECK(a2d.front().kind == AnchorKind::Start && a2d.front().timeNs == 0);
    CHECK(a2d[1].kind == AnchorKind::Interval && a2d[1].timeNs == 15'000'000'000);
    CHECK(a2d.back().kind == AnchorKind::Interval && a2d.back().timeNs == 165'000'000'000);

    // 2. 混合切场与长空白段：仅对超过 1.5*15s 的区间补点。
    std::vector<Anchor> cf = {
        {10'000'000'000, AnchorKind::ChangeField, 1},
        {70'000'000'000, AnchorKind::ChangeField, 2},
        {80'000'000'000, AnchorKind::ChangeField, 3},
    };
    const auto mix = BuildAnchors(cf, 100'000'000'000, 1'000'000'000, 15'000'000'000);
    // 0, 10, (25, 40, 55), 70, 80 -> 共 7 个
    CHECK(mix.size() == 7);
    CHECK(mix[2].kind == AnchorKind::Interval && mix[2].timeNs == 25'000'000'000);
    CHECK(mix[3].kind == AnchorKind::Interval && mix[3].timeNs == 40'000'000'000);
    CHECK(mix[4].kind == AnchorKind::Interval && mix[4].timeNs == 55'000'000'000);
    CHECK(mix[5].kind == AnchorKind::ChangeField && mix[5].timeNs == 70'000'000'000);
}

void TestCameraSyncFilter(const OpcodeTable& t) {
    // 模拟 Hello, Worker：0s 只有 1 条 DATA_CAMERA（长镜头），10s/20s 有 SET_MOTION；
    // 10s 无镜头重置应被过滤，20s 同刻有 DATA_CAMERA 应保留。
    std::vector<int32_t> w;
    auto push = [&](int op, std::initializer_list<int32_t> args) {
        w.push_back(op);
        for (int32_t a : args) w.push_back(a);
    };
    w.push_back(0x14050921);
    push(t.opTime, {0});
    push(t.opDataCamera, {0, 1});
    push(t.opSetMotion, {0, 1, -1, 1000});
    push(t.opTime, {1000000});  // 10s：仅 SET_MOTION，无镜头重置
    push(t.opSetMotion, {0, 2, -1, 1000});
    push(t.opTime, {2000000});  // 20s：SET_MOTION + DATA_CAMERA 同刻重置
    push(t.opDataCamera, {0, 2});
    push(t.opSetMotion, {0, 3, -1, 1000});
    push(t.opTime, {3000000});
    push(t.opPvEnd, {});
    push(t.opEnd, {});

    ScanOptions opt;
    const ScanResult r = ScanDsc(w.data(), w.size(), t, opt);
    CHECK(r.ok);
    CHECK(r.motionPoints.size() == 1);
    CHECK(r.motionPoints[0].timeNs == 20'000'000'000);
}
// 回放 PV045 的实测缓冲增量。原生 Scene 有请求时只定位，无请求时才累加并检查片尾。
void TestItemSeekBuffer() {
    constexpr int64_t start = 3'500'000'000;
    constexpr int64_t target = 104'000'000'000;
    CHECK(ItemFrameAt(target, -1) < 0);
    CHECK(ItemFrameAt(start - 1, start) < 0);
    CHECK(ItemFrameAt(start, start) == 0.0f);
    CHECK(ItemFrameAt(15'866'666'667, start) == 742.0f);
    CHECK(ItemFrameAt(129'766'666'667, start) == 7576.0f);
    CHECK(NextSeekSync(false, target, 0) == SeekSync::None);
    CHECK(NextSeekSync(true, 0, 0) == SeekSync::None);
    CHECK(NextSeekSync(true, target, target) == SeekSync::AlignScene);
    float frame = ItemFrameAt(target, start);
    CHECK(frame == 6030.0f);
    constexpr float jumpDelta = 6244.82f;
    constexpr float size = 11637.0f;
    CHECK(frame + jumpDelta > size);
    bool pending = true;
    for (const int64_t now : {int64_t{0}, target, target + 16'666'667}) {
        const auto sync = NextSeekSync(pending, target, now);
        if (sync == SeekSync::HoldItems) frame = ItemFrameAt(target, start);
        else if (sync == SeekSync::AlignScene) {
            frame = ItemFrameAt(now, start);
            pending = false;
        } else frame += now == 0 ? jumpDelta : 1.0f;
        CHECK(frame < size);
    }
    CHECK(!pending && frame == 6031.0f);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("用法：PvSeekTests <opcode_table.txt> [DSC 目录 ...]\n");
        return 2;
    }
    OpcodeTable t;
    CHECK(LoadTable(argv[1], t));
    TestSettings();
    TestAnchors();
    TestGapFillAnd2D();
    TestSelection();
    TestItemSeekBuffer();
    if (t.Complete()) {
        TestSynthetic(t);
        TestCameraSyncFilter(t);
        for (int i = 2; i < argc; ++i) TestRealDir(t, argv[i]);
    }
    std::printf("通过 %d，失败 %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
