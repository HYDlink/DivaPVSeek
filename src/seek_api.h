// DivaPVSeek 对外接口（C ABI，版本 1）。
// 用法：其他 Mod 在 PostInit 之后用 GetModuleHandleW(L"DivaPVSeek.dll") 与 GetProcAddress 取函数；DLL 不存在即视为未安装。
// 所有函数可在任意线程调用，内部只持有微秒级的锁；跳转本身在下一次 pv_game::ctrl 中执行。
// 本头文件可原样复制到其他项目中使用。
#pragma once

#include <stdint.h>

#define PVSEEK_API_VERSION 1u

// 锚点类型。
enum PvSeekAnchorKind {
    PVSEEK_ANCHOR_START = 0,         // PV 开头
    PVSEEK_ANCHOR_MOTION = 1,        // 动作安全点
    PVSEEK_ANCHOR_CHANGE_FIELD = 2,  // 切场点（仅实验 free_seek 时出现）
};

// PvSeek_RequestSeek 的返回值。
enum PvSeekResult {
    PVSEEK_OK = 0,                    // 已排队，下一帧执行
    PVSEEK_QUEUED_UNTIL_RESUME = 1,   // PV 暂停中：已设为暂停选点，继续播放后执行
    PVSEEK_ERR_UNAVAILABLE = -1,      // 当前不可跳转（未加载、游戏类型不在白名单、插件停用等）
    PVSEEK_ERR_NO_TARGET = -2,        // 没有可用锚点
    PVSEEK_ERR_BAD_ARG = -3,          // 参数非法
};

// PvSeek_RequestSeek 的标志。
enum PvSeekRequestFlags {
    PVSEEK_REQUEST_SNAP = 0,   // 吸附到最近的锚点（默认，推荐）
    PVSEEK_REQUEST_EXACT = 1,  // 精确时间；仅当用户开启实验 free_seek 时生效，否则仍吸附
};

// 状态快照。调用方须先把 size 设为 sizeof(PvSeekState)。
typedef struct PvSeekState {
    uint32_t size;
    int32_t available;         // 1：PV 已加载、游戏类型在白名单、可以跳转或选点
    int32_t paused;            // 1：原生暂停或继续倒计时中（跳转会变成暂停选点）
    int32_t busy;              // 1：跳转进行中（两段式等待）
    int64_t nowNs;             // 当前 PV 时间（纳秒）
    int64_t endNs;             // PV 结束时间（纳秒，未知为 0）
    int64_t selectedNs;        // 暂停选点目标（纳秒，无为 -1）
    uint64_t dscHash;          // 当前 DSC 哈希（换曲时变化，可据此重新取锚点）
    int32_t anchorCount;       // 锚点数（含开头）
    int32_t freeSeek;          // 1：用户开启了实验 free_seek
} PvSeekState;

typedef uint32_t (*PvSeek_GetApiVersion_t)(void);
// 返回 1 表示成功；size 不符返回 0。
typedef int32_t (*PvSeek_GetState_t)(PvSeekState* out);
// 写入最多 capacity 个锚点（kinds 可为 NULL），返回锚点总数。
typedef int32_t (*PvSeek_GetAnchors_t)(int64_t* timesNs, int32_t* kinds, int32_t capacity);
// 请求跳转到 targetNs，返回 PvSeekResult。
typedef int32_t (*PvSeek_RequestSeek_t)(int64_t targetNs, uint32_t flags);
// 1：宿主自己绘制时间轴，DivaPVSeek 不再显示提示条与小时间轴；0：恢复。
typedef void (*PvSeek_SetOverlaySuppressed_t)(int32_t suppressed);
