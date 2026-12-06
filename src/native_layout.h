// DivaPVSeek：PC 1.03 原生地址与结构偏移（单一事实源）。
// 全部为 RVA（相对 DivaMegaMix.exe 模块基址）。证据与推导见 docs/PHASE1_STATIC_RE.md。
// 来源标记：[自拟] 本项目静态逆向命名；[ReDIVA] 结构语义参考街机版；[RTTI] 游戏自带类名。
#pragma once

#include <cstddef>
#include <cstdint>

namespace pvseek::native {

// ---- 构建身份：不符则关闭全部 Hook 与原生读写 ----
inline constexpr uint32_t kExpectedTimeDateStamp = 1666920875;
inline constexpr uint32_t kExpectedSizeOfImage = 602353664;

// ---- 函数 ----
// [ReDIVA] pv_game::ctrl：int(pv_game*, float delta, int64_t curr_time_ns)，每帧主控。
inline constexpr uintptr_t kPvGameCtrl = 0x241DF0;
// [ReDIVA] pv_game::restart：void(pv_game*, int64_t)，原地重置 PV（练习模式重试同款），并置时钟清零标志。
inline constexpr uintptr_t kPvGameRestart = 0x2436F0;
// [ReDIVA] aet_manager_add_aet_args：uint32_t(const AetArgs*, uint32_t)，创建 2D AET 播放对象；
// AetArgs+0x00 为 scene/aet_id，+0x08 为 layer_name（const char*）。
inline constexpr uintptr_t kAetManagerAddAetArgs = 0x2CA220;

// [自拟，DivaInGameSearch 已核对] const char*()，返回形如 "lang2/cn" 的游戏语言目录；调用前核对 0x239835 处的 call。
inline constexpr uintptr_t kGetLanguageDirectory = 0x2C8D30;
inline constexpr uintptr_t kGetLanguageDirectoryCall = 0x239835;
inline constexpr uint8_t kGetLanguageDirectoryCallBytes[] = {0xE8, 0xF6, 0xF4, 0x08, 0x00};

// ---- 全局 ----
// [自拟] pv_game 静态实例（构造 0x240080）。
inline constexpr uintptr_t kPvGameInstance = 0x12C2330;
// [ReDIVA] struc_14::type 游戏类型（getter 0x27DD90），PC 编号与街机不同；PV 鉴赏推定为 2。
inline constexpr uintptr_t kGameType = 0xDAE930;
// [自拟] 原生 DSC 定义表：24 字节/项（+0 编号，+4 旧格式参数数，+8 FT 参数数，+0x10 名称指针）。
inline constexpr uintptr_t kDscOpcodeTable = 0xDAC350;
inline constexpr size_t kDscOpcodeRecordSize = 24;
inline constexpr size_t kDscOpcodeCount = 107;
// [自拟] 练习上下文持有者指针（非 0 表示存在 GamePracticeArcade/Mix）。仅用于日志。
inline constexpr uintptr_t kPracticeHolder = 0xCC10400;

// ---- pv_game 偏移 ----
inline constexpr size_t kPvGameLoaded = 0x0;          // uint8：已加载（ctrl 入口检查）
inline constexpr size_t kPvGamePvData = 0xC8;         // pv_game_pv_data 内嵌对象
inline constexpr size_t kPvGameEnded = 0x2D17D;       // uint8：结束分支（restart 清零）
inline constexpr size_t kPvGamePauseRequest = 0x2DBE9; // uint8：原生暂停请求（ctrl 每帧复制到 +0x2DBEA）
inline constexpr size_t kPvGamePaused = 0x2DBEA;       // uint8：非 0 时 pv_data::ctrl 不推进（0x24EBF8）
// uint8：选择“继续”后的恢复倒计时进行中（0x242757 置 1，倒计时结束 0x242B92 清零；restart 0x243A95 清零）。
inline constexpr size_t kPvGameResuming = 0x2DBE8;
inline constexpr size_t kSeekFrameCounter = 0x2D2A8;  // int32：跳转请求帧计数（> 0 才处理）
inline constexpr size_t kSeekMuteFade = 0x2D2AC;      // uint8：跳转后静音淡入中
inline constexpr size_t kSeekPending = 0x2D2AD;       // uint8：跳转挂起（ctrl 处理后清零）
inline constexpr size_t kSeekTargetSec = 0x2D2B0;     // float：目标秒数
inline constexpr size_t kSeekFlag2B4 = 0x2D2B4;       // uint8：练习路径同时置 1（语义待查）
inline constexpr size_t kPvGameCurrentTime = 0x2D348; // int64：pv_data::ctrl 返回的当前时间（纳秒）
// [ReDIVA] title_image_state：int32，0 等待 / 1 等待到时 / 2 显示中 / 3 已结束或无标题图。
// restart（0x2438D6）写 0，title_image_ctrl（0x24A409）读、写 2/3。跳转时若原本已显示过则恢复为 3，避免标题图再次出现。
inline constexpr size_t kPvGameTitleImageState = 0x2D3B0;

// ---- pv_game_pv_data 偏移（与 ReDIVA 注释掉的街机布局一致）----
inline constexpr size_t kPvDataInitialized = 0x0;     // uint8
inline constexpr size_t kPvDataPlay = 0x8;            // uint8
inline constexpr size_t kPvDataDscBuffer = 0xC;       // int32[45000]
inline constexpr size_t kPvDataDscCapacity = 45000;
inline constexpr size_t kPvDataCursor = 0x2BF2C;      // int32
inline constexpr size_t kPvDataClockBase = 0x2BF30;   // int64
inline constexpr size_t kPvDataClockOffset = 0x2BF38; // int64
inline constexpr size_t kPvDataCurrTime = 0x2BF40;    // int64 纳秒
inline constexpr size_t kPvDataDscTime = 0x2BFA8;     // int64 纳秒（最近 TIME）
inline constexpr size_t kPvDataMusicPlaying = 0x2BFC1;// uint8
inline constexpr size_t kPvDataFormatFlag = 0x2C4E1;  // uint8：0 旧格式 / 1 FT（长度选择 0x24DC60 的 dl）

// opcode 26（MODE_SELECT）在 FT 格式且游戏类型 >= 5 时少消费一个参数（0x24DC60）。
inline constexpr int kModeSelectShortTypeMin = 5;

}  // namespace pvseek::native
