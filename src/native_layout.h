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
// [ReDIVA] rob_chara 动作替换、帧与 OPD/皮肤同步（0x24F130 与 SET_MOTION 0x250B23-0x250B85 已核对）：
// replace_rob_motion: uint8(void* rob_chr, uint32 motion_id, float frame, float blend_dur, uint8 blend, uint8 unk, int32 blend_type)
// get_frame: float(void* rob_chr); set_frame: void(void* rob_chr, float frame);
// reset_data / skin_param: void(void* rob_chr, const uint32_t* motion_id, const float* dsc_frame);
// set_motion_step: void(void* rob_chr, float step); pv_expression_array_set_motion: uint8(int64 rob_id, uint32 motion_id)。
inline constexpr uintptr_t kRobCharaReplaceMotion = 0x5082E0;
inline constexpr uintptr_t kRobCharaGetFrame = 0x509FD0;
inline constexpr uintptr_t kRobCharaSetFrame = 0x509FB0;
inline constexpr uintptr_t kRobCharaSetMotionResetData = 0x509EB0;
inline constexpr uintptr_t kRobCharaSetMotionSkinParam = 0x509EC0;
inline constexpr uintptr_t kRobCharaSetMotionStep = 0x509F10;
inline constexpr uintptr_t kPvExpressionSetMotion = 0x4C6110;
// [ReDIVA] 镜头与不连续标记（DATA_CAMERA 0x250FBD-0x250FD1 已核对）：
// set_data_campv: void(uint8* pv_game, int32 id, int32 index, float frame); set_discontinuity2: void()。
inline constexpr uintptr_t kPvGameSetDataCamPv = 0x2491A0;
inline constexpr uintptr_t kCameraSetDiscontinuity = 0x2FC890;
// [ReDIVA] 道具动画（ITMPV，ITEM_ANIM 0x252857 / 0x25291D 已核对）：
// get_data_itmpv_time: int64(uint8* pv_game, int32 rob_id, int32 index)，未启用返回 -1，否则返回启用时的 DSC 纳秒时间；
// set_data_itmpv_req_frame: void(uint8* pv_game, int32 rob_id, int32 index, float frame)，将道具 auth_3d 同步到目标帧。
inline constexpr uintptr_t kPvGameGetDataItmpvTime = 0x249610;
inline constexpr uintptr_t kPvGameSetDataItmpvReqFrame = 0x249670;
// PC 1.03 原生道具表查找（0x249670）和 Handle::get_frame（0x2E1380）。
inline constexpr size_t kItemMaps = 0x2DD10, kItemMapStride = 0x10;
inline constexpr size_t kTreeLeft = 0, kTreeRoot = 8, kTreeRight = 0x10, kTreeNil = 0x19;
inline constexpr size_t kItemKey = 0x20, kItemHandle = 0x28, kItemStart = 0x30;
inline constexpr uintptr_t kAuthGetFrame = 0x2E1380, kScenePool = 0x14AC188;
inline constexpr size_t kSceneStride = 0xC90, kSceneCount = 0x100, kSceneMask = 0x7FFF;
// Scene::ctrl（0x2E0140）先检查加载、启用与父场景，再消费请求或根据帧率控制器增帧。
inline constexpr size_t kSceneId = 4, kSceneEnabled = 8, kSceneFinished = 0xD;
inline constexpr size_t kSceneParent = 0x90, kSceneFrc = 0xB0, kSceneRequest = 0xC0;
inline constexpr size_t kSceneMax = 0xC4, kScenePending = 0xC8, kScenePaused = 0xF8;
inline constexpr size_t kSceneSize = 0x13C, kSceneLoad = 0xC70;
// 层级对象求值 0x2E0468 → 0x2D0E50，节点矩阵计算 0x2D0EA0。
inline constexpr size_t kSceneHrcBegin = 0xB98, kSceneHrcEnd = 0xBA0;
inline constexpr size_t kHrcNodesBegin = 0x58, kHrcNodesEnd = 0x60, kNodeStride = 0x488;
inline constexpr size_t kNodeMatrix = 0x28, kNodeFrame = kNodeMatrix + 0x410;
// [ReDIVA] rndr::Render 后处理槽位 0 复位（0x2448D5-0x2448F1、0x241C21-0x241C3F、0x435BC0 已核对）：
// pv_game::restart 仅复位槽位 1（DSC），未复位槽位 0（auth_3d CameraAuxiliary.saturate / PostProcess.Specular / DOF）；
// 在 pv_606 等由 field light auth_3d 驱动去色/泛白后处理的 PV 中，若未播完即跳转，槽位 0 会残留整曲。
// get_render: void*()；reset_saturate_lock: void(void*)；set_saturate_coef_default: void(void*, int32 index, uint8 lock)；
// set_fade_color_default / set_tone_trans_default: void(void*, int32 index)；enable_dof_set: void(void*, uint8 enable)。
inline constexpr uintptr_t kRenderGet = 0x49F8E0;
inline constexpr uintptr_t kRenderResetSaturateLock = 0x4A0570;
inline constexpr uintptr_t kRenderSetSaturateCoefDefault = 0x4A0580;
inline constexpr uintptr_t kRenderSetFadeColorDefault = 0x4A0690;
inline constexpr uintptr_t kRenderSetToneTransDefault = 0x4A07C0;
inline constexpr uintptr_t kRenderEnableDofSet = 0x49F740;

