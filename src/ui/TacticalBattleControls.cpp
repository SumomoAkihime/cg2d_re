#include "cg/tactical/TacticalBattleControls.hpp"

#include "WindowRuntimeInternal.hpp"
#include "TacticalBattleWindows.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "cg/platform/LegacyMouse.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/session/ClientSession.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <numbers>
#include <string_view>
#include <tuple>

namespace cg::tactical {
namespace {

constexpr int kCommandWidth = 299;
constexpr int kCommandHeight = 69;
constexpr int kSkillWidth = 241;
constexpr int kSkillHeight = 258;
constexpr int kTimelineRowHeight = 46;

struct Point {
    int x, y;
};

constexpr std::array<Point, 8> kDirections {{
    {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1},
}};

bool ValidCell(int cell)
{
    return cell >= 0 && cell < kBoardCells;
}

Point Grid(int cell)
{
    return {cell % kBoardWidth, cell / kBoardWidth};
}

Point Difference(int origin, int target)
{
    const auto a = Grid(origin);
    const auto b = Grid(target);
    return {b.x - a.x, b.y - a.y};
}

int Distance(Point delta)
{
    return std::max(std::abs(delta.x), std::abs(delta.y));
}

bool Directional(const Area& area)
{
    return area.shape == Shape::Line || area.shape == Shape::Fan;
}

int Direction(Point delta)
{
    return (static_cast<int>(std::round(std::atan2(delta.y, delta.x)
        / (std::numbers::pi / 4.0))) + 8) % 8;
}

bool Contains(const Area& area, Point offset, int direction, int range)
{
    if (area.offsetsByDirection) {
        const auto& offsets = (*area.offsetsByDirection)[direction];
        return std::ranges::find(offsets, std::pair{offset.x, offset.y}) != offsets.end();
    }
    const int squared = offset.x * offset.x + offset.y * offset.y;
    if (area.shape == Shape::Circle) {
        const int diameter = std::max(0, area.diameter - 1);
        return 4 * squared <= diameter * diameter;
    }
    const auto [x, y] = kDirections[direction];
    const int along = offset.x * x + offset.y * y;
    if (along <= 0) {
        return false;
    }
    const int across = offset.x * y - offset.y * x;
    if (area.shape == Shape::Fan) {
        return std::abs(across) <= along && squared <= area.radius * area.radius;
    }
    const int length = std::min(24, area.length > 0 ? area.length : range);
    const int facing = x * x + y * y;
    const int width = std::max(0, area.width - 1);
    return length > 0 && along * along <= length * length * facing
        && 4 * across * across <= width * width * facing;
}

const Unit* FindUnit(const Snapshot& state, int id)
{
    const auto found = std::ranges::find(state.units, id, &Unit::id);
    return found == state.units.end() ? nullptr : &*found;
}

const Skill* FindSkill(const Unit& unit, int tech)
{
    const auto found = std::ranges::find(unit.skills, tech, &Skill::tech);
    return found == unit.skills.end() ? nullptr : &*found;
}

const Prediction* Forecast(const Snapshot& state, ActionChoice choice)
{
    if (!state.preview) {
        return nullptr;
    }
    const Preview& preview = *state.preview;
    switch (choice.kind) {
    case Kind::Wait: return &preview.wait;
    case Kind::Move: return &preview.move;
    case Kind::Attack: return &preview.attack;
    case Kind::Interrupt: return &preview.interrupt;
    case Kind::Skill:
        const auto found = std::ranges::find(preview.skills, choice.tech, &Prediction::tech);
        return found == preview.skills.end() ? nullptr : &*found;
    }
    return nullptr;
}

struct Cost {
    int amount = 0;
    int owner = -1;
    bool known = false;
    bool cp = false;
    bool free = false;
};

template<class Entry>
Cost ReadCost(const Entry& entry)
{
    const bool cp = entry.cpKnown || entry.cp > 0 || entry.cpOwner >= 0;
    return cp ? Cost{entry.cp, entry.cpOwner, entry.cpKnown, true, entry.free}
              : Cost{entry.mp, -1, entry.mpKnown, false, entry.free};
}

bool Affordable(const Cost& cost, const Snapshot& state, const Unit& actor)
{
    if (cost.free || !cost.known) {
        return true;
    }
    if (!cost.cp) {
        return cost.amount <= actor.mp;
    }
    const Unit* owner = cost.owner >= 0 ? FindUnit(state, cost.owner) : &actor;
    return owner != nullptr && cost.amount <= owner->cp;
}

struct Selection {
    Aim aim = Aim::Enemy;
    Recipients recipients = Recipients::Enemy;
    Area area;
    int reach = 0;
    int legacyRadius = 0;
    bool unlimited = false;
    bool move = false;
    bool healing = false;
};

Selection ReadSelection(const Snapshot& state, const Unit& actor, ActionChoice choice)
{
    const auto* forecast = Forecast(state, choice);
    Selection result;
    if (const Skill* skill = FindSkill(actor, choice.tech); choice.kind == Kind::Skill && skill) {
        result = {skill->aim, skill->recipients, skill->area, skill->range,
            skill->radius, skill->unlimitedRange, skill->move, skill->command == 45};
    } else {
        result.reach = choice.kind == Kind::Attack ? actor.range : 0;
        result.move = choice.kind != Kind::Wait;
        result.aim = choice.kind == Kind::Move ? Aim::Ground : Aim::Enemy;
    }
    if (forecast) {
        result.reach = forecast->range;
        result.unlimited = forecast->unlimitedRange;
        if (choice.kind == Kind::Skill) {
            result.aim = forecast->aim;
            result.recipients = forecast->recipients;
            if (forecast->area.fromTemplate) {
                result.area = forecast->area;
            }
        }
    }
    return result;
}

struct Paths {
    std::array<int, kBoardCells> distance, previous;
};

Paths FindPaths(const Snapshot& state, int start, int limit)
{
    Paths paths;
    paths.distance.fill(-1);
    paths.previous.fill(-1);
    auto occupied = state.blocked;
    for (const Unit& unit : state.units) {
        if (unit.hp > 0 && unit.cell != start && ValidCell(unit.cell)) {
            occupied.set(unit.cell);
        }
    }
    std::array<int, kBoardCells> queue {};
    int tail = 1;
    queue[0] = start;
    paths.distance[start] = 0;
    for (int head = 0; head < tail; ++head) {
        const int cell = queue[head];
        const int cost = paths.distance[cell];
        if (cost >= limit) {
            continue;
        }
        const auto [x, y] = Grid(cell);
        for (int ny = std::max(0, y - 1); ny <= std::min(kBoardWidth - 1, y + 1); ++ny) {
            for (int nx = std::max(0, x - 1); nx <= std::min(kBoardWidth - 1, x + 1); ++nx) {
                const int next = ny * kBoardWidth + nx;
                if (paths.distance[next] != -1 || occupied.test(next)) {
                    continue;
                }
                if (nx != x && ny != y
                    && (occupied.test(y * kBoardWidth + nx) || occupied.test(ny * kBoardWidth + x))) {
                    continue;
                }
                paths.distance[next] = cost + 1;
                paths.previous[next] = cell;
                queue[tail++] = next;
            }
        }
    }
    return paths;
}

bool InRange(int origin, int target, const Selection& selection)
{
    const auto delta = Difference(origin, target);
    const bool directional = Directional(selection.area);
    if (directional && delta.x == 0 && delta.y == 0) {
        return false;
    }
    if (selection.unlimited) {
        return true;
    }
    return Distance(delta) <= selection.reach && (!directional
        || Contains(selection.area, delta, Direction(delta), selection.reach));
}

int BestOrigin(const Paths& paths, int start, int target, const Selection& selection)
{
    if (InRange(start, target, selection)) {
        return start;
    }
    int best = -1;
    for (int cell = 0; cell < kBoardCells; ++cell) {
        const int cost = paths.distance[cell];
        if (cost >= 0 && (best < 0 || cost < paths.distance[best]) && InRange(cell, target, selection)) {
            best = cell;
        }
    }
    return best;
}

bool CanInterrupt(const Snapshot& state, int target)
{
    return std::ranges::any_of(state.casts, [target](const Cast& cast) {
        return cast.unit == target && cast.prepare == Preparation::Magic;
    });
}

int UpdateHighlight(Highlight& highlight, const Snapshot& state, const Unit& actor, ActionChoice choice, int hover)
{
    const Selection selection = ReadSelection(state, actor, choice);
    const bool moveOnly = choice.kind == Kind::Move;
    const int limit = selection.move && (!selection.unlimited || Directional(selection.area)) ? state.movement : 0;
    const Paths paths = FindPaths(state, actor.cell, limit);
    highlight.originCell = actor.cell;
    highlight.friendly = selection.aim == Aim::Ally || selection.recipients == Recipients::Ally
        || selection.recipients == Recipients::Self || selection.healing;
    highlight.ground = selection.aim == Aim::Ground;
    for (int cell = 0; cell < kBoardCells; ++cell) {
        if (paths.distance[cell] > 0 && choice.kind != Kind::Interrupt && !selection.unlimited) {
            highlight.movement.set(cell);
        }
    }
    const bool onBoard = ValidCell(hover);
    int target = -1;
    int origin = -1;
    if (onBoard && moveOnly && paths.distance[hover] > 0) {
        target = origin = hover;
    } else if (onBoard && !moveOnly) {
        if (highlight.ground) {
            target = hover;
        } else {
            const auto found = std::ranges::find_if(state.units, [&](const Unit& unit) {
                return unit.hp > 0 && unit.cell == hover
                    && (unit.enemy != actor.enemy) == (selection.aim == Aim::Enemy);
            });
            if (found != state.units.end() && (choice.kind != Kind::Interrupt || CanInterrupt(state, found->id))) {
                target = found->id;
            }
        }
        if (target >= 0) {
            origin = BestOrigin(paths, actor.cell, hover, selection);
        }
    }
    if (origin >= 0) {
        highlight.hoverCell = hover;
        highlight.targetUnit = highlight.ground ? -1 : target;
        highlight.originCell = origin;
        for (int cell = origin; cell >= 0; cell = paths.previous[cell]) {
            highlight.path.push_back(cell);
        }
        std::ranges::reverse(highlight.path);
        if (!moveOnly) {
            const int radius = highlight.ground ? selection.legacyRadius : 0;
            const int reach = selection.unlimited ? kBoardWidth - 1 : selection.reach;
            highlight.area = TacticalAreaCells(selection.area, origin, hover, reach, -1, radius);
            if (highlight.ground) {
                highlight.circleRadius = TacticalCircleRadius(selection.area, radius);
            }
        }
    }
    if (!moveOnly && !selection.unlimited) {
        auto excluded = state.blocked;
        const bool enemyRange = selection.aim == Aim::Enemy && choice.kind != Kind::Interrupt;
        if (enemyRange) {
            for (const Unit& unit : state.units) {
                if (unit.hp > 0 && unit.enemy == actor.enemy && ValidCell(unit.cell)) {
                    excluded.set(unit.cell);
                }
            }
        }
        for (int cell = 0; cell < kBoardCells; ++cell) {
            if (!excluded.test(cell) && (enemyRange ? BestOrigin(paths, actor.cell, cell, selection) >= 0
                : Distance(Difference(highlight.originCell, cell)) <= selection.reach)) {
                highlight.range.set(cell);
            }
        }
    }
    return origin >= 0 ? target : -1;
}

int Remaining(const BattleSession& battle)
{
    const auto now = platform::ReadTickCount64();
    const auto elapsed = now > battle.receivedAtMs ? now - battle.receivedAtMs : 0;
    const int remaining = battle.latest->remaining;
    if (remaining <= 0) {
        return remaining;
    }
    return elapsed >= static_cast<std::uint64_t>(remaining) ? 0 : remaining - static_cast<int>(elapsed);
}

ui::WindowInstance* VisibleNativeWindow(session::ClientSession& session, int id)
{
    auto* window = ui::detail::WindowRuntime_States(session)[id].window;
    return window && !(window->state & 0x8000u) ? window : nullptr;
}

void CloseWindow(session::ClientSession& session, int id)
{
    if (auto* window = VisibleNativeWindow(session, id); window && window->release == ui::detail::ReleaseTacticalWindow) {
        window->state |= 0x8000u;
    }
}

void HideMenus(session::ClientSession& session, ControlsState& controls)
{
    if (controls.commands) {
        CloseWindow(session, ui::WindowId_BattleCommand);
    }
    if (controls.skills) {
        CloseWindow(session, ui::WindowId_Skill);
    }
    controls.commands = controls.skills = false;
}

void PositionMenus(session::ClientSession& session, ControlsState& controls, const Unit& unit)
{
    if (!controls.commands || !VisibleNativeWindow(session, ui::WindowId_BattleCommand)) {
        controls.commands = true;
        ui::detail::OpenTacticalCommands(session, unit);
    }
    const int width = platform::gWindowWidth;
    if (auto* command = VisibleNativeWindow(session, ui::WindowId_BattleCommand)) {
        command->x = std::max(0, width - kCommandWidth);
        command->y = 0;
    }
    if (!controls.skills) {
        return;
    }
    const auto* opened = VisibleNativeWindow(session, ui::WindowId_Skill);
    if (!opened || !ui::detail::IsTacticalSkillWindow(*opened)) {
        ui::detail::OpenTacticalSkills(session);
    }
    if (auto* skills = VisibleNativeWindow(session, ui::WindowId_Skill)) {
        const int rightX = std::max(kTimelineWidth, width - kSkillWidth - 20);
        const int bottom = platform::gWindowHeight - kPartyHeight;
        int x = rightX;
        int y = kCommandHeight + 4;
        if (bottom - y < kSkillHeight + 6 && width - kCommandWidth - 4 - kTimelineWidth >= kSkillWidth) {
            x = width - kCommandWidth - 4 - kSkillWidth;
            y = 4;
        }
        skills->x = std::clamp(x, 0, std::max(0, width - kSkillWidth));
        skills->y = std::clamp(y, 0, std::max(0, bottom - kSkillHeight));
    }
}

void Send(session::ClientSession& session, ControlsState& controls, ActionChoice choice, int target)
{
    if (SubmitAction(session, choice.kind, target, choice.tech)) {
        controls.selection.reset();
        controls.highlight = {};
        controls.ready = false;
        HideMenus(session, controls);
    }
}

struct TimelineEntry {
    const Unit* unit;
    std::uint64_t at, order;
    std::wstring_view mark;
};

std::vector<TimelineEntry> Timeline(const Snapshot& visual, int current, const Prediction* forecast)
{
    std::vector<TimelineEntry> rows;
    for (const Unit& unit : visual.units) {
        if (unit.hp <= 0) {
            continue;
        }
        if (unit.id == visual.active && forecast) {
            rows.push_back({&unit, forecast->timing.at, forecast->timing.order, L"预计再动"});
            if (forecast->timing.releaseAt) {
                rows.push_back({&unit, *forecast->timing.releaseAt, forecast->timing.releaseOrder, L"预计释放"});
            }
            continue;
        }
        const auto cast = std::ranges::find_if(visual.casts, [&](const Cast& entry) {
            return entry.unit == unit.id;
        });
        if (cast != visual.casts.end()) {
            rows.push_back({&unit, cast->releaseAt, cast->releaseOrder,
                cast->prepare == Preparation::Physical ? L"准备完成" : L"咏唱释放"});
            rows.push_back({&unit, cast->nextAt, cast->nextOrder, L"预计术后"});
        } else if (unit.id != current || visual.action) {
            rows.push_back({&unit, unit.timing.at, unit.timing.order, {}});
        }
    }
    std::ranges::sort(rows, {}, [](const TimelineEntry& entry) {
        return std::tuple{entry.at, entry.order, entry.unit->id};
    });
    return rows;
}

void Box(int x, int y, int width, int height, std::uint32_t color)
{
    if (width > 0 && height > 0) {
        render::DrawRectangle(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
            static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), 200, color);
    }
}

void Label(int x, int y, int width, std::wstring_view text, std::int8_t color = 0)
{
    if (width <= 0 || text.empty()) {
        return;
    }
    const std::array<std::int32_t, 4> clip {x, y, x + width, y + 16};
    render::DrawText2_456670(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        0, 12, color, text, 0, &clip);
}

std::wstring DisplayName(const Unit& unit)
{
    return unit.name.empty() ? L"#" + std::to_wstring(unit.id) : unit.name;
}

void Meter(int x, int y, int width, std::wstring_view label, int value, int maximum,
    int graphic, std::uint32_t fill, int spend)
{
    if (width <= 5) {
        return;
    }
    const int barWidth = width - 4;
    const auto toWidth = [&](int units) {
        return maximum > 0 ? static_cast<int>(static_cast<std::int64_t>(barWidth)
            * std::clamp(units, 0, maximum) / maximum) : 0;
    };
    const int used = toWidth(value);
    Box(x, y, width, 13, 0xFF28242Du);
    Box(x + 2, y + 10, barWidth, 2, 0xFF544B47u);
    Box(x + 2, y + 10, used, 2, fill);
    if (graphic > 0) {
        render::GraphicDescriptor16 crop {};
        crop.color = 0xFFFFFFFFu;
        crop.sourceX = -16;
        crop.sourceY = -1;
        crop.sourceHeight = 2;
        crop.clipMode = 1;
        crop.mixFlags = render::GraphicMixFlag_OriginalPalette;
        for (int offset = 0; offset < used; offset += 32) {
            crop.sourceWidth = static_cast<std::int16_t>(std::min(32, used - offset));
            render::DrawGraphic3_520970(x + 2 + offset, y + 10, 201, graphic, 0, 1, 0, &crop);
        }
    }
    if (maximum > 0 && spend > 0) {
        const int after = toWidth(std::max(0, value) - std::min(std::max(0, value), spend));
        if (used > after) {
            render::DrawRectangle(static_cast<std::int16_t>(x + 2 + after), static_cast<std::int16_t>(y + 10),
                static_cast<std::int16_t>(used - after), 2, 202, 0xFFFFCD81u);
        }
        const std::wstring cost = L"-" + std::to_wstring(spend);
        const int costWidth = render::TextMeasure(cost, 12);
        if (width > costWidth + 28) {
            Label(x + width - costWidth - 2, y - 1, costWidth, cost, 4);
            width -= costWidth + 4;
        }
    }
    std::wstring valueText = std::wstring(label) + L" " + std::to_wstring(value);
    if (maximum >= 0) {
        const std::wstring full = valueText + L"/" + std::to_wstring(maximum);
        if (render::TextMeasure(full, 12) <= width - 3) {
            valueText = full;
        }
    }
    Label(x + 2, y - 1, width - 3, valueText, value > 0 ? 0 : 7);
}

void DrawParty(session::ClientSession& session, const Snapshot& visual, int active, const Cost& cost)
{
    constexpr int gap = 4;
    const int width = platform::gWindowWidth;
    const int y = platform::gWindowHeight - kPartyHeight;
    std::vector<const Unit*> party;
    for (const Unit& unit : visual.units) {
        if (!unit.enemy && unit.id == unit.owner) {
            party.push_back(&unit);
        }
    }
    std::ranges::sort(party, {}, &Unit::id);
    const int count = std::min(5, static_cast<int>(party.size()));
    Box(0, y, width, kPartyHeight, 0xF11F1E27u);
    if (count == 0) {
        return;
    }
    const int cardWidth = std::min(218, (width - 12 - (count - 1) * gap) / count);
    const int margin = (width - cardWidth * count - gap * (count - 1)) / 2;
    const int amount = !cost.free && cost.known ? cost.amount : 0;
    const auto* mouse = session.UiFrame().mouse.state.get();
    const int mouseX = mouse ? mouse->mouseX.Peek() : -1;
    const int mouseY = mouse ? mouse->mouseY.Peek() : -1;
    const Unit* hovered = nullptr;
    for (int index = 0; index < count; ++index) {
        const Unit& unit = *party[index];
        const int x = margin + index * (cardWidth + gap);
        const bool overCard = mouseX >= x && mouseX < x + cardWidth && mouseY >= y + 2 && mouseY < y + 98;
        if (overCard) {
            hovered = &unit;
        }
        const bool selected = unit.id == active;
        const int payCp = cost.cp && (cost.owner == unit.id || (cost.owner < 0 && selected)) ? amount : 0;
        Box(x, y + 2, cardWidth, kPartyHeight - 4, selected ? 0xFFC7A66Au : 0xFF756854u);
        Box(x + 1, y + 3, cardWidth - 2, kPartyHeight - 6, selected ? 0xFF443B31u : 0xFF30303Bu);
        Label(x + 5, y + 4, cardWidth - 10, DisplayName(unit), selected ? 4 : (unit.hp > 0 ? 0 : 7));
        Meter(x + 4, y + 20, cardWidth - 8, L"HP", unit.hp, unit.maxHp, 0x3BDF0, 0xFFC45344u, 0);
        Meter(x + 4, y + 34, cardWidth - 8, L"MP", unit.mp, unit.maxMp, 0x3BDEF, 0xFF4E85BDu,
            selected && !cost.cp ? amount : 0);
        Meter(x + 4, y + 48, cardWidth - 8, L"CP", unit.cp, unit.maxCp, 0, 0xFFC1944Fu, payCp);
        const auto pet = std::ranges::find_if(visual.units, [&](const Unit& member) {
            return !member.enemy && member.id != unit.id && member.owner == unit.id;
        });
        if (pet == visual.units.end()) {
            continue;
        }
        if (overCard && mouseY >= y + 63 && mouseY < y + 94) {
            hovered = &*pet;
        }
        const bool petSelected = pet->id == active;
        const int meterWidth = (cardWidth - 11) / 2;
        Box(x + 4, y + 63, cardWidth - 8, 31, petSelected ? 0xFF504538u : 0xFF26262Fu);
        const bool showPetCp = pet->maxCp > 0 && cardWidth >= 78;
        Label(x + 7, y + 64, (showPetCp ? meterWidth : cardWidth - 10),
            L"宠 " + DisplayName(*pet), petSelected ? 4 : (pet->hp > 0 ? 0 : 7));
        if (showPetCp) {
            Meter(x + 7 + meterWidth, y + 64, meterWidth, L"CP", pet->cp, pet->maxCp, 0, 0xFFC1944Fu,
                cost.cp && (cost.owner == pet->id || (cost.owner < 0 && petSelected)) ? amount : 0);
        }
        Meter(x + 5, y + 79, meterWidth, L"HP", pet->hp, pet->maxHp, 0x3BDF0, 0xFFC45344u, 0);
        Meter(x + 7 + meterWidth, y + 79, meterWidth, L"MP", pet->mp, pet->maxMp, 0x3BDEF, 0xFF4E85BDu,
            petSelected && !cost.cp ? amount : 0);
    }
    if (hovered) {
        const auto hint = std::format(L"{}  HP {}/{}  MP {}/{}  CP {}/{}", DisplayName(*hovered),
            hovered->hp, hovered->maxHp, hovered->mp, hovered->maxMp, hovered->cp, hovered->maxCp);
        const int hintWidth = std::min(width - kTimelineWidth - 8, render::TextMeasure(hint, 12) + 12);
        const int hintX = std::max(kTimelineWidth, std::min(mouseX - hintWidth / 2, width - hintWidth - 4));
        Box(hintX, y - 22, hintWidth, 20, 0xEF252129u);
        Label(hintX + 6, y - 20, hintWidth - 12, hint);
    }
}

void DrawTimer(session::ClientSession& session, ControlsState& controls)
{
    auto& battle = session.Tactical();
    if (!battle.latest || battle.submitted || battle.latest->opening || battle.ending) {
        return;
    }
    const auto* unit = FindUnit(*battle.latest, battle.latest->active);
    const int remaining = Remaining(battle);
    if (!unit || unit->enemy || unit->owner != battle.latest->owner || unit->hp <= 0 || remaining <= 0) {
        return;
    }
    const auto seconds = remaining / 1000;
    const bool red = remaining < 10000;
    if (red && seconds < controls.timerSecond) {
        audio::PlaySe_52C450(session, 202, 320);
        controls.timerSecond = seconds;
    }
    const auto digits = std::to_wstring(seconds);
    const int x = (platform::gWindowWidth - 32 * (static_cast<int>(digits.size()) - 1)) / 2;
    for (int i = 0; i < static_cast<int>(digits.size()); ++i) {
        render::DrawGraphic(static_cast<std::int16_t>(x + i * 32),
            static_cast<std::int16_t>(platform::gWindowHeight / 2),
            209, (red ? 0x569A : 0x5690) + digits[i] - L'0', 0, nullptr);
    }
}

} // namespace

