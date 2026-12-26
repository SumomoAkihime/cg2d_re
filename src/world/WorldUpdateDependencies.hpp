#pragma once

namespace cg::network { class CgConnection; }
namespace cg::session { class ClientSession; }

#include "cg/platform/LegacyCryptInt.hpp"

#include <cstdint>
#include <string>
// 世界场景调度与交互编排所需的共享声明。

namespace cg::world {

// World::Update@0x51C430 的直接目标声明；保留原地址及调用契约，提供者按所属模块实现。
// 原函数：0x0045F190。
void UpdateCapability3LoginScene_45F190(network::CgConnection& connection); // 原 0x45F190。
// 原函数：0x00464840。
void UpdateCapability4LoginScene_464840(network::CgConnection& connection); // 原 0x464840。
// 原函数：0x00476680。
void DrawChatRangeOverlay_476680(session::ClientSession& session); // 原 [476680,476739)：玩家范围覆盖入队及显示倒计时。
// 原函数：0x0050C870。
void __cdecl HandlePlayerWorldTimeReply_50C870(cg::network::CgConnection& networkConnection, std::int32_t playerValue,
    std::int32_t timeOffset, std::int32_t pathValue,
    std::int32_t adjustment); // GTP01：PudO 校时，持有 category，保留两次时间采样及旧 adjustment 的使用顺序。
// 原函数：0x0050E1A0。
void HandleDirectionalMapEffectsReply_50E1A0(cg::network::CgConnection& networkConnection, std::int32_t mask, std::int32_t value,
    const char* unusedText); // 三效果半字写入后调用既有46E0D0。
// 原函数：0x0050E210。
void HandleNotificationSoundReply_50E210(cg::network::CgConnection& networkConnection, std::int32_t value); // 按九种指定值播放音效，忽略其他值。
// 原函数：0x0050E650。
void HandleMapSceneEffectReply_50E650(cg::network::CgConnection& networkConnection, std::int32_t mode, std::int32_t duration,
    std::int32_t floor, std::int32_t mapX, std::int32_t mapY); // PVfz原序转449700，socket未用。
// 原函数：0x00440B50。
std::int32_t IsObservationSceneTransitionActive_440B50(session::ClientSession& session); // 原当前场景U32闭区间250..252门禁。
// 原快捷按钮与两条键盘路径共用；caller均不消费EAX，复用唯一62B5AC计时槽。
// 原函数：0x00470050。
void RequestDuelWithFacingPlayer_470050(session::ClientSession& session); // 对战请求。
// 原函数：0x00470150。
void RequestSpectateFacingBattle_470150(session::ClientSession& session); // 观战请求，先查地图名单。
// 原函数：0x00470270。
void RequestPartyJoinOrLeave_470270(session::ClientSession& session); // 组队请求，保留跟随分支和静默返回。
// 原函数：0x004703C0。
void RequestFacingPlayerContactCard_4703C0(session::ClientSession& session); // 名片请求，无跟随门禁。
// 原函数：0x004704A0。
void RequestNearbyPlayerTrade_4704A0(session::ClientSession& session); // 交易请求，两格查询均执行。
// 原函数：0x00470670。
void RequestFacingPlayerGuildInvitation_470670(session::ClientSession& session); // 家族邀请，读取同源职级权限低U8。
// 原函数：0x004FA8E0。
void RequestPlayerEmote_4FA8E0(session::ClientSession& session, std::int32_t index); // 既有弃返回调用的动作命令接口。
// 原函数：0x004410E0。
std::int32_t GetActorStatusIconCount_4410E0();                 // 原 [0x4410E0,0x4410E6)，无参返回 17。
// 原 [51D640,51D6E3)：场景地图画入 Back 后复制到 Temp，随后采样渲染时间。
void CaptureMapTilesForTransition_51D640(session::ClientSession& session);

namespace detail {

// 原函数：0x004590E0。
void RenderInput_4590E0(session::ClientSession& session); // 原 World::RenderInput@0x4590E0，已完整还原。
// 原函数：0x00458F40。
void __cdecl UpdatePlayerCountdown_458F40(session::ClientSession& session); // GTP01：同源倒计时旧字段先齐取/持有判负，场景9要求玩家 T*。
// 原函数：0x00458F00。
void __cdecl UpdateDayPeriodPaletteAndTimers_458F00(session::ClientSession& session); // GTP01：类别变化后可选过渡，末尾总推进同源倒计时；原残值 ABI 待。
// 原函数：0x00519EB0。
void __cdecl SetPlayerObjectIndex_519EB0(session::ClientSession& session, std::int32_t value); // GTP01：真实玩家 W32 对象号写回。
// 原函数：0x00455C60。
void ResetTimedMapNotice_455C60(session::ClientSession& session); // 仅清既有62B5B0，不关闭窗口。
// 原函数：0x00455FC0。
void SynchronizeTimedMapNoticeWindow_455FC0(session::ClientSession& session); // 窗口39创建/动画清理父入口，保留额外SE56。
// 原函数：0x00455A90。
std::int32_t IsMapBattleSpectatingAllowed_455A90(); // G05：所有地图允许通过观战地图门禁。
// 原函数：0x004FA8E0。
std::uintptr_t RequestEmoteWithResult_4FA8E0(session::ClientSession& session, std::int32_t index); // 旧随机快捷键需要的原生action地址/完整W32混合返回。
// 原函数：0x004D3170。
void ResetCurrentDialogType_4D3170(session::ClientSession& session); // 原 [0x4D3170,0x4D317B)，重置 0x581800 为 -1。
// 原函数：0x00455BD0。
void InitializeWorldSceneFlags_455BD0(session::ClientSession& session); // GVC01保留有效状态重置，已清理原无消费者槽。
// 原函数：0x00504A30。
void InitializeGameplayNotifications_504A30(session::ClientSession& session); // 原 [0x504A30,0x504A43)，调用 44A090、清两槽。
// 原函数：0x00504100。
void ResetSceneUiState_504100(session::ClientSession& session); // 原 [0x504100,0x504113)，顺序清两槽。
// 原函数：0x0045EBB0。
void ProcessLogoutScene_45EBB0(session::ClientSession& session); // 原 0x45EBB0。
// 原函数：0x0045EEE0。
std::int32_t ProcessLogoutTransition_45EEE0(session::ClientSession& session); // 原45EEE0，场景7过渡初始化/绘制，仅完成时返回1。
// 原函数：0x0045ED80。
void ResetLogoutScene_45ED80(session::ClientSession& session); // 原 [0x45ED80,0x45ED8B)，重置 9A6204。
// 原函数：0x0045ED90。
std::int32_t UpdateLogoutScene_45ED90(session::ClientSession& session); // 原 [0x45ED90,0x45EEDA)，场景 7 请求与展示。
// 原函数：0x0051C7D0。
void DrawNormalScene_51C7D0(session::ClientSession& session); // 原 World::DrawNormalScene@0x51C7D0。
// 原函数：0x0051D5B0。
void* __cdecl PrepareMapTransitionObservationState_51D5B0(session::ClientSession& session); // 原 [0x51D5B0,0x51D63A)；非空链尾返指针，空链 EAX 未定义；46ADA0 透传位型。
// 原函数：0x0051D750。
void CaptureSceneAndSelectEvenVariant_51D750(session::ClientSession& session); // 原 0x51D750；取随机数后清低位，写入完整 W32 变体值。

// 原 0x51FDE0；第三槽保持原 32 位载荷，浮点目标自行解释位模式。
std::int32_t ProcessSceneTransitionEffect_51FDE0(
    session::ClientSession& session, std::int32_t selector, std::int32_t value, std::uint32_t payloadBits,
    bool completionPolledLater = false);
// 51FDE0 原调用均压入三个 W32 槽；新端声明只保留目标实际读取的逻辑参数。
// completeImmediately只跳视觉过程，仍复用各目标原有的正常完成分支。
// 原函数：0x0051D790。
std::int32_t ProcessSceneSlideOut_51D790(
    session::ClientSession& session, std::int32_t index, std::int32_t value, std::uint32_t payloadBits,
    bool completeImmediately);
// 原函数：0x0051E0D0。
std::int32_t ProcessSceneSlideIn_51E0D0(
    session::ClientSession& session, std::int32_t index, std::int32_t value, std::uint32_t payloadBits,
    bool completeImmediately);
// 原函数：0x0051EC10。
std::int32_t ProcessSceneQuadrantTransition_51EC10(
    session::ClientSession& session, std::int32_t index, std::int32_t value, bool completeImmediately);
// 原函数：0x0051EF80。
std::int32_t ProcessSceneRandomTileTransition_51EF80(
    session::ClientSession& session, std::int32_t index, std::int32_t value, std::uint32_t payloadBits,
    bool completeImmediately);
// 原函数：0x0051F610。
std::int32_t ProcessSceneGridScaleTransition_51F610(
    session::ClientSession& session, std::int32_t value, bool completeImmediately);
// 原函数：0x0051F860。
std::int32_t ProcessTopScanlineTransition_51F860(
    session::ClientSession& session, std::int32_t index, std::int32_t value, bool completeImmediately);
// 原函数：0x0051FA70。
std::int32_t ProcessBottomScanlineTransition_51FA70(
    session::ClientSession& session, std::int32_t index, std::int32_t value, bool completeImmediately);
// 原函数：0x0051FC90。
std::int32_t ProcessSceneCenterScanlineTransition_51FC90(
    session::ClientSession& session, std::int32_t index, std::int32_t value, bool completeImmediately);
// 原函数：0x00455C90。
std::int32_t UpdateDisconnectDialog_455C90(session::ClientSession& session); // 原 0x455C90，返回值按任意非零判断。

} // namespace detail

} // namespace cg::world
