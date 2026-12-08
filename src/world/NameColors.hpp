#pragma once

#include <cstdint>

namespace cg::session { class ClientSession; }
namespace cg::network { class CgConnection; }
namespace cg::world {

// 玩家面板按当前场景取色：战斗优先使用已同步的本人战位，其他情况沿用nsY低BYTE。
std::uint8_t GetPlayerNameColor(session::ClientSession& session) noexcept;

// NmClV/NmClQ/NmClR v1：EXE原生名色同步，服务端只补发名色，不参与UI绘制。
void ResetNameColorSync(session::ClientSession& session);
void SetNameColorProtocolVersion(session::ClientSession& session, std::int32_t version);
void HandleNameColorReply(network::CgConnection& connection, const char* payload);

// 原始栏位/战位改变时立即作废旧回复；-1表示清除所有宠物栏位或战位。
void InvalidatePetNameColors(session::ClientSession& session, std::int32_t index = -1);
void InvalidateBattleNameColorSlot(session::ClientSession& session, std::int32_t position);
void ResetBattleNameColors(session::ClientSession& session);
void BeginBattleNameColorRoster(session::ClientSession& session);
void CompleteBattleNameColorRoster(session::ClientSession& session);

// 可见窗口/名字绘制调用；每秒最多一次，等待回复时不重复发送。
void PollPetNameColors(session::ClientSession& session);
void PollBattleNameColors(session::ClientSession& session);
// 世界帧统一发送，将同帧的面板刷新和原生数据变化合并。
void UpdateNameColorSync(session::ClientSession& session);

} // namespace cg::world