std::bitset<kBoardCells> TacticalAreaCells(const Area& area, int origin, int target, int reach,
    int lockedDirection, int legacyRadius)
{
    std::bitset<kBoardCells> cells;
    if (area.shape == Shape::All) {
        return cells.set();
    }
    const bool directional = Directional(area);
    const int anchor = directional ? origin : target;
    if (!ValidCell(anchor) || (!ValidCell(target) && lockedDirection < 0)) {
        return cells;
    }
    if (area.shape == Shape::Single) {
        const int radius = area.fromTemplate ? 0 : legacyRadius;
        for (int cell = 0; cell < kBoardCells; ++cell) {
            if (Distance(Difference(anchor, cell)) <= radius) {
                cells.set(cell);
            }
        }
        return cells;
    }
    int direction = 0;
    if (directional) {
        if (lockedDirection >= 0 && lockedDirection <= 8 && lockedDirection != 4) {
            direction = Direction({lockedDirection % 3 - 1, lockedDirection / 3 - 1});
        } else {
            if (origin == target || !ValidCell(target)) {
                return cells;
            }
            direction = Direction(Difference(origin, target));
        }
    }
    for (int cell = 0; cell < kBoardCells; ++cell) {
        if (Contains(area, Difference(anchor, cell), direction, reach)) {
            cells.set(cell);
        }
    }
    return cells;
}

