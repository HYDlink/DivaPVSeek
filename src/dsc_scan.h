// DivaPVSeek：DSC 缓冲静态扫描与章节锚点生成（纯逻辑，不依赖游戏进程，可离线单测）。
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pvseek {

// 原生 DSC 定义表在本插件中的投影：按名称解析出关键 opcode，避免硬编码编号。
struct OpcodeTable {
    static constexpr int kMax = 128;
    int count = 0;                       // 有效 opcode 数
    std::array<int, kMax> oldCount{};    // 旧格式参数数
    std::array<int, kMax> ftCount{};     // FT 格式参数数
    int opEnd = -1;
    int opTime = -1;
    int opChangeField = -1;
    int opPvEnd = -1;
    int opBranchMode = -1;
    int opModeSelect = -1;
    int opMikuDisp = -1;
    int opSetMotion = -1;
    int opSetChara = -1;
    int opEditMotion = -1;
    int opEditMotionLoop = -1;
    int opEditMotionF = -1;
    int opEditDisp = -1;
    int opMoviePlay = -1;
    int opItemAnim = -1;
    int opDataCamera = -1;
    int opEditCamera = -1;
    int opSetCamera = -1;
    int opMoveCamera = -1;

    // 按名称登记一个 opcode；返回 false 表示编号越界或参数数异常。
    bool Set(int op, int oldParams, int ftParams, const std::string& name);
    // 检查关键 opcode 是否都已解析。
    bool Complete() const;
};

// 章节锚点类型。
// Start=开头(0s)，Motion=动作安全点，ChangeField=切场点，Interval=长空白段/纯2D视频的均匀兜底刻度。
enum class AnchorKind { Start, Motion, ChangeField, Interval };

// 单个章节锚点。
struct Anchor {
    int64_t timeNs = 0;   // DSC 时间（纳秒）
    AnchorKind kind = AnchorKind::Start;
    int field = 0;        // 同一时刻的 CHANGE_FIELD 参数（无则 0）
};

// DSC 中出现过的 ITEM_ANIM 道具槽位（角色 + 道具索引）。
struct ItemAnimKey {
    int rob = 0;
    int index = 0;
};

// 扫描结果。
struct ScanResult {
    bool ok = false;
    std::string error;            // 失败原因（中文，开发者日志）
    size_t commands = 0;          // 已解析指令数
    size_t endWord = 0;           // 停止位置（字下标）
    int64_t lastTimeNs = 0;       // 最后一个 TIME 值
    int64_t pvEndTimeNs = -1;     // PV_END 所在时间（无则 -1）
    std::vector<Anchor> changeFields;  // 原始 CHANGE_FIELD（文件顺序，时间不减）
    std::vector<Anchor> motionPoints;  // 动作安全点（时间升序，不含 0），field 为同刻 CHANGE_FIELD
    std::vector<ItemAnimKey> itemAnimKeys;  // 去重后的 ITEM_ANIM (rob, index) 列表，跳转后同步道具帧
    size_t setMotions = 0;             // SET_MOTION 条数
    size_t editMotions = 0;            // EDIT_MOTION / EDIT_MOTION_LOOP / EDIT_MOTION_F 条数
    size_t moviePlays = 0;             // MOVIE_PLAY（非 0）条数
    int performers = 0;                // 出现过的角色数
};

// 扫描参数。
struct ScanOptions {
    bool ftFormat = true;         // 使用 FT 参数数
    bool modeSelectShort = false; // MODE_SELECT 少一个参数（游戏类型 >= 5）
    int64_t motionWindowNs = 250'000'000;  // 安全点判定窗口：各角色 SET_MOTION / 镜头重置允许的先后差
    bool requireCameraSync = true;         // 若 DSC 含镜头指令，安全点须在窗口内同时重置镜头（避免长镜头从头播）
};

// 扫描 DSC 缓冲（与 pv_data+0xC 相同的 int32 布局，首字为签名时从下标 1 开始）。
// capacityWords 为可读字数；遇到未知 opcode 或参数越界即失败，不跳过。
ScanResult ScanDsc(const int32_t* words, size_t capacityWords, const OpcodeTable& table, const ScanOptions& options);

// 由候选点生成章节锚点：首个锚点固定为 0；与上一锚点相距不足 mergeNs 的丢弃（保留较早者）；不超过 endNs。
// 当 maxGapNs > 0 时，若任意相邻锚点（或末尾到 endNs）间隔超过 1.5 * maxGapNs，自动按均匀步长（<= maxGapNs）
// 补入 Interval 刻度，兼容纯 2D 视频 PV（如 PV265）或长无切场段落。
std::vector<Anchor> BuildAnchors(const std::vector<Anchor>& motionPoints, int64_t endNs, int64_t mergeNs,
                                 int64_t maxGapNs = 0);

// 跳转命令。
enum class SeekCommand { None, PrevChapter, NextChapter, Restart, Back, Forward, External, ShowTimeline, HideTimeline, ToggleTimeline };  // External：对外接口请求

// 计算跳转目标（纳秒），目标总是锚点（或 0）。nowNs 为当前 PV 时间；
// prevGraceNs 为“刚过章节起点多少时间内按上一章再往前”的宽限；
// Back/Forward 取“当前 -/+ stepNs”之外最近的锚点；endNs 为可跳转上限（<= 0 表示不限）。返回 -1 表示无可跳目标。
// exactStep 为 true 时（实验 free_seek）Back/Forward 直接按秒数跳，不对齐锚点。
int64_t ComputeTarget(SeekCommand command, int64_t nowNs, const std::vector<Anchor>& anchors,
                      int64_t prevGraceNs, int64_t stepNs, int64_t endNs, bool exactStep = false);

// 合并两组锚点源（如动作安全点与 CHANGE_FIELD），按时间排序、同刻去重。
std::vector<Anchor> MergeSources(const std::vector<Anchor>& a, const std::vector<Anchor>& b);

// 命令的中文名（日志用）。
const char* CommandName(SeekCommand command);

}  // namespace pvseek
