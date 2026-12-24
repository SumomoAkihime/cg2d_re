#include "cg/ui/GamepadNpcMenu.hpp"

#include "cg/platform/Startup.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/text/Encoding.hpp"
#include "NativeMenuSkin.hpp"
#include "../Yobi/base.hpp"
#include "../world/WorldMapState.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace cg::ui {
namespace {

struct NpcMenu {
    std::uint64_t sessionId = 0;
    std::uint64_t bindingEpoch = 0;
    std::uint64_t requestedAt = 0;
    std::uint32_t token = 0;
    std::uint32_t mapId = 0;
    int floor = 0;
    int x = 0;
    int y = 0;
    int focused = 0;
    bool pending = false;
    std::vector<world::detail::NearbyNpc> choices;
};

NpcMenu gMenu;
std::uint32_t gNextToken = 0;
constexpr std::size_t kMaxNpcChoices = 64;

bool IsCurrent(session::ClientSession& session)
{
    const auto& scene = session.WorldScene();
    return GamepadNpcMenuActive() && session::GetClientHost().CurrentId() == gMenu.sessionId
        && session.TacticalProtocol().bindingEpoch == gMenu.bindingEpoch
        && session.TacticalProtocol().npcDialogueAvailable
        && scene.sceneType == 9 && !session.Tactical().Active()
        && scene.npcDialog.type == -1 && scene.player && scene.player->action && scene.map.crypt
        && scene.map.mapId == gMenu.mapId && scene.map.floor == gMenu.floor
        && scene.map.crypt->playerX.Peek() == gMenu.x && scene.map.crypt->playerY.Peek() == gMenu.y;
}

std::string_view TakeField(std::string_view& text, char separator)
{
    const auto position = text.find(separator);
    const auto field = text.substr(0, position);
    text = position == text.npos ? std::string_view{} : text.substr(position + 1);
    return field;
}

template <typename Integer>
bool ReadInteger(std::string_view text, Integer& value)
{
    if (text.empty()) return false;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

bool ReadNpc(std::string_view entry, world::detail::NearbyNpc& npc)
{
    if (!ReadInteger(TakeField(entry, ','), npc.objectIndex) || npc.objectIndex < 0
        || !ReadInteger(TakeField(entry, ','), npc.x) || !ReadInteger(TakeField(entry, ','), npc.y)
        || entry.empty() || entry.size() > 64 || entry.size() % 2 != 0) return false;
    const auto dx = static_cast<std::int64_t>(npc.x) - gMenu.x;
    const auto dy = static_cast<std::int64_t>(npc.y) - gMenu.y;
    if (dx < -1 || dx > 1 || dy < -1 || dy > 1) return false;
    std::string gbk;
    for (std::size_t i = 0; i < entry.size(); i += 2) {
        unsigned byte = 0;
        const auto end = entry.data() + i + 2;
        const auto parsed = std::from_chars(entry.data() + i, end, byte, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != end || byte < 0x20 || byte == 0x7F) return false;
        gbk.push_back(static_cast<char>(byte));
    }
    npc.name = cg::text::FromGbkWide(gbk);
    return !npc.name.empty();
}

void DrawLabel(int x, int y, int right, int bottom, std::wstring_view label, bool selected)
{
    const std::array<std::int32_t, 4> clip{x, y, right, bottom};
    render::DrawText2_456670(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 5, 12,
        static_cast<std::int8_t>(selected ? 0x80 : 0xFB), label, 0, &clip);
}

} // namespace

bool GamepadNpcMenuActive() noexcept
{
    return gMenu.sessionId != 0;
}

bool OpenGamepadNpcMenu(session::ClientSession& session)
{
    if (++gNextToken == 0) ++gNextToken;
    if (world::detail::RequestNearbyNpcChoices(session, gNextToken) != world::detail::FieldRequestResult::Queued)
        return false;
    const auto& map = session.WorldScene().map;
    gMenu = {};
    gMenu.sessionId = session::GetClientHost().CurrentId();
    gMenu.bindingEpoch = session.TacticalProtocol().bindingEpoch;
    gMenu.requestedAt = platform::ReadTickCount64();
    gMenu.token = gNextToken;
    gMenu.mapId = map.mapId;
    gMenu.floor = map.floor;
    gMenu.x = map.crypt->playerX.Peek();
    gMenu.y = map.crypt->playerY.Peek();
    gMenu.pending = true;
    return true;
}

void ReceiveGamepadNpcChoices(session::ClientSession& session, std::string_view payload)
{
    std::uint32_t token = 0;
    if (!gMenu.pending || !IsCurrent(session) || !ReadInteger(TakeField(payload, '|'), token)
        || token != gMenu.token) return;
    std::vector<world::detail::NearbyNpc> choices;
    while (!payload.empty()) {
        world::detail::NearbyNpc npc{};
        if (choices.size() == kMaxNpcChoices || !ReadNpc(TakeField(payload, '|'), npc)) return;
        if (std::ranges::none_of(choices, [&](const auto& item) { return item.objectIndex == npc.objectIndex; }))
            choices.push_back(std::move(npc));
    }
    std::ranges::sort(choices, {}, [](const auto& npc) {
        return std::tuple{npc.x != gMenu.x || npc.y != gMenu.y, npc.y, npc.x, npc.objectIndex};
    });
    gMenu.choices = std::move(choices);
    gMenu.pending = false;
}

void CloseGamepadNpcMenu() noexcept
{
    gMenu = {};
}

void UpdateGamepadNpcMenu(session::ClientSession& session, int step, bool confirm, bool cancel)
{
    if (cancel || !IsCurrent(session)) {
        CloseGamepadNpcMenu();
        return;
    }
    if (gMenu.choices.empty()) {
        if (!gMenu.pending || platform::ReadTickCount64() - gMenu.requestedAt >= 2000)
            CloseGamepadNpcMenu();
        return;
    }
    const int count = static_cast<int>(gMenu.choices.size());
    gMenu.focused = (gMenu.focused + step + count) % count;
    if (confirm) {
        const auto npc = std::move(gMenu.choices[gMenu.focused]);
        CloseGamepadNpcMenu();
        world::detail::RequestNpcDialogue(session, npc);
    }
}

void DrawGamepadNpcMenu(session::ClientSession& session)
{
    if (!IsCurrent(session)) {
        CloseGamepadNpcMenu();
        return;
    }
    if (gMenu.choices.empty()) return;
    constexpr int margin = 6, inset = 8, rowHeight = 24, footerHeight = 22;
    constexpr std::wstring_view hint = L"A 对话　B 返回";
    const int usableWidth = platform::gWindowWidth - 2 * margin;
    const int usableRows = (platform::gWindowHeight - 2 * margin - 2 * inset - footerHeight) / rowHeight;
    if (usableWidth < 2 * inset + 1 || usableRows < 1) return;
    int labelWidth = render::TextMeasure(hint, 12);
    for (const auto& npc : gMenu.choices)
        labelWidth = std::max(labelWidth, render::TextMeasure(npc.name, 12));
    const int width = std::min({usableWidth, 320, std::max(146, labelWidth + 3 * inset)});
    const int count = static_cast<int>(gMenu.choices.size());
    const int rows = std::min({count, usableRows, 9});
    const int first = std::clamp(gMenu.focused - rows / 2, 0, count - rows);
    const int height = 2 * inset + rows * rowHeight + footerHeight;
    const auto& player = *session.WorldScene().player->action;
    const int x = std::clamp(player.x + 30, margin, platform::gWindowWidth - width - margin);
    const int y = std::clamp(player.y - 36, margin, platform::gWindowHeight - height - margin);

    render::ClearTextQueueTail_456D50(5);
    const auto start = render::gGraphicQueue.count;
    detail::nativeMenuSkin::Panel(x, y, width, height, 0xFF8C6945u, 0xFFF4E4BEu, 225);
    for (int row = 0; row < rows; ++row) {
        const int top = y + inset + row * rowHeight;
        const int index = first + row;
        const bool selected = index == gMenu.focused;
        if (selected)
            detail::nativeMenuSkin::Panel(x + inset, top, width - 2 * inset, rowHeight,
                0xFF18545Au, 0xFF32727Bu, 228);
        DrawLabel(x + inset + 5, top + 5, x + width - inset - 4, top + rowHeight,
            gMenu.choices[index].name, selected);
    }
    const int footer = y + inset + rows * rowHeight;
    DrawLabel(x + inset, footer + 5, x + width - inset, y + height - 2, hint, false);
    render::ClearTextQueueTail_456D50(5);
    render::QueueWindowStackRange(start, render::gGraphicQueue.count, 0x0FFF);
}

} // namespace cg::ui