float TacticalCircleRadius(const Area& area, int legacyRadius)
{
    if (!area.fromTemplate && area.shape == Shape::Single && legacyRadius >= 0) {
        return std::sqrt(2.0f) * static_cast<float>(legacyRadius);
    }
    if (area.shape != Shape::Circle) {
        return -1.0f;
    }
    if (area.diameter > 0 || !area.offsetsByDirection) {
        return static_cast<float>(std::max(0, area.diameter - 1)) * 0.5f;
    }
    int radiusSquared = 0;
    for (const auto& [x, y] : (*area.offsetsByDirection)[0]) {
        radiusSquared = std::max(radiusSquared, x * x + y * y);
    }
    return std::sqrt(static_cast<float>(radiusSquared));
}

const Unit* CommandUnit(session::ClientSession& session)
{
    auto& battle = session.Tactical();
    if (!battle.controls || !battle.controls->ready || !battle.latest || battle.submitted || battle.ending
        || Remaining(battle) == 0) {
        return nullptr;
    }
    const Unit* unit = FindUnit(*battle.latest, battle.latest->active);
    return unit && !unit->enemy && unit->hp > 0 && unit->owner == battle.latest->owner ? unit : nullptr;
}

bool ActionAvailable(session::ClientSession& session, ActionChoice choice)
{
    const auto* actor = CommandUnit(session);
    if (!actor) {
        return false;
    }
    const auto& state = *session.Tactical().latest;
    const auto* forecast = Forecast(state, choice);
    if (state.preview && (!forecast || !forecast->available)) {
        return false;
    }
    if (choice.kind == Kind::Interrupt) {
        return actor->id == actor->owner && actor->maxCp > 0 && forecast
            && Affordable(ReadCost(*forecast), state, *actor);
    }
    if (choice.kind != Kind::Skill) {
        return true;
    }
    const auto* skill = FindSkill(*actor, choice.tech);
    return skill && Affordable(forecast ? ReadCost(*forecast) : ReadCost(*skill), state, *actor);
}