// [自拟，DivaInGameSearch 已核对] GetInputState：void*(int player)，返回玩家输入状态对象；
// 拦截热键时把 player=0 重定向到 player=1（空输入），避免 Ctrl+Left/Right 穿透到 PV 播放列表切歌。
// 校验 +0x19 处 10 字节（避开其他 Mod 已安装的入口跳板）。
inline constexpr uintptr_t kGetInputState = 0x2AC970;
inline constexpr size_t kGetInputStateSigOffset = 0x19;
inline constexpr uint8_t kGetInputStateSigBytes[] = {0x49, 0x8B, 0x48, 0x08, 0x49, 0x2B, 0x08, 0x48, 0xF7, 0xE9};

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
// [自拟，DivaExtraModuleSets 已核对] PV 播放列表模式标志（uint8，getter 0x1F1990 为 movzx eax, byte ptr [base+0x1133BD0]; ret）。
// pv_game（0x24B142）与 GameWork（0x1F0263）均以该标志判定当前是否处于 PV 播放列表播放与切歌链路。
inline constexpr uintptr_t kPlaylistModeFlag = 0x1133BD0;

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
inline constexpr size_t kPvDataPlayData = 0x2BFD8;    // pv_play_data[6]，步长 0xA0（0x24F17D）
inline constexpr size_t kPvPlayDataSize = 0xA0;
inline constexpr size_t kPvPlayDataRobChara = 0x18;   // rob_chara*（0x24F1B9）
inline constexpr size_t kPvPlayDataDisp = 0x30;       // uint8：角色是否显示（0x250AF9）
inline constexpr size_t kPvDataFormatFlag = 0x2C4E1;  // uint8：0 旧格式 / 1 FT（长度选择 0x24DC60 的 dl）
// SET_MOTION（0x250AB2-0x250AF0）记录每个角色最近一次设置动作的完整参数：
inline constexpr size_t kPvDataLastMotionFlag = 0x2C560;   // uint8[6]：该角色是否已记录动作
inline constexpr size_t kPvDataLastMotionTable = 0x2C568;  // 6 项，步长 0x30
inline constexpr size_t kPvLastMotionEntrySize = 0x30;
inline constexpr size_t kPvLastMotionFrameSpeed = 0x00;    // float
inline constexpr size_t kPvLastMotionId = 0x04;            // uint32
inline constexpr size_t kPvLastMotionFrame = 0x08;         // float
inline constexpr size_t kPvLastMotionDscTime = 0x20;       // int64 纳秒
// DATA_CAMERA（0x250F87-0x250FB6）记录最近一次设置镜头的完整参数：
inline constexpr size_t kPvDataLastCamFlag = 0x2C820;      // uint8：是否启用
inline constexpr size_t kPvDataLastCamId = 0x2C824;        // int32：id (0/1/2)
inline constexpr size_t kPvDataLastCamIndex = 0x2C828;     // int32：index
inline constexpr size_t kPvDataLastCamFrame = 0x2C82C;     // float：frame
inline constexpr size_t kPvDataLastCamDscTime = 0x2C830;   // int64 纳秒

// opcode 26（MODE_SELECT）在 FT 格式且游戏类型 >= 5 时少消费一个参数（0x24DC60）。
inline constexpr int kModeSelectShortTypeMin = 5;

}  // namespace pvseek::native
