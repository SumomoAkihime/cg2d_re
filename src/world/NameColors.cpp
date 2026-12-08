#include "NameColors.hpp"

#include "cg/network/CgConnection.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/session/ClientSession.hpp"

#include <array>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>

namespace cg::world {
namespace name_color_detail {

constexpr std::uint64_t kPollIntervalMs = 1000;
constexpr std::uint64_t kReplyTimeoutMs = 3000;
constexpr std::uint64_t kQueueRetryMs = 250;
constexpr std::uint32_t kMaxRequestToken = 0x7FFFFFFFu;
using Request = WorldSceneRuntimeState::NameColorSyncState::Request;

static void InvalidateRequest(Request& request)
{
    request.token = 0;
    request.nextPollAt = 0;
    request.replyDeadline = 0;
    request.wanted = true;
}

static void PollRequest(Request& request, const std::uint64_t now)
{
    if (request.token != 0 && now < request.replyDeadline) return;
    if (now >= request.nextPollAt) request.wanted = true;
}

static bool ReadInteger(const std::string_view text, std::int32_t& value)
{
    if (text.empty()) return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

static void SendRequest(session::ClientSession& session, Request& request,
    const char kind, const std::uint64_t now)
{
    if (!request.wanted || now < request.nextPollAt) return;
    auto& state = session.WorldScene().nameColorSync;
    state.serial = state.serial >= kMaxRequestToken ? 1u : state.serial + 1u;
    const std::uint32_t token = state.serial;
    const std::string packet = "NmClQ 1," + std::to_string(token) + ',' + kind + '\n';
    auto& connection = session.Connection();
    const auto connectionId = connection.Id();
    const auto result = connection.SendPacket(packet.data(), static_cast<std::uint32_t>(packet.size()));
    // Lua发送观察器可同步关闭/更换连接；不向新连接回写旧请求的状态。
    if (connection.Id() != connectionId || !connection.Active()) return;
    request.nextPollAt = now + (result == network::SendResult::Queued ? kPollIntervalMs : kQueueRetryMs);
    if (result != network::SendResult::Queued) return;
    request.token = token;
    request.replyDeadline = now + kReplyTimeoutMs;
    request.wanted = false;
}

} // namespace name_color_detail

std::uint8_t GetPlayerNameColor(session::ClientSession& session) noexcept
{
    const auto& scene = session.WorldScene();
    const auto position = scene.battle.currentPosition;
    if (scene.sceneType == 10 && position >= 0 && position < 20) {
        const auto color = scene.battle.nameColors[position];
        if (color >= 0) return static_cast<std::uint8_t>(color);
    }
    return static_cast<std::uint8_t>(scene.player->value188);
}

void ResetNameColorSync(session::ClientSession& session)
{
    auto& scene = session.WorldScene();
    scene.nameColorSync = {};
    scene.battle.nameColors.fill(-1);
    if (scene.petRecords) {
        for (auto& pet : *scene.petRecords) {
            pet.nameColor = -1;
            pet.updated510C = 1;
        }
    }
}

void SetNameColorProtocolVersion(session::ClientSession& session, const std::int32_t version)
{
    if (version != 1) {
        ResetNameColorSync(session);
        return;
    }
    auto& state = session.WorldScene().nameColorSync;
    state.enabled = true;
    name_color_detail::InvalidateRequest(state.pets);
    if (state.battleRosterReady) name_color_detail::InvalidateRequest(state.battle);
}

void InvalidatePetNameColors(session::ClientSession& session, const std::int32_t index)
{
    auto& scene = session.WorldScene();
    if (scene.petRecords) {
        for (std::int32_t slot = 0; slot < 5; ++slot) {
            if (index >= 0 && index != slot) continue;
            auto& pet = (*scene.petRecords)[slot];
            pet.nameColor = -1;
            pet.updated510C = 1;
        }
    }
    name_color_detail::InvalidateRequest(scene.nameColorSync.pets);
}

void ResetBattleNameColors(session::ClientSession& session)
{
    auto& scene = session.WorldScene();
    scene.battle.nameColors.fill(-1);
    scene.nameColorSync.battle = {};
    scene.nameColorSync.battleRosterReady = false;
    scene.nameColorSync.battleId = -1;
}

void BeginBattleNameColorRoster(session::ClientSession& session)
{
    auto& scene = session.WorldScene();
    scene.battle.nameColors.fill(-1);
    scene.nameColorSync.battleRosterReady = false;
    name_color_detail::InvalidateRequest(scene.nameColorSync.battle);
}

void CompleteBattleNameColorRoster(session::ClientSession& session)
{
    auto& state = session.WorldScene().nameColorSync;
    state.battleRosterReady = true;
    name_color_detail::InvalidateRequest(state.battle);
}

void InvalidateBattleNameColorSlot(session::ClientSession& session, const std::int32_t position)
{
    if (position < 0 || position >= 20) return;
    auto& scene = session.WorldScene();
    scene.battle.nameColors[position] = -1;
    name_color_detail::InvalidateRequest(scene.nameColorSync.battle);
}

void PollPetNameColors(session::ClientSession& session)
{
    auto& state = session.WorldScene().nameColorSync;
    if (state.enabled) name_color_detail::PollRequest(state.pets, platform::ReadTickCount64());
}

void PollBattleNameColors(session::ClientSession& session)
{
    auto& state = session.WorldScene().nameColorSync;
    if (state.enabled && state.battleRosterReady) {
        name_color_detail::PollRequest(state.battle, platform::ReadTickCount64());
    }
}

void UpdateNameColorSync(session::ClientSession& session)
{
    auto& scene = session.WorldScene();
    auto& state = scene.nameColorSync;
    if (scene.sceneType != 10 && state.battleRosterReady) ResetBattleNameColors(session);
    if (!state.enabled || !session.Connection().Active() || scene.gameplayRepliesSuppressed != 0
        || (scene.sceneType != 9 && scene.sceneType != 10)) return;
    const auto now = platform::ReadTickCount64();
    if (scene.petRecords) name_color_detail::SendRequest(session, state.pets, 'P', now);
    if (scene.sceneType == 10 && state.battleRosterReady) {
        name_color_detail::SendRequest(session, state.battle, 'B', now);
    }
}

void HandleNameColorReply(network::CgConnection& connection, const char* const payload)
{
    if (!payload) return;
    const std::string_view text(payload);
    if (text.empty() || text.size() > 256) return;
    std::array<std::string_view, 24> fields {};
    std::size_t count = 0;
    std::size_t offset = 0;
    for (;;) {
        if (count == fields.size()) return;
        const auto end = text.find(',', offset);
        fields[count++] = text.substr(offset, end == text.npos ? text.size() - offset : end - offset);
        if (end == text.npos) break;
        offset = end + 1;
    }
    if (count < 4 || fields[0] != "1") return;
    const bool pets = fields[2] == "P";
    if ((!pets && fields[2] != "B") || count != (pets ? 9u : 24u)) return;
    std::int32_t token = 0;
    std::int32_t battleId = -1;
    if (!name_color_detail::ReadInteger(fields[1], token) || token <= 0
        || !name_color_detail::ReadInteger(fields[3], battleId)
        || (pets ? battleId != 0 : battleId < -1)) return;
    std::array<std::int16_t, 20> colors {};
    colors.fill(-1);
    for (std::size_t index = 4; index < count; ++index) {
        std::int32_t color = -1;
        if (!name_color_detail::ReadInteger(fields[index], color) || color < -1 || color > 255) return;
        colors[index - 4] = static_cast<std::int16_t>(color);
    }
    auto& session = connection.Owner();
    auto& scene = session.WorldScene();
    auto& state = scene.nameColorSync;
    auto& request = pets ? state.pets : state.battle;
    if (!state.enabled || request.token != static_cast<std::uint32_t>(token)
        || scene.gameplayRepliesSuppressed != 0 || (scene.sceneType != 9 && scene.sceneType != 10)) return;
    if (pets) {
        if (!scene.petRecords) return;
        for (std::size_t slot = 0; slot < 5; ++slot) {
            auto& pet = (*scene.petRecords)[slot];
            const auto color = pet.used != 0 ? colors[slot] : std::int16_t{-1};
            if (pet.nameColor != color) pet.updated510C = 1;
            pet.nameColor = color;
        }
    } else {
        if (scene.sceneType != 10 || !state.battleRosterReady) return;
        if (battleId >= 0 && state.battleId >= 0 && state.battleId != battleId) {
            request.token = 0;
            return;
        }
        if (battleId >= 0) state.battleId = battleId;
        for (std::size_t position = 0; position < colors.size(); ++position) {
            scene.battle.nameColors[position] = battleId >= 0 && scene.battle.entries[position]
                ? colors[position] : std::int16_t{-1};
        }
    }
    request.token = 0;
}

} // namespace cg::world