std::wstring SkillCostText(session::ClientSession& session, const Skill& skill)
{
    const auto* forecast = Forecast(*session.Tactical().latest, {Kind::Skill, skill.tech});
    const auto cost = forecast ? ReadCost(*forecast) : ReadCost(skill);
    if (cost.free) {
        return L"无消耗";
    }
    return std::wstring(cost.cp ? L"CP " : L"MP ") + (cost.known ? std::to_wstring(cost.amount) : L"待结算");
}

void ChooseAction(session::ClientSession& session, ActionChoice choice)
{
    if (!ActionAvailable(session, choice)) {
        return;
    }
    auto& controls = *session.Tactical().controls;
    audio::PlaySe_52C450(session, 51, 320);
    if (choice.kind == Kind::Wait) {
        Send(session, controls, choice, -1);
        return;
    }
    const auto& state = *session.Tactical().latest;
    if (ReadSelection(state, *CommandUnit(session), choice).aim == Aim::Automatic) {
        Send(session, controls, choice, -1);
        return;
    }
    controls.selection = choice;
    HideMenus(session, controls);
}

void BackFromSkills(session::ClientSession& session)
{
    auto& controls = *session.Tactical().controls;
    if (controls.skillGroup >= 0) {
        controls.skillGroup = -1;
        controls.skillScroll = 0;
        return;
    }
    CloseWindow(session, ui::WindowId_Skill);
    controls.skills = false;
}

void ToggleSkills(session::ClientSession& session)
{
    const auto* actor = CommandUnit(session);
    if (!actor || actor->skills.empty()) {
        return;
    }
    auto& controls = *session.Tactical().controls;
    if (controls.skills) {
        BackFromSkills(session);
    } else {
        controls.skills = true;
        controls.skillGroup = -1;
        controls.skillScroll = 0;
        PositionMenus(session, controls, *actor);
    }
}

void ResetControls(session::ClientSession& session)
{
    CloseWindow(session, ui::WindowId_BattleCommand);
    CloseWindow(session, ui::WindowId_Skill);
    session.Tactical().controls.reset();
}

void UpdateControls(session::ClientSession& session, bool ready, int hoverCell)
{
    auto& battle = session.Tactical();
    if (!battle.latest) {
        ResetControls(session);
        return;
    }
    const Snapshot& state = *battle.latest;
    if (!battle.controls) {
        battle.controls = std::make_unique<ControlsState>();
    }
    auto& controls = *battle.controls;
    if (controls.lease != state.lease || controls.sequence != state.sequence || controls.active != state.active) {
        HideMenus(session, controls);
        const int timelineScroll = controls.lease == state.lease ? controls.timelineScroll : 0;
        controls = {};
        controls.lease = state.lease;
        controls.sequence = state.sequence;
        controls.active = state.active;
        controls.timelineScroll = timelineScroll;
    }
    controls.ready = ready && !state.opening && Remaining(battle) != 0;
    controls.hoveredAction.reset();
    controls.highlight = {};
    const auto* mouse = session.UiFrame().mouse.state.get();
    const auto edges = platform::ReadSessionMouseEdgeButtons(session);
    if (controls.pointerCaptured
        && (platform::ReadSessionMouseHeldButtons(session) & platform::LegacyMouseButton_Left) == 0) {
        controls.pointerCaptured = false;
    }
    if (mouse) {
        const int x = mouse->mouseX.Peek();
        const int y = mouse->mouseY.Peek();
        if (x >= 0 && x < kTimelineWidth && y >= 0 && y < platform::gWindowHeight - kPartyHeight) {
            const auto delta = std::bit_cast<std::int32_t>(platform::ReadSessionMouseWheelDelta(session));
            controls.timelineScroll = std::clamp(controls.timelineScroll - (delta > 0) + (delta < 0), 0, 40);
        }
        if (ControlsCover(session, x, y)) {
            hoverCell = -1;
            if ((edges & platform::LegacyMouseEdge_LDown) != 0) {
                controls.pointerCaptured = true;
            }
        }
    }
    auto& uiFrame = session.UiFrame();
    const auto clearPress = [&](int key) {
        uiFrame.keyStates[key] &= static_cast<std::uint8_t>(~4u);
    };
    const auto keyPressed = [&](int key) {
        return (platform::ReadSessionKeyState(session, key) & 4u) != 0;
    };
    const auto keyHeld = [&](int key) {
        return (platform::ReadSessionKeyState(session, key) & 2u) != 0;
    };
    const bool typing = !uiFrame.ime.composition.empty() || uiFrame.ime.candidateList != nullptr
        || uiFrame.focusedInput.windowId >= 0
        || (uiFrame.inputState.currentContext && (uiFrame.inputState.currentContext != &uiFrame.native.inputs.chat
            || !uiFrame.native.inputs.chat.empty() || uiFrame.native.pointer.focusedElementData != nullptr));
    if (!battle.ending && !state.opening && !typing
        && !keyHeld(0x10) && !keyHeld(0x11) && !keyHeld(0x12) && keyPressed(0x74)) {
        clearPress(0x74);
        controls.selection.reset();
        controls.skillGroup = -1;
        controls.skillScroll = 0;
        HideMenus(session, controls);
        RequestSync(session);
    }
    const int shortcutMode = ui::detail::WindowRuntime_Settings(session).hotkeyLayoutMode;
    if (keyHeld(0x11) && (shortcutMode == 0 || shortcutMode == 1)) {
        const int skillKey = shortcutMode == 1 ? 'W' : 'E';
        if (keyPressed(skillKey)) {
            clearPress(skillKey);
            if (!typing && !keyHeld(0x10) && !keyHeld(0x12) && !controls.selection) {
                ToggleSkills(session);
            }
        }
        for (const int key : {shortcutMode == 1 ? 'E' : 'R', shortcutMode == 1 ? 'R' : 'A'}) {
            if (keyPressed(key)) {
                clearPress(key);
            }
        }
    }
    const auto* unit = CommandUnit(session);
    if (!unit || !ValidCell(unit->cell)) {
        controls.selection.reset();
        HideMenus(session, controls);
        return;
    }
    if (controls.selection && !ActionAvailable(session, *controls.selection)) {
        controls.skills = controls.selection->kind == Kind::Skill;
        controls.selection.reset();
    }
    const bool escape = !typing && (controls.selection || controls.skills) && keyPressed(0x1B);
    if (escape) {
        clearPress(0x1B);
    }
    if (escape || (edges & platform::LegacyMouseEdge_RDown) != 0) {
        if (controls.selection) {
            controls.skills = controls.selection->kind == Kind::Skill;
            controls.selection.reset();
        } else if (controls.skills) {
            BackFromSkills(session);
        }
    }
    if (!controls.selection) {
        PositionMenus(session, controls, *unit);
        return;
    }
    const auto choice = *controls.selection;
    const int target = UpdateHighlight(controls.highlight, state, *unit, choice, hoverCell);
    if (target >= 0 && (edges & platform::LegacyMouseEdge_LDown) != 0) {
        Send(session, controls, choice, target);
    }
}

bool ControlsCover(session::ClientSession& session, int x, int y)
{
    const auto& controls = session.Tactical().controls;
    return x < kTimelineWidth || y >= platform::gWindowHeight - kPartyHeight
        || (controls && controls->pointerCaptured)
        || std::ranges::any_of(ui::detail::WindowRuntime_Windows(session), [x, y](const auto* window) {
            return window && !(window->state & 0x8000u) && !window->scriptHidden
                && x >= window->x && y >= window->y
                && x < window->x + window->width && y < window->y + window->height;
        });
}

const Highlight& CurrentHighlight(session::ClientSession& session)
{
    static const Highlight empty;
    const auto& controls = session.Tactical().controls;
    return controls ? controls->highlight : empty;
}

bool IsTargeting(session::ClientSession& session)
{
    const auto& controls = session.Tactical().controls;
    return controls && controls->selection.has_value();
}

void DrawControls(session::ClientSession& session, const Snapshot& visual)
{
    auto& battle = session.Tactical();
    auto* controls = battle.controls.get();
    const int bottom = platform::gWindowHeight - kPartyHeight;
    const int current = visual.action ? visual.action->unit : visual.active;
    const Unit* actor = FindUnit(visual, current);
    const Prediction* forecast = nullptr;
    if (controls && controls->ready && battle.latest && visual.sequence == battle.latest->sequence
        && visual.lease == battle.latest->lease && visual.active == battle.latest->active) {
        const auto choice = controls->selection ? controls->selection : controls->hoveredAction;
        if (choice && ActionAvailable(session, *choice)) {
            forecast = Forecast(*battle.latest, *choice);
        }
    }
    Box(0, 0, kTimelineWidth, bottom, 0xF022222Bu);
    Box(kTimelineWidth - 1, 0, 1, bottom, 0xFF79694Fu);
    Label(6, 3, kTimelineWidth - 12, L"AT", 4);
    int y = 20;
    if (actor && !visual.opening) {
        std::wstring_view phase = controls && controls->ready ? L"当前输入" : L"当前行动";
        if (visual.action && visual.action->phase == Phase::Cast) {
            phase = visual.action->prepare == Preparation::Physical ? L"正在准备" : L"正在咏唱";
        } else if (visual.action && visual.action->phase == Phase::Release) {
            phase = L"正在释放";
        }
        Box(3, y, kTimelineWidth - 7, kTimelineRowHeight, 0xFF574A3Cu);
        Label(6, y + 1, kTimelineWidth - 12, DisplayName(*actor), 4);
        Label(6, y + 15, kTimelineWidth - 12, L"AT " + std::to_wstring(visual.now));
        Label(6, y + 29, kTimelineWidth - 12, phase);
        y += kTimelineRowHeight + 2;
    }
    if (!visual.opening) {
        const auto rows = Timeline(visual, current, forecast);
        const int visible = std::max(0, (bottom - y) / kTimelineRowHeight);
        const int scroll = std::clamp(controls ? controls->timelineScroll : 0,
            0, std::max(0, static_cast<int>(rows.size()) - visible));
        if (controls) {
            controls->timelineScroll = scroll;
        }
        for (int index = scroll; index < static_cast<int>(rows.size()) && y + kTimelineRowHeight <= bottom; ++index) {
            const auto& entry = rows[index];
            Box(3, y, kTimelineWidth - 7, kTimelineRowHeight - 1, entry.unit->enemy ? 0xFF43303Au : 0xFF303B48u);
            Label(6, y + 1, kTimelineWidth - 12, DisplayName(*entry.unit), entry.unit->enemy ? 7 : 0);
            const auto timing = L"AT " + std::to_wstring(entry.at);
            Label(6, y + 15, kTimelineWidth - 12, timing);
            Label(6, y + 29, kTimelineWidth - 12, entry.mark, 4);
            y += kTimelineRowHeight;
        }
    }
    DrawParty(session, visual, current, forecast ? ReadCost(*forecast) : Cost{});
    if (controls) {
        DrawTimer(session, *controls);
        if (controls->selection) {
            const auto& highlight = controls->highlight;
            const Unit* target = battle.latest ? FindUnit(*battle.latest, highlight.targetUnit) : nullptr;
            const auto hint = target ? DisplayName(*target)
                : controls->selection->kind == Kind::Move ? L"请选择移动落点"
                : highlight.ground ? L"请选择地面落点" : L"请选择目标";
            Label(kTimelineWidth + 8, bottom - 20, platform::gWindowWidth - kTimelineWidth - 16, hint);
        }
    }
    if (!battle.feedback.empty()) {
        Label(kTimelineWidth + 8, 5, std::max(0, platform::gWindowWidth - kTimelineWidth - kCommandWidth - 16),
            battle.feedback, 4);
    }
}

} // namespace cg::tactical

namespace cg::ui::detail {

void ReleaseTacticalWindow(WindowInstance& window)
{
    // 窗口销毁会保存坐标。战棋的临时停靠位置不写入普通场景的布局。
    const auto& state = WindowRuntime_States(*window.ownerSession)[window.id];
    window.x = state.x;
    window.y = state.y;
}

} // namespace cg::ui::detail
