#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/tactical/TacticalLink.hpp"
#include "cg/tactical/TacticalMovePaths.hpp"
#include "cg/tactical/TacticalSpeciesGeometry.hpp"
#include "cg/tactical/PetTraits.hpp"
#include <windows.h>
#include "cg/tactical/TacticalBattleView.hpp"
#include "cg/tactical/MercenaryAutoBattle.hpp"
#include "MercenaryTacticsSkin.hpp"
#include "cg/tactical/TacticalPreferences.hpp"
#include "ArcaneButtonSkin.hpp"
#include "TacticalPetVisual.hpp"
#include <filesystem>
#include <fstream>
#include "cg/tactical/GamepadSkillBindings.hpp"
#include "cg/platform/GamepadInput.hpp"
#include "cg/tactical/StatusPresentation.hpp"

#include "WindowRuntimeInternal.hpp"
#include "WindowRuntimeState.hpp"
#include "WindowComponents.hpp"
#include "WindowComponentHost.hpp"
#include "../world/PlayerState.hpp"
#include "TacticalBattleWindows.hpp"
#include "TacticalMenuInput.hpp"
#include "ArcaneButtonSkin.hpp"
#include "cg/tactical/TacticalSkillMenu.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "cg/platform/LegacyMouse.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/text/Encoding.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>
#include <map>
#include <numbers>
#include <string_view>
#include <tuple>

namespace cg::tactical {
namespace {

constexpr int kTimelineLeft = 8;
constexpr int kTimelineTop = 8;
constexpr int kTimelineHeadingHeight = 22;

constexpr int kPartyNameHeight = 18;
constexpr int kPartyCardHeight = kPartyNameHeight + 30;
constexpr int kPartyRowGap = 5;
constexpr int kPartyColumnGap = 6;
constexpr int kPartyTopPadding = 4;
constexpr int kPartyBottomPadding = 8;
constexpr int kPartyRowsHeight = 2 * kPartyCardHeight + kPartyRowGap;
constexpr int kPartyMinimumFooter = kPartyTopPadding + kPartyRowsHeight + kPartyBottomPadding;

struct TacticalLayout {
    int footer;
    int timelineWidth;
    int timelineRowHeight;
    int forecastRows;
};

TacticalLayout ReadTacticalLayout() noexcept
{
    const int height = platform::gWindowHeight;
    if (height >= 1080) return {124, 78, 56, 4};
    if (height >= 960) return {116, 70, 48, 4};
    return {kPartyMinimumFooter, 64, 48, 3};
}

int TimelineRight()
{
    return kTimelineLeft + ReadTacticalLayout().timelineWidth;
}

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
    if (area.shape == Shape::Circle) {
        return CircleContainsOffset(std::max(1, area.diameter), offset.x, offset.y, area.extended);
    }
    const int squared = offset.x * offset.x + offset.y * offset.y;
    const auto [x, y] = kDirections[direction];
    const int along = offset.x * x + offset.y * y;
    const int across = offset.x * y - offset.y * x;
    if (area.centeredRow) {
        const int facing = x * x + y * y;
        const int width = std::max(0, area.width - 1);
        return 2 * std::abs(across) <= (area.length - 1) * facing
            && 4 * along * along <= width * width * facing;
    }
    if (along <= 0) {
        return false;
    }
    if (area.shape == Shape::Fan) {
        return std::abs(across) <= along && squared <= area.radius * area.radius;
    }
    const int length = std::min(24, area.length > 0 ? area.length : range);
    const int facing = x * x + y * y;
    const int width = std::max(0, area.width - 1);
    const bool withinLength = area.gridLength ? along <= length * facing : along * along <= length * length * facing;
    return length > 0 && withinLength && 4 * across * across <= width * width * facing;
}

const Skill* FindSkill(const Unit& unit, int tech)
{
    const auto found = std::ranges::find(unit.skills, tech, &Skill::tech);
    return found == unit.skills.end() ? nullptr : &*found;
}

bool UsesOption(Kind kind)
{
    return kind == Kind::Item || kind == Kind::Pet;
}

template<class Option>
const Option* FindOption(const std::optional<std::vector<Option>>& options, int slot)
{
    if (!options) return nullptr;
    const auto found = std::ranges::find(*options, slot, &Option::slot);
    return found == options->end() ? nullptr : &*found;
}

const Prediction* Forecast(const Snapshot& state, ActionChoice choice)
{
    if (!state.preview) {
        return nullptr;
    }
    const Preview& preview = *state.preview;
    switch (choice.kind) {
    case Kind::Wait:
    case Kind::Link:
    case Kind::Item:
    case Kind::Transform:
    case Kind::Pet: return nullptr;
    case Kind::Defend: return preview.defend ? &*preview.defend : nullptr;
    case Kind::Escape: return preview.escape ? &*preview.escape : nullptr;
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
    int moveBonus = 0;
    bool healing = false;
    bool revive = false;
    bool linkedStrike = false;
    int command = -1;
    bool melee = false;
    bool comboAim = false;
};

Selection ReadSelection(const Snapshot& state, const Unit& actor, ActionChoice choice)
{
    Selection result;
    if (choice.kind == Kind::Item) {
        if (const auto* item = FindOption(state.items, choice.tech)) {
            const bool recovery = item->type == ItemKind::Recovery;
            result.aim = recovery ? Aim::Ally : Aim::Enemy;
            result.recipients = recovery ? Recipients::Ally : Recipients::Enemy;
            result.area.shape = item->diameter == 1 ? Shape::Single : Shape::Circle;
            result.area.diameter = item->diameter;
            result.area.fromTemplate = true;
            result.reach = item->range;
            result.move = true;
        }
        return result;
    }
    const auto* forecast = Forecast(state, choice);
    if (const Skill* skill = FindSkill(actor, choice.tech); choice.kind == Kind::Skill && skill) {
        result = {skill->aim, skill->recipients, skill->area, skill->range,
            skill->radius, skill->unlimitedRange, skill->move, skill->moveBonus,
            skill->command == 45 || skill->command == 60, TargetsFallenAlly(*skill), skill->command == kWattackCommand,
            skill->command, skill->melee, skill->comboAim};
    } else {
        result.melee = choice.kind == Kind::Attack && actor.melee;
        result.reach = (choice.kind == Kind::Attack || choice.kind == Kind::Interrupt) ? actor.range : 0;
        result.move = choice.kind == Kind::Move || choice.kind == Kind::Attack || choice.kind == Kind::Interrupt;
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

struct Paths : battle_movement::Paths<kBoardWidth> {
    std::optional<battle_species::Paths<kBoardWidth>> species;

    std::vector<int> path(int to) const {
        return species ? species->path(to) : battle_movement::Paths<kBoardWidth>::path(to);
    }
};

Paths FindPaths(const Snapshot& state, const Unit& actor, int limit, bool allowPassage)
{
    Paths paths;
    auto occupied = state.blocked;
    std::bitset<kBoardCells> friendly, available, bodies;
    const bool pass = allowPassage && actor.size == 1 && actor.speciesTravel == 0;
    for (const Unit& unit : state.units) {
        if (unit.id == actor.id || !EligibleRecipient(unit, false)) continue;
        bodies |= Footprint(unit);
        if (pass && unit.size == 1 && unit.enemy == actor.enemy && !state.blocked.test(unit.cell))
            friendly.set(unit.cell);
    }
    occupied |= bodies;
    std::bitset<kBoardCells> forbidden, transit;
    if (actor.speciesTravel) {
        for (int cell = 0; cell < kBoardCells; ++cell)
            if (!battle_species::traversable(actor.speciesTravel, state.blocked.test(cell),
                    state.lowObstacles.test(cell), bodies.test(cell) && !state.blocked.test(cell))) forbidden.set(cell);
    }
    for (int cell = 0; cell < kBoardCells; ++cell) {
        const auto [x, y] = Grid(cell);
        available.set(cell, CanPlaceFootprint(x, y, actor.size, occupied));
        if (actor.speciesTravel) transit.set(cell, CanPlaceFootprint(x, y, actor.size, forbidden));
    }
    if (actor.speciesTravel) {
        auto& species = paths.species.emplace();
        species.search(actor.cell, limit, actor.speciesTravel, available, transit);
        paths.distance = species.distance;
    } else {
        paths.search(actor.cell, limit, available, friendly);
    }
    return paths;
}

bool InRange(int origin, int originSize, int target, int targetSize, const Selection& selection)
{
    if (!selection.unlimited && FootprintDistance(origin, originSize, target, targetSize) > selection.reach) {
        return false;
    }
    if (selection.comboAim || !Directional(selection.area)) return true;
    if (origin == target) return false;
    if (selection.area.extended && selection.area.shape == Shape::Line) return true;
    if (selection.unlimited && (selection.command != kMagicMissileCommand || selection.area.shape != Shape::Line)) {
        return true;
    }
    if (!selection.unlimited && selection.area.centeredRow) return true;
    const int direction = Direction(Difference(origin, target));
    if (targetSize == 1) return Contains(selection.area, Difference(origin, target), direction, selection.reach);
    const auto cells = Footprint(target, targetSize);
    for (int cell = 0; cell < kBoardCells; ++cell) {
        if (cells.test(cell) && Contains(selection.area, Difference(origin, cell), direction, selection.reach)) {
            return true;
        }
    }
    return false;
}

int BestOrigin(const Paths& paths, int start, int originSize, int target, int targetSize, const Selection& selection)
{
    if (paths.distance[start] < 0) return -1;
    if (InRange(start, originSize, target, targetSize, selection)) return start;
    int best = -1;
    for (int cell = 0; cell < kBoardCells; ++cell) {
        const int cost = paths.distance[cell];
        if (cost >= 0 && (best < 0 || cost < paths.distance[best] ||
                (cost == paths.distance[best] && battle_movement::offsetFromLine<kBoardWidth>(start, target, cell)
                    < battle_movement::offsetFromLine<kBoardWidth>(start, target, best)))
            && InRange(cell, originSize, target, targetSize, selection)) {
            best = cell;
        }
    }
    return best;
}

bool CanInterrupt(const Snapshot& state, int target)
{
    const auto* unit = FindUnit(state, target);
    if (state.statusV2 && unit && unit->mechanicWard) return false;
    return std::ranges::any_of(state.casts, [target](const Cast& cast) {
        return cast.unit == target && cast.prepare == Preparation::Magic;
    });
}

void HighlightCraftSupport(Highlight& highlight, const Snapshot& state, const Unit& actor, int tech)
{
    // 只预告当前站位下可受益的同伴。实伤、已有增益和蓄力期间的变化由服务端结算。
    const Unit* lowest = nullptr;
    for (const auto& unit : state.units) {
        if (unit.id == actor.id || unit.enemy != actor.enemy || !EligibleRecipient(unit, false)
            || FootprintDistance(highlight.originCell, actor.size, unit.cell, unit.size) >
                (tech == kRadiantVerdictTech ? 3 : 1)) continue;
        if (tech == kRadiantVerdictTech) {
            if (unit.hp <= 0 || unit.maxHp <= unit.hp) continue;
            if (!lowest || std::tuple{std::int64_t{unit.hp} * lowest->maxHp, unit.hp - unit.maxHp, unit.id}
                < std::tuple{std::int64_t{lowest->hp} * unit.maxHp, lowest->hp - lowest->maxHp, lowest->id})
                lowest = &unit;
        } else if (tech == kBladeStormTech) {
            highlight.craftSupport.set(unit.id);
        } else if (unit.maxHp > 0 && (!lowest ||
            std::tuple{std::int64_t{unit.hp} * lowest->maxHp, unit.hp, unit.id}
            < std::tuple{std::int64_t{lowest->hp} * unit.maxHp, lowest->hp, lowest->id})) {
            lowest = &unit;
        }
    }
    if (lowest) highlight.craftSupport.set(lowest->id);
}

void HighlightPiercingFist(Highlight& highlight, const Snapshot& state, const Unit& actor, int target, int reach)
{
    const auto picks = PiercingFistTargets(state, actor, target, reach, &highlight.area);
    if (const auto* first = FindUnit(state, picks[0])) {
        highlight.affected |= Footprint(*first);
        highlight.firstStrikeCell = first->cell;
    }
    if (const auto* second = FindUnit(state, picks[1])) {
        highlight.affected |= Footprint(*second);
        highlight.linkedCell = second->cell;
    }
}

std::bitset<kBoardCells> PiercingFistRange(const Snapshot& state, const Unit& actor, int reach)
{
    std::bitset<kBoardCells> result;
    for (const auto& [dx, dy] : kDirections) {
        auto [x, y] = Grid(actor.cell);
        for (int step = 1; step <= (std::min)(reach, 5); ++step) {
            x += dx;
            y += dy;
            if (x < 0 || y < 0 || x >= kBoardWidth || y >= kBoardWidth) break;
            const int cell = y * kBoardWidth + x;
            // 只选择方向，点在障碍后仍可击中障碍前的敌人。
            if (step == 1 && PiercingFistTargets(state, actor, cell, reach)[0] < 0) break;
            result.set(cell);
        }
    }
    return result;
}

void HighlightPincerAlly(Highlight& highlight, const Snapshot& state, const Unit& actor, const Unit& enemy)
{
    const auto delta = Difference(highlight.originCell, enemy.cell);
    const int dx = std::clamp(delta.x, -1, 1), dy = std::clamp(delta.y, -1, 1);
    if (dx == 0 && dy == 0) return;
    const auto cells = Footprint(enemy);
    auto [x, y] = Grid(highlight.originCell);
    for (int step = 1; step <= enemy.size + 1; ++step) {
        x += dx;
        y += dy;
        if (x < 0 || y < 0 || x >= kBoardWidth || y >= kBoardWidth) return;
        const int cell = y * kBoardWidth + x;
        if (state.blocked.test(cell)) return;
        if (cells.test(cell)) continue;
        if (step == 1) return;
        for (const auto& member : state.units) {
            if (member.id != actor.id && member.enemy == actor.enemy && EligibleRecipient(member, false)
                && Footprint(member).test(cell)) highlight.craftSupport.set(member.id);
        }
        return;
    }
}

const Skill* SpiracleVolley(const Unit& actor, ActionChoice choice)
{
    const auto* skill = choice.kind == Kind::Skill ? FindSkill(actor, choice.tech) : nullptr;
    return skill && skill->shotsMin > 0 ? skill : nullptr;
}

void HighlightVolley(Highlight& highlight, const Snapshot& state, const Unit& actor, const Skill& skill)
{
    int count = 0;
    for (const auto& unit : state.units) {
        if (unit.enemy == actor.enemy || unit.projectileBlocked || !EligibleRecipient(unit, false)) continue;
        const auto occupied = Footprint(unit);
        if ((occupied & highlight.area).none()) continue;
        ++count;
        if (unit.id == highlight.targetUnit) highlight.guaranteed |= occupied;
        else if (skill.shotsMax > 1) highlight.possible |= occupied;
    }
    const bool repeat = IsBowVolleyTech(skill.tech);
    highlight.shotsMin = repeat ? skill.shotsMin : std::min(skill.shotsMin, count);
    highlight.shotsMax = repeat ? skill.shotsMax : std::min(skill.shotsMax, count);
    highlight.minimumVolleyTargets = MinimumVolleyTargets(skill.tech, highlight.shotsMin, count);
    if (highlight.minimumVolleyTargets == count) {
        highlight.guaranteed |= highlight.possible;
        highlight.possible.reset();
    }
    highlight.affected = highlight.guaranteed | highlight.possible;
}

constexpr std::array<std::wstring_view, 6> kSpeciesShapes{
    L"单体", L"横扫", L"贯穿", L"十字溅射", L"周身", L"扇形"};
constexpr std::array<std::wstring_view, 6> kSpeciesTravel{
    L"步行", L"飞行", L"漂浮", L"灵体", L"跳跃", L"钻地"};
constexpr std::array<std::wstring_view, 6> kSpeciesPassage{
    L"", L"越过低障和单位", L"越过低障", L"穿过墙壁和单位", L"越过一格低障或单位", L"穿过至多两格墙壁或单位"};
constexpr std::array<int, 6> kSpeciesSecondaryPct{0, 60, 70, 50, 45, 50};

void HighlightSpeciesAttack(Highlight& highlight, const Snapshot& state, const Unit& actor, const Unit& target)
{
    highlight.areaCenter = target.cell;
    highlight.targetCells = Footprint(target);
    highlight.area = highlight.targetCells;
    for (int cell = 0; cell < kBoardCells; ++cell)
        if (battle_species::covers<kBoardWidth>(actor.speciesShape, highlight.originCell, target.cell, cell))
            highlight.area.set(cell);
    highlight.affected.reset();
    highlight.shotsMax = 0;
    for (const auto& candidate : state.units) {
        if (candidate.enemy == actor.enemy || !EligibleRecipient(candidate, false)) continue;
        const auto cells = Footprint(candidate);
        if ((cells & highlight.area).none()) continue;
        ++highlight.shotsMax;
        highlight.affected |= cells;
    }
    highlight.guaranteed = highlight.affected;
}

void HighlightKnife(Highlight& highlight, const Snapshot& state, const Unit& actor, int reach)
{
    highlight.guaranteed = highlight.targetCells;
    highlight.shotsMax = 1;
    const auto [dx, dy] = kDirections[Direction(Difference(highlight.originCell, highlight.areaCenter))];
    auto [x, y] = Grid(highlight.areaCenter);
    for (int step = 1; step < kBoardWidth; ++step) {
        x += dx;
        y += dy;
        if (x < 0 || y < 0 || x >= kBoardWidth || y >= kBoardWidth) break;
        const int cell = y * kBoardWidth + x;
        if (FootprintDistance(highlight.originCell, actor.size, cell, 1) > reach) break;
        const Unit* second = nullptr;
        for (const auto& unit : state.units) {
            if (unit.id == highlight.targetUnit || unit.enemy == actor.enemy || unit.projectileBlocked || !EligibleRecipient(unit, false)
                || !Footprint(unit).test(cell)) continue;
            if (!second || unit.id < second->id) second = &unit;
        }
        if (second) {
            highlight.guaranteed |= Footprint(*second);
            ++highlight.shotsMax;
            break;
        }
    }
    highlight.area = highlight.affected = highlight.guaranteed;
}

void HighlightThrownRow(Highlight& highlight, const Snapshot& state, const Unit& actor)
{
    const auto [dx, dy] = kDirections[Direction(Difference(highlight.originCell, highlight.areaCenter))];
    highlight.area.reset();
    for (int cell = 0; cell < kBoardCells; ++cell) {
        const auto [x, y] = Difference(highlight.areaCenter, cell);
        if (x * dx + y * dy == 0) highlight.centeredRow.set(cell);
    }
    for (const auto& unit : state.units) {
        if (unit.enemy == actor.enemy || unit.projectileBlocked || !EligibleRecipient(unit, false)) continue;
        const auto cells = Footprint(unit);
        if ((cells & highlight.centeredRow).none()) continue;
        highlight.guaranteed |= cells;
        ++highlight.shotsMax;
    }
    highlight.area = highlight.affected = highlight.guaranteed;
}

void HighlightBoomerang(Highlight& highlight, const Snapshot& state, const Unit& actor, int command, int target)
{
    const bool cycle = command == kKarmaCycleCommand;
    const auto mainCells = highlight.area;
    highlight.area.reset();
    if (!cycle) {
        highlight.centeredRow = mainCells;
        highlight.returnRisk.set(highlight.originCell);
    }
    std::bitset<kBoardCells> returning;
    if (cycle) {
        const auto [dx, dy] = kDirections[Direction(Difference(highlight.originCell, target))];
        const Area row{.shape = Shape::Line, .width = 1, .length = 5, .centeredRow = true};
        returning = TacticalAreaCells(row, highlight.originCell, highlight.originCell, 0, (dy + 1) * 3 + dx + 1);
    }
    for (const auto& unit : state.units) {
        if (!EligibleRecipient(unit, false) || !ValidCell(unit.cell)) {
            continue;
        }
        const auto footprint = Footprint(unit);
        if (unit.enemy != actor.enemy) {
            if ((mainCells & footprint).any()) highlight.area |= footprint;
            continue;
        }
        if (unit.id == actor.id) {
            continue;
        }
        const bool guard = unit.stance && ((unit.stance->command == 40 && unit.stance->target == actor.id
                && FootprintDistance(unit.cell, unit.size, highlight.originCell, actor.size) <= unit.stance->guardReach)
            || (unit.stance->command == 2502 && unit.hp > actor.hp));
        if (cycle ? (returning & footprint).any() : guard) highlight.returnRisk |= footprint;
    }
}

#include "TacticalCareerPreview.inc"

int UpdateHighlight(Highlight& highlight, const Snapshot& state, const Unit& actor, ActionChoice choice, int hover,
    int preferredUnit = -1, bool targetOnly = false, std::optional<Paths>* sharedPaths = nullptr)
{
    if (choice.kind == Kind::Skill && IsNewCraft(choice.tech)) {
        const auto* skill = FindSkill(actor,choice.tech);
        if (!skill || !JobCraftEnabled(state,choice.tech)) return -1;
        return HighlightNewCraft(highlight,state,actor,*skill,hover,preferredUnit,choice.stepTarget,targetOnly);
    }
    // 追加行动只使用服务端列出的格子或敌方战斗位，不套用普通移动力和开场突进。
    const bool petPath=state.traitPaths && state.traitChoices.empty() &&
        (choice.kind==Kind::Move || choice.kind==Kind::Attack);
    if (petPath || !state.traitChoices.empty()) {
        highlight.originCell = actor.cell;
        highlight.ground = choice.kind == Kind::Move;
        int selected = -1;
        const auto& options=petPath ? (highlight.ground ? state.traitMoves : state.traitAttacks) : state.traitChoices;
        for (int id : options) {
            if (highlight.ground) {
                highlight.movement.set(id);
                if (hover == id) selected = id;
            } else if (const auto* enemy = FindUnit(state, id)) {
                const auto cells = Footprint(*enemy);
                highlight.range |= cells;
                highlight.affected |= cells;
                if (ValidCell(hover) && cells.test(hover) && (preferredUnit < 0 || preferredUnit == id)) {
                    highlight.targetUnit = selected = id;
                    highlight.targetCells = cells;
                }
            }
        }
        if (selected >= 0) highlight.hoverCell = hover;
        // 天性可改写走位，使用服务端最终出手格。追击等追加行动不触发物种范围。
        if (petPath && selected >= 0 && actor.speciesMove >= 0) {
            if (highlight.ground) {
                highlight.originCell = selected;
            } else if (const auto* target = FindUnit(state, selected)) {
                const auto found = std::ranges::find(state.traitAttacks, selected);
                const auto slot = static_cast<std::size_t>(found - state.traitAttacks.begin());
                if (slot < state.traitAttackOrigins.size()) {
                    highlight.originCell = state.traitAttackOrigins[slot];
                    HighlightSpeciesAttack(highlight, state, actor, *target);
                }
            }
        }
        return selected;
    }
    const Selection selection = ReadSelection(state, actor, choice);
    const bool moveOnly = choice.kind == Kind::Move;
    const auto* volley = SpiracleVolley(actor, choice);
    const bool projectile = volley || (choice.kind == Kind::Attack && (actor.knife || actor.boomerang));
    highlight.mobileVolley = volley != nullptr;
    const bool centered = choice.kind == Kind::Skill && IsSelfCenteredCraft(choice.tech);
    const bool relief = choice.kind == Kind::Skill && choice.tech == kReliefBladeTech;
    const bool cleanse = state.statusV2 && choice.kind == Kind::Skill && IsPurifySpell(choice.tech);
    const bool piercing = choice.kind == Kind::Skill && choice.tech == kPiercingFistTech;
    const bool otherAllies = choice.kind == Kind::Skill && (choice.tech == kLanceWallTech || choice.tech == kReturnOriginTech);
    const bool resonance = choice.kind == Kind::Skill && choice.tech == kResonanceTech;
    const bool warning = choice.kind == Kind::Skill && choice.tech == kEarlyWarningTech;
    const Cast* warningCast = nullptr;
    highlight.earlyWarning = warning;
    // 固定中心的指令始终展示本人周围的范围；仍须点中本人，不能点空地或其他友军发令。
    const bool confirmCenter = !centered || (ValidCell(hover) && Footprint(actor).test(hover)
        && (preferredUnit < 0 || preferredUnit == actor.id));
    if (centered) {
        hover = actor.cell;
        preferredUnit = actor.id;
    }
    const int limit = selection.move && (!selection.unlimited || Directional(selection.area))
        ? state.movement + selection.moveBonus + (selection.melee ? state.openingSteps : 0) : 0;
    const bool passage = moveOnly ? state.ground && state.ground->passAllies : selection.melee && state.strikePass;
    std::optional<Paths> localPaths;
    auto& cached = sharedPaths ? *sharedPaths : localPaths;
    if (!cached) cached = FindPaths(state, actor, limit, passage);
    const Paths& paths = *cached;
    const int pinned = volley && choice.key > 0 && choice.key <= kBoardCells ? static_cast<int>(choice.key) - 1 : -1;
    const auto firingCell = [&](int target, int size) {
        if (pinned < 0) return BestOrigin(paths, actor.cell, highlight.ground ? 1 : actor.size, target, size, selection);
        return paths.distance[pinned] >= 0 && InRange(pinned, actor.size, target, size, selection) ? pinned : -1;
    };
    highlight.originCell = pinned >= 0 ? pinned : actor.cell;
    if (pinned >= 0 && paths.distance[pinned] >= 0) highlight.path = paths.path(pinned);
    highlight.friendly = warning || (!relief && selection.aim == Aim::Ally) || selection.recipients == Recipients::Ally
        || selection.recipients == Recipients::Self || selection.healing;
    highlight.ground = selection.aim == Aim::Ground;
    highlight.centeredOnUnit = IsAttributeDance(selection.command) ||
        (selection.area.shape == Shape::Circle && (selection.aim == Aim::Ally || selection.aim == Aim::Enemy));
    for (int cell = 0; cell < kBoardCells; ++cell) {
        if (paths.distance[cell] > 0 && choice.kind != Kind::Interrupt && !selection.unlimited) {
            highlight.movement.set(cell);
        }
    }
    const bool onBoard = ValidCell(hover);
    int target = -1;
    int origin = -1;
    const Unit* selectedUnit = nullptr;
    if (onBoard && moveOnly && paths.distance[hover] > 0) {
        target = origin = hover;
    } else if (onBoard && !moveOnly) {
        if (highlight.ground) {
            target = hover;
        } else {
            const auto found = std::ranges::find_if(state.units, [&](const Unit& unit) {
                return EligibleRecipient(unit, selection.revive) && (!projectile || !unit.projectileBlocked) && Footprint(unit).test(hover)
                    && SelectableSkillRecipient(selection.command, actor, unit)
                    && (preferredUnit < 0 || unit.id == preferredUnit)
                    && (unit.enemy != actor.enemy) == (selection.aim == Aim::Enemy);
            });
            if (warning && found != state.units.end()) warningCast = EarlyWarningCast(state, actor, *found);
            if (found != state.units.end() && (choice.kind != Kind::Interrupt || CanInterrupt(state, found->id))
                && (!warning || warningCast) && (!resonance || state.resonancePreview[found->id])) {
                selectedUnit = &*found;
                target = found->id;
            }
        }
        if (target >= 0) {
            origin = firingCell(selectedUnit ? selectedUnit->cell : hover, selectedUnit ? selectedUnit->size : 1);
        }
    }
    if (origin >= 0) {
        highlight.hoverCell = hover;
        highlight.areaCenter = selectedUnit ? selectedUnit->cell : hover;
        highlight.targetUnit = selectedUnit ? selectedUnit->id : -1;
        if (selectedUnit) highlight.targetCells = Footprint(*selectedUnit);
        else if (moveOnly) highlight.targetCells = Footprint(origin, actor.size);
        highlight.originCell = origin;
        highlight.path = paths.path(origin);
        if (!moveOnly) {
            const int radius = highlight.ground ? selection.legacyRadius : 0;
            const int reach = selection.unlimited ? kBoardWidth - 1 : selection.reach;
            const int aimed = highlight.areaCenter;
            highlight.area = TacticalAreaCells(selection.area, origin, aimed, reach, -1, radius);
            if (selection.area.extended && selection.area.shape == Shape::Line)
                highlight.beamWidth = selection.area.width;
            if (selection.comboAim && selectedUnit) highlight.area |= highlight.targetCells;
            if (choice.kind == Kind::Skill) {
                if (choice.tech == kArrowRainTech) {
                    const Area inner{.shape = Shape::Circle, .diameter = 3, .fromTemplate = true};
                    highlight.craftCore = highlight.area & TacticalAreaCells(inner, origin, aimed, reach);
                } else if (choice.tech == kSacredSwapTech && selectedUnit) {
                    highlight.area |= Footprint(actor) | Footprint(*selectedUnit);
                    highlight.craftSupport.set(actor.id);
                    highlight.craftSupport.set(selectedUnit->id);
                } else if (choice.tech == kGaleSlashTech || choice.tech == kBladeStormTech || choice.tech == kRadiantVerdictTech) {
                    HighlightCraftSupport(highlight, state, actor, choice.tech);
                } else if (choice.tech == kPincerStrikeTech && selectedUnit) {
                    HighlightPincerAlly(highlight, state, actor, *selectedUnit);
                } else if (relief && selectedUnit) {
                    // 服务端以圆 3 封装，但解围刃取友方完整占地外的一圈，包括斜邻。
                    highlight.area.reset();
                    highlight.targetCells.reset();
                    highlight.craftSupport.set(selectedUnit->id);
                    for (int cell = 0; cell < kBoardCells; ++cell)
                        if (FootprintDistance(aimed, selectedUnit->size, cell, 1) == 1) highlight.area.set(cell);
                } else if (otherAllies) {
                    highlight.area &= ~Footprint(actor);
                } else if (resonance) {
                    highlight.resonanceElement = state.resonancePreview[target];
                } else if (warningCast) {
                    // 指向准备中的敌人；支援圈不使用他的占地、单体模板或重新推算的红区。
                    highlight.area = warningCast->warningCells;
                    highlight.targetCells.reset();
                }
            }
            if (selection.command == kMadmaxCommand || selection.command == kKarmaCycleCommand) {
                HighlightBoomerang(highlight, state, actor, selection.command, aimed);
            }
            if (warningCast) {
                for (const auto& member : state.units) {
                    if (member.enemy != actor.enemy || !EligibleRecipient(member, false)) continue;
                    const auto footprint = Footprint(member);
                    if ((highlight.area & footprint).none()) continue;
                    highlight.affected |= footprint;
                    highlight.craftSupport.set(member.id);
                }
            } else if (volley) {
                HighlightVolley(highlight, state, actor, *volley);
            } else if (choice.kind == Kind::Attack && actor.speciesShape && selectedUnit) {
                HighlightSpeciesAttack(highlight, state, actor, *selectedUnit);
            } else if (choice.kind == Kind::Attack && actor.knife && selectedUnit) {
                HighlightKnife(highlight, state, actor, reach);
            } else if (choice.kind == Kind::Attack && actor.boomerang) {
                HighlightThrownRow(highlight, state, actor);
            } else if (piercing) {
                HighlightPiercingFist(highlight, state, actor, aimed, reach);
            } else if (selection.linkedStrike && selection.area.shape == Shape::Line) {
                std::vector<const Unit*> recipients;
                for (const auto& unit : state.units) {
                    if (EligibleRecipient(unit, false) && unit.enemy != actor.enemy
                        && (highlight.area & Footprint(unit)).any()) {
                        recipients.push_back(&unit);
                    }
                }
                std::ranges::sort(recipients, {}, [origin, &actor](const Unit* unit) {
                    return std::pair{FootprintDistance(origin, actor.size, unit->cell, unit->size), unit->id};
                });
                if (!recipients.empty()) {
                    highlight.firstStrikeCell = recipients[0]->cell;
                    highlight.affected |= Footprint(*recipients[0]);
                }
                if (recipients.size() > 1) {
                    highlight.linkedCell = recipients[1]->cell;
                    highlight.affected |= Footprint(*recipients[1]);
                }
            } else {
                const bool areaAction = highlight.ground || selection.area.shape != Shape::Single;
                const bool rangeTargets = selection.command == 18 || selection.command == 4000
                    || ((selection.command == 16 || selection.command == 24) && !selection.area.fromTemplate);
                for (const auto& unit : state.units) {
                    if (!EligibleRecipient(unit, selection.revive)) continue;
                    if (otherAllies && unit.id == actor.id) continue;
                    if (choice.kind == Kind::Skill && choice.tech == kMarchOrderTech && !unit.marchReady) continue;
                    const bool recipient = selection.recipients == Recipients::Self ? unit.id == actor.id
                        : selection.recipients == Recipients::Ally ? unit.enemy == actor.enemy
                        : selection.recipients != Recipients::Enemy || unit.enemy != actor.enemy;
                    // 施药可能先接近。把本人放在预计出手格，再计算能否同时得到回复。
                    const bool groupMedicine = choice.kind == Kind::Item && selection.aim == Aim::Ally
                        && selection.area.shape == Shape::Circle;
                    const bool movingMedic = groupMedicine && unit.id == actor.id;
                    const auto footprint = movingMedic ? Footprint(origin, actor.size) : Footprint(unit);
                    const bool affected = rangeTargets ? FootprintDistance(origin, actor.size, unit.cell, unit.size) <= reach
                        : groupMedicine ? highlight.area.test(movingMedic ? origin : unit.cell)
                        : areaAction ? (highlight.area & footprint).any() : unit.id == target;
                    if (recipient && affected && (!cleanse || CanCleanse(unit))) {
                        if (cleanse) highlight.craftSupport.set(unit.id);
                        highlight.affected |= footprint;
                        if (selection.revive) highlight.reviveTargets |= footprint;
                        if (centered) highlight.craftSupport.set(unit.id);
                    }
                }
                if (selection.linkedStrike && selectedUnit && origin != aimed) {
                    const auto [dx, dy] = kDirections[Direction(Difference(origin, aimed))];
                    auto [x, y] = Grid(aimed);
                    x += dx;
                    y += dy;
                    while (x >= 0 && x < kBoardWidth && y >= 0 && y < kBoardWidth
                        && highlight.targetCells.test(y * kBoardWidth + x)) {
                        x += dx;
                        y += dy;
                    }
                    if (x >= 0 && x < kBoardWidth && y >= 0 && y < kBoardWidth) {
                        const int linked = y * kBoardWidth + x;
                        const auto second = std::ranges::find_if(state.units, [&](const Unit& unit) {
                            return unit.id != target && EligibleRecipient(unit, false) && unit.enemy != actor.enemy
                                && Footprint(unit).test(linked);
                        });
                        if (!state.blocked.test(linked) && second != state.units.end()) {
                            highlight.linkedCell = second->cell;
                            highlight.affected |= Footprint(*second);
                        }
                    }
                }
            }
            if (!relief && (highlight.ground || highlight.centeredOnUnit
                || (choice.kind == Kind::Item && selection.area.shape == Shape::Circle))) {
                highlight.circleRadius = TacticalCircleRadius(selection.area, radius);
            }
        }
    }
    if (!confirmCenter || (choice.kind == Kind::Skill && (choice.tech == kShadowBindTech || piercing || relief || otherAllies || warning || cleanse)
        && highlight.affected.none())) target = -1;
    // 射程底色只影响渲染。批量查询仍走下方相同的目标判定。
    if (targetOnly) {
        // 不生成整张棋盘的底色。
    } else if (piercing) {
        highlight.range = PiercingFistRange(state, actor, selection.reach);
    } else if (warning || resonance) {
        for (const auto& unit : state.units) {
            if (unit.enemy == actor.enemy || !EligibleRecipient(unit, false)
                || (warning ? !EarlyWarningCast(state, actor, unit) : !state.resonancePreview[unit.id])) continue;
            if (BestOrigin(paths, actor.cell, actor.size, unit.cell, unit.size, selection) >= 0)
                highlight.range |= Footprint(unit);
        }
    } else if (cleanse && selection.aim == Aim::Ally) {
        for (const auto& unit : state.units)
            if (unit.enemy == actor.enemy && CanCleanse(unit) && firingCell(unit.cell,unit.size) >= 0)
                highlight.range |= Footprint(unit);
    } else if (selection.command == kGuardCommand && !selection.move) {
        // 轮廓表示护卫距离，点击仍只接受合法友军。
        for (int cell = 0; cell < kBoardCells; ++cell)
            if (FootprintDistance(actor.cell, actor.size, cell, 1) <= selection.reach) highlight.range.set(cell);
    } else if (selection.command == kCopyCommand || selection.command == kGuardCommand
        || selection.command == JobCraftCommand(kOathGuardTech) || selection.command == JobCraftCommand(kSacredSwapTech) || centered || relief
        || (choice.kind == Kind::Skill && choice.tech == kHomeHymnTech)) {
        for (const auto& unit : state.units) {
            if (unit.enemy == actor.enemy && SelectableSkillRecipient(selection.command, actor, unit)
                && EligibleRecipient(unit, selection.revive) && ValidCell(unit.cell)
                && (!relief || ReliefBladeHasTarget(state, unit))
                && BestOrigin(paths, actor.cell, actor.size, unit.cell, unit.size, selection) >= 0) {
                highlight.range |= Footprint(unit);
            }
        }
    } else if (!moveOnly && !selection.unlimited) {
        auto excluded = state.blocked;
        // 职业战技锁定地格，障碍只影响寻路，不限制落点。
        if (choice.kind == Kind::Skill && IsJobCraftTech(choice.tech) && highlight.ground) excluded.reset();
        const bool enemyRange = selection.aim == Aim::Enemy && choice.kind != Kind::Interrupt;
        if (enemyRange) {
            for (const Unit& unit : state.units) {
                if (unit.enemy == actor.enemy && EligibleRecipient(unit, false)) excluded |= Footprint(unit);
            }
        }
        const bool movingRange = enemyRange || choice.kind == Kind::Item;
        for (int cell = 0; cell < kBoardCells; ++cell) {
            const int originSize = highlight.ground ? 1 : actor.size;
            if (!excluded.test(cell) && (movingRange ? firingCell(cell, 1) >= 0
                : FootprintDistance(highlight.originCell, originSize, cell, 1) <= selection.reach)) {
                highlight.range.set(cell);
            }
        }
        if (!highlight.ground) {
            std::bitset<kBoardCells> unitCells, reachableUnits;
            for (const Unit& unit : state.units) {
                if (!EligibleRecipient(unit, selection.revive) || !SelectableSkillRecipient(selection.command, actor, unit)
                    || (unit.enemy != actor.enemy) != (selection.aim == Aim::Enemy)) continue;
                const auto footprint = Footprint(unit);
                unitCells |= footprint;
                if ((choice.kind != Kind::Interrupt || CanInterrupt(state, unit.id))
                    && firingCell(unit.cell, unit.size) >= 0) {
                    reachableUnits |= footprint;
                }
            }
            highlight.range = (highlight.range & ~unitCells) | reachableUnits;
        }
    }
    return origin >= 0 ? target : -1;
}

int Remaining(const BattleSession& battle)
{
    const auto now = platform::ReadTickCount64();
    const auto elapsed = now > battle.receivedAtMs ? now - battle.receivedAtMs : 0;
    if (battle.latest->inputPending) return battle.latest->timeout * 1000;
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

int OptionWindow(Kind kind)
{
    return kind == Kind::Item ? ui::WindowId_BattleItems : ui::WindowId_BattlePets;
}

void CloseOptionMenu(session::ClientSession& session, ControlsState& controls)
{
    controls.gamepadOptionSlot = -1;
    controls.petPreview.reset();
    if (controls.optionMenu) {
        CloseWindow(session, OptionWindow(*controls.optionMenu));
        controls.optionMenu.reset();
    }
}

void OpenOptionMenu(session::ClientSession& session, ControlsState& controls, Kind kind)
{
    CloseOptionMenu(session, controls);
    CloseWindow(session, ui::WindowId_Skill);
    controls.skills = false;
    controls.optionMenu = kind;
    if (kind == Kind::Item) {
        ui::detail::OpenTacticalItems(session);
    } else {
        ui::detail::OpenTacticalPets(session);
    }
    if (auto* window = VisibleNativeWindow(session, OptionWindow(kind))) {
        const int width = platform::gWindowWidth;
        const int bottom = TacticalPartyTop();
        window->x = std::clamp((width + TimelineRight() - window->width) / 2,
            0, std::max(0, width - window->width));
        window->y = std::clamp((bottom - window->height) / 2,
            0, std::max(0, bottom - window->height));
        // Tactical option menus have their own placement, separate from legacy battle pages.
        window->popupPositionBound = false;
        ui::WindowRuntime_UsePopupPosition(*window, 0x54414354u);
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
    CloseOptionMenu(session, controls);
    controls.commands = controls.skills = false;
}

void PlaceCommandMenu(session::ClientSession& session, ControlsState& controls, const Unit& actor,
    ui::WindowInstance& window, int anchorX, int anchorY)
{
    const auto layout = CurrentCommandMenuLayout(session);
    const auto& view = *session.Tactical().view;
    const int minX = TimelineRight() + 6;
    const int maxX = std::max(minX, platform::gWindowWidth - layout.width - 6);
    const int maxY = std::max(0, TacticalPartyTop() - layout.height - 6);
    const int top = std::clamp(anchorY - layout.anchorLift - layout.height / 2, std::min(40, maxY), maxY);
    const int nameGap = (render::TextMeasure(actor.name, kBattleUnitNameFont) + 1) / 2 + 6;
    const int gap = std::max({48, nameGap, static_cast<int>(std::lround(32.0f * actor.size * view.zoom)) + 24});
    const int rightX = anchorX + gap, leftX = anchorX - gap - layout.width;
    const auto place = [&](int x) {
        x = std::clamp(x, minX, maxX);
        return ControlBounds{x, top, x + layout.width, top + layout.height};
    };
    const auto right = place(rightX), left = place(leftX);
    if (rightX > maxX || leftX < minX) {
        // 靠近边缘时优先选择容得下整窗的一侧。
        controls.commandsOnLeft = maxX - rightX < leftX - minX;
    } else {
        // 两侧都放得下时比较遮住的单位面积，给当前侧留出动画抖动余量。
        const auto overlap = [](const ControlBounds& panel, const ControlBounds& unit) {
            if (!panel.Overlaps(unit)) return 0;
            return (std::min(panel.right, unit.right) - std::max(panel.left, unit.left))
                * (std::min(panel.bottom, unit.bottom) - std::max(panel.top, unit.top));
        };
        int coveredRight = 0, coveredLeft = 0;
        for (const auto& other : view.visual.units) {
            if (other.id == actor.id || other.escaped || (other.enemy && other.hp <= 0 && !other.revivable)) continue;
            const auto bounds = BattleUnitScreenBounds(session, other);
            coveredRight += overlap(right, bounds);
            coveredLeft += overlap(left, bounds);
        }
        constexpr int switchMargin = 256;
        if (std::abs(coveredLeft - coveredRight) > switchMargin)
            controls.commandsOnLeft = coveredLeft < coveredRight;
    }
    window.x = controls.commandsOnLeft ? left.left : right.left;
    window.y = top;
    window.width = layout.width;
    window.height = layout.height;
    controls.commandPointerY = std::clamp(anchorY - layout.anchorLift - top, 20, layout.height - 20);
}

void PositionMenus(session::ClientSession& session, ControlsState& controls, const Unit& unit)
{
    const int width = platform::gWindowWidth;
    const int height = platform::gWindowHeight;
    const int bottom = TacticalPartyTop();
    const int timelineRight = TimelineRight();
    // 一级指令窗跟随行动者，二级菜单与目标选择独占输入。
    if (controls.commandsCollapsed || controls.skills || controls.optionMenu) {
        CloseWindow(session, ui::WindowId_BattleCommand);
        controls.commands = false;
    } else {
        int anchorX = 0, anchorY = 0;
        if (CommandScreenAnchor(session, anchorX, anchorY)) {
            if (!controls.commands || !VisibleNativeWindow(session, ui::WindowId_BattleCommand)) {
                controls.commands = true;
                ui::detail::OpenTacticalCommands(session, unit);
            }
            if (auto* command = VisibleNativeWindow(session, ui::WindowId_BattleCommand)) {
                PlaceCommandMenu(session, controls, unit, *command, anchorX, anchorY);
            }
        } else {
            CloseWindow(session, ui::WindowId_BattleCommand);
            controls.commands = false;
        }
    }
    if (controls.optionMenu && !VisibleNativeWindow(session, OptionWindow(*controls.optionMenu)))
        CloseOptionMenu(session, controls);
    // 收起仅改变指令窗的可见性，不暂停回合的输入确认与倒计时。
    if (controls.commands || controls.commandsCollapsed || controls.skills || controls.optionMenu)
        (void)AcknowledgeInputReady(session);
    if (!controls.skills) return;
    const auto* opened = VisibleNativeWindow(session, ui::WindowId_Skill);
    const bool opening = !opened || !ui::detail::IsTacticalSkillWindow(*opened);
    if (opening) ui::detail::OpenTacticalSkills(session);
    if (auto* skills = VisibleNativeWindow(session, ui::WindowId_Skill)) {
        const auto layout = ReadSkillMenuLayout(width, height, static_cast<int>(controls.skillRows.size()));
        skills->width = layout.width;
        skills->height = layout.height;
        if (opening && !ui::WindowRuntime_HasPopupPosition(session, ui::WindowId_Skill, 0x54414354u)) {
            skills->x = std::clamp((width + timelineRight - layout.width) / 2,
                0, std::max(0, width - layout.width));
            skills->y = std::clamp((bottom - layout.height) / 2,
                0, std::max(0, bottom - layout.height));
        }
        ui::WindowRuntime_ClampPopupPosition(*skills);
    }
}

bool Send(session::ClientSession& session, ControlsState& controls, ActionChoice choice, int target, bool physicalShift = true)
{
    if (const auto& latest=session.Tactical().latest;physicalShift && latest && latest->traitChoices.empty() && choice.key==0) {
        const auto* actingPet=FindUnit(*latest,latest->active);
        if (actingPet && PetTraitOption(actingPet->petTrait,choice.kind,choice.tech) &&
            (::GetKeyState(VK_SHIFT)&0x8000)!=0) choice.key=86;
    }
    if (physicalShift && choice.kind == Kind::Skill && HasCraftStep(choice.tech) && controls.selection) {
        const auto* actor = CommandUnit(session);
        if (!actor) return false;
        if (choice.stepTarget < 0) {
            // 先锁主目标。选定落脚格后再发一条完整指令，点自己表示留在原地。
            controls.selection->stepTarget = target;
            controls.gamepadAimUnit = -1;
            controls.gamepadAimCell = ValidCell(controls.gamepadAimCell) ? actor->cell : -1;
            controls.highlight = {};
            return true;
        }
        choice.key = target == actor->cell ? 0 : static_cast<std::uint64_t>(target+1);
        target = choice.stepTarget;
    }
    if (physicalShift) MarkTacticalManualInput(session);
    if (!SubmitAction(session, choice.kind, target, choice.tech, choice.key)) return false;
    if (session.Tactical().controls.get() == &controls) {
        if (UsesOption(choice.kind)) controls.retryMenu = choice.kind;
        controls.selection.reset();
        controls.gamepadAimCell = controls.gamepadAimUnit = -1;
        controls.highlight = {};
        controls.ready = false;
        HideMenus(session, controls);
    }
    return true;
}

struct TimelineEntry {
    const Unit* unit;
    std::uint64_t at, order;
    std::wstring_view mark;
    std::wstring_view badge;
    AtBonusKind bonus = AtBonusKind::None;
};

std::vector<TimelineEntry> Timeline(const Snapshot& schedule, const Timing* forecast)
{
    const auto& atBonus = schedule.atBonus;
    const int current = atBonus ? atBonus->current : schedule.active;
    std::vector<TimelineEntry> rows;
    for (const Unit& unit : schedule.units) {
        if (unit.hp <= 0) {
            continue;
        }
        if (unit.id == schedule.active && forecast) {
            rows.push_back({&unit, forecast->at, forecast->order, forecast->atEstimated ? L"再动估算" : L"预计再动", L"预"});
            if (forecast->releaseAt) {
                rows.push_back({&unit, *forecast->releaseAt, forecast->releaseOrder, L"预计释放", L"释"});
            }
            continue;
        }
        const auto cast = std::ranges::find(schedule.casts, unit.id, &Cast::unit);
        if (cast != schedule.casts.end()) {
            if (unit.id != current) {
                rows.push_back({&unit, cast->releaseAt, cast->releaseOrder,
                    cast->prepare == Preparation::Physical ? L"准备完成" : L"咏唱释放",
                    cast->prepare == Preparation::Physical ? L"备" : L"咏"});
            }
            const bool jobCraft = IsJobCraftTech(cast->tech);
            rows.push_back({&unit, cast->nextAt, cast->nextOrder, jobCraft ? L"预计再动" : L"预计术后",
                jobCraft ? L"预" : L"术"});
        } else if (unit.id != current) {
            rows.push_back({&unit, unit.timing.at, unit.timing.order, {}, {}});
        }
    }
    std::ranges::sort(rows, {}, [](const TimelineEntry& entry) {
        return std::tuple{entry.at, entry.order, entry.unit->id};
    });
    if (atBonus) {
        const auto& slots = atBonus->slots;
        for (std::size_t index = 0; index < std::min(rows.size(), slots.size()); ++index) {
            rows[index].bonus = slots[index];
        }
    }
    return rows;
}

void Box(int x, int y, int width, int height, std::uint32_t color, std::uint8_t layer = 200)
{
    if (width > 0 && height > 0) {
        render::DrawRectangle(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
            static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), layer, color);
    }
}

void Label(int x, int y, int width, std::wstring_view text, std::int8_t color = 0,
    std::int8_t renderMode = 0)
{
    if (width <= 0 || text.empty()) {
        return;
    }
    const std::array<std::int32_t, 4> clip {x, y, x + width, y + 16};
    render::DrawText2_456670(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        renderMode, 12, color, text, 0, &clip);
}

std::wstring_view AtBonusHint(AtBonusKind kind)
{
    switch (kind) {
    case AtBonusKind::Hp: return L"AT 奖励　生命回复";
    case AtBonusKind::Mp: return L"AT 奖励　魔力回复";
    case AtBonusKind::Cp: return L"AT 奖励　CP 回复";
    case AtBonusKind::Critical: return L"AT 奖励　本次行动获得必杀资格";
    case AtBonusKind::None: return {};
    }
    return {};
}

std::wstring DisplayName(const Unit& unit)
{
    return unit.name.empty() ? L"#" + std::to_wstring(unit.id) : unit.name;
}

std::wstring MeterReadout(std::wstring_view label, int value, int maximum, int width)
{
    const auto fits = [&](std::wstring_view text) { return render::TextMeasure(text, 12) <= width; };
    const std::wstring prefix(label);
    const auto number = std::to_wstring(value);
    if (maximum >= 0) {
        const auto values = number + L"/" + std::to_wstring(maximum);
        for (const auto& text : {prefix + L" " + values, prefix + values, values}) {
            if (fits(text)) return text;
        }
    }
    for (const auto& text : {prefix + L" " + number, prefix + number, number}) {
        if (fits(text)) return text;
    }

    if (value >= 1000) {
        const int divisor = value >= 100000000 ? 100000000 : value >= 10000 ? 10000 : 1000;
        const auto suffix = divisor == 100000000 ? L"亿" : divisor == 10000 ? L"万" : L"千";
        const auto tenths = (static_cast<std::int64_t>(value) * 10 + divisor / 2) / divisor;
        auto shortValue = std::to_wstring(tenths / 10);
        if (tenths % 10 != 0) shortValue += L"." + std::to_wstring(tenths % 10);
        shortValue += suffix;
        const auto rounded = std::to_wstring((static_cast<std::int64_t>(value) + divisor / 2) / divisor) + suffix;
        for (const auto& text : {prefix + shortValue, shortValue, rounded}) {
            if (fits(text)) return text;
        }
    }
    return {};
}

void Meter(int x, int y, int width, std::wstring_view label, int value, int maximum,
    std::uint32_t fill, std::uint32_t light, int spend)
{
    if (width <= 5) return;
    const int bar = width - 2;
    const auto pixels = [&](int amount) {
        if (maximum <= 0 || amount <= 0) return 0;
        return std::max(1, static_cast<int>(static_cast<std::int64_t>(bar) * std::min(amount, maximum) / maximum));
    };
    const int used = pixels(value);
    const int after = spend > 0 ? pixels(std::max(value, 0) - spend) : used;
    const bool narrow = width < 47;
    const int valueY = y + (narrow ? 11 : 0);
    const auto text = narrow ? MeterReadout(L"", value, -1, width) : MeterReadout(label, value, maximum, width);
    if (narrow) Label(x, y, width, label, static_cast<std::int8_t>(0x8C));
    Label(x, valueY, width, text, static_cast<std::int8_t>(value > 0 ? 0xFB : 0xFC));
    if (spend > 0) {
        const auto cost = L"-" + std::to_wstring(spend);
        const int costWidth = render::TextMeasure(cost, 12);
        if (render::TextMeasure(text, 12) + costWidth + 3 <= width)
            Label(x + width - costWidth, valueY, costWidth, cost, static_cast<std::int8_t>(0x8D));
    }
    const int top = y + (narrow ? 23 : 16);
    constexpr int thickness = 5;
    Box(x, top, width, thickness, 0xFF96734Au, 201);
    Box(x + 1, top + 1, bar, thickness - 2, 0xFFD4BB8Fu, 202);
    Box(x + 1, top + 1, after, thickness - 2, fill, 203);
    Box(x + 1, top + 1, after, 1, light, 204);
    Box(x + 1 + after, top + 1, used - after, thickness - 2, 0xFF99643Bu, 204);
}

bool IsPartyUnit(const Unit& unit)
{
    return !unit.enemy && !unit.escaped && (unit.hp != 0 || unit.graphic != 0 || unit.revivable);
}

std::array<PartyCardTarget, 2 * kPartyColumns> ReadPartyLayout(const Snapshot& state)
{
    std::array<PartyCardTarget, 2 * kPartyColumns> cards{};
    if (state.multiPet) {
        // 六个独立卡位，人物及其全部宠物相邻。倒地也保留卡位和复活目标。
        std::vector<const Unit*> party;
        for (const auto& unit : state.units) if (IsPartyUnit(unit)) party.push_back(&unit);
        const auto sortKey = [](const Unit* unit) {
            const bool hero = IsBattleCharacter(*unit);
            return std::array{hero ? unit->id : PetMaster(*unit), hero ? -2 : unit->petSlot, unit->id};
        };
        std::ranges::sort(party, {}, sortKey);
        const int count = std::min(6, static_cast<int>(party.size()));
        if (!count) return cards;
        const int right = ResetCameraBounds().left - 8;
        const bool wide = right - 8 >= count * 172 + (count - 1) * kPartyColumnGap;
        const int columns = wide ? count : std::min(count, 3);
        const int width = std::min(224, (right - 8 - (columns - 1) * kPartyColumnGap) / columns);
        if (width <= 0) return cards;
        const int span = columns * width + (columns - 1) * kPartyColumnGap;
        const int left = std::min((platform::gWindowWidth - span) / 2, right - span);
        for (int index = 0; index < count; ++index) {
            const int x = left + (index % columns) * (width + kPartyColumnGap);
            const int y = TacticalPartyTop() + kPartyTopPadding + (count <= columns ? 1 : index / columns)
                * (kPartyCardHeight + kPartyRowGap);
            cards[index] = {{x, y, x + width, y + kPartyCardHeight}, party[index]->id};
        }
        return cards;
    }
    std::vector<const Unit*> owners;
    owners.reserve(kPartyColumns);
    for (const auto& unit : state.units)
        if (IsPartyUnit(unit) && (unit.id == unit.owner || unit.mercenary)) owners.push_back(&unit);
    std::ranges::sort(owners, {}, &Unit::id);
    const auto count = std::min(static_cast<int>(owners.size()), kPartyColumns);
    if (count == 0) return cards;

    constexpr int margin = 8;
    const int right = ResetCameraBounds().left - margin;
    const int width = std::min(224, (right - margin - (kPartyColumns - 1) * kPartyColumnGap) / kPartyColumns);
    if (width <= 0) return cards;
    const int span = count * width + (count - 1) * kPartyColumnGap;
    const int left = std::min((platform::gWindowWidth - span) / 2, right - span);
    const int ownerTop = TacticalPartyBottom() - kPartyCardHeight;
    const int petTop = ownerTop - kPartyRowGap - kPartyCardHeight;

    for (int column = 0; column < count; ++column) {
        const int x = left + column * (width + kPartyColumnGap);
        const auto& owner = *owners[column];
        cards[kPartyColumns + column] = {{x, ownerTop, x + width, ownerTop + kPartyCardHeight}, owner.id};
        const auto pet = std::ranges::find_if(state.units, [&](const Unit& unit) {
            return IsPartyUnit(unit) && unit.id != owner.id && !unit.mercenary
                && (unit.master >= 0 ? unit.master == owner.id : unit.owner == owner.id);
        });
        if (pet != state.units.end())
            cards[column] = {{x, petTop, x + width, petTop + kPartyCardHeight}, pet->id};
    }
    return cards;
}

const Unit* PartyCardRecipient(const std::array<PartyCardTarget, 2 * kPartyColumns>& cards,
    const Snapshot& state, int x, int y)
{
    for (const auto& card : cards) {
        if (card.unit >= 0 && card.bounds.Contains(x, y)) {
            const auto* member = FindUnit(state, card.unit);
            return member && IsPartyUnit(*member) ? member : nullptr;
        }
    }
    return nullptr;
}

void InspectPartyMember(session::ClientSession& session, ControlsState& controls, const Snapshot& state, const Unit& unit)
{
    auto& frame = session.UiFrame();
    auto& hud = frame.tacticalHud;
    const bool pet = !unit.mercenary && unit.id != unit.owner && unit.master < 0;
    if (unit.mercenary) {
        controls.inspectedAlly = controls.inspectedAlly == unit.id ? -1 : unit.id;
        return;
    }
    // 战斗站位与宠物栏下标无关。队友和无法核对的宠物只能查看当前战斗快照。
    int row = -1;
    if (unit.owner == state.owner && pet && session.WorldScene().petRecords) {
        const auto& world = session.WorldScene();
        for (int i = 0; i < 5; ++i) {
            const auto slot = world.petPairs[i].index;
            if (slot >= 5) continue;
            const auto& record = (*world.petRecords)[slot];
            if (!record.used || FindOwnedBattlePet(state, state.owner, slot, record.flags6AA == 2) != &unit) continue;
            if (row >= 0) { row = -1; break; }
            row = i;
        }
    }
    if (unit.owner != state.owner || (unit.master >= 0) || (pet && row < 0)) {
        controls.inspectedAlly = controls.inspectedAlly == unit.id ? -1 : unit.id;
        return;
    }
    controls.inspectedAlly = -1;
    if (pet) {
        hud.battlePetRow = row;
        frame.native.business.selectedPetCC3E5C = row;
    }
    if (!pet) {
        hud.hideMapProfile = false;
        // 四张资料页互斥。已有页面时直接前置，避免叠开一个明细页，导致切页失效。
        for (const int page : ui::detail::kPlayerInfoPages) {
            if (auto* existing = VisibleNativeWindow(session, page)) {
                existing->state |= ui::component_detail::WIN_STATE_FOCUS;
                return;
            }
        }
    }
    const int id = pet ? ui::WindowId_PetAttributes : ui::WindowId_PlayerAttributes;
    if (auto* window = VisibleNativeWindow(session, id)) {
        window->state |= ui::component_detail::WIN_STATE_FOCUS;
    } else if (!ui::WindowRuntime_CreateAnimation(session, id, 1, 0, nullptr)) {
        if (pet) hud.battlePetRow = -1;
        controls.inspectedAlly = unit.id;
    }
}

ControlBounds BattleHudColumn() noexcept
{
    auto bounds = BattleHudBounds(BattleHudAction::Automation);
    bounds.bottom = BattleHudBounds(BattleHudAction::Chat).bottom;
    return bounds;
}

bool NativeWindowsObscure(session::ClientSession& session, int left, int top, int right, int bottom)
{
    return ui::WindowRuntime_TacticalHudObscures(session, left, top, right, bottom);
}

// 键盘跟随最前方的浮窗；鼠标返回只由指针命中的最前窗口处理。
// 与 MergeWindowOrder 使用相同的层和置顶次序，不能把战斗菜单自身当作遮挡物。
bool OtherPanelInFront(session::ClientSession& session, bool atPointer, bool allowPartyInfo = false, bool allowChat = false)
{
    const auto& frame = session.UiFrame();
    const auto* mouse = frame.mouse.state.get();
    if (atPointer && !mouse) return false;
    const ui::WindowInstance* first = nullptr;
    const auto& order = frame.extension.windowOrder;
    const auto rank = [&](int id) {
        const auto found = order.find(id);
        return found == order.end() ? std::uint64_t{} : found->second;
    };
    for (auto* panel : ui::detail::WindowRuntime_Windows(session)) {
        if (!panel || panel->id == ui::WindowId_TimerNotice) continue;
        if (allowChat && (panel->id == ui::WindowId_Chat || panel->id == ui::WindowId_CompactChat)) continue;
        if (!atPointer && panel->id < ui::WindowId_PlayerProfile) continue;
        int l,t,r,b;
        if (!ui::WindowRuntime_HudWindowRect(session,*panel,l,t,r,b)) continue;
        if (atPointer && (mouse->mouseX.Peek()<l || mouse->mouseX.Peek()>=r ||
            mouse->mouseY.Peek()<t || mouse->mouseY.Peek()>=b)) continue;
        if (!first || panel->layer<first->layer ||
            (panel->layer==first->layer && rank(panel->id)>rank(first->id))) first=panel;
    }
    if (!first) return false;
    if (allowPartyInfo && (first->id == ui::WindowId_PetAttributes
        || std::ranges::find(ui::detail::kPlayerInfoPages, first->id) != std::end(ui::detail::kPlayerInfoPages)))
        return false;
    return first->id!=ui::WindowId_BattleCommand && first->id!=ui::WindowId_BattleItems &&
        first->id!=ui::WindowId_BattlePets && !ui::detail::IsTacticalSkillWindow(*first);
}

int PartySpend(const Unit& unit, int active, const Cost& cost)
{
    if (cost.free || !cost.known) return 0;
    const int payer = cost.cp && cost.owner >= 0 ? cost.owner : active;
    return payer == unit.id ? cost.amount : 0;
}

std::wstring PartyName(std::wstring name, int width)
{
    if (render::TextMeasure(name, 12) <= width) return name;
    const int available = width - render::TextMeasure(L"…", 12);
    while (!name.empty() && render::TextMeasure(name, 12) > available)
        name.resize(cg::text::Previous(name, name.size()));
    return name + L"…";
}

void DrawStatusFrame(const ControlBounds& bounds, std::uint8_t layer = 226,
    std::uint32_t headerTint = 0xFFFFFFFFu, std::uint32_t panelTint = 0xFFFFFFFFu);

void DrawPartyMember(const Unit& unit, const ControlBounds& bounds, int active, bool revive,
    bool hovered, const Cost& cost, bool multiPet)
{
    const bool pet = !unit.mercenary && unit.id != unit.owner;
    const bool selected = unit.id == active;
    const bool revivable = revive && EligibleRecipient(unit, true);
    const std::wstring_view state = unit.hp == 0 ? (revivable ? L"可复活" : L"倒地")
        : selected ? L"行动中" : L"";
    auto name = DisplayName(unit);
    if (unit.mercenary) name = L"佣兵 · " + name;
    if (multiPet) {
        if (pet) name = std::format(L"{}号宠{} · {}", PetMaster(unit) + 1,
            unit.petSlot >= 0 ? std::to_wstring(unit.petSlot + 1) : L"", name);
        else name = std::format(L"{}号 · {}", unit.id + 1, name);
    }
    std::wstring mark;
    if (unit.oathGuard >= 0 && unit.hp > 0) mark += unit.lanceCharges ? L"阵" : L"护";
    if (unit.dualForm) mark += unit.dualForm == 1 ? L"攻" : L"守";
    if (!mark.empty()) name = mark + L" " + name;

    const int x = bounds.left, y = bounds.top, width = bounds.right - x;
    const auto edge = hovered ? 0xFF43BC88u : selected ? 0xFFEEC675u : 0xFF9D7947u;
    const auto body = unit.hp == 0 ? 0xFFE1D6C5u : 0xFFF8E5C3u;
    const auto header = selected ? 0xFF246372u : pet ? 0xFF496568u : 0xFF3F566Fu;
    const bool detailed = width >= 158;
    if (detailed) {
        const auto tint = selected ? 0xFFFFFFFFu : pet ? 0xFFE0F4DEu : 0xFFD1D3FFu;
        DrawStatusFrame(bounds, 199, tint, unit.hp == 0 ? 0xFFE3E5EDu : 0xFFFFFFFFu);
        if (hovered || selected) {
            Box(x + 3, y, width - 6, 2, edge, 201);
            Box(x + 3, y + kPartyCardHeight - 2, width - 6, 2, edge, 201);
        }
    } else {
        Box(x, y, width, kPartyCardHeight, edge, 199);
        Box(x + 1, y + 1, width - 2, kPartyCardHeight - 2, body);
        Box(x + 1, y + 1, width - 2, kPartyNameHeight, header, 201);
    }

    const int stateWidth = render::TextMeasure(state, 12);
    const int inset = detailed ? 17 : 5;
    const int nameWidth = width - stateWidth - 2 * inset - (state.empty() ? 0 : 5);
    const int nameY = y + 1 + (kPartyNameHeight - 12) / 2;
    Label(x + inset, nameY, nameWidth, PartyName(name, nameWidth));
    Label(x + width - stateWidth - inset, nameY, stateWidth, state, selected || revivable ? 4 : 0);

    const int spend = PartySpend(unit, active, cost);
    constexpr int padding = 5, meterGap = 5;
    const int meterWidth = (width - 2 * padding - 2 * meterGap) / 3;
    const int first = x + padding, stride = meterWidth + meterGap;
    const int meterY = y + kPartyNameHeight + 2;
    Meter(first, meterY, meterWidth, L"HP", unit.hp, unit.maxHp, 0xFFC44338u, 0xFFFF9180u, 0);
    Meter(first + stride, meterY, meterWidth, L"MP", unit.mp, unit.maxMp, 0xFF397EBFu, 0xFF8BCDFBu, cost.cp ? 0 : spend);
    if (unit.linkState == 3) Label(first + 2 * stride, meterY, meterWidth, L"CP —", 4);
    else Meter(first + 2 * stride, meterY, meterWidth, L"CP", unit.cp, unit.maxCp, 0xFFCB8625u, 0xFFFFDC71u, cost.cp ? spend : 0);
}

void DrawParty(session::ClientSession& session, const Snapshot& visual, int active, const Cost& cost)
{
    const auto cards = ReadPartyLayout(visual);
    auto* controls = session.Tactical().controls.get();
    Selection selection;
    if (controls && controls->selection) {
        if (auto* source = CommandSession(session)) {
            const auto& state = *source->Tactical().latest;
            if (const auto* actor = FindUnit(state, active)) {
                selection = ReadSelection(state, *actor, *controls->selection);
            }
        }
    }
    const bool revive = selection.revive && selection.aim == Aim::Ally;
    const auto* mouse = session.UiFrame().mouse.state.get();
    const int mouseX = mouse ? mouse->mouseX.Peek() : -1;
    const int mouseY = mouse ? mouse->mouseY.Peek() : -1;
    const Unit* hovered = PartyCardRecipient(cards, visual, mouseX, mouseY);
    if (hovered && (NativeWindowsObscure(session, mouseX, mouseY, mouseX + 1, mouseY + 1)
        || ui::WindowRuntime_PointerDragBlocksMouse(session))) hovered = nullptr;
    // The last rendered boxes also drive click targeting and window occlusion.
    if (controls) controls->partyCards = cards;
    for (const auto& card : cards) {
        if (card.unit < 0) continue;
        if (const auto* unit = FindUnit(visual, card.unit))
            DrawPartyMember(*unit, card.bounds, active, revive, unit == hovered, cost, visual.multiPet);
    }
}

std::wstring AffinityHint(int mask)
{
    if (mask == 15) return L"中性";
    std::wstring result;
    for (int i = 0; i < 4; ++i) {
        if (!(mask & (1 << i))) continue;
        if (!result.empty()) result += L"、";
        result += MagicSchoolName(i);
    }
    return L"有利：" + result;
}

const Unit* PointerBattleRecipient(session::ClientSession& session, const Snapshot& state,
    const Unit* actor, const std::optional<ActionChoice>& choice, int x, int y, int fallbackCell)
{
    const auto selection = actor && choice ? std::optional{ReadSelection(state, *actor, *choice)} : std::nullopt;
    std::bitset<kBattleSlots> candidates;
    for (const auto& unit : state.units) {
        if (unit.id < 0 || unit.id >= kBattleSlots || !EligibleRecipient(unit, selection && selection->revive)) continue;
        if (selection && (selection->aim == Aim::Enemy || selection->aim == Aim::Ally)
            && (((unit.enemy != actor->enemy) != (selection->aim == Aim::Enemy))
                || !SelectableSkillRecipient(selection->command, *actor, unit))) continue;
        candidates.set(unit.id);
    }
    return BattleUnitAtPoint(session, state, x, y, candidates, fallbackCell);
}

// 场上信息卡锚定单位外接框，鼠标在同一图档内移动时不改变选边。
std::optional<ControlBounds> FindStatusBounds(session::ClientSession& session, const ControlsState& controls,
    const Snapshot& visual, const Unit& unit, int width, int height, int mouseX, int mouseY,
    bool fromParty, const ControlBounds& previous, const ControlBounds& anchor)
{
    const bool targeting = controls.selection.has_value();
    const int maxX = platform::gWindowWidth - width - 8;
    const int maxY = TacticalPartyTop() - height - (targeting ? 30 : 4);
    if (maxX < 8 || maxY < 6) return std::nullopt;
    const auto box = [&](int x, int y) {
        x = std::clamp(x, 8, maxX);
        y = std::clamp(y, 6, maxY);
        return ControlBounds{x, y, x + width, y + height};
    };
    const ControlBounds timer{platform::gWindowWidth - 83, 8, platform::gWindowWidth - 11, 33};
    const auto available = [&](const ControlBounds& rect) {
        return !controls.timeline.Overlaps(rect) && !controls.timelineDetail.Overlaps(rect)
            && !controls.returnToController.Overlaps(rect) && !controls.swapConsent.Overlaps(rect) && !timer.Overlaps(rect)
            && !BattleHudColumn().Overlaps(rect)
            && !NativeWindowsObscure(session, rect.left, rect.top, rect.right, rect.bottom);
    };
    const auto subject = BattleUnitScreenBounds(session, unit);
    if (!targeting && controls.statusUnit == unit.id && previous.Contains(mouseX, mouseY)
        && previous.right - previous.left == width && previous.bottom - previous.top == height
        && !subject.Overlaps(previous) && available(previous)) return previous;

    const auto clear = [&](const ControlBounds& rect) {
        return !subject.Overlaps(rect) && available(rect);
    };
    if (fromParty && !targeting && controls.gamepadEnemy < 0) {
        const ControlBounds cursor{mouseX - 18, mouseY - 18, mouseX + 24, mouseY + 26};
        const auto above = box(mouseX - width / 2, maxY);
        if (clear(above) && !above.Overlaps(cursor)) return above;
        for (auto candidate : {box(mouseX + 36, mouseY - height / 2), box(mouseX - width - 36, mouseY - height / 2),
                               box(mouseX - width / 2, mouseY + 32), box(mouseX - width / 2, mouseY - height - 58)})
            if (clear(candidate) && !candidate.Overlaps(cursor)) return candidate;
    }
    // 优先避开所有单位；拥挤时选择遮挡最少的位置，始终不盖住正在查看的单位。
    std::array<ControlBounds, kBattleSlots> actors{};
    int count = 0;
    for (const auto& member : visual.units) {
        if (member.id == unit.id || member.escaped || (member.enemy && member.hp <= 0 && !member.revivable)
            || count == kBattleSlots) continue;
        actors[count++] = BattleUnitScreenBounds(session, member);
    }
    const auto overlap = [&](const ControlBounds& rect) {
        std::int64_t area = 0;
        for (int i = 0; i < count; ++i) {
            const auto& actor = actors[i];
            area += static_cast<std::int64_t>(std::max(0, std::min(rect.right, actor.right) - std::max(rect.left, actor.left)))
                * std::max(0, std::min(rect.bottom, actor.bottom) - std::max(rect.top, actor.top));
        }
        return area;
    };
    constexpr int gap = 16;
    const int centerX = (subject.left + subject.right) / 2;
    const int centerY = (subject.top + subject.bottom) / 2;
    if (!fromParty && controls.statusUnit == unit.id && anchor.right - anchor.left == width
        && anchor.bottom - anchor.top == height) {
        const auto& oldSubject = controls.statusSubject;
        const int dx = centerX - (oldSubject.left + oldSubject.right) / 2;
        const int dy = subject.bottom - oldSubject.bottom;
        // Ignore small changes in a standing animation while keeping a moving
        // target and its card together. Never relax the subject exclusion.
        const int distance = std::max({subject.left - anchor.right, anchor.left - subject.right,
            subject.top - anchor.bottom, anchor.top - subject.bottom});
        if (std::abs(dx) <= 4 && std::abs(dy) <= 4 && distance >= 10 && distance <= 22
            && clear(anchor) && overlap(anchor) == 0 && anchor.left >= 8 && anchor.right <= maxX + width
            && anchor.top >= 6 && anchor.bottom <= maxY + height) return anchor;
        const auto retained = box(anchor.left + dx, anchor.top + dy);
        if (clear(retained) && overlap(retained) == 0) return retained;
    }
    std::optional<ControlBounds> best;
    auto bestOverlap = std::numeric_limits<std::int64_t>::max();
    const auto consider = [&](const ControlBounds& candidate) {
        if (!clear(candidate)) return;
        const auto covered = overlap(candidate);
        if (covered < bestOverlap) {
            best = candidate;
            bestOverlap = covered;
        }
    };
    // 在单位的右、左、上、下尝试。裁剪后必须再次避让，不能将侧边候选挤到单位身上。
    for (int y : {centerY - height / 2, subject.bottom - height, subject.top}) {
        consider(box(subject.right + gap, y));
        consider(box(subject.left - gap - width, y));
    }
    for (int x : {centerX - width / 2, subject.left, subject.right - width}) {
        consider(box(x, subject.top - gap - height));
        consider(box(x, subject.bottom + gap));
    }
    return best;
}

void DrawStatusFrame(const ControlBounds& bounds, std::uint8_t layer,
    std::uint32_t headerTint, std::uint32_t panelTint)
{
    const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    constexpr auto path = L"effects/arcane-ui/battle-status-panel.png";
    // 保留原图的金边、角饰和标题，只有中段按卡片尺寸延伸。
    if (height >= 26) {
        const std::array sx{0, 18, 424, 442}, sy{0, 20, 44, 50};
        const std::array dx{0, 18, width - 18, width}, dy{0, 20, height - 6, height};
        bool failed = false;
        for (int row = 0; row < 3; ++row) for (int col = 0; col < 3; ++col) {
            const render::PngRectangle src{sx[col], sy[row], sx[col+1], sy[row+1]};
            failed |= render::DrawPngImage(path, &src, bounds.left + dx[col], bounds.top + dy[row],
                dx[col+1] - dx[col], dy[row+1] - dy[row], row == 0 ? headerTint : panelTint, layer) < 0;
        }
        if (!failed) return;
    }
    Box(bounds.left, bounds.top, width, height, 0xFF936B3Au, layer);
    Box(bounds.left+1, bounds.top+1, width-2, height-2, 0xFFF9E7C2u, static_cast<std::uint8_t>(layer + 1));
    Box(bounds.left+1, bounds.top+1, width-2, 17, 0xFF285D66u, static_cast<std::uint8_t>(layer + 2));
}

// 只预告已确认的普通护卫关系和铜墙铁壁的距离变化，不预测命中或代挡。
std::wstring ProtectionMoveHint(const Snapshot& state, const Unit& mover, int cell)
{
    if (!ValidCell(cell) || cell == mover.cell || !EligibleRecipient(mover, false)) return {};
    int guardsLost = 0, guardsGained = 0, wallsLost = 0, wallsGained = 0;
    const auto protects = [](const Unit& pet, const Unit& owner) {
        return (pet.wallState == 1 || pet.wallState == 2) && pet.owner == owner.id && PetMaster(pet) == owner.id;
    };
    for (const auto& other : state.units) {
        if (other.id == mover.id || other.enemy != mover.enemy || !EligibleRecipient(other, false)) continue;
        const int now = FootprintDistance(mover.cell, mover.size, other.cell, other.size);
        const int next = FootprintDistance(cell, mover.size, other.cell, other.size);
        if (other.stance && other.stance->command == 40 && other.stance->target == mover.id) {
            const int reach = other.stance->guardReach;
            if (now <= reach && next > reach) ++guardsLost;
            if (now > reach && next <= reach) ++guardsGained;
        }
        if (!protects(mover, other) && !protects(other, mover)) continue;
        if (now <= 2 && next > 2) ++wallsLost;
        if (now > 2 && next <= 2) ++wallsGained;
    }
    std::wstring hint;
    if (guardsLost) hint = std::format(L"超出范围 · {} 个护卫暂停", guardsLost);
    if (guardsGained) {
        if (!hint.empty()) hint += L" · ";
        hint += std::format(L"回到范围 · {} 个护卫恢复", guardsGained);
    }
    if (wallsLost || wallsGained) {
        if (!hint.empty()) hint += L" · ";
        if (wallsLost && wallsGained) hint += std::format(L"铜墙铁壁 · 移出范围 {} 只，移入 {} 只", wallsLost, wallsGained);
        else if (wallsLost) hint += std::format(L"铜墙铁壁 · {} 只将超出 2 格", wallsLost);
        else hint += std::format(L"铜墙铁壁 · {} 只将进入 2 格内", wallsGained);
    }
    return hint;
}

const Unit* HoveredBoardUnit(session::ClientSession& session, const Snapshot& state, const ControlsState& controls,
    int mouseX, int mouseY)
{
    if (!controls.ready || !platform::IsSessionInputTarget(session) || !platform::IsClientWindowForeground()
        || !platform::IsPointerInGameClient() || ControlsCover(session, mouseX, mouseY)) return nullptr;
    return PointerBattleRecipient(session, state, CommandUnit(session), controls.selection,
        mouseX, mouseY, controls.inspectCell);
}

// 只投影普通攻击，不推算 AI 的选招或伤害。金色轮廓是可选主目标，橙色表示当前站位可能波及的单位。
void PreviewSpeciesThreat(Highlight& highlight, const Snapshot& state, const Unit& actor)
{
    if (!actor.enemy || actor.speciesMove < 0 || !ValidCell(actor.cell)
        || !EligibleRecipient(actor, false) || actor.range <= 0) return;
    const auto paths = FindPaths(state, actor, actor.speciesMove, false);
    if (paths.distance[actor.cell] < 0) return;
    highlight = {};
    highlight.speciesThreat = true;
    auto excluded = state.blocked;
    for (const auto& unit : state.units)
        if (unit.enemy == actor.enemy && EligibleRecipient(unit, false)) excluded |= Footprint(unit);
    for (int origin = 0; origin < kBoardCells; ++origin) {
        if (paths.distance[origin] < 0) continue;
        if (origin != actor.cell) highlight.movement.set(origin);
        if (actor.speciesPassive) continue;
        // 大型单位的占格锚点与 Footprint 一致，展开其四边即可得到可选单格的并集。
        const auto [x, y] = Grid(origin);
        const int before = (actor.size - 1) / 2 + actor.range, after = actor.size / 2 + actor.range;
        for (int row = std::max(0, y - before); row <= std::min(kBoardWidth - 1, y + after); ++row)
            for (int col = std::max(0, x - before); col <= std::min(kBoardWidth - 1, x + after); ++col)
                highlight.range.set(row * kBoardWidth + col);
    }
    if (actor.speciesPassive) return;
    highlight.range &= ~excluded;
    std::bitset<kBoardCells> outside;
    for (const auto& unit : state.units) {
        if (unit.enemy == actor.enemy || !EligibleRecipient(unit, false)) continue;
        const auto cells = Footprint(unit);
        if ((cells & highlight.range).none()) outside |= cells;
        else {
            highlight.range |= cells;
            highlight.area |= cells;
        }
    }
    // 怪物可为多打几个目标改选侧翼出手格。只检查尚未被主射程覆盖的友方占格。
    if (actor.speciesShape && outside.any()) {
        std::vector<int> candidates;
        for (int cell = 0; cell < kBoardCells; ++cell)
            if (outside.test(cell)) candidates.push_back(cell);
        for (const auto& main : state.units) {
            if (main.enemy == actor.enemy || !EligibleRecipient(main, false)
                || (Footprint(main) & highlight.range).none()) continue;
            for (int origin = 0; origin < kBoardCells; ++origin) {
                if (paths.distance[origin] < 0 ||
                    FootprintDistance(origin, actor.size, main.cell, main.size) > actor.range) continue;
                for (const int cell : candidates)
                    if (battle_species::covers<kBoardWidth>(actor.speciesShape, origin, main.cell, cell))
                        highlight.area.set(cell);
            }
        }
        for (const auto& unit : state.units) {
            if (unit.enemy == actor.enemy || !EligibleRecipient(unit, false)) continue;
            const auto cells = Footprint(unit);
            if ((cells & highlight.area).any()) highlight.area |= cells;
        }
    }
    highlight.affected = highlight.area;
}

void DrawStatusDetails(session::ClientSession& session, const Snapshot& visual, int active, const Cost& cost)
{
    auto* controls = session.Tactical().controls.get();
    const auto* mouse = session.UiFrame().mouse.state.get();
    if (!controls) return;
    const auto previous = controls->statusDetail;
    const auto previousPlacement = controls->statusPlacement;
    controls->statusPlacement = {};
    controls->statusDetail = {};
    if (!mouse || platform::gWindowWidth < 160 || controls->linkTarget >= 0) return;
    const int mouseX = mouse->mouseX.Peek();
    const int mouseY = mouse->mouseY.Peek();
    const bool inspecting = controls->gamepadEnemy >= 0;
    const bool gamepadTarget = controls->selection && controls->gamepadAimUnit >= 0
        && controls->gamepadAimValid && !controls->gamepadPointerMode;
    if (!inspecting && !gamepadTarget && NativeWindowsObscure(session,mouseX,mouseY,mouseX+1,mouseY+1)) return;
    const bool pinned = !controls->selection && previous.Contains(mouseX, mouseY);
    // 队伍栏悬停只高亮卡片；场上单位优先按实际图档命中，手柄瞄准直接使用单位 ID。
    const auto* partyUnit = controls->inspectedAlly >= 0 && !controls->selection
        ? FindUnit(visual, controls->inspectedAlly) : nullptr;
    if (partyUnit && !partyUnit->mercenary && partyUnit->master < 0 && partyUnit->owner == visual.owner) {
        const auto open = [&](int id) {
            return VisibleNativeWindow(session, id) && !ui::WindowRuntime_HidesHudWindow(session, id);
        };
        if (partyUnit->id == visual.owner ? std::ranges::any_of(ui::detail::kPlayerInfoPages, open)
                                        : open(ui::WindowId_PetAttributes)) return;
    }
    const Unit* unit = inspecting ? FindUnit(visual, controls->gamepadEnemy)
        : gamepadTarget ? FindUnit(visual, controls->gamepadAimUnit) : partyUnit;
    if (inspecting && !unit) return;
    if (!unit && pinned) unit=FindUnit(visual,controls->statusUnit);
    if (!unit) unit = HoveredBoardUnit(session, visual, *controls, mouseX, mouseY);
    if (!unit) return;
    const auto trait = PetTrait(unit->petTrait);
    const bool showElements = unit->showRates && unit->elementRates.has_value();
    if (unit->speciesMove < 0 && trait.name.empty() && !unit->wallState && !inspecting && !gamepadTarget && !partyUnit && !pinned && !unit->enemy
        && unit->oathGuard < 0 && !unit->dualForm && !unit->insightTurns &&
        !unit->intel && !unit->darkness && !unit->combatAttributes && !unit->level && !unit->race && !unit->statusResistances &&
        !showElements && (!unit->unifiedStatus || (unit->effects.empty() && unit->statusExtras.empty()))) return;
    const auto statuses = OrderedStatuses(*unit);
    const int spend = PartySpend(*unit, active, cost);
    const int preferredWidth = (visual.statusV2 || unit->speciesMove >= 0) ? 254 : showElements ? 246 : (!trait.name.empty() || unit->wallState) ? 230
        : statuses.empty() && !unit->intel ? 168 : 202;
    const int width = std::min(platform::gWindowWidth - 16, preferredWidth);
    constexpr int meterPitch = 15;
    constexpr int statsPitch = 16;
    const int effectPitch = visual.statusV2 ? 36 : 21;
    constexpr int statsTop = 22 + 2 * meterPitch + 3;

    // 等级和种族固定成对。仅列出已知且非零的抗性。
    struct Stat { std::wstring_view label; std::wstring value; };
    std::array<Stat, kStatusResistanceCount + 2> stats{};
    int statCount = 0;
    const auto level = unit->level ? unit->level : (unit->intel && unit->intel->level > 0
        ? std::optional<int>{unit->intel->level} : std::nullopt);
    stats[statCount++] = {L"等级", level ? std::to_wstring(*level) : L"—"};
    const bool knownRace = unit->race && *unit->race >= 0 && *unit->race < 19;
    stats[statCount++] = {L"种族", knownRace ? ui::detail::gTribeNames57CB54[*unit->race] : L"—"};
    const int attributeStatCount = statCount;
    if (unit->statusResistances) for (std::size_t i = 0; i < kStatusResistanceCount; ++i) {
        const bool known = i < kAilmentResistanceCount ||
            (i == kInstantDeathResistance && unit->instantDeathResistanceKnown) ||
            (i == kAttributeDownResistance && unit->attributeDownResistanceKnown);
        const int value = (*unit->statusResistances)[i];
        if (known && value != 0) stats[statCount++] = {kAilmentNames[i], std::to_wstring(value)};
    }
    std::vector<std::wstring> notes;
    if (unit->speciesMove >= 0) {
        const int travel = unit->speciesTravel, shape = unit->speciesShape;
        if (unit->speciesPassive)
            notes.push_back(std::format(L"{} {} 格  ·  不主动攻击", kSpeciesTravel[travel], unit->speciesMove));
        else
            notes.push_back(std::format(L"{} {} 格  ·  {} {} 格  ·  {}", kSpeciesTravel[travel], unit->speciesMove,
                unit->speciesProjectile ? L"投射" : L"射程", unit->range, kSpeciesShapes[shape]));
        if (travel) notes.emplace_back(kSpeciesPassage[travel]);
        if (unit->enemy && !unit->speciesPassive && controls->highlight.speciesThreat)
            notes.emplace_back(L"蓝格移动 · 黄线普攻 · 橙格受威胁");
    }
    const auto speciesRows = notes.size();
    if (!trait.name.empty()) {
        notes.push_back(std::format(L"天性 · {}", trait.name));
        std::wstring line;
        for (wchar_t ch : trait.description) {
            if (!line.empty() && render::TextMeasure(line + ch, 12) > width - 20) {
                notes.push_back(std::move(line));
                line.clear();
            }
            line += ch;
        }
        if (!line.empty()) notes.push_back(std::move(line));
    }
    if (unit->wallState == 3) {
        notes.push_back(L"铜墙铁壁 · 交接后暂停护主");
    } else if (unit->wallState && EligibleRecipient(*unit, false)) {
        const auto* master = FindUnit(visual, PetMaster(*unit));
        if (!master || !EligibleRecipient(*master, false)) {
            notes.push_back(L"主人当前不在场或已倒下");
        } else {
            const int distance = FootprintDistance(unit->cell, unit->size, master->cell, master->size);
            const auto stateText = unit->wallState == 2 ? L"已分担，宠物行动后重置"
                : distance > 2 ? L"超出护主范围" : L"在护主范围内";
            notes.push_back(std::format(L"距主人 {} 格 · {}", distance, stateText));
        }
    }
    const auto guardNote = [&](const Unit& protector, const Unit& ward) {
        const int reach = protector.stance->guardReach;
        const int gap = FootprintDistance(protector.cell, protector.size, ward.cell, ward.size);
        const bool guarding = protector.id == unit->id;
        notes.push_back(std::format(L"{} {} · {}/{} 格", gap > reach ? L"护卫暂停" : guarding ? L"护卫" : L"受护卫",
            DisplayName(guarding ? ward : protector), gap, reach));
    };
    if (unit->stance && unit->stance->command == 40) {
        if (const auto* ward = FindUnit(visual, unit->stance->target)) guardNote(*unit, *ward);
    }
    for (const auto& guard : visual.units) {
        if (guard.stance && guard.stance->command == 40 && guard.stance->target == unit->id)
            guardNote(guard, *unit);
    }
    if (const auto* guard = unit->oathGuard >= 0 ? FindUnit(visual, unit->oathGuard) : nullptr) {
        const bool nearby = FootprintDistance(unit->cell, unit->size, guard->cell, guard->size) <= 3;
        notes.push_back((unit->lanceCharges > 0 ? std::format(L"枪阵余{}次 ", unit->lanceCharges)
            : std::wstring(nearby ? L"誓约代挡 " : L"守护超距 ")) + DisplayName(*guard));
    }
    if (unit->dualForm) notes.push_back(std::format(L"{}  余{}动",
        unit->dualForm == 1 ? L"攻姿 攻+15% 防-10%" : L"守姿 防+20% 攻-10%", unit->formTurns));
    else if (unit->insightTurns)
        notes.push_back(std::format(L"洞察 {}动 {}", unit->insightTurns, AffinityHint(unit->affinityMask)));
    if (unit->intel) {
        const auto& intel = *unit->intel;
        notes.push_back(std::format(L"攻击 {}  防御 {}  敏捷 {}", intel.attack, intel.defense, intel.agility));
        if (unit->speciesMove < 0)
            notes.push_back(std::format(L"移动{} 射程{} 行动{}次{}", intel.movement, unit->range, unit->actions,
                unit->pushImmune ? L" 免击退" : L""));
        else if (unit->actions != 1 || unit->pushImmune)
            notes.push_back(std::format(L"行动{}次{}", unit->actions, unit->pushImmune ? L" 免击退" : L""));
    }
    if (visual.statusV2) {
        if (unit->mechanicWard) notes.emplace_back(L"机制保护 · 不可打断或控制");
        if (unit->cleanseCount) notes.push_back(std::format(L"可净化 {} 项", unit->cleanseCount));
        constexpr std::array<std::wstring_view,5> wardNames{L"硬控",L"混乱",L"遗忘",L"封技",L"封魔"};
        std::wstring wards;
        for (std::size_t i=0; i<wardNames.size(); ++i) if (unit->statusWards[i])
            wards += std::format(L" {}{}动", wardNames[i], unit->statusWards[i]);
        if (!wards.empty()) notes.push_back(L"保护" + wards);
        const auto* source = FindUnit(visual, active);
        const auto* selected = source && controls->selection && controls->selection->kind == Kind::Skill
            ? FindSkill(*source,controls->selection->tech) : nullptr;
        const auto has = [&](int kind) {
            return std::ranges::any_of(unit->effects, [kind](const auto& effect){ return effect.kind == kind; });
        };
        if (has(2)) notes.emplace_back(L"气绝中 · 直接攻击命中必暴");
        if (selected && selected->statusIdentity >= 0 && unit->statusResistances && source->enemy != unit->enemy) {
            const auto preview = [&](int identity, int base, int turns) {
                if ((identity == static_cast<int>(kInstantDeathResistance) && !unit->instantDeathResistanceKnown)
                    || (identity == static_cast<int>(kAttributeDownResistance) && !unit->attributeDownResistanceKnown)) return;
                const bool hard = identity == 1 || identity == 2 || identity == 4 || identity == 5;
                const int ward = hard ? 0 : identity == 3 ? 1 : identity == 6 ? 3 : identity == 7 ? 4 : -1;
                const int resistance = std::clamp((*unit->statusResistances)[identity],0,100);
                const std::wstring label(kAilmentNames[identity]);
                if (unit->mechanicWard && ward >= 0) notes.push_back(label + L" · 机制保护");
                else if (ward >= 0 && unit->statusWards[ward]) notes.push_back(label + L" · 保护中");
                else if ((hard || identity == 3) && (has(0) || has(2) || has(13) || has(14) || unit->skipTurns))
                    notes.push_back(label + L" · 已受硬控");
                else if (selected->magic && has(10)) notes.push_back(label + L" · 魔法屏障");
                else if (resistance == 100) notes.push_back(label + L" · 免疫");
                else {
                    if (unit->statusBoss) turns = std::min(turns, identity == 0 ? 3 : identity == 9 ? 2 : 1);
                    const int chance = base * (100 - resistance);
                    const auto rate = chance % 100 ? std::format(L"{}.{:02}%", chance/100,chance%100)
                        : std::format(L"{}%",chance/100);
                    if (identity == 8) { notes.push_back(label + L" " + rate); return; }
                    notes.push_back(std::format(L"{}{} {} · {}{}",selected->tech >= 97100 ? L"首目标" : L"",
                        label,rate,turns,identity == 0 ? L"跳" : L"动"));
                }
            };
            preview(selected->statusIdentity,selected->statusChance,selected->statusTurns);
            if (selected->tech == 96069) preview(9,100,2);
        }
    }

    if (unit->darkness && !visual.statusV2) notes.push_back(std::format(L"黑暗 命中-30 余{}回合", unit->darkness));
    if (unit->linkState == 3) notes.push_back(L"连携未授权");
    if (spend > 0 && !cost.cp) notes.push_back(std::format(L"预计 MP -{}", spend));
    const int resistanceCount = statCount - attributeStatCount;
    const int resistanceTop = statsTop + (attributeStatCount / 2) * statsPitch + 6;
    const int elementsTop = resistanceCount ? resistanceTop + ((resistanceCount + 1) / 2 + 1) * statsPitch
        : statsTop + (attributeStatCount / 2) * statsPitch;
    constexpr int elementRows = 4;
    const int elementHeight = showElements ? 6 + (2 + elementRows) * statsPitch : 0;
    const int noteTop = elementsTop + elementHeight;
    // 小窗口优先保留移动、射程和形状，避免新增说明把已有状态卡挤出战场。
    for (auto rows = speciesRows; rows > 1; --rows) {
        const int needed = noteTop + static_cast<int>(notes.size()) * statsPitch + 56
            + (statuses.empty() ? 0 : effectPitch);
        if (needed <= TacticalPartyTop()) break;
        notes.erase(notes.begin() + static_cast<std::ptrdiff_t>(rows - 1));
    }
    const int effectTop = noteTop + static_cast<int>(notes.size()) * statsPitch;
    const int count = static_cast<int>(statuses.size());
    const int room = std::max(0, (TacticalPartyTop() - effectTop - 56) / effectPitch);
    const int visible = std::min({count, controls->selection ? 3 : 5, room});
    const int maximumScroll = count - visible;
    const bool scrollable = maximumScroll > 0 && visible > 0 && (inspecting || !controls->selection);
    if (controls->statusUnit != unit->id || !scrollable) controls->statusScroll = 0;
    if (!inspecting && pinned && scrollable) {
        const auto wheel = std::bit_cast<std::int32_t>(platform::ReadSessionMouseWheelDelta(session));
        controls->statusScroll += (wheel < 0) - (wheel > 0);
    }
    controls->statusScroll = std::clamp(controls->statusScroll, 0, maximumScroll);
    const int height = effectTop + visible * effectPitch + (maximumScroll ? 16 : 0) + 5;
    const auto placement = FindStatusBounds(session, *controls, visual, *unit, width, height,
        mouseX, mouseY, partyUnit != nullptr, previous, previousPlacement);
    if (!placement) return;
    const auto bounds = *placement;
    const int x = bounds.left, y = bounds.top;
    // 窗口绘制完后再提交独立文字链。底色、图标、文字一起排序，位于鼠标和原生悬停提示下方。
    render::ClearTextQueueTail_456D50(5);
    const auto first=render::gGraphicQueue.count;
    const auto paperLabel=[&](int left,int top,int span,std::wstring_view line,int color=0) {
        if (span<=0 || line.empty()) return;
        const std::array<std::int32_t,4> clip{left,top,std::min(bounds.right-3,left+span),std::min(bounds.bottom-1,top+16)};
        render::DrawText2_456670(static_cast<std::int16_t>(left),static_cast<std::int16_t>(top),5,12,
            static_cast<std::int8_t>(color==5?0x80:color==4?0x8C:color==7?0x8D:color==1?0x93:0xFB),line,0,&clip);
    };
    DrawStatusFrame(bounds);
    const auto title = PartyName(DisplayName(*unit), width - 40);
    const int titleWidth = render::TextMeasure(title, 12);
    paperLabel(x + (width - titleWidth) / 2, y + 4, titleWidth + 1, title, 5);
    const auto meter = [&](int row, std::wstring_view label, int value, int maximum,
                           std::uint32_t color, std::uint32_t light) {
        const int top = y + 22 + row * meterPitch;
        const int valueWidth = std::min(85, width - 76);
        const auto text = MeterReadout(L"", value, maximum, valueWidth);
        const int size = render::TextMeasure(text, 12);
        const int track = width - 40 - std::max(55, size);
        const int fill = maximum > 0 ? static_cast<int>(static_cast<std::int64_t>(track - 2)
            * std::clamp(value, 0, maximum) / maximum) : 0;
        paperLabel(x + 9, top, 20, label, 4);
        Box(x + 29, top + 4, track, 6, 0xFF96734Au, 227);
        Box(x + 30, top + 5, track - 2, 4, 0xFFD9C29Au, 228);
        const int used = value > 0 && maximum > 0 ? std::max(1, fill) : 0;
        Box(x + 30, top + 5, used, 4, color, 229);
        Box(x + 30, top + 5, used, 1, light, 230);
        paperLabel(bounds.right - 9 - size, top, size + 1, text);
    };
    meter(0, L"HP", unit->hp, unit->maxHp, 0xFFD75542u, 0xFFFFA986u);
    meter(1, L"MP", unit->mp, unit->maxMp, 0xFF387BB2u, 0xFF8FD4F8u);
    const auto sectionLine = [&](int top) {
        Box(x + 8, y + top, width - 16, 1, 0xFFC7A670u, 228);
        Box(x + 8, y + top + 1, width - 16, 1, 0xFFFFF4CEu, 228);
    };
    sectionLine(statsTop - 3);
    constexpr int statInset = 9;
    const auto valueAt = [&](int right, int top, std::wstring_view value, int color) {
        const int size = render::TextMeasure(value, 12);
        paperLabel(right - size, top, size + 1, value, color);
    };
    const int half = width / 2;
    const auto& statFont = render::GetFontMetrics(render::ResolveFontId(12));
    const int statGlyphHeight = statFont.fontHeight ? statFont.fontHeight
        : statFont.doubleHeight > 0 ? statFont.doubleHeight : statFont.sHeight;
    const int statTextInset = std::max(0, (statsPitch - statGlyphHeight) / 2);
    const auto columnLine = [&](int top) {
        Box(x + half, top + 2, 1, statsPitch - 4, 0xFFC7A670u, 228);
    };
    const auto statCell = [&](int column, int top, std::wstring_view label, std::wstring_view value, int color) {
        const int left = x + statInset + column * half;
        const int right = x + (column == 0 ? half : width) - statInset;
        const int labelWidth = right - left - render::TextMeasure(value, 12) - 4;
        paperLabel(left, top + statTextInset, labelWidth, label, 4);
        valueAt(right, top + statTextInset, value, color);
    };
    if (resistanceCount) {
        sectionLine(resistanceTop - 4);
        paperLabel(x + statInset, y + resistanceTop, width - 2 * statInset, L"异常抗性", 4);
    }
    for (int i = 0; i < statCount; ++i) {
        const int top = y + (i < attributeStatCount ? statsTop + (i / 2) * statsPitch
            : resistanceTop + (1 + (i - attributeStatCount) / 2) * statsPitch);
        if (i % 2 == 0) columnLine(top);
        statCell(i % 2, top, stats[i].label, stats[i].value, 1);
    }
    if (showElements) {
        const int top = y + elementsTop + 6;
        sectionLine(elementsTop + 2);
        paperLabel(x + statInset, top, width - 2 * statInset, L"受伤倍率", 4);
        constexpr std::array<std::wstring_view, 7> elements{L"地系", L"水系", L"火系", L"风系", L"时系", L"空系", L"幻系"};
        const int gridTop = top + statsPitch;
        for (int row = 0; row < elementRows; ++row) {
            const int rowTop = gridTop + row * statsPitch;
            if (row % 2 == 0) Box(x + 8, rowTop, width - 16, statsPitch, 0xFFF3E3BFu, 226);
            columnLine(rowTop);
        }
        for (int i = 0; i < static_cast<int>(elements.size()); ++i) {
            const int rowTop = gridTop + (i / 2) * statsPitch;
            const int rate = (*unit->elementRates)[i];
            statCell(i % 2, rowTop, elements[i], std::format(L"{}%", rate), rate > 100 ? 7 : rate < 100 ? 1 : 0);
        }
        const int attackTop = gridTop + elementRows * statsPitch;
        Box(x + 8, attackTop, width - 16, statsPitch, 0xFFF0DCB4u, 226);
        columnLine(attackTop);
        paperLabel(x + statInset, attackTop + statTextInset, half - 2 * statInset, L"普攻属性", 4);
        const std::wstring school = unit->attackSchool ? MagicSchoolName(unit->attackSchool - 1) : L"无属性";
        const auto attack = unit->enchantTurns > 0 && unit->attackSchool
            ? std::format(L"{}系 · 附魔余 {} 动", school, unit->enchantTurns)
            : unit->attackSchool ? school + L"系" : school;
        valueAt(x + width - statInset, attackTop + statTextInset, attack, 1);
    }
    for (int i = 0; i < static_cast<int>(notes.size()); ++i)
        paperLabel(x + 9, y + noteTop + i * statsPitch, width - 18, PartyName(notes[i], width - 18), 4);
    for (int i = 0; i < visible; ++i) {
        const auto& effect = *statuses[static_cast<std::size_t>(controls->statusScroll + i)];
        const int top = y + effectTop + i * effectPitch;
        if (!DrawStatusIcon(effect, x + 8, top + 1, 18, 229))
            paperLabel(x + 10, top + 3, 16, StatusName(effect).substr(0, 1), 4);
        auto line = StatusDescription(effect);
        if (visual.statusV2) {
            switch (effect.kind) {
            case 0: line += L" · 火伤125%后破冰"; break;
            case 1: line += L" · 禁用CP战技"; break;
            case 2: line += L" · 命中必暴"; break;
            case 11: line += L" · 禁用魔法"; break;
            case 12: line += std::format(L" · 每跳{} HP{}",unit->poisonTick,
                unit->poisonTick >= unit->hp ? L" 危险" : L""); break;
            case 13: line += L" · 直伤唤醒"; break;
            case 14: line += L" · 直伤降低40%"; break;
            case 16: line += L" · 可能误伤"; break;
            case 26: line += L" · 降低命中"; break;
            }
            auto origin = StatusOrigin(effect, visual);
            if (origin.empty()) origin = L"来源未记录";
            const bool debuff = effect.kind <= 2 || (effect.kind >= 11 && effect.kind <= 17)
                || effect.kind >= 26 || effect.value < 0;
            if (debuff) origin = (effect.kind != 31 && unit->cleanseCount ? L"可净化 · " : L"不可净化 · ") + origin;
            paperLabel(x + 31, top + 19, width - 39, PartyName(origin, width - 39), 4);
        }
        paperLabel(x + 31, top + 3, width - 39, PartyName(line, width - 39), effect.value < 0 ? 7 : 0);
    }
    if (maximumScroll) {
        const auto summary = scrollable
            ? std::format(L"{}  {}–{} / {}", inspecting ? L"上下查看" : L"滚轮查看", controls->statusScroll + 1, controls->statusScroll + visible, count)
            : std::format(L"另有 {} 个状态", maximumScroll);
        paperLabel(x + 9, y + height - 20, width - 18, summary, 4);
    }
    render::ClearTextQueueTail_456D50(5);
    render::QueueWindowStackRange(first,render::gGraphicQueue.count,0x0FFE);
    controls->statusUnit=unit->id;
    controls->statusPlacement = bounds;
    controls->statusSubject = BattleUnitScreenBounds(session, *unit);
    if (scrollable) controls->statusDetail = bounds;
}

// 战场由快照白名单确认。只提示已进入准备队列的动作，优先展示最早释放的一项。
#include "TacticalDojoNotices.inc"

struct ExpeditionNotice {
    int scene, wave;
    const wchar_t* title;
    const wchar_t* hint;
};
constexpr ExpeditionNotice kExpeditionNotices[] = {
#include "TacticalLeagueNotices.inc"
#include "TacticalEncoreNotices.inc"
#include "TacticalOutpostNotices.inc"
#include "TacticalRoamingNotices.inc"
#include "TacticalFrontierNotices.inc"
#include "TacticalJourneyNotices.inc"
#include "TacticalHeritageNotices.inc"
};

const ExpeditionNotice* FindFixedBattleNotice(int scene, int wave)
{
    static constexpr ExpeditionNotice notices[] = {
#include "TacticalFixedBattleNotices.inc"
    };
    for (const auto& notice : notices) {
        if (notice.scene == scene && (notice.wave == 0 || notice.wave == wave)) return &notice;
    }
    return nullptr;
}

const wchar_t* DragonCastName(int scene, int tech)
{
    if (IsDojoScene(scene) || IsExpeditionScene(scene)) return ChallengeCastName(tech);
    if (IsClassicScene(scene)) {
        switch (tech) {
        case 9304: return L"召唤骷髅与蜥蜴";
        case 9303: case 9305: return L"召唤祢宜";
        case 9302: return L"祢宜呼援";
        case 9707: return L"大地之怒";
        case 4302: return L"强力遗忘";
        case 96000: return L"石之锤";
        case 96002: return L"水之矢";
        case 96004: return L"火之矢";
        case 96009: return L"巨石冲击";
        case 96010: return L"岩石之云";
        case 96015: return L"钻石星尘";
        case 96020: return L"火之矢·改";
        case 96024: return L"风之领域";
        case 96037: return L"吸血魔法";
        case 96074: return L"回复术·复";
        default: return nullptr;
        }
    }
    if (scene == 5239901 && tech == 4954) return L"全场遗忘";
    if (scene == 5239901 && tech == 9707) return L"大地之怒";
    if (scene == 5221301 && tech == 4809) return L"全场混乱";
    if (scene == 1432901 && tech == 9707) return L"大地之怒";
    if ((IsArgosScene(scene) || IsSkyCityScene(scene)) && tech == 96001) return L"大地之枪";
    if (IsLightDarkScene(scene) || IsArgosScene(scene) || IsSkyCityScene(scene) || IsDangerGameScene(scene)) {
        switch (tech) {
        case 8803: return L"全场魔封";
        case 9707: return L"大地之怒";
        }
    }
    if (IsFairyTaleScene(scene)) {
        switch (tech) {
        case 9308: return L"召唤圣兽分身";
        case 9707: return L"大地之怒";
        }
    }
    if (IsLightDarkScene(scene) || IsArgosScene(scene) || IsSkyCityScene(scene) || IsDangerGameScene(scene) || IsFairyTaleScene(scene) || IsSnowLadyScene(scene)) {
        switch (tech) {
        case 3804: return L"强力中毒";
        case 3904: return L"强力昏睡";
        case 4004: return L"强力石化";
        case 96016: return L"冰狱冥嚎";
        case 96074: return L"回复术·复";
        }
    }
    if (IsSkyIsleScene(scene)) {
        switch (tech) {
        case 9306: return L"召唤术式";
        case 9707: return L"大地之怒";
        case 96074: return L"回复术·复";
        }
    }
    if (IsLightDarkScene(scene) || IsArgosScene(scene) || IsSkyCityScene(scene) || IsDangerGameScene(scene) || IsFairyTaleScene(scene) ||
        IsSnowLadyScene(scene) || IsSkyIsleScene(scene) ||
        IsMoonstoneScene(scene) || IsStarleafScene(scene) ||
        IsMoleScene(scene) || IsColeusScene(scene)) {
        switch (tech) {
        case 4404: return L"全场中毒";
        case 4954: return L"全场遗忘";
        case 4204: return L"强力混乱";
        case 4302: return L"强力遗忘";
        case 25704: return L"戒骄戒躁";
        case 96003: return L"冰蓝冲击";
        case 96005: return L"螺旋之炎";
        case 96008: return L"岩石之息";
        case 96010: return L"岩石之云";
        case 96014: return L"水蓝轰炸";
        case 96015: return L"钻石星尘";
        case 96017: return L"炎之箭";
        case 96018: return L"燃烧之息";
        case 96024: return L"风之领域";
        case 96025: return L"狂怒风暴";
        case 96027: return L"闪电光束";
        case 96030: return L"风之枪";
        case 96071: return L"中回复术";
        }
    }
    if (IsFlowerScene(scene)) {
        switch (tech) {
        case 8803: return L"全场魔封";
        case 9707: return L"大地之怒";
        case 96005: return L"螺旋之炎";
        case 96009: return L"巨石冲击";
        case 96014: return L"水蓝轰炸";
        case 96015: return L"钻石星尘";
        }
    }
    if (IsPrincessScene(scene)) {
        switch (tech) {
        case 96004: return L"火之矢";
        case 96006: return L"风之轮";
        case 96024: return L"风之领域";
        case 96071: return L"中回复术";
        }
    }
    if (IsKangouScene(scene)) {
        switch (tech) {
        case 4554: return L"全场昏睡";
        case 4204: return L"强力混乱";
        case 96000: return L"石之锤";
        case 96003: return L"冰蓝冲击";
        case 96006: return L"风之轮";
        case 96009: return L"巨石冲击";
        case 96017: return L"炎之箭";
        case 96043: return L"大地之障";
        }
    }
    if (IsAlchemyScene(scene) || scene == 5221301 || IsKangouScene(scene)) {
        switch (tech) {
        case 3406: return L"单体石化";
        case 3606: return L"单体混乱";
        case 96010: return L"岩石之云";
        case 96015: return L"钻石星尘";
        case 96005: return L"螺旋之炎";
        case 96024: return L"风之领域";
        case 96027: return L"闪电光束";
        }
    }
    switch (tech) {
    case 9300: return L"召唤麒麟";
    case 9301: return L"召唤援军";
    case 9302: return L"召唤忍者";
    case 4854: return L"全场混乱";
    case 96032: return L"死亡咆哮";
    case 9303: return L"召唤反抗军之灵";
    case 9751: return L"大地之怒";
    case 8850: return L"全场魔封";
    case 8653: return L"强力即死";
    case 8200: return L"自爆";
    case 8300: return L"献祭";
    case 96071: return L"单体补血";
    case 96075: return L"群体补血";
    case 3802: return L"中毒";
    case 3902: return L"昏睡";
    case 4002: return L"石化";
    case 4202: return L"混乱";
    case 4302: return L"遗忘";
    case 96037: return L"吸血魔法";
    default: return nullptr;
    }
}

void DrawBossWarning(session::ClientSession& session, const Snapshot& visual, int left, int top, int bottom)
{
    const int scene = visual.ground ? visual.ground->bossScene : 0;
    const bool towerGuard = scene == 2015001 || scene == 2015201 || scene == 2015401 || scene == 2015601 ||
        scene == 2015801 || scene == 2016001 || scene == 2016101 || scene == 2016401;
    const bool towerBarrage = scene == 2016601 || scene == 2016801 || scene == 2011201;
    const bool dragon = scene == 2011401 || scene == 2011601;
    const bool campaignScene = IsDragonScene(scene) || IsMedalScene(scene) || IsAmberScene(scene) ||
        IsSingerScene(scene) || IsDawnScene(scene) || IsBaptismScene(scene) || IsHillsideScene(scene) ||
        IsVillageScene(scene) || IsSenroScene(scene) || IsWonderScene(scene) || IsSinsScene(scene) || IsBondsScene(scene) ||
        IsTrigramsScene(scene) || IsVortexScene(scene) || IsAlchemyScene(scene) || IsUndercurrentScene(scene) ||
        IsKecunScene(scene) || IsKangouScene(scene) || IsPrincessScene(scene) || IsFlowerScene(scene) ||
        IsColeusScene(scene) || IsMoleScene(scene) || IsStarleafScene(scene) || IsMoonstoneScene(scene) || IsSkyIsleScene(scene) ||
        IsSnowLadyScene(scene) || IsFairyTaleScene(scene) || IsDangerGameScene(scene) || IsSkyCityScene(scene) || IsArgosScene(scene) || IsLightDarkScene(scene) || IsClassicScene(scene) || IsDojoScene(scene) || IsExpeditionScene(scene);
    const Cast* next = nullptr;
    const Unit* marked = nullptr;
    for (const auto& cast : visual.casts) {
        const auto* target = BossWarningTarget(visual, cast);
        const auto* source = FindUnit(visual, cast.unit);
        const bool special = source && source->enemy && EligibleRecipient(*source, false) &&
            ((campaignScene && DragonCastName(scene, cast.tech)) || (source->size == 3 &&
            ((scene == 1550701 && (cast.tech == 96000 || cast.tech == 96075 || cast.tech == 9301)) ||
             (scene == 2401801 && cast.tech == 9301) ||
             (scene == 2404801 && (cast.tech == 96071 || cast.tech == 96075)) ||
             (scene == 2405801 && (cast.tech == 3802 || cast.tech == 4202 || cast.tech == 4002 || cast.tech == 3902)) ||
             (scene == 2406801 && (cast.tech == 8850 || cast.tech == 96032)) ||
             (scene == 2052701 && (cast.tech == 9305 || cast.tech == 4806)) ||
             (scene == 2041401 && cast.tech == 8653) ||
             (dragon && cast.tech == 9751) ||
             (scene == 2012001 && cast.tech == 4854) ||
             (scene == 2000401 && cast.tech == 96032) ||
             ((scene == 2012001 || scene == 2000401) &&
                (cast.tech == 3802 || cast.tech == 4002 || cast.tech == 4202)) ||
             (scene == 2030601 && (cast.tech == 96024 || cast.tech == 96015)) ||
             (scene == 2030602 && (cast.tech == 96010 || cast.tech == 96005)))));
        if ((!target && !special) || (next && std::tie(next->releaseAt, next->releaseOrder)
            <= std::tie(cast.releaseAt, cast.releaseOrder))) continue;
        next = &cast;
        marked = target;
    }
    std::wstring text;
    std::wstring_view hint;
    if (!next) {
        if (IsExpeditionScene(scene)) {
            const int noticeWave=scene==5235401 ? 1 : static_cast<int>(visual.wave);
            for (const auto& notice : kExpeditionNotices) {
                if (notice.scene != scene || notice.wave != noticeWave) continue;
                text = notice.title;
                hint = notice.hint;
                break;
            }
        } else if (scene == 930001 && visual.wave == 2) {
            text = L"第100道场 · 大鳄";
            hint = L"弱风，避开点名，打断蓄力重击";
        } else if (IsDojoScene(scene)) {
            const auto& notice = kDojoNotices[scene / 100 - 9201];
            text = notice.title;
            hint = notice.hint;
        } else if (const auto* fixed = FindFixedBattleNotice(scene, static_cast<int>(visual.wave))) {
            text = fixed->title;
            hint = fixed->hint;
        } else if (scene == 5203101 || scene == 5203401 || scene == 5203701 || scene == 5204001) {
            text = L"地狱守门人";
            hint = scene == 5203101 ? L"防备石化，低血时可能自疗" :
                scene == 5203401 ? L"防备昏睡，低血时可能自疗" :
                scene == 5203701 ? L"防备中毒与重击，低血时可能自疗" : L"防备混乱，低血时可能自疗";
        } else if (scene == 5204201) {
            text = L"冥界塔顶";
            hint = L"两位首领正在互攻，远离交锋处，活到决斗结束";
        } else if (scene == 5204601) {
            text = L"死神的陷阱";
            hint = L"仆从半血后会施放强力即死，留好打断";
        } else if (scene == 5204701) {
            text = L"死神的摇篮";
            hint = L"瑞纳只剩四名时，茫可施放全场魔封";
        } else if (scene == 5207101) {
            text = L"圣魔双殿";
            hint = L"先杀魔龙会触发魔封，先杀圣龙会触发死亡咆哮";
        } else if (scene == 5206601 || scene == 5206701 || scene == 5206801 || scene == 5206901) {
            text = L"龙之试炼";
            hint = L"神使生命降至 45% 后可施放大地之怒，保留打断";
        } else if (scene == 5207501) {
            text = L"最后的洗礼 · 奥尔曼";
            hint = L"近卫可能施放全场魔封，注意打断回复";
        } else if (scene == 5207601) {
            text = L"最后的洗礼 · 古尔迪亚";
            hint = L"四系魔法轮换，留意中毒和大地之怒";
        } else if (scene == 5207701) {
            text = L"最后的洗礼 · 菲尔尼";
            hint = L"四名士官长各擅一系，分散躲避弹幕";
        } else if (scene == 5234301 && visual.wave == 1) {
            text = L"地下实验室 · 1/2";
            hint = L"清掉改造僵尸后，阿鲁巴斯会带九名援兵登场";
        } else if (scene == 5234301 && visual.wave == 2) {
            text = L"地下实验室 · 2/2";
            hint = L"注意异常魔法，剩两只僵尸时可打断补援";
        } else if (scene == 5234601 && visual.wave == 1) {
            text = L"奇异之镜 · 1/2";
            hint = L"恶梦鼠会施放昏睡，留好下一战的打断";
        } else if (scene == 5234601 && visual.wave == 2) {
            text = L"奇异之镜 · 2/2";
            hint = L"露比可群体回复，鼠群剩两只时提防增援";
        } else if (scene >= 5234801 && scene <= 5234804) {
            static constexpr std::array<const wchar_t*,4> titles{
                L"弭患之境 · 星门", L"弭患之境 · 月环", L"弭患之境 · 日轮", L"弭患之境 · 天穹"};
            static constexpr std::array<const wchar_t*,4> tactics{
                L"圣盾和近战点名，注意打断群体回复", L"留意攻击吸收，分散躲避弹幕",
                L"提防攻击反弹，掩护被点名的队友", L"留意魔法反弹，分散躲避弹幕"};
            text = titles[scene - 5234801];
            hint = tactics[scene - 5234801];
        } else if (scene == 5998501 && visual.wave == 1) {
            text = L"幼体摇篮 · 1/2";
            hint = L"下一战雪蕾洁与两名护卫登场，留好打断";
        } else if (scene == 5998501 && visual.wave == 2) {
            text = L"幼体摇篮 · 2/2";
            hint = L"注意雪蕾洁的回复，分散站位";
        } else if (scene == 5999201 && visual.wave >= 1 && visual.wave <= 5) {
            static constexpr std::array<const wchar_t*,5> names{
                L"真之顶 · 1/5 青龙", L"真之顶 · 2/5 白虎", L"真之顶 · 3/5 朱雀",
                L"真之顶 · 4/5 玄武", L"真之顶 · 5/5 四使者"};
            static constexpr std::array<const wchar_t*,5> tips{
                L"留意中毒和回复，下一战白虎擅长近战", L"提防点名重击，下一战朱雀擅长火系魔法",
                L"分散避开火焰，下一战玄武擅长防守", L"下一战四使者同时登场，保留回复和打断",
                L"布欧可群体回复，保护血量较低的队友"};
            text = names[visual.wave - 1];
            hint = tips[visual.wave - 1];
        } else if (scene == 5976101 && visual.wave >= 1 && visual.wave <= 3) {
            text = std::format(L"星咏祭坛 · {}/3", visual.wave);
            hint = visual.wave == 1 ? L"本战可打断荷特普对雪蕾洁的召唤" :
                visual.wave == 2 ? L"本战可打断荷特普对半神约尔克的召唤" :
                L"两名伙伴倒下后，荷特普可再召唤一人";
        } else if (scene == 3500801 && visual.wave == 1) {
            text = L"研究管理室 · 三忍";
            hint = L"三忍撤退后盖美拉登场，留好打断技能";
        } else if ((scene == 4606501 || scene == 4606001) && visual.wave == 1) {
            text = scene == 4606501 ? L"马杜克 · 前哨战" : L"仲时 · 前哨战";
            hint = L"还有第二波，结束前注意站位和剩余 CP";
        } else if (scene == 4701701 && visual.wave == 1) {
            text = L"森之墓场 · 亡灵";
            hint = L"下一战紧接本场，留好打断召唤所需的 CP";
        } else if (scene == 450101 && visual.wave == 1) {
            text = L"依代 · 分身";
            hint = L"集中攻击一个分身，压至半血以下迫使它们撤退";
        } else return;
    } else if (!marked) {
        if (campaignScene) {
            const auto* source = FindUnit(visual, next->unit);
            const auto* title = DragonCastName(scene, next->tech);
            if (scene == 5223601 && next->tech == 9301) {
                title = L"召唤细胞分裂";
            } else if (scene == 5223701 && next->tech == 9301) {
                title = L"召唤教团守卫";
            } else if (scene == 5229701 && next->tech == 9303) {
                title = L"召唤僵尸或腐尸";
            } else if ((scene == 5234301 || scene == 5211201) && next->tech == 9301) {
                title = L"召唤改造僵尸";
            } else if (scene == 5234601 && next->tech == 9301) {
                title = L"召唤鼠群";
            } else if (IsSingerScene(scene) && next->tech == 9300) {
                title = scene == 5998204 ? L"召唤怨念" : visual.wave == 1 ? L"召唤雪蕾洁" :
                    visual.wave == 2 ? L"召唤半神约尔克" : L"召回伙伴";
            } else if (IsSingerScene(scene) && next->tech == 9302) {
                title = L"召唤亡灵";
            }
            if (!source || !title) return;
            text = DisplayName(*source) + L" · " + title;
            switch (next->tech) {
            case 9300: case 9301: case 9302: case 9303: case 9304: case 9305: hint = L"打断可阻止本次增援"; break;
            case 4404: case 4554: case 4954: case 8803: case 9707:
            case 9751: case 8850: case 4809: case 4854: case 96032: hint = L"全场生效，优先打断"; break;
            case 96043: hint = L"可打断护盾，或先处理其他敌人"; break;
            case 4204: case 4302: case 3406: case 3606: hint = L"优先打断，命中后可净化"; break;
            case 96027: case 96030: hint = L"避开施法直线或打断施法"; break;
            case 25704: hint = L"蓄力重击，优先打断"; break;
            case 8200:
                hint = scene == 3199501 ? L"撤出地雷周围三格，或打断自爆" : L"远离僵尸周围三格，或打断自爆";
                break;
            case 8300: case 96071: case 96074: case 96075: hint = L"打断可阻止敌方回血"; break;
            default: hint = L"避开落点或打断施法"; break;
            }
        } else if (dragon) {
            text = scene == 2011401 ? L"北方护龙神 · 大地之怒" : L"南方护龙神 · 大地之怒";
            hint = L"全场伤害，优先打断";
        } else if (scene == 2000401 && next->tech == 96032) {
            text = L"李贝留斯 · 死亡咆哮";
            hint = L"全场生效，打断后不会再次施放";
        } else if (scene == 2012001 || scene == 2000401) {
            text = next->tech == 4854 ? L"巴洛斯 · 全场混乱" : next->tech == 3802 ? L"巴洛斯 · 中毒" :
                next->tech == 4002 ? L"巴洛斯 · 石化" : L"巴洛斯 · 混乱";
            hint = next->tech == 4854 ? L"全场生效，优先打断" : L"分散站位或打断施法";
        } else if (scene == 2052701) {
            text = next->tech == 9305 ? L"露比 · 鼠群增援" : L"露比 · 全场混乱";
            hint = next->tech == 9305 ? L"打断可阻止本场召唤" : L"全场生效，优先打断";
        } else if (scene == 2041401) {
            text = L"佛利波罗 · 强力即死";
            hint = L"尽快离开落点或打断施法";
        } else if (scene == 2030601 || scene == 2030602) {
            text = next->tech == 96024 ? L"西守护者 · 风之领域" : next->tech == 96015 ? L"西守护者 · 钻石星尘" :
                next->tech == 96010 ? L"东守护者 · 岩石之云" : L"东守护者 · 螺旋之炎";
            hint = L"分散站位或打断施法";
        } else if (scene == 2401801) {
            text = L"纳帕 · 召唤翼龙";
            hint = L"打断可阻止援军入场";
        } else if (scene == 2404801) {
            text = next->tech == 96071 ? L"亚尔法 · 单体回复" : L"亚尔法 · 群体回复";
            hint = L"打断可阻止本次回复";
        } else if (scene == 2405801) {
            text = next->tech == 3802 ? L"马帝亚 · 中毒" : next->tech == 4202 ? L"马帝亚 · 混乱" :
                next->tech == 4002 ? L"马帝亚 · 石化" : L"马帝亚 · 昏睡";
            hint = L"分散站位或打断施法";
        } else if (scene == 2406801) {
            text = next->tech == 8850 ? L"凯法 · 全场魔封" : L"帕布提斯马 · 死亡咆哮";
            hint = L"全场生效，优先打断";
        } else if (next->tech == 96000) {
            text = L"树精长老 · 落石";
            hint = L"离开红圈，落点不会移动";
        } else if (next->tech == 96075) {
            text = L"树精长老 · 群体回复";
            hint = L"打断可阻止本场唯一一次回复";
        } else {
            text = L"树精长老 · 召唤";
            hint = L"打断可阻止援军入场";
        }
    } else {
        const auto* caster = FindUnit(visual, next->unit);
        const int distance = FootprintDistance(next->origin, caster->size, marked->cell, marked->size);
        const bool outside = distance < next->bossWarning->inner || distance > next->bossWarning->outer;
        const bool duel = next->bossWarning->kind == BossWarning::Kind::Duel;
        auto name = DisplayName(*marked);
        if (name.size() > 7) {
            name.resize(6);
            if (name.back() >= 0xD800 && name.back() <= 0xDBFF) name.pop_back();
            name += L"…";
        }
        if (campaignScene) text = DisplayName(*caster) + (duel ? L" · 重击" : L" · 气功弹");
        else text = scene == 1100401 ? L"熊男重击" : scene == 2400101 ? L"犹大重击" :
            scene == 2403801 ? L"瑟贝塔重击" : scene == 2406801 ? L"凯法重击" :
            scene == 450101 ? L"依代重击" : scene == 2000201 ? L"阿卡斯重击" :
            scene == 200001 ? L"渔夫重击" : towerGuard ? L"塔卫重击" : towerBarrage ? L"气功弹" : duel ? L"锁阵重击" : L"金羽弹幕";
        text += L"  点名 " + name;
        hint = outside ? L"已脱离，释放前别回红区" : scene == 1100401 ? L"离熊男至少两格"
            : scene == 2400101 ? L"离犹大至少两格" : scene == 2403801 ? L"离瑟贝塔至少两格"
            : scene == 2406801 ? L"离凯法至少两格" : scene == 450101 ? L"离依代至少两格"
            : scene == 2000201 ? L"离阿卡斯至少两格" : scene == 200001 || towerGuard || (campaignScene && duel) ? L"与首领拉开至少两格" :
              duel ? L"离将军至少两格" : L"点名者走出红区可化解整波";
    }
    if (next) {
        const auto remaining = next->releaseAt > visual.now ? next->releaseAt - visual.now : 0;
        text += L"  剩余 " + std::to_wstring(remaining) + L" AT";
    }
    const int textWidth = render::TextMeasure(text, 12);
    const int hintWidth = render::TextMeasure(hint, 12);
    const int right = platform::gWindowWidth - 8;
    // 优先贴上沿；小窗口可分两行，避开原生菜单、队伍栏和选格提示。
    for (const bool stacked : {false, true}) {
        const int width = stacked ? std::max(textWidth, hintWidth) + 16 : textWidth + hintWidth + 28;
        const int height = stacked ? 38 : 21;
        for (const int y : {top, bottom - height - 25}) {
            for (const int x : {left, right - width}) {
                if (x < left || x + width > right || y < top || y + height > bottom - 20 ||
                    NativeWindowsObscure(session, x, y, x + width, y + height)) continue;
                Box(x, y, width, height, 0xF4352026u);
                Box(x, y, 3, height, 0xFFFF6959u, 201);
                Label(x + 8, y + 3, textWidth + 2, text, 4);
                Label(x + (stacked ? 8 : textWidth + 20), y + (stacked ? 20 : 3), hintWidth + 2, hint);
                return;
            }
        }
    }
}

void DrawTimer(session::ClientSession& session, ControlsState& controls)
{
    const auto& display = session.Tactical();
    const bool rehearsing = display.view && display.view->rehearsal && display.latest;
    auto* source = rehearsing ? &session : CommandSession(session);
    if (!source) return;
    const int remaining = Remaining(source->Tactical());
    if (remaining <= 0) return;
    const int seconds = (remaining + 999) / 1000;
    const bool red = remaining <= 5000;
    if (red && seconds < controls.timerSecond) {
        audio::PlaySe_52C450(session, 202, 320);
    }
    controls.timerSecond = seconds;
    // 倒计时固定在右上角，避开角色、目标提示和指令窗。
    const int x = platform::gWindowWidth-83, y = 8;
    const auto label = std::to_wstring(seconds) + L" 秒";
    const int width = render::TextMeasure(label,12);
    Box(x,y,72,25,0xFF68472Cu,204);
    Box(x+1,y+1,70,23,0xFFF9E6BDu,205);
    Box(x+3,y+3,66,19,red ? 0xFFA34032u : 0xFF285765u,206);
    Label(x+(72-width)/2,y+(25-12+1)/2,width+2,label);
    const int limit=std::max(1,source->Tactical().latest->timeout);
    Box(x+3,y+20,std::clamp(seconds*66/limit,1,66),2,red?0xFFFFA86Cu:0xFFF4CC79u,207);
}

} // namespace

// 预览和发包共用：射线遇障碍即止，友军不挡，多格单位只计首次穿过。
std::array<int, 2> PiercingFistTargets(const Snapshot& state, const Unit& actor, int target, int reach,
    std::bitset<kBoardCells>* path)
{
    std::array<int, 2> picks{-1, -1};
    if (path) path->reset();
    if (!ValidCell(actor.cell) || !ValidCell(target) || actor.cell == target) return picks;
    const auto delta = Difference(actor.cell, target);
    if (Distance(delta) > (std::min)(reach, 5) || (delta.x && delta.y && std::abs(delta.x) != std::abs(delta.y))) return picks;
    const int dx = std::clamp(delta.x, -1, 1), dy = std::clamp(delta.y, -1, 1);
    auto [x, y] = Grid(actor.cell);
    for (int step = 1; step <= 5 && picks[1] < 0; ++step) {
        x += dx;
        y += dy;
        if (x < 0 || y < 0 || x >= kBoardWidth || y >= kBoardWidth) break;
        const int cell = y * kBoardWidth + x;
        if (state.blocked.test(cell)) break;
        if (path) path->set(cell);
        for (const auto& member : state.units) {
            if (member.enemy == actor.enemy || !EligibleRecipient(member, false)
                || FootprintDistance(cell, 1, member.cell, member.size) != 0) continue;
            if (picks[0] != member.id) picks[picks[0] < 0 ? 0 : 1] = member.id;
            break;
        }
    }
    return picks;
}

bool ReliefBladeHasTarget(const Snapshot& state, const Unit& center)
{
    return std::ranges::any_of(state.units, [&](const Unit& member) {
        return member.enemy != center.enemy && EligibleRecipient(member, false)
            && FootprintDistance(center.cell, center.size, member.cell, member.size) == 1;
    });
}

const Cast* EarlyWarningCast(const Snapshot& state, const Unit& actor, const Unit& enemy)
{
    if (!state.professionCrafts4 || enemy.enemy == actor.enemy || !EligibleRecipient(enemy, false)) return nullptr;
    const auto cast = std::ranges::find(state.casts, enemy.id, &Cast::unit);
    if (cast == state.casts.end() || cast->warningCells.none()) return nullptr;
    for (const auto& member : state.units) {
        if (member.enemy == actor.enemy && EligibleRecipient(member, false)
            && (cast->warningCells & Footprint(member)).any()) return &*cast;
    }
    return nullptr;
}

bool HasOtherCraftAlly(const Snapshot& state, const Unit& actor, const Skill& skill)
{
    const auto area = TacticalAreaCells(skill.area, actor.cell, actor.cell, skill.range);
    return std::ranges::any_of(state.units, [&](const Unit& member) {
        return member.id != actor.id && member.enemy == actor.enemy && EligibleRecipient(member, false)
            && (area & Footprint(member)).any();
    });
}

bool ValidNewCraftChoice(const Snapshot& state, const Unit& actor, const Skill& skill, int target, std::uint64_t key)
{
    if (!IsNewCraft(skill.tech) || !JobCraftEnabled(state,skill.tech) || key > kBoardCells) return false;
    const CraftBoard board(state,actor,skill);
    Highlight preview;
    return board.Build(target,preview) && (!key || board.Step(preview.areaCenter,static_cast<int>(key)-1));
}

static bool HasCraftTarget(const Snapshot& state, const Unit& actor, const Skill& skill)
{
    if (IsNewCraft(skill.tech)) return CraftBoard(state,actor,skill).HasTarget();
    if (skill.tech == kSacredSwapTech)
        return std::ranges::any_of(state.units, [](const Unit& member) { return member.swapTarget; });
    if (skill.tech == kReturnOriginTech) return actor.dualForm && HasOtherCraftAlly(state, actor, skill);
    if (skill.tech == kResonanceTech || skill.tech == kEarlyWarningTech || skill.tech == kInsightTech)
        return std::ranges::any_of(state.units, [&](const Unit& member) {
            return member.enemy != actor.enemy && EligibleRecipient(member, false)
                && FootprintDistance(actor.cell, actor.size, member.cell, member.size) <= skill.range
                && (skill.tech != kResonanceTech || state.resonancePreview[member.id])
                && (skill.tech != kEarlyWarningTech || EarlyWarningCast(state, actor, member));
        });
    if (skill.tech == kPiercingFistTech) return PiercingFistRange(state, actor, skill.range).any();
    if (skill.tech == kHomeHymnTech || skill.tech == kReliefBladeTech)
        return std::ranges::any_of(state.units, [&](const Unit& member) {
            return member.enemy == actor.enemy && EligibleRecipient(member, TargetsFallenAlly(skill))
                && FootprintDistance(actor.cell, actor.size, member.cell, member.size) <= skill.range
                && (skill.tech != kReliefBladeTech || ReliefBladeHasTarget(state, member));
        });
    return true;
}

std::bitset<kBoardCells> TacticalAreaCells(const Area& area, int origin, int target, int reach,
    int lockedDirection, int legacyRadius)
{
    std::bitset<kBoardCells> cells;
    if (area.shape == Shape::All) {
        return cells.set();
    }
    const bool directional = Directional(area);
    const int anchor = directional && !area.centeredRow ? origin : target;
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
    if (area.extended && area.shape == Shape::Line) {
        if (!ValidCell(target)) return cells;
        const auto [dx, dy] = Difference(origin, target);
        const int size = area.width;
        for (int cell = 0; cell < kBoardCells; ++cell) {
            const auto [x, y] = Difference(origin, cell);
            if (dx * x + dy * y <= 0) continue;
            const int gap = 2 * std::abs(x * dy - y * dx) - std::abs(dx) - std::abs(dy);
            if (gap <= 0 || gap * gap < size * size * (dx * dx + dy * dy)) cells.set(cell);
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
        return static_cast<float>(std::max(0, area.diameter - (area.extended ? 0 : 1))) * 0.5f;
    }
    int radiusSquared = 0;
    for (const auto& [x, y] : (*area.offsetsByDirection)[0]) {
        radiusSquared = std::max(radiusSquared, x * x + y * y);
    }
    return std::sqrt(static_cast<float>(radiusSquared));
}

session::ClientSession* CommandSession(session::ClientSession& session)
{
    const auto& display = session.Tactical();
    if (!display.controls || !display.controls->ready || !display.latest || display.ending
        || !display.view || display.view->stage != ViewState::Stage::Playing
        || display.view->playback || display.view->rehearsal || !display.frames.empty()) {
        return nullptr;
    }
    const auto control = ResolveControl(session);
    auto* source = control.commandSession;
    if (!source || !control.synchronized) return nullptr;
    const auto& battle = source->Tactical();
    if (!battle.latest || battle.submitted || battle.ending || Remaining(battle) == 0) return nullptr;

    const auto& current = *battle.latest;
    const auto& visual = display.view->visual;
    const auto& controls = *display.controls;
    if (current.serverInstance != visual.serverInstance || current.lease != visual.lease
        || current.wave != visual.wave || current.sequence != visual.sequence
        || current.revision != visual.revision || current.active != visual.active
        || current.lease != controls.lease || current.wave != controls.wave
        || current.sequence != controls.sequence || current.active != controls.active
        || control.modeEpoch != controls.modeEpoch || control.controllerId != controls.controllerId
        || control.centralized != controls.centralized || GetControlIdentity(*source) != controls.commandIdentity) {
        return nullptr;
    }
    const auto* unit = FindUnit(current, current.active);
    return unit && !unit->enemy && unit->hp > 0 && unit->owner == current.owner ? source : nullptr;
}

const Unit* CommandUnit(session::ClientSession& session)
{
    auto* source = CommandSession(session);
    if (!source) return nullptr;
    const auto& state = *source->Tactical().latest;
    return FindUnit(state, state.active);
}

bool OptionMenuAvailable(session::ClientSession& session, Kind kind)
{
    auto* source = CommandSession(session);
    if (!source) return false;
    const auto& state = *source->Tactical().latest;
    return kind == Kind::Item ? state.items.has_value() : kind == Kind::Pet && state.pets.has_value();
}

const ItemOption* ItemForSlot(session::ClientSession& session, int slot)
{
    auto* source = CommandSession(session);
    if (!source) return nullptr;
    const auto& battle = source->Tactical();
    const auto& state = *battle.latest;
    const auto* actor = FindUnit(state, state.active);
    if (battle.pendingBagPage || (actor && actor->id == state.owner
        && state.bagPage != source->UiFrame().native.business.bagCurrentPage)) return nullptr;
    const auto* item = FindOption(state.items, slot);
    return item && (item->type != ItemKind::Bomb || !actor || actor->id != state.owner
        || ui::detail::TacticalBombAvailable(*source, slot, actor->mp)) ? item : nullptr;
}

const PetOption* PetForSlot(session::ClientSession& session, int slot)
{
    auto* source = CommandSession(session);
    if (!source) return nullptr;
    const auto& state = *source->Tactical().latest;
    if (!state.multiPet) return FindOption(state.pets, slot);
    // 点击在场宠物先预览收回。此后点候补即以同一离场宠物查找替换选项。
    if (const auto* pet = FindOwnedBattlePet(state, state.active, slot, false))
        return FindPetAction(state, pet->id, 255);
    const auto* controls = session.Tactical().controls.get();
    const int out = controls && controls->petPreview ? controls->petPreview->choice.petOut : -1;
    return FindPetAction(state, out, slot);
}

void CyclePetReceiver(session::ClientSession& session, int direction)
{
    auto* controls = session.Tactical().controls.get();
    auto* source = CommandSession(session);
    if (!controls || !controls->petPreview || !source) return;
    const auto& state = *source->Tactical().latest;
    const auto choice = controls->petPreview->choice;
    const auto* option = FindPetAction(state, choice.petOut, choice.tech);
    if (!state.multiPet || !option || option->slot != 255 || option->giveTo.empty() ||
        controls->petPreview->revision != state.revision || option->key != choice.key) return;
    const auto& receivers = option->giveTo;
    const auto current = std::ranges::find(receivers, choice.tech - 256);
    const int size = static_cast<int>(receivers.size()) + 1;
    const int index = current == receivers.end() ? 0 : static_cast<int>(current - receivers.begin()) + 1;
    const int next = (index + size + direction) % size;
    ChooseAction(session, {Kind::Pet, next ? 256 + receivers[next - 1] : 255, choice.key, -1, choice.petOut});
}

void HoverOption(session::ClientSession& session, ActionChoice choice)
{
    auto* controls = session.Tactical().controls.get();
    if (!controls || controls->optionMenu != choice.kind || !ActionAvailable(session, choice)) return;
    if (choice.kind == Kind::Pet && controls->petPreview &&
        (controls->petPreview->choice.tech != choice.tech || controls->petPreview->choice.petOut != choice.petOut)) return;
    controls->hoveredAction = choice;
    if (controls->gamepadOptionSlot < 0) {
        if (const auto* mouse = session.UiFrame().mouse.state.get()) {
            controls->gamepadPointerX = mouse->mouseX.Peek();
            controls->gamepadPointerY = mouse->mouseY.Peek();
        }
    }
    if (choice.kind == Kind::Pet) {
        auto* source = CommandSession(session);
        const auto* pet = source ? FindPetAction(*source->Tactical().latest, choice.petOut, choice.tech) : nullptr;
        if (pet && pet->out >= 0) {
            const auto* departing = FindUnit(*source->Tactical().latest, pet->out);
            if (departing && ValidCell(departing->cell)) {
                controls->highlight.targetCells.set(departing->cell);
                controls->highlight.targetUnit = departing->id;
                controls->highlight.friendly = true;
            }
        }
        if (pet && ValidCell(pet->cell)) {
            controls->highlight.area.set(pet->cell);
            controls->highlight.friendly = true;
        }
    }
}

bool ActionAvailable(session::ClientSession& session, ActionChoice choice)
{
    auto* source = CommandSession(session);
    if (!source || choice.kind == Kind::Wait) {
        return false;
    }
    const auto& state = *source->Tactical().latest;
    const auto* actor = FindUnit(state, state.active);
    if (!state.traitChoices.empty())
        return choice.tech == 0 && choice.key == 0 && (choice.kind == PetTraitCommand(actor->petTrait)
            || (choice.kind == Kind::Defend && ValidPetTraitChoice(state, *actor, choice.kind, -1)));
    if (choice.kind == Kind::Item) {
        const auto* option = ItemForSlot(session, choice.tech);
        return option && option->key == choice.key && state.bagPage == choice.bagPage;
    }
    if (choice.kind == Kind::Pet) {
        const auto* option = FindPetAction(state, choice.petOut, choice.tech);
        return option && option->key == choice.key;
    }
    if (choice.kind == Kind::Link) return link::StartIssue(state).empty();
    if (choice.kind == Kind::Transform) {
        return CopyCharacter(*actor) && actor->transformMode >= 0;
    }
    const auto* forecast = Forecast(state, choice);
    if (choice.kind == Kind::Escape && actor->id != actor->owner && !actor->mercenary) {
        return false;
    }
    if ((state.preview || choice.kind == Kind::Defend || choice.kind == Kind::Escape) &&
        (!forecast || !forecast->available)) {
        return false;
    }
    if (choice.kind == Kind::Interrupt) {
        return (actor->id == actor->owner || actor->mercenary) && actor->hasInterrupt && actor->maxCp > 0 && forecast
            && Affordable(ReadCost(*forecast), state, *actor);
    }
    if (choice.kind != Kind::Skill) {
        return true;
    }
    const auto* skill = FindSkill(*actor, choice.tech);
    if (IsJobCraftTech(choice.tech) && (!JobCraftEnabled(state, choice.tech) || !CopyCharacter(*actor)
        || !forecast || !skill || !HasCraftTarget(state, *actor, *skill))) return false;
    if (state.statusV2 && IsPurifySpell(choice.tech) && std::ranges::none_of(state.units, [&](const Unit& unit) {
        return unit.enemy == actor->enemy && CanCleanse(unit);
    })) return false;
    if (choice.tech == kDualFormTech) {
        if (choice.key < 1 || choice.key > 2 || static_cast<int>(choice.key) == actor->dualForm) return false;
    } else if (choice.key && !(HasCraftStep(choice.tech) && choice.key <= kBoardCells)
        && !(skill && skill->shotsMin && choice.key <= kBoardCells)
        && !(choice.key == 86 && PetTraitOption(actor->petTrait, choice.kind, choice.tech))) return false;
    if (choice.tech == kBloodOathTech && actor->hp <= BloodOathCost(*actor)) return false;
    return skill && skill->eligible && Affordable(forecast ? ReadCost(*forecast) : ReadCost(*skill), state, *actor);
}

std::wstring ActionUnavailableReason(session::ClientSession& session, ActionChoice choice)
{
    if (ActionAvailable(session, choice)) return {};
    auto* source = CommandSession(session);
    const auto* actor = CommandUnit(session);
    if (!source || !actor) return L"当前不是可操作回合";
    const auto& state = *source->Tactical().latest;
    const auto* skill = choice.kind == Kind::Skill ? FindSkill(*actor, choice.tech) : nullptr;
    if (choice.kind == Kind::Link) return link::StartIssue(state);
    if (choice.kind == Kind::Skill && !skill) return L"技能列表已更新";
    if (skill && !skill->eligible && (skill->tech == kBloodOathTech || skill->tech == kSoulReturnTech
        || skill->tech == 97113)) return L"需要装备可用的剑或枪";
    if (skill && !skill->eligible) return L"职业、等级或装备资格不符";
    if (skill && skill->tech == kDualFormTech) {
        if (choice.key < 1 || choice.key > 2) return L"请选择攻姿或守姿";
        if (static_cast<int>(choice.key) == actor->dualForm)
            return std::format(L"已在{}，剩余 {} 次行动", actor->dualForm == 1 ? L"攻姿" : L"守姿", actor->formTurns);
    }
    if (skill && skill->tech == kReturnOriginTech && !actor->dualForm) return L"须先进入攻姿或守姿";
    const auto* forecast = Forecast(state, choice);
    const Cost cost = forecast ? ReadCost(*forecast) : skill ? ReadCost(*skill) : Cost{};
    if (!Affordable(cost, state, *actor)) {
        if (cost.cp && cost.owner >= 0 && !FindUnit(state, cost.owner)) return L"CP 所属单位当前不可用";
        return cost.cp ? L"CP 不足" : L"MP 不足";
    }
    if (skill || choice.kind == Kind::Interrupt) {
        const bool magic = skill && (state.statusV2 ? skill->magic || NewCraftMagic(skill->tech) : IsMagicMenuSkill(*skill));
        const bool craft = state.statusV2 ? choice.kind == Kind::Interrupt || cost.cp || (skill && skill->usesCp) : !magic;
        for (const auto* effect : OrderedStatuses(*actor)) {
            if ((magic && effect->kind == 11) || (craft && effect->kind == 1))
                return std::wstring(StatusName(*effect)) + L"中";
        }
    }
    if (choice.kind == Kind::Interrupt && forecast) {
        if (forecast->cp > actor->cp) return L"CP 不足";
        return L"范围内没有可打断的魔法吟唱";
    }
    if (skill && state.statusV2 && ((skill->tech == kPurifyTech && !HasCraftTarget(state,*actor,*skill))
        || (IsPurifySpell(skill->tech) && std::ranges::none_of(state.units,[&](const Unit& unit) {
            return unit.enemy == actor->enemy && CanCleanse(unit);
        })))) return L"范围内没有可解除异常的友方";
    if (skill && skill->tech == kMarchOrderTech && forecast && !forecast->available)
        return L"当前没有可提前行动的同伴";
    if (skill && skill->tech == kBloodOathTech && actor->hp <= BloodOathCost(*actor))
        return L"生命不足，支付后须保留 1 HP";
    if (skill && forecast && (!forecast->available || !HasCraftTarget(state, *actor, *skill))) {
        if (IsNewCraft(skill->tech)) {
            if (!skill->eligible || !forecast->available) return L"请检查武器、CP 和战技状态";
            if (skill->tech == 97108) return L"请让自己的出战宠物靠近敌人";
            if (skill->tech == 97102) return L"没有可让敌人向两侧退开的冲锋路线";
            if (skill->tech == 97112) return L"须能到达友军与敌人相邻的位置";
            return L"范围内没有可命中的敌人";
        }
        if (skill->tech == kLanceWallTech) return L"范围内没有可保护的同伴";
        if (skill->tech == kHomeHymnTech) return L"范围内没有可复苏的队友";
        if (skill->tech == kReliefBladeTech) return L"范围内没有需要解围的友军";
        if (skill->tech == kPiercingFistTech) return L"八个方向的直线上没有敌人";
        if (skill->tech == kReturnOriginTech) return L"范围内没有其他存活友军";
        if (skill->tech == kSacredSwapTech) return L"没有可换位的友军，请检查移动力、路径和队友许可";
        if (skill->tech == kEarlyWarningTech) return L"射程内没有覆盖友军的固定预警";
        if (skill->tech == kResonanceTech || skill->tech == kInsightTech) return L"范围内没有可选的敌人";
    }
    if (choice.kind == Kind::Escape && actor->id != actor->owner && !actor->mercenary) return L"宠物不能发起逃跑";
    if (choice.kind == Kind::Transform && !CopyCharacter(*actor)) return L"当前行动者不能使用精灵变身";
    return L"当前状态或目标条件不满足";
}

std::wstring ActionScopeText(session::ClientSession& session, ActionChoice choice)
{
    auto* source = CommandSession(session);
    const auto* actor = CommandUnit(session);
    if (!source || !actor) return L"范围数据待同步";
    const auto selection = ReadSelection(*source->Tactical().latest, *actor, choice);
    if (choice.kind == Kind::Skill && selection.command == 42 && !selection.move)
        return L"原地反击 · 不会自动接近敌人";
    if (choice.kind == Kind::Skill && selection.command == 40)
        return std::format(L"护卫移动力范围内的友军 · 当前 {} 格 · 超距暂停，返回恢复", selection.reach);
    if (choice.kind == Kind::Skill && IsNewCraft(choice.tech)) {
        const auto& profile = NewCraft(choice.tech);
        const auto* skill = FindSkill(*actor,choice.tech);
        if (!skill) return L"范围数据待同步";
        if (choice.tech == kPurifyTech)
            return std::format(L"友方含自己 {} 格 · {} · 立即净化",skill->range,skill->level >= 3 ? std::format(L"直径 {} 格", skill->area.diameter) : L"单体");
        const auto aim = profile.aim == CraftAim::Self ? L"自身" : profile.aim == CraftAim::Pet ? L"自己的宠物" :
            profile.aim == CraftAim::Ally ? L"友方含自己" : profile.landing ? L"空地" :
            profile.aim == CraftAim::Ground ? L"地点" : L"敌方";
        const auto shape = profile.pattern == CraftPattern::Circle ? L"圆" : profile.pattern == CraftPattern::Square ?
            L"方" : profile.pattern == CraftPattern::Row ? L"横排" : profile.pattern == CraftPattern::Wings ?
            L"侧翼" : L"直线";
        std::wstring result = aim;
        if (skill->range) result += std::format(L" {} 格",skill->range);
        result += std::format(L" · {} {} · 最多 {} 敌",shape,
            profile.pattern == CraftPattern::Circle ? skill->area.diameter : profile.span,CraftTargetLimit(choice.tech,skill->level));
        return result;
    }
    std::wstring result = selection.recipients == Recipients::Self ? L"自身"
        : selection.recipients == Recipients::Ally ? L"我方" : selection.recipients == Recipients::Enemy ? L"敌方" : L"双方";
    if (selection.aim == Aim::Ground) result = L"地点 / " + result;
    if (const auto* volley = SpiracleVolley(*actor, choice))
        return std::format(L"可移动 · 射程 {} · 圆 {} · {}～{} 发", selection.reach, selection.area.diameter,
            volley->shotsMin, volley->shotsMax);
    if (choice.kind == Kind::Attack && actor->speciesMove >= 0 && source->Tactical().latest->traitChoices.empty()) {
        auto hint = std::format(L"{} · 移动 {} · 射程 {} · {}", kSpeciesTravel[actor->speciesTravel],
            actor->speciesMove, selection.reach, kSpeciesShapes[actor->speciesShape]);
        if (actor->speciesShape) hint += std::format(L" · 副目标 {}%", kSpeciesSecondaryPct[actor->speciesShape]);
        return hint;
    }
    if (choice.kind == Kind::Attack && actor->knife)
        return std::format(L"纵列最多 2 人 · 射程 {} · 共用 50%～80% 倍率", selection.reach);
    if (choice.kind == Kind::Attack && actor->boomerang)
        return std::format(L"整条横线 · 射程 {} · 共用 10%～60% 倍率", selection.reach);
    const bool centered = choice.kind == Kind::Skill && IsSelfCenteredCraft(choice.tech);
    if (centered) result = choice.tech == kSmokeVeilTech ? L"自身周围 · 含自己" : L"自身周围 · 其他友军";
    if (choice.kind == Kind::Skill && choice.tech == kDualFormTech)
        return choice.key == 1 ? L"自身 · 攻姿" : L"自身 · 守姿";
    if (choice.kind == Kind::Skill && choice.tech == kEarlyWarningTech)
        return L"选准备中的敌人 · 保护落区友军 · 射程 " + std::to_wstring(selection.reach);
    if (choice.kind == Kind::Skill && choice.tech == kSacredSwapTech) result = L"获准换位的友军";
    if (choice.kind == Kind::Skill && choice.tech == kOathGuardTech) result = L"其他友军";
    if (choice.kind == Kind::Skill && choice.tech == kHomeHymnTech) result = L"可复苏的倒地队友";
    if (choice.kind == Kind::Skill && choice.tech == kReliefBladeTech)
        return L"选友军 · 周围八格敌人 · 射程 " + std::to_wstring(selection.reach);
    if (choice.kind == Kind::Skill && choice.tech == kPiercingFistTech)
        return std::format(L"八方向 · 射程 {} 格 · 贯穿 {} 格 · 前两名敌人", selection.reach, selection.area.length);
    result += L" · ";
    switch (selection.area.shape) {
    case Shape::Single: result += !selection.area.fromTemplate && selection.legacyRadius > 0
        ? L"方形半径 " + std::to_wstring(selection.legacyRadius) : L"单体"; break;
    case Shape::Circle: result += selection.area.diameter > 0
        ? L"圆形直径 " + std::to_wstring(selection.area.diameter) : L"圆形模板范围"; break;
    case Shape::Line:
        result += selection.area.extended ? std::format(L"宽 {} 格 · 延伸至边界", selection.area.width)
            : selection.area.centeredRow ? L"横列" : L"直线";
        break;
    case Shape::Fan: result += L"扇形"; break;
    case Shape::All: result += L"全场范围"; break;
    }
    if (!centered) result += selection.unlimited ? L" · 射程不限" : L" · 射程 " + std::to_wstring(selection.reach);
    const auto& snapshot = *source->Tactical().latest;
    if (selection.melee && snapshot.openingSteps)
        result += L" · 突进 +" + std::to_wstring(snapshot.openingSteps) + L" 格";
    return result;
}

std::wstring SkillCostText(session::ClientSession& session, const Skill& skill, bool showUnknown)
{
    auto* source = CommandSession(session);
    const auto* forecast = source ? Forecast(*source->Tactical().latest, {Kind::Skill, skill.tech}) : nullptr;
    const auto cost = forecast ? ReadCost(*forecast) : ReadCost(skill);
    if (cost.free) return L"无消耗";
    if (!cost.known && !cost.cp && cost.amount >= 0) return L"MP 约" + std::to_wstring(cost.amount);
    if (!cost.known && !showUnknown) return {};
    auto text = std::wstring(cost.cp ? L"CP " : L"MP ") + (cost.known ? std::to_wstring(cost.amount) : L"待结算");
    if (skill.tech == kBloodOathTech) {
        if (const auto* actor = CommandUnit(session)) text += L" + HP " + std::to_wstring(BloodOathCost(*actor));
    }
    return text;
}

bool CommandFrameReady(session::ClientSession& session)
{
    return CommandSession(session) != nullptr;
}

bool InputClockRunning(const BattleSession& battle)
{
    return battle.latest && !battle.latest->inputPending && Remaining(battle) > 0;
}

int CommandRemainingMs(const BattleSession& battle)
{
    return battle.latest ? Remaining(battle) : 0;
}

static ActionPreview::Target ControlTarget(const Snapshot& state, const Unit& actor, ActionChoice choice)
{
    using Target = ActionPreview::Target;
    switch (choice.kind) {
    case Kind::Defend:
    case Kind::Escape:
    case Kind::Pet: return Target::None;
    case Kind::Transform: return Target::Mode;
    default: {
        const auto aim = ReadSelection(state, actor, choice).aim;
        if (aim == Aim::Automatic) return Target::None;
        return aim == Aim::Ground ? Target::Cell : Target::Unit;
    }
    }
}

static bool CheckControlTarget(const Snapshot& state, const Unit& actor, ActionChoice choice,
    ActionPreview::Target type, int target, Highlight& highlight)
{
    using Target = ActionPreview::Target;
    if (type == Target::None) return target == (choice.kind == Kind::Pet ? choice.petOut : -1);
    if (type == Target::Mode) return target == actor.transformMode;
    const auto* unit = type == Target::Unit ? FindUnit(state, target) : nullptr;
    const int cell = type == Target::Cell ? target : (unit ? unit->cell : -1);
    return ValidCell(cell) && UpdateHighlight(highlight, state, actor, choice, cell,
        unit ? unit->id : -1, true) == target;
}

ActionPreview PreviewControlAction(session::ClientSession& session, ActionChoice choice, std::optional<int> focus)
{
    ActionPreview result;
    auto* source = CommandSession(session);
    if (!source || !ActionAvailable(session, choice)) return result;
    const auto& state = *source->Tactical().latest;
    const auto* actor = FindUnit(state, state.active);
    if (!actor || !ValidCell(actor->cell)) return result;
    result.type = ControlTarget(state, *actor, choice);
    const auto consider = [&](int target) {
        Highlight highlight;
        if (!CheckControlTarget(state, *actor, choice, result.type, target, highlight)) return;
        result.targets.push_back(target);
        if (focus && target == *focus) result.detail = std::move(highlight);
    };
    switch (result.type) {
    case ActionPreview::Target::None: consider(choice.kind == Kind::Pet ? choice.petOut : -1); break;
    case ActionPreview::Target::Mode: consider(actor->transformMode); break;
    case ActionPreview::Target::Cell:
        for (int cell = 0; cell < kBoardCells; ++cell) consider(cell);
        break;
    case ActionPreview::Target::Unit:
        for (const auto& unit : state.units) consider(unit.id);
        break;
    }
    return result;
}

static bool SubmitReadyControlAction(session::ClientSession& session, ActionChoice choice, int target)
{
    auto* source = CommandSession(session);
    if (!source || !ActionAvailable(session, choice)) return false;
    auto& battle = session.Tactical();
    const auto& state = *source->Tactical().latest;
    const auto* actor = FindUnit(state, state.active);
    Highlight highlight;
    if (!actor || !ValidCell(actor->cell) ||
        !CheckControlTarget(state, *actor, choice, ControlTarget(state, *actor, choice), target, highlight))
        return false;

    // MCP 与自动战斗显式传入选项，避免桌面的 Shift 状态改变自动化指令。
    return Send(session, *session.Tactical().controls, choice, target, false);
}

bool SubmitControlAction(session::ClientSession& session, ActionChoice choice, int target)
{
    MarkTacticalManualInput(session);
    return SubmitReadyControlAction(session, choice, target);
}

#include "MercenaryTactics.inc"

static void SelectActionTarget(session::ClientSession& session, ControlsState& controls, ActionChoice choice)
{
    controls.selection = choice;
    controls.linkMembers.clear();
    controls.linkTarget = controls.linkCell = -1;
    controls.linkPanel = controls.linkConfirm = controls.linkBack = {};
    if (choice.kind == Kind::Link) {
        if (const auto* actor = CommandUnit(session)) controls.linkMembers.push_back(actor->id);
    }
    controls.gamepadQuickAim = false;
    controls.gamepadAimStarted = false;
    controls.gamepadAimCell = controls.gamepadAimUnit = -1;
    HideMenus(session, controls);
}

static bool PetPreviewCurrent(session::ClientSession& session, const ControlsState& controls)
{
    auto* source = CommandSession(session);
    if (!source || controls.optionMenu != Kind::Pet || !controls.petPreview) return false;
    const auto& preview = *controls.petPreview;
    const auto* option = FindPetAction(*source->Tactical().latest, preview.choice.petOut, preview.choice.tech);
    return option && option->key == preview.choice.key && option->cell == preview.cell
        && source->Tactical().latest->revision == preview.revision;
}

bool PetOptionConfirmsPreview(const ControlsState& controls, const PetOption& pet) noexcept
{
    const auto& preview = controls.petPreview;
    return preview && preview->choice.petOut == pet.out &&
        (preview->choice.tech == pet.slot || (preview->choice.tech >= 256 && pet.slot == 255));
}

void ConfirmPetOption(session::ClientSession& session)
{
    auto* controls = session.Tactical().controls.get();
    if (!controls || !controls->petPreview) return;
    if (!PetPreviewCurrent(session, *controls)) {
        controls->petPreview.reset();
        return;
    }
    const auto choice = controls->petPreview->choice;
    controls->petPreview.reset();
    Send(session, *controls, choice, choice.petOut);
}

void ChooseAction(session::ClientSession& session, ActionChoice choice)
{
    auto* source = CommandSession(session);
    if (!source || !ActionAvailable(session, choice)) {
        return;
    }
    auto& controls = *session.Tactical().controls;
    if (UsesOption(choice.kind) && controls.optionMenu != choice.kind) return;
    audio::PlaySe_52C450(session, 51, 320);
    if (choice.kind == Kind::Transform) {
        if (const auto* actor = CommandUnit(session)) Send(session, controls, choice, actor->transformMode);
        return;
    }
    if (choice.kind == Kind::Pet) {
        if (const auto* option = FindPetAction(*source->Tactical().latest, choice.petOut, choice.tech)) {
            controls.petPreview = ControlsState::PendingPet{choice, source->Tactical().latest->revision, option->cell};
            controls.highlight = {};
            HoverOption(session, choice);
        }
        return;
    }
    if (choice.kind == Kind::Defend || choice.kind == Kind::Escape) {
        Send(session, controls, choice, -1);
        return;
    }
    const auto& state = *source->Tactical().latest;
    if (ReadSelection(state, *FindUnit(state, state.active), choice).aim == Aim::Automatic) {
        Send(session, controls, choice, -1);
        return;
    }
    SelectActionTarget(session, controls, choice);
}

void BackFromSkills(session::ClientSession& session)
{
    auto& controls = *session.Tactical().controls;
    if (controls.skillGroup >= 0) {
        controls.skillGroup = -1;
        controls.skillScroll = controls.skillParentScroll;
        controls.skillFocus = controls.skillParentFocus;
        controls.skillDetailScroll = 0;
        return;
    }
    CloseWindow(session, ui::WindowId_Skill);
    controls.skills = false;
}

void ToggleSkills(session::ClientSession& session, SkillMenu menu)
{
    const auto* actor = CommandUnit(session);
    auto* source = CommandSession(session);
    if (!actor || !source || (menu == SkillMenu::Magic &&
        std::ranges::none_of(actor->skills, IsMagicMenuSkill))) return;
    auto& controls = *session.Tactical().controls;
    if (controls.skills && controls.skillMenu == menu) {
        BackFromSkills(session);
        return;
    }
    CloseOptionMenu(session, controls);
    controls.optionReturnToCrafts = false;
    controls.skills = true;
    controls.skillMenu = menu;
    controls.skillGroup = -1;
    controls.skillDetailScroll = 0;
    const auto& battle = source->Tactical();
    const int subject = actor->id == actor->owner ? 0 : 1;
    if (menu == SkillMenu::Magic) {
        controls.magicSchool = actor->mercenary || actor->master >= 0 ? kAllMagicSchools : battle.magicSchool[subject];
        const auto hasSchool = [&](int school) {
            return std::ranges::any_of(actor->skills, [&](const Skill& skill) {
                return IsMagicMenuSkill(skill) && static_cast<int>(skill.school) == school;
            });
        };
        if (controls.magicSchool != kAllMagicSchools && !hasSchool(controls.magicSchool))
            controls.magicSchool = kAllMagicSchools;
        controls.skillScroll = actor->mercenary || actor->master >= 0 || controls.magicSchool == kAllMagicSchools
            ? 0 : battle.magicSkillScroll[subject][controls.magicSchool];
    } else if (actor->id == actor->owner || (actor->id != actor->owner && actor->master < 0))
        controls.skillScroll = subject == 0 ? battle.playerSkillScroll : battle.petSkillScroll;
    controls.skillFocus = controls.skillScroll;
    PositionMenus(session, controls, *actor);
}

void ToggleOptionMenu(session::ClientSession& session, Kind kind)
{
    if (!OptionMenuAvailable(session, kind)) return;
    auto& controls = *session.Tactical().controls;
    if (controls.optionMenu == kind) {
        CloseOptionMenu(session, controls);
    } else {
        controls.optionReturnToCrafts = kind == Kind::Pet && controls.skills && controls.skillMenu == SkillMenu::Crafts;
        OpenOptionMenu(session, controls, kind);
    }
}

#include "TacticalLinkControls.inc"

static void CancelTargetSelection(session::ClientSession& session, ControlsState& controls)
{
    const auto kind = controls.selection->kind;
    controls.linkMembers.clear();
    controls.linkTarget = controls.linkCell = -1;
    controls.linkPanel = controls.linkConfirm = controls.linkBack = {};
    controls.gamepadAimCell = controls.gamepadAimUnit = -1;
    controls.selection.reset();
    if (!controls.gamepadQuickAim && (kind == Kind::Skill || kind == Kind::Interrupt)) controls.skills = true;
    controls.gamepadQuickAim = false;
    if (kind == Kind::Item && OptionMenuAvailable(session, kind)) OpenOptionMenu(session, controls, kind);
}

static void BackFromCurrentMenu(session::ClientSession& session, ControlsState& controls)
{
    if (auto* source = CommandSession(session); source && !source->Tactical().latest->traitChoices.empty()) {
        Send(session, controls, {Kind::Defend}, -1);
    } else if (controls.selection) {
        if (controls.selection->kind == Kind::Link) {
            LinkBack(controls);
            return;
        }
        if (controls.selection->stepTarget >= 0) {
            controls.selection->stepTarget = -1;
            controls.gamepadAimCell = controls.gamepadAimUnit = -1;
            controls.highlight = {};
            return;
        }
        const auto* actor = source ? CommandUnit(session) : nullptr;
        if (actor && controls.selection->key && SpiracleVolley(*actor, *controls.selection)) {
            controls.selection->key = 0;
            controls.highlight = {};
            return;
        }
        CancelTargetSelection(session, controls);
    } else if (controls.skills) {
        BackFromSkills(session);
    } else if (controls.petPreview) {
        const auto choice = controls.petPreview->choice;
        if (source && choice.petOut >= 0 && choice.tech != 255 && PetPreviewCurrent(session, controls)) {
            const auto& state = *source->Tactical().latest;
            if (const auto* recall = FindPetAction(state, choice.petOut, 255)) {
                if (const auto* pet = FindUnit(state, choice.petOut); pet && controls.gamepadOptionSlot >= 0)
                    controls.gamepadOptionSlot = pet->petSlot;
                ChooseAction(session, {Kind::Pet, 255, recall->key, -1, choice.petOut});
                return;
            }
        }
        controls.petPreview.reset();
        controls.hoveredAction.reset();
        controls.highlight = {};
    } else if (controls.optionMenu) {
        const bool crafts = controls.optionReturnToCrafts;
        CloseOptionMenu(session, controls);
        controls.optionReturnToCrafts = false;
        if (crafts) ToggleSkills(session, SkillMenu::Crafts);
    }
}

MenuActionResult ApplyMenuAction(session::ClientSession& session, MenuAction action, int tech)
{
    using Result = MenuActionResult;
    if (!CommandFrameReady(session)) return Result::NotReady;
    const auto* actor = CommandUnit(session);
    if (!actor || !ValidCell(actor->cell)) return Result::NotReady;
    auto& battle = session.Tactical();
    auto& controls = *battle.controls;

    if (action != MenuAction::Back && !CommandSession(session)->Tactical().latest->traitChoices.empty())
        return Result::Unavailable;
    switch (action) {
    case MenuAction::Commands:
        controls.commandsCollapsed = false;
        controls.selection.reset();
        if (controls.skills) CloseWindow(session, ui::WindowId_Skill);
        controls.skills = false;
        CloseOptionMenu(session, controls);
        PositionMenus(session, controls, *actor);
        return Result::Applied;
    case MenuAction::Skills: // 保留旧自动化入口，现指向战技。
    case MenuAction::Crafts:
    case MenuAction::Magic: {
        if (controls.selection) return Result::Unavailable;
        const auto menu = action == MenuAction::Magic ? SkillMenu::Magic : SkillMenu::Crafts;
        if (!controls.skills || controls.skillMenu != menu) ToggleSkills(session, menu);
        return controls.skills && controls.skillMenu == menu ? Result::Applied : Result::Unavailable;
    }
    case MenuAction::Back:
        BackFromCurrentMenu(session, controls);
        PositionMenus(session, controls, *actor);
        return Result::Applied;
    case MenuAction::Items:
    case MenuAction::Pets: {
        const auto kind = action == MenuAction::Items ? Kind::Item : Kind::Pet;
        if (controls.selection || !OptionMenuAvailable(session, kind)) return Result::Unavailable;
        if (controls.optionMenu != kind) ToggleOptionMenu(session, kind);
        PositionMenus(session, controls, *actor);
        return controls.optionMenu == kind ? Result::Applied : Result::Unavailable;
    }
    case MenuAction::Attack:
    case MenuAction::Move:
    case MenuAction::Skill: {
        const Kind kind = action == MenuAction::Attack ? Kind::Attack
            : action == MenuAction::Move ? Kind::Move : Kind::Skill;
        const ActionChoice choice{kind, tech};
        if (!ActionAvailable(session, choice)) return Result::Unavailable;
        const auto& state = *ResolveControl(session).commandSession->Tactical().latest;
        if (ReadSelection(state, *actor, choice).aim == Aim::Automatic) return Result::AutomaticTarget;
        SelectActionTarget(session, controls, choice);
        return Result::Applied;
    }
    }
    return Result::Unavailable;
}

namespace {

template<class Position>
int DirectionalFocus(const std::vector<int>& choices, int current, int dx, int dy, Position position)
{
    if ((!dx && !dy) || current < 0) return current;
    const auto origin = position(current);
    int best = current;
    auto bestScore = std::tuple{std::numeric_limits<int>::max(), std::numeric_limits<int>::max(), best};
    for (const int choice : choices) {
        if (choice == current) continue;
        const auto point = position(choice);
        const int x = point.x - origin.x;
        const int y = point.y - origin.y;
        const int forward = x * dx + y * dy;
        if (forward <= 0) continue;
        const auto score = std::tuple{forward + 3 * std::abs(x * dy - y * dx), x * x + y * y, choice};
        if (score < bestScore) {
            bestScore = score;
            best = choice;
        }
    }
    return best;
}

bool GamepadUsesUnitAim(const Snapshot& state, const Unit& actor, ActionChoice choice)
{
    if (choice.stepTarget >= 0) return false;
    const auto aim = ReadSelection(state, actor, choice).aim;
    return aim == Aim::Ally || aim == Aim::Enemy;
}

std::vector<int> GamepadOptions(session::ClientSession& session, session::ClientSession& source, Kind kind)
{
    std::vector<int> slots;
    const auto& state = *source.Tactical().latest;
    if (kind == Kind::Item && state.items) {
        for (const auto& item : *state.items) if (ItemForSlot(session, item.slot)) slots.push_back(item.slot);
    } else if (kind == Kind::Pet && state.pets) {
        if (state.multiPet) {
            // 按当前窗口实际显示的槽号导航，不能让手柄焦点停在折叠行。
            if (auto* window = VisibleNativeWindow(session, ui::WindowId_BattlePets)) {
                for (int slot = 0; slot < 5; ++slot)
                    if (ui::detail::TacticalPetRowVisible(*window, slot)) slots.push_back(slot);
            }
        } else {
            slots = {0, 1, 2, 3, 4};
            if (PetForSlot(session, 255)) slots.push_back(255);
        }
    }
    return slots;
}

void NavigateGamepadOptions(session::ClientSession& session, session::ClientSession& source,
    ControlsState& controls, Kind kind, int dx, int dy, int cycle, bool confirm)
{
    const auto& state = *source.Tactical().latest;
    const auto& bag = source.UiFrame().native.business;
    const int page = state.bagPage.value_or(bag.bagCurrentPage);
    if (cycle) {
        if (kind == Kind::Item) {
            const int pages = state.bagPages.value_or(bag.bagPageCount);
            if (pages > 1 && SelectTacticalBagPage(session, (page + cycle + pages) % pages))
                controls.gamepadOptionSlot = -1;
        }
    }
    if (kind == Kind::Pet && state.multiPet && dx && controls.petPreview &&
        controls.petPreview->choice.tech >= 255) {
        const auto* recall = PetForSlot(session, 255);
        if (recall && !recall->giveTo.empty()) {
            CyclePetReceiver(session, dx);
            return;
        }
    }
    const auto slots = GamepadOptions(session, source, kind);
    const auto current = std::ranges::find(slots, controls.gamepadOptionSlot);
    int focused = current == slots.end() ? -1 : *current;
    if (focused < 0 && !slots.empty()) {
        if (kind == Kind::Item) focused = slots.front();
        else {
            const auto first = std::ranges::find_if(slots, [&](int slot) { return PetForSlot(session, slot) != nullptr; });
            focused = first != slots.end() ? *first : slots.front();
        }
    } else if (focused >= 0) {
        if (kind == Kind::Item) {
            focused = DirectionalFocus(slots, focused, dx, dy, [](int slot) {
                return Point{(slot - 8) % 5, (slot - 8) / 5};
            });
        } else if (dx || dy || cycle) {
            const auto n = static_cast<int>(slots.size());
            const auto offset = static_cast<int>(current - slots.begin());
            focused = slots[(offset + (cycle ? cycle : dy ? dy : dx) + n) % n];
        }
    }
    controls.gamepadOptionSlot = focused;
    if (kind == Kind::Pet && !state.multiPet && controls.petPreview && controls.petPreview->choice.tech != focused)
        controls.petPreview.reset();
    if (!confirm || cycle) return;
    if (kind == Kind::Item) {
        if (const auto* item = ItemForSlot(session, focused)) {
            ChooseAction(session, {kind, focused, item->key, page});
            return;
        }
    } else if (const auto* pet = PetForSlot(session, focused)) {
        if (PetOptionConfirmsPreview(controls, *pet))
            ConfirmPetOption(session);
        else ChooseAction(session, {kind, pet->slot, pet->key, -1, pet->out});
        return;
    }
    static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
}

void NavigateGamepadAim(session::ClientSession& session, const Snapshot& state, const Unit& actor,
    ControlsState& controls, int dx, int dy, int cycle, bool confirm)
{
    const auto choice = *controls.selection;
    if (choice.kind == Kind::Link) {
        if (controls.linkTarget >= 0) {
            if (confirm) ConfirmLink(session, controls, state);
            return;
        }
        std::vector<int> candidates;
        for (const auto& unit : state.units) {
            if (unit.id == actor.id || !EligibleRecipient(unit, false) || !ValidCell(unit.cell)) continue;
            if (unit.enemy ? controls.linkMembers.size() >= 2 : IsBattleCharacter(unit) == IsBattleCharacter(actor))
                candidates.push_back(unit.id);
        }
        if (candidates.empty()) return;
        const auto it = std::ranges::find(candidates, controls.gamepadAimUnit);
        const int step = cycle ? cycle : dx ? dx : dy;
        const auto size = static_cast<int>(candidates.size());
        const int index = it == candidates.end() ? 0 : (static_cast<int>(it - candidates.begin()) + step + size) % size;
        controls.gamepadAimStarted = true;
        controls.gamepadAimUnit = candidates[index];
        controls.gamepadAimCell = FindUnit(state, controls.gamepadAimUnit)->cell;
        UpdateLink(session, controls, state, controls.gamepadAimCell, controls.gamepadAimUnit, confirm, false);
        return;
    }
    int cell = controls.gamepadAimCell;
    int preferred = -1;
    const auto selection = ReadSelection(state, actor, choice);
    if (choice.stepTarget < 0 && (selection.aim == Aim::Ally || selection.aim == Aim::Enemy)) {
        std::vector<int> candidates;
        for (const auto& unit : state.units) {
            if (!ValidCell(unit.cell) || (unit.enemy != actor.enemy) != (selection.aim == Aim::Enemy)
                || !EligibleRecipient(unit, selection.revive)
                || !SelectableSkillRecipient(selection.command, actor, unit)) continue;
            Highlight preview;
            if (UpdateHighlight(preview, state, actor, choice, unit.cell, unit.id) == unit.id)
                candidates.push_back(unit.id);
        }
        std::ranges::sort(candidates, {}, [&](int id) {
            const auto& unit = *FindUnit(state, id);
            return std::pair{FootprintDistance(actor.cell, actor.size, unit.cell, unit.size), id};
        });
        const auto current = std::ranges::find(candidates, controls.gamepadAimUnit);
        cell = -1;
        if (!candidates.empty()) {
            preferred = current == candidates.end() ? candidates.front() : *current;
            if (cycle && current != candidates.end()) {
                const auto size = static_cast<int>(candidates.size());
                preferred = candidates[(static_cast<int>(current - candidates.begin()) + cycle + size) % size];
            } else {
                preferred = DirectionalFocus(candidates, preferred, dx, dy, [&](int id) {
                    const auto point = Grid(FindUnit(state, id)->cell);
                    return Point{point.x + point.y, point.y - point.x};
                });
            }
            cell = FindUnit(state, preferred)->cell;
        }
    } else {
        const auto prior = Grid(ValidCell(cell) ? cell : actor.cell);
        // 屏幕右上和右下分别是棋盘的 +X 和 +Y。每个方向都走一条菱形边。
        const int x = std::clamp(prior.x + dx, 0, kBoardWidth - 1);
        const int y = std::clamp(prior.y + dy, 0, kBoardWidth - 1);
        cell = y * kBoardWidth + x;
    }
    controls.gamepadAimStarted = true;
    controls.gamepadAimCell = cell;
    controls.gamepadAimUnit = preferred;
    if (!confirm) return;
    Highlight preview;
    const int target = UpdateHighlight(preview, state, actor, choice, cell, preferred);
    if (target >= 0 && Send(session, controls, choice, target)) return;
    static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
}

} // namespace

namespace {

constexpr std::array<std::wstring_view, 4> kSkillSlotNames{L"A", L"B", L"X", L"Y"};

void GamepadNotice(ControlsState& controls, std::wstring text)
{
    controls.gamepadNotice = std::move(text);
    controls.gamepadNoticeUntil = platform::ReadTickCount64() + 1700;
}

int InspectEnemy(const Snapshot& state, int current, int step)
{
    std::vector<int> enemies;
    for (const auto& unit : state.units) {
        if (unit.enemy && !unit.escaped && unit.hp > 0 && ValidCell(unit.cell)) enemies.push_back(unit.id);
    }
    if (enemies.empty()) return -1;
    std::ranges::sort(enemies);
    const auto it = std::ranges::find(enemies, current);
    if (it == enemies.end()) return enemies.front();
    const int count = static_cast<int>(enemies.size());
    return enemies[(static_cast<int>(it - enemies.begin()) + step + count) % count];
}

std::wstring GamepadSkillName(session::ClientSession& source, const Unit& actor, ActionChoice choice)
{
    const auto name = ui::detail::TacticalSkillRowName(source, actor, {choice});
    if (name.empty()) return L"未习得";
    return name.starts_with(L"专属 · ") ? name.substr(5) : name;
}

} // namespace

void EndGamepadInspection(session::ClientSession& session) noexcept
{
    auto* controls = session.Tactical().controls.get();
    if (!controls || (controls->gamepadTimelineRow < 0 && controls->gamepadEnemy < 0)) return;
    if (controls->gamepadEnemy >= 0) {
        controls->statusDetail = {};
        controls->statusScroll = 0;
        controls->statusUnit = -1;
    }
    controls->gamepadTimelineRow = controls->gamepadEnemy = -1;
}

bool NavigateGamepadInspection(session::ClientSession& session, int dx, int dy, int cycle, bool dismiss)
{
    auto& battle = session.Tactical();
    auto* controls = battle.controls.get();
    if (!controls || (controls->gamepadTimelineRow < 0 && controls->gamepadEnemy < 0)) return false;
    if (dismiss || !battle.latest || battle.ending || OtherPanelInFront(session, false)) {
        EndGamepadInspection(session);
    } else if (controls->gamepadTimelineRow >= 0) {
        auto& row = controls->gamepadTimelineRow;
        row = std::max(0, row + (dy ? dy : cycle));
    } else if (dx || cycle) {
        controls->gamepadEnemy = InspectEnemy(*battle.latest, controls->gamepadEnemy, dx ? dx : cycle);
        controls->statusScroll = 0;
    } else if (dy) {
        controls->statusScroll = std::max(0, controls->statusScroll + dy);
    }
    return true;
}

void UseGamepadBattleShortcut(session::ClientSession& session, GamepadBattleShortcut shortcut)
{
    auto& battle = session.Tactical();
    using Shortcut = GamepadBattleShortcut;
    if (!battle.latest || !battle.controls || battle.ending || !battle.view
        || battle.view->stage != ViewState::Stage::Playing) return;
    auto& controls = *battle.controls;
    const auto& state = *battle.latest;
    if (shortcut == Shortcut::MercenaryTactics) {
        if (!state.opening && controls.mercenaryAuto) ToggleTactics(session, controls);
        else GamepadNotice(controls, L"当前没有可设置的参战单位");
        return;
    }
    if (MercenaryTacticsOpen(controls)) return;
    const bool close = (shortcut == Shortcut::Timeline && controls.gamepadTimelineRow >= 0)
        || (shortcut == Shortcut::Enemy && controls.gamepadEnemy >= 0);
    EndGamepadInspection(session);
    controls.gamepadNoticeUntil = 0;
    if (close) return;
    // 旁观会话没有 CommandSession，也必须能够回到主控。
    if (shortcut == Shortcut::ReturnToController) {
        if (!RequestReturnToController(session)) GamepadNotice(controls, L"当前无需返回主控");
        return;
    }
    const bool party = shortcut == Shortcut::Character || shortcut == Shortcut::Pet;
    if (state.opening || OtherPanelInFront(session, false, party)) {
        GamepadNotice(controls, L"请先关闭前方窗口或等待战斗开始");
        return;
    }
    if (shortcut == Shortcut::ToggleCommands) {
        if (controls.ShowCommandToggle() && CommandFrameReady(session))
            controls.commandsCollapsed = !controls.commandsCollapsed;
        else GamepadNotice(controls, L"请在指令菜单操作");
        return;
    }
    if (shortcut == Shortcut::Timeline) {
        controls.gamepadTimelineRow = 0;
        controls.timelineScroll = 0;
        return;
    }
    if (shortcut == Shortcut::Enemy) {
        controls.inspectedAlly = -1;
        controls.gamepadEnemy = InspectEnemy(state, controls.gamepadAimUnit, 0);
        if (controls.gamepadEnemy < 0) GamepadNotice(controls, L"当前没有可查看的敌人");
        return;
    }
    if (controls.selection) {
        GamepadNotice(controls, L"请先取消目标选择");
        return;
    }
    const bool pet = shortcut == Shortcut::Pet;
    const auto* acting = FindUnit(state, state.active);
    const int master = acting && acting->mercenary ? acting->id
        : acting && acting->master >= 0 ? acting->master : state.owner;
    if (state.multiPet) {
        std::vector<const Unit*> members;
        for (const auto& card : ReadPartyLayout(state)) {
            const auto* unit = FindUnit(state, card.unit);
            if (unit && pet != IsBattleCharacter(*unit)) members.push_back(unit);
        }
        if (members.empty()) { GamepadNotice(controls, pet ? L"当前没有出战宠物" : L"当前没有出战角色"); return; }
        auto next = std::ranges::find(members, controls.gamepadPartyId, &Unit::id);
        if (next == members.end() || ++next == members.end()) next = members.begin();
        controls.gamepadPartyId = (*next)->id;
        InspectPartyMember(session, controls, state, **next);
        return;
    }
    const auto member = std::ranges::find_if(state.units, [&](const Unit& unit) {
        if (!IsPartyUnit(unit)) return false;
        if (pet) return !unit.mercenary && unit.id != unit.owner && PetMaster(unit) == master;
        return unit.id == master && (unit.id == unit.owner || unit.mercenary);
    });
    if (member != state.units.end()) InspectPartyMember(session, controls, state, *member);
    else GamepadNotice(controls, pet ? L"当前没有出战宠物" : L"当前没有出战角色");
}

static bool CanUseGamepadSkillSlots(const Snapshot& state, const Unit& actor)
{
    return !actor.mercenary && (IsBattleCharacter(actor) || !actor.petTag.empty() ||
        (actor.master < 0 && !state.multiPet));
}

void UseGamepadSkillSlot(session::ClientSession& session, int slot)
{
    auto* controls = session.Tactical().controls.get();
    if (!controls || slot < 0 || slot >= static_cast<int>(kSkillSlotNames.size())) return;
    if (controls->gamepadTimelineRow >= 0 || controls->gamepadEnemy >= 0) {
        GamepadNotice(*controls, L"请先按 B 退出查看");
        return;
    }
    auto* source = CommandSession(session);
    const auto* actor = CommandUnit(session);
    if (!source || !actor || OtherPanelInFront(session, false) || controls->selection || controls->optionMenu
        || (!controls->skills && !controls->ShowCommandToggle())) {
        GamepadNotice(*controls, L"请在本回合的指令或技能菜单操作");
        return;
    }
    if (!CanUseGamepadSkillSlots(*source->Tactical().latest, *actor)) {
        GamepadNotice(*controls, L"请从技能菜单选择此行动者的技能");
        return;
    }
    const bool pet = actor->id != actor->owner && !actor->mercenary;
    const auto bound = actor->mercenary ? std::optional<ActionChoice>{} : ReadGamepadSkills(*source, pet)[slot];
    const auto key = std::wstring(kSkillSlotNames[slot]);
    if (controls->skills) {
        const int index = controls->skillFocus;
        if (index < 0 || index >= static_cast<int>(controls->skillRows.size())) {
            GamepadNotice(*controls, L"请先选中技能");
            return;
        }
        const auto& row = controls->skillRows[index];
        const auto choice = row.choice;
        if (row.group >= 0 || !GamepadSkillKind(choice.kind)) {
            GamepadNotice(*controls, L"请选择具体战技或魔法等级");
            return;
        }
        const bool clear = bound && bound->kind == choice.kind && bound->tech == choice.tech && bound->key == choice.key;
        if (!SetGamepadSkill(*source, pet, slot, clear ? std::nullopt : std::optional{choice}))
            GamepadNotice(*controls, L"无法保存快捷技能，请检查角色配置目录");
        else GamepadNotice(*controls, key + (clear ? L"  已解除绑定" : L"  已绑定 " + GamepadSkillName(*source, *actor, choice)));
        return;
    }
    if (!bound) {
        GamepadNotice(*controls, key + L"  未绑定，请在战技或魔法中设置");
        return;
    }
    if (bound->kind == Kind::Skill && (IsPausedDanceTech(bound->tech) || !FindSkill(*actor, bound->tech))) {
        GamepadNotice(*controls, L"当前行动者无法使用该技能，请重新绑定");
        return;
    }
    if (!ActionAvailable(session, *bound)) {
        GamepadNotice(*controls, ActionUnavailableReason(session, *bound));
        return;
    }
    controls->gamepadNoticeUntil = 0;
    controls->menuKeyboardFocus = true;
    controls->gamepadPointerMode = false;
    ChooseAction(session, *bound);
    if (auto* current = session.Tactical().controls.get(); current && current->selection)
        current->gamepadQuickAim = true;
}

bool HandleGamepadTacticalMenuKey(session::ClientSession& session, int key)
{
    if (OtherPanelInFront(session, false) || !ui::detail::HandleTacticalMenuKey(session, key)) return false;
    if (auto* controls = session.Tactical().controls.get()) controls->gamepadPointerMode = false;
    return true;
}

bool GamepadBattleShouldersNavigate(session::ClientSession& session)
{
    auto* controls = session.Tactical().controls.get();
    auto* source = CommandSession(session);
    if (!controls || !source || OtherPanelInFront(session, false)) return false;
    if (controls->optionMenu || controls->skills) return true;
    const auto& state = *source->Tactical().latest;
    if (controls->selection) return GamepadUsesUnitAim(state, *FindUnit(state, state.active), *controls->selection);
    // 指令窗的肩键打开普通攻击选目标，确认仍由 A 提交。
    return controls->commands;
}

bool HandleGamepadBattleNavigation(session::ClientSession& session, int dx, int dy,
    int cycle, bool confirm, bool pointerMoved)
{
    auto* controls = session.Tactical().controls.get();
    auto* source = CommandSession(session);
    if (!controls || !source) return false;
    if (pointerMoved) {
        controls->gamepadPointerMode = true;
        controls->gamepadAimCell = controls->gamepadAimUnit = controls->gamepadOptionSlot = -1;
    }
    if (OtherPanelInFront(session, false)) return false;
    if (!controls->selection && !controls->optionMenu) {
        if (controls->commands && cycle && CommandFrameReady(session)) {
            const ActionChoice attack{Kind::Attack};
            if (!ActionAvailable(session, attack)) return true;
            SelectActionTarget(session, *controls, attack);
            dx = dy = 0;
            confirm = false;
        } else {
            if (!controls->skills || !cycle) return false;
            const bool magic = controls->skillMenu == SkillMenu::Magic && controls->skillGroup < 0;
            return HandleGamepadTacticalMenuKey(session, magic ? (cycle < 0 ? 0x25 : 0x27) : (cycle < 0 ? 0x21 : 0x22));
        }
    }
    const auto& state = *source->Tactical().latest;
    const auto& actor = *FindUnit(state, state.active);
    if (!ValidCell(actor.cell)) return false;
    if (dx || dy || cycle) controls->gamepadPointerMode = false;
    if (controls->gamepadPointerMode) {
        // A 也可使用摇杆指向的有效道具，沿用同一项 HoverOption 和回合校验。
        const auto* mouse = session.UiFrame().mouse.state.get();
        if (confirm && !pointerMoved && mouse && controls->optionMenu == Kind::Item && controls->hoveredAction
            && mouse->mouseX.Peek() == controls->gamepadPointerX && mouse->mouseY.Peek() == controls->gamepadPointerY
            && ActionAvailable(session, *controls->hoveredAction)) {
            ChooseAction(session, *controls->hoveredAction);
            return true;
        }
        return false;
    }
    const bool needsFocus = controls->menuKeyboardFocus && (controls->selection
        ? !controls->gamepadAimStarted : controls->gamepadOptionSlot < 0);
    if (dx || dy || cycle || confirm || needsFocus) {
        if (const auto* mouse = session.UiFrame().mouse.state.get()) {
            controls->gamepadPointerX = mouse->mouseX.Peek();
            controls->gamepadPointerY = mouse->mouseY.Peek();
        }
        if (controls->selection) NavigateGamepadAim(session, state, actor, *controls, dx, dy, cycle, confirm);
        else NavigateGamepadOptions(session, *source, *controls, *controls->optionMenu, dx, dy, cycle, confirm);
    }
    return true;
}

void ResetControls(session::ClientSession& session)
{
    CloseWindow(session, ui::WindowId_BattleCommand);
    CloseWindow(session, ui::WindowId_Skill);
    CloseWindow(session, ui::WindowId_BattleItems);
    CloseWindow(session, ui::WindowId_BattlePets);
    session.Tactical().controls.reset();
}

std::array<BattleHudButton, 5> BattleHudButtons(session::ClientSession& session)
{
    const auto& battle = session.Tactical();
    const auto* controls = battle.controls.get();
    const bool visible = controls && battle.latest && !battle.ending;
    const bool started = visible && !battle.latest->opening;
    const bool hasTactics = started && controls->mercenaryAuto;
    const bool editing = hasTactics && MercenaryTacticsOpen(*controls);
    const bool automation = hasTactics && ResolveControl(session).isController
        && (session.GetBattleAutomation() != Automation::Stopped || AnyTacticsEnabled(*controls->mercenaryAuto));
    const auto button = [&](BattleHudAction action, std::wstring_view label, bool enabled) {
        const bool hover = enabled && controls && controls->hudHovered == action;
        const bool focus = enabled && controls && controls->hudFocus == action;
        const bool pressed = enabled && controls && ((hover && controls->hudPressed == action)
            || (controls->hudActivated == action && platform::ReadTickCount64() < controls->hudPressUntil));
        return BattleHudButton{action, BattleHudBounds(action), label, enabled, hover, focus, pressed};
    };
    return {{
        button(BattleHudAction::Automation, TacticalAutomationToggleLabel(session), automation),
        button(BattleHudAction::Tactics, L"战斗战术", hasTactics && (editing || !OtherPanelInFront(session, false))),
        button(BattleHudAction::Commands, controls && controls->commandsCollapsed ? L"展开指令" : L"收起指令",
            started && !editing && controls->ShowCommandToggle() && CommandFrameReady(session)),
        button(BattleHudAction::Camera, L"恢复视距", visible),
        button(BattleHudAction::Chat, session.UiFrame().tacticalHud.chatExpanded ? L"收起聊天" : L"聊天",
            session.UiFrame().tacticalHud.active)
    }};
}

namespace {

void ActivateBattleHudButton(session::ClientSession& session, ControlsState& controls, BattleHudAction action)
{
    controls.hudActivated = action;
    controls.hudPressUntil = platform::ReadTickCount64() + 120;
    switch (action) {
    case BattleHudAction::Automation:
        ToggleTacticalAutomation(session, controls);
        break;
    case BattleHudAction::Tactics:
        ToggleTactics(session, controls);
        controls.hudFocus.reset();
        break;
    case BattleHudAction::Commands:
        controls.commandsCollapsed = !controls.commandsCollapsed;
        if (controls.commandsCollapsed) HideMenus(session, controls);
        break;
    case BattleHudAction::Camera:
        static_cast<void>(ResetTacticalCamera(session));
        break;
    case BattleHudAction::Chat:
        ui::detail::WindowRuntime_ToggleTacticalChat(session, !controls.hudFocus);
        break;
    }
}

bool UpdateBattleHudPointer(session::ClientSession& session, ControlsState& controls,
    const platform::LegacyMouseState* mouse, unsigned edges)
{
    controls.hudHovered.reset();
    std::optional<BattleHudButton> hit;
    if (mouse && platform::IsPointerInGameClient() && !ui::WindowRuntime_PointerDragBlocksMouse(session)) {
        const int x = mouse->mouseX.Peek(), y = mouse->mouseY.Peek();
        if (BattleHudColumn().Contains(x, y)
            && !ui::WindowRuntime_TacticalHudObscures(session, x, y, x + 1, y + 1, ui::WindowId_BottomBar)) {
            const auto* tactics = controls.mercenaryAuto.get();
            const bool overEditor = tactics && tactics->open
                && ControlBounds{tactics->window.x, tactics->window.y, tactics->window.x + tactics->window.width,
                    tactics->window.y + tactics->window.height}.Contains(x, y);
            if (!overEditor) {
                for (const auto& button : BattleHudButtons(session)) {
                    if (button.bounds.Contains(x, y)) {
                        hit = button;
                        break;
                    }
                }
            }
        }
    }
    if (hit && hit->enabled) controls.hudHovered = hit->action;
    if (edges & platform::LegacyMouseEdge_LDown) {
        controls.hudFocus.reset();
        if (hit && !controls.pointerCaptured) {
            controls.pointerCaptured = true;
            if (hit->enabled) {
                controls.hudPressed = hit->action;
                controls.hudPressedLabel = hit->label;
            }
        }
    }
    if ((edges & platform::LegacyMouseEdge_LUp) && controls.hudPressed) {
        const auto pressed = std::exchange(controls.hudPressed, std::nullopt);
        if (hit && hit->enabled && pressed == hit->action && controls.hudPressedLabel == hit->label)
            ActivateBattleHudButton(session, controls, hit->action);
        return true;
    }
    if (!controls.pointerCaptured) controls.hudPressed.reset();
    return hit && (edges & platform::LegacyMouseEdge_LDown);
}

} // namespace

bool ToggleBattleHudFocus(session::ClientSession& session)
{
    auto* controls = session.Tactical().controls.get();
    if (!controls) return false;
    if (controls->hudFocus) {
        controls->hudFocus.reset();
        return true;
    }
    if (session.Tactical().ending || MercenaryTacticsOpen(*controls)
        || OtherPanelInFront(session, false, false, true)) return false;
    const auto buttons = BattleHudButtons(session);
    const auto first = std::ranges::find_if(buttons, &BattleHudButton::enabled);
    if (first == buttons.end()) return false;
    EndGamepadInspection(session);
    controls->hudFocus = first->action;
    GamepadNotice(*controls, L"↑↓ 选择   A 确认   B 返回");
    return true;
}

bool NavigateBattleHud(session::ClientSession& session, int vertical, bool confirm, bool cancel)
{
    auto* controls = session.Tactical().controls.get();
    if (!controls || !controls->hudFocus) return false;
    if (session.Tactical().ending || MercenaryTacticsOpen(*controls)
        || OtherPanelInFront(session, false, false, true)) {
        controls->hudFocus.reset();
        return false;
    }
    if (cancel) {
        controls->hudFocus.reset();
        return true;
    }
    const auto buttons = BattleHudButtons(session);
    const int count = static_cast<int>(buttons.size());
    const int current = static_cast<int>(*controls->hudFocus);
    int choice = current;
    if (vertical || !buttons[current].enabled) {
        const int direction = vertical < 0 ? -1 : 1;
        for (int i = 0; i < count; ++i) {
            choice = (choice + direction + count) % count;
            if (buttons[choice].enabled) break;
        }
        if (choice != current && !buttons[current].enabled && !vertical) confirm = false;
    }
    if (buttons[choice].enabled) {
        controls->hudFocus = buttons[choice].action;
        if (confirm) ActivateBattleHudButton(session, *controls, buttons[choice].action);
    }
    return true;
}

void UpdateControls(session::ClientSession& session, bool ready, int hoverCell)
{
    auto& battle = session.Tactical();
    if (!battle.latest) {
        ResetControls(session);
        return;
    }
    const Snapshot& display = *battle.latest;
    const auto control = ResolveControl(session);
    const auto identity = control.commandSession ? GetControlIdentity(*control.commandSession) : std::nullopt;
    if (!battle.controls) {
        battle.controls = std::make_unique<ControlsState>();
    }
    auto& controls = *battle.controls;
    const bool sameWave = controls.lease == display.lease && controls.wave == display.wave;
    const bool sameTurn = sameWave && controls.sequence == display.sequence && controls.active == display.active
        && controls.modeEpoch == control.modeEpoch && controls.controllerId == control.controllerId
        && controls.centralized == control.centralized;
    const bool changed = !sameTurn || controls.commandIdentity != identity;
    const bool retireMenus = changed && controls.active >= 0 && (controls.centralized || control.centralized);
    if (changed) {
        HideMenus(session, controls);
        const bool commandsCollapsed = sameTurn && controls.commandsCollapsed;
        const int timelineScroll = sameWave ? controls.timelineScroll : 0;
        const bool timelineExpanded = sameWave && controls.timelineExpanded;
        const auto timeline = controls.timeline;
        const auto timelineDetail = controls.timelineDetail;
        const auto partyCards = controls.partyCards;
        const auto statusDetail = sameWave ? controls.statusDetail : ControlBounds{};
        const auto statusPlacement = sameWave ? controls.statusPlacement : ControlBounds{};
        const auto statusSubject = sameWave ? controls.statusSubject : ControlBounds{};
        const int inspectedAlly = sameWave ? controls.inspectedAlly : -1;
        const int statusUnit = sameWave ? controls.statusUnit : -1;
        const int statusScroll = sameWave ? controls.statusScroll : 0;
        const bool sameLease = controls.lease == display.lease;
        auto tactics = sameLease ? std::move(controls.mercenaryAuto) : nullptr;
        const auto hudFocus = sameLease ? controls.hudFocus : std::nullopt;
        const auto hudPressed = sameLease ? controls.hudPressed : std::nullopt;
        const auto hudPressedLabel = controls.hudPressedLabel;
        const auto hudActivated = sameLease ? controls.hudActivated : std::nullopt;
        const auto hudPressUntil = controls.hudPressUntil;
        controls = {};
        controls.mercenaryAuto = std::move(tactics);
        controls.hudFocus = hudFocus;
        controls.hudPressed = hudPressed;
        controls.hudPressedLabel = hudPressedLabel;
        controls.hudActivated = hudActivated;
        controls.hudPressUntil = hudPressUntil;
        controls.pointerCaptured = hudPressed.has_value();
        controls.lease = display.lease;
        controls.wave = display.wave;
        controls.sequence = display.sequence;
        controls.active = display.active;
        controls.modeEpoch = control.modeEpoch;
        controls.controllerId = control.controllerId;
        controls.centralized = control.centralized;
        controls.commandIdentity = identity;
        controls.commandsCollapsed = commandsCollapsed;
        controls.timelineScroll = timelineScroll;
        controls.timelineExpanded = timelineExpanded;
        controls.timeline = timeline;
        controls.timelineDetail = timelineDetail;
        if (sameWave) controls.partyCards = partyCards;
        controls.statusDetail = statusDetail;
        controls.statusPlacement = statusPlacement;
        controls.statusSubject = statusSubject;
        controls.inspectedAlly = inspectedAlly;
        controls.statusUnit = statusUnit;
        controls.statusScroll = statusScroll;
        session.UiFrame().hoverText.clear();
        session.UiFrame().native.inventory.battleHover = -1;
        session.UiFrame().native.interaction.tooltipSource = -1;
    }
    // 让旧窗口先销毁再开放输入，重新创建的背包页签取新角色的页数。
    controls.ready = ready && !retireMenus && !display.opening;
    controls.hoveredAction.reset();
    controls.highlight = {};
    controls.inspectCell = hoverCell;
    const auto* mouse = session.UiFrame().mouse.state.get();
    const auto edges = platform::ReadSessionMouseEdgeButtons(session);
    if (controls.pointerCaptured
        && (platform::ReadSessionMouseHeldButtons(session) & platform::LegacyMouseButton_Left) == 0) {
        controls.pointerCaptured = false;
    }
    RefreshTactics(session, controls, display);
    // A committed action still owns its turn. Window and menu input never reserve it.
    const auto runAuto = [&] {
        if (session.GetBattleAutomation() != Automation::Running) return false;
        if (auto* source = CommandSession(session)) {
            const auto& state = *source->Tactical().latest;
            if (state.inputPending) (void)AcknowledgeInputReady(session);
            else if (const auto* unit = FindUnit(state, state.active))
                return RunMercenaryTactics(session, controls, state, *unit);
        }
        return false;
    };
    if (!platform::IsSessionInputTarget(session) || !platform::IsClientWindowForeground()) {
        controls.hudHovered.reset();
        controls.hudPressed.reset();
        controls.hudFocus.reset();
        runAuto();
        return;
    }
    if (UpdateBattleHudPointer(session, controls, mouse, edges)) {
        runAuto();
        return;
    }
    if (UpdateTacticsInput(session, controls, display)) {
        if (session.Tactical().controls.get() != &controls) return;
        if (controls.ready && display.inputPending) (void)AcknowledgeInputReady(session);
        runAuto();
        if (session.Tactical().controls.get() != &controls) return;
        HideMenus(session, controls);
        return;
    }
    if (auto* source = CommandSession(session); source && !source->Tactical().latest->traitChoices.empty()) {
        const auto& extra = *source->Tactical().latest;
        const auto kind = PetTraitCommand(FindUnit(extra, extra.active)->petTrait);
        if (!controls.selection || controls.selection->kind != kind)
            SelectActionTarget(session, controls, {kind});
        // 追加行动直接选格或选敌，不经过 PositionMenus 的输入确认。
        (void)AcknowledgeInputReady(session);
    }
    const bool pointerWasCaptured = controls.pointerCaptured;
    if (mouse) {
        const int x = mouse->mouseX.Peek();
        const int y = mouse->mouseY.Peek();
        if ((controls.gamepadAimCell >= 0 || controls.gamepadOptionSlot >= 0)
            && (x != controls.gamepadPointerX || y != controls.gamepadPointerY
                || (edges & platform::LegacyMouseEdge_LDown) != 0)) {
            controls.gamepadAimCell = controls.gamepadAimUnit = controls.gamepadOptionSlot = -1;
            controls.gamepadPointerMode = true;
        }
        if (controls.skipPetTrait.Contains(x, y) && platform::IsSessionInputTarget(session)
            && platform::IsClientWindowForeground() && platform::IsPointerInGameClient()
            && (edges & platform::LegacyMouseEdge_LDown) != 0 && !pointerWasCaptured
            && !ui::WindowRuntime_PointerDragBlocksMouse(session)
            && !NativeWindowsObscure(session, x, y, x + 1, y + 1)) {
            if (auto* source = CommandSession(session); source && !source->Tactical().latest->traitChoices.empty())
                Send(session, controls, {Kind::Defend}, -1);
            controls.pointerCaptured = true;
            return;
        }
        for (int i = 0; i < 2; ++i) {
            if (!controls.linkConsent[i].Contains(x, y) || !platform::IsSessionInputTarget(session)
                || !platform::IsClientWindowForeground() || !platform::IsPointerInGameClient()
                || !(edges & platform::LegacyMouseEdge_LDown) || pointerWasCaptured
                || NativeWindowsObscure(session, x, y, x + 1, y + 1)) continue;
            controls.pointerCaptured = true;
            ToggleLinkConsent(session, 1 << i);
            return;
        }
        if (controls.swapConsent.Contains(x, y) && platform::IsSessionInputTarget(session)
            && platform::IsClientWindowForeground() && platform::IsPointerInGameClient()
            && (edges & platform::LegacyMouseEdge_LDown) != 0 && !pointerWasCaptured
            && !NativeWindowsObscure(session, x, y, x + 1, y + 1)) {
            ToggleSwapConsent(session);
            controls.pointerCaptured = true;
            return;
        }
        if (controls.returnToController.Contains(x, y) && platform::IsSessionInputTarget(session)
            && platform::IsClientWindowForeground() && platform::IsPointerInGameClient()
            && (edges & platform::LegacyMouseEdge_LDown) != 0 && !pointerWasCaptured
            && !NativeWindowsObscure(session, x, y, x + 1, y + 1)
            && RequestReturnToController(session)) {
            controls.pointerCaptured = true;
            return;
        }
        if ((controls.timeline.Contains(x, y) || controls.timelineDetail.Contains(x, y))
            && !NativeWindowsObscure(session, x, y, x + 1, y + 1)) {
            const auto delta = std::bit_cast<std::int32_t>(platform::ReadSessionMouseWheelDelta(session));
            controls.timelineScroll = std::clamp(controls.timelineScroll - (delta > 0) + (delta < 0), 0, 40);
            if (controls.timeline.Contains(x, y) && y < kTimelineTop + kTimelineHeadingHeight
                && (edges & platform::LegacyMouseEdge_LDown) != 0 && !pointerWasCaptured) {
                controls.timelineExpanded = !controls.timelineExpanded;
            }
        }
        // 道具、回复、复活等选目标操作仍由下方统一派发，绝不同时开明细。
        if (controls.selection) controls.inspectedAlly = -1;
        if (!pointerWasCaptured && !controls.selection && !display.opening && !battle.ending
            && (edges & platform::LegacyMouseEdge_LDown) && platform::IsSessionInputTarget(session)
            && platform::IsClientWindowForeground() && platform::IsPointerInGameClient()
            && !ui::WindowRuntime_PointerDragBlocksMouse(session)
            && !NativeWindowsObscure(session, x, y, x + 1, y + 1)) {
            if (const auto* member = PartyCardRecipient(controls.partyCards, display, x, y)) {
                InspectPartyMember(session, controls, display, *member);
                controls.pointerCaptured = true;
            } else if (!controls.statusDetail.Contains(x, y)) {
                controls.inspectedAlly = -1;
            }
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
        || uiFrame.focusedInput.winId >= 0
        || (uiFrame.inputState.currentContext && (uiFrame.inputState.currentContext != &uiFrame.native.inputs.chat
            || !uiFrame.native.inputs.chat.empty() || uiFrame.native.pointer.focusedElementData != nullptr));
    // 主菜单数字键只取首次按下沿。在自动调度前处理，手动指令优先。
    // 不把旧回合的按键投给刚接管的分页，也不让数字穿透到已打开的子菜单。
    if (!controls.commandsCollapsed && !controls.skills
        && !controls.selection && !controls.optionMenu && !typing && !uiFrame.tacticalHud.chatExpanded
        && !uiFrame.inputState.currentContext && !pointerWasCaptured
        && !(edges & (platform::LegacyMouseEdge_LDown | platform::LegacyMouseEdge_RDown))
        && !keyHeld(VK_SHIFT) && !keyHeld(VK_CONTROL) && !keyHeld(VK_MENU)
        && !keyPressed(VK_SHIFT) && !keyPressed(VK_CONTROL) && !keyPressed(VK_MENU)
        && !keyPressed(VK_ESCAPE) && !keyPressed(VK_RETURN)) {
        for (int i = 0; i < CommandMenuLayout::rows; ++i) {
            const int digit = '1' + i, keypad = VK_NUMPAD1 + i;
            if (!keyPressed(digit) && !keyPressed(keypad)) continue;
            if (!platform::IsClientWindowForeground() || !platform::IsSessionInputTarget(session)
                || !control.isController || OtherPanelInFront(session, false)) break;
            // 换人演出与指令窗就绪之间，不把数字键排队交给下一位。
            if (changed || !controls.commands || !VisibleNativeWindow(session, ui::WindowId_BattleCommand)
                || !CommandFrameReady(session)) break;
            if (ui::detail::HandleTacticalMenuKey(session, digit)) {
                clearPress(digit);
                clearPress(keypad);
                return;
            }
        }
    }
    if (!battle.ending && !display.opening && !typing
        && !keyHeld(0x10) && !keyHeld(0x11) && !keyHeld(0x12) && keyPressed(0x74)) {
        clearPress(0x74);
        controls.selection.reset();
        controls.skillGroup = -1;
        controls.skillScroll = 0;
        HideMenus(session, controls);
        RequestSync(session);
        if (control.commandSession && control.commandSession != &session) RequestSync(*control.commandSession);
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
        const std::array optionKeys{shortcutMode == 1 ? 'E' : 'R', shortcutMode == 1 ? 'R' : 'A'};
        for (int i = 0; i < static_cast<int>(optionKeys.size()); ++i) {
            const int key = optionKeys[i];
            if (keyPressed(key)) {
                clearPress(key);
                if (!typing && !keyHeld(0x10) && !keyHeld(0x12) && !controls.selection) {
                    ToggleOptionMenu(session, i == 0 ? Kind::Item : Kind::Pet);
                }
            }
        }
    }
    if (runAuto()) return;
    const auto* unit = CommandUnit(session);
    if (!unit || !ValidCell(unit->cell)) {
        controls.selection.reset();
        HideMenus(session, controls);
        return;
    }
    auto& sourceBattle = control.commandSession->Tactical();
    const auto& state = *sourceBattle.latest;
    if (controls.retryMenu && !sourceBattle.feedback.empty() && OptionMenuAvailable(session, *controls.retryMenu)) {
        const auto kind = *controls.retryMenu;
        controls.retryMenu.reset();
        OpenOptionMenu(session, controls, kind);
    }
    if (controls.petPreview) {
        if (PetPreviewCurrent(session, controls)) HoverOption(session, controls.petPreview->choice);
        else {
            controls.petPreview.reset();
            sourceBattle.feedback = L"宠物选项已更新，请重新选择。";
        }
    }
    if (controls.selection && !ActionAvailable(session, *controls.selection)) {
        if (controls.selection->kind == Kind::Item) sourceBattle.feedback = L"道具选项已更新，请重新选择。";
        CancelTargetSelection(session, controls);
    }
    const bool menuKeysAllowed = !typing && !OtherPanelInFront(session,false);
    const bool escape = menuKeysAllowed && (controls.selection || controls.skills || controls.optionMenu) && keyPressed(0x1B);
    if (escape) {
        clearPress(0x1B);
    }
    if (escape || ((edges & platform::LegacyMouseEdge_RDown) != 0 && !OtherPanelInFront(session,true))) {
        BackFromCurrentMenu(session, controls);
        if (!state.traitChoices.empty()) return;
    }
    if (!controls.selection) {
        PositionMenus(session, controls, *unit);
        if (menuKeysAllowed && !keyHeld(0x10) && !keyHeld(0x11) && !keyHeld(0x12)) {
            constexpr std::array menuKeys{0x25, 0x26, 0x27, 0x28, 0x21, 0x22, 0x0D};
            for (const int key : menuKeys) {
                if (keyPressed(key) && ui::detail::HandleTacticalMenuKey(session, key)) {
                    clearPress(key);
                    break;
                }
            }
        }
        return;
    }
    const auto choice = *controls.selection;
    if (choice.kind == Kind::Link) {
        const bool click = mouse && !pointerWasCaptured && (edges & platform::LegacyMouseEdge_LDown)
            && !OtherPanelInFront(session, true) && platform::IsSessionInputTarget(session)
            && platform::IsClientWindowForeground() && platform::IsPointerInGameClient();
        const int mx = mouse ? mouse->mouseX.Peek() : -1, my = mouse ? mouse->mouseY.Peek() : -1;
        if (click && controls.linkTarget >= 0 && controls.linkBack.Contains(mx, my)) {
            LinkBack(controls);
            controls.pointerCaptured = true;
            return;
        }
        if (menuKeysAllowed && !uiFrame.tacticalHud.chatExpanded) {
            for (const int key : {VK_LEFT, VK_UP, VK_RIGHT, VK_DOWN, VK_RETURN}) {
                if (!keyPressed(key)) continue;
                clearPress(key);
                const int direction = key == VK_RETURN ? 0 : key == VK_LEFT || key == VK_UP ? -1 : 1;
                NavigateGamepadAim(session, state, *unit, controls, 0, 0, direction, key == VK_RETURN);
                return;
            }
        }
        const bool aiming = ValidCell(controls.gamepadAimCell);
        int cell = aiming ? controls.gamepadAimCell : hoverCell;
        int preferred = aiming ? controls.gamepadAimUnit : -1;
        if (!aiming && controls.linkTarget < 0 && mouse && !NativeWindowsObscure(session, mx, my, mx + 1, my + 1)) {
            if (const auto* member = PartyCardRecipient(controls.partyCards, display, mx, my)) {
                cell = member->cell;
                preferred = member->id;
            }
        }
        const bool confirm = click && (controls.linkTarget < 0 || controls.linkConfirm.Contains(mx, my));
        if (confirm) controls.pointerCaptured = true;
        controls.gamepadAimValid = aiming;
        UpdateLink(session, controls, state, cell, preferred, confirm, keyHeld(VK_SHIFT));
        return;
    }
    const auto selection = ReadSelection(state, *unit, choice);
    const Unit* cardTarget = nullptr;
    const bool craftAlly = choice.kind == Kind::Skill && IsJobCraftTech(choice.tech) && choice.stepTarget < 0;
    // 普通回复药也可从队伍栏指定目标。射程、寻路与受体资格仍由 UpdateHighlight 统一判定。
    const bool medicine = choice.kind == Kind::Item && selection.aim == Aim::Ally;
    if (mouse && !pointerWasCaptured && (selection.revive || craftAlly || medicine) && selection.aim == Aim::Ally) {
        const int x = mouse->mouseX.Peek();
        const int y = mouse->mouseY.Peek();
        if (const auto* member = PartyCardRecipient(controls.partyCards, display, x, y);
            member && EligibleRecipient(*member, selection.revive) && !NativeWindowsObscure(session, x, y, x + 1, y + 1)) {
            cardTarget = FindUnit(state, member->id);
        }
    }
    const bool gamepadAim = ValidCell(controls.gamepadAimCell) && !OtherPanelInFront(session, false);
    const Unit* pointerTarget = nullptr;
    if (!gamepadAim && !cardTarget && mouse && !pointerWasCaptured && choice.kind != Kind::Move
        && selection.aim != Aim::Ground) {
        const int x = mouse->mouseX.Peek();
        const int y = mouse->mouseY.Peek();
        if (platform::IsSessionInputTarget(session) && platform::IsClientWindowForeground()
            && platform::IsPointerInGameClient() && !ControlsCover(session, x, y)) {
            pointerTarget = PointerBattleRecipient(session, state, unit, controls.selection, x, y, hoverCell);
        }
    }
    const int target = UpdateHighlight(controls.highlight, state, *unit, choice,
        gamepadAim ? controls.gamepadAimCell : cardTarget ? cardTarget->cell : pointerTarget ? pointerTarget->cell : hoverCell,
        gamepadAim ? controls.gamepadAimUnit : cardTarget ? cardTarget->id : pointerTarget ? pointerTarget->id : -1);
    controls.gamepadAimValid = gamepadAim && target >= 0;
    if ((edges & platform::LegacyMouseEdge_LDown) != 0) {
        if (target >= 0) {
            Send(session, controls, choice, target);
        } else if (!gamepadAim && !pointerWasCaptured && ValidCell(hoverCell) && SpiracleVolley(*unit, choice)
            && (hoverCell == unit->cell || controls.highlight.movement.test(hoverCell))) {
            // 只暂存出手格，等点中主目标后再作为同一条指令发送。
            controls.selection->key = static_cast<std::uint64_t>(hoverCell + 1);
        }
    }
}

int TacticalPartyTop() noexcept
{
    return std::max(1, platform::gWindowHeight - ReadTacticalLayout().footer);
}

int TacticalPartyBottom() noexcept
{
    return TacticalPartyTop() + kPartyTopPadding + kPartyRowsHeight;
}

ControlBounds ResetCameraBounds() noexcept
{
    return BattleHudBounds(BattleHudAction::Camera);
}

ControlBounds BattleHudBounds(BattleHudAction action) noexcept
{
    constexpr int width = 80, height = 20, gap = 4, margin = 8;
    const int right = platform::gWindowWidth - margin;
    const int steps = static_cast<int>(BattleHudAction::Chat) - static_cast<int>(action);
    const int bottom = TacticalPartyBottom() - steps * (height + gap);
    return {right - width, bottom - height, right, bottom};
}

static bool HudOverlaps(session::ClientSession& session, const ControlBounds& rect)
{
    const auto* controls = session.Tactical().controls.get();
    const int timerLeft = platform::gWindowWidth - 83;
    return controls && ((controls->ready && ControlBounds{timerLeft, 8, timerLeft + 72, 33}.Overlaps(rect))
            || MercenaryTacticsOpen(*controls)
            || BattleHudColumn().Overlaps(rect)
            || controls->timeline.Overlaps(rect) || controls->timelineDetail.Overlaps(rect)
            || (!controls->selection && controls->statusDetail.Overlaps(rect))
            || controls->returnToController.Overlaps(rect) || controls->swapConsent.Overlaps(rect)
            || controls->linkPanel.Overlaps(rect) || controls->linkConsent[0].Overlaps(rect)
            || controls->linkConsent[1].Overlaps(rect)
            || controls->skipPetTrait.Overlaps(rect)
            || std::ranges::any_of(controls->partyCards, [&](const auto& card) { return card.bounds.Overlaps(rect); }));
}

bool ControlsObscure(session::ClientSession& session, int left, int top, int right, int bottom)
{
    return HudOverlaps(session, {left, top, right, bottom})
        || NativeWindowsObscure(session, left, top, right, bottom);
}

bool ControlsBlockWheel(session::ClientSession& session, int x, int y)
{
    const auto& controls = session.Tactical().controls;
    return (controls && controls->pointerCaptured) || ui::WindowRuntime_PointerDragBlocksMouse(session)
        || ControlsObscure(session, x, y, x + 1, y + 1);
}

bool ControlsCover(session::ClientSession& session, int x, int y)
{
    const auto& controls = session.Tactical().controls;
    return (controls && controls->pointerCaptured) || ControlsObscure(session, x, y, x + 1, y + 1);
}

static std::optional<ActionChoice> FocusedAction(const ControlsState& controls)
{
    if (controls.selection) return controls.selection;
    if (controls.skills && controls.menuKeyboardFocus
        && controls.skillFocus >= 0 && controls.skillFocus < static_cast<int>(controls.skillRows.size())) {
        const auto& row = controls.skillRows[controls.skillFocus];
        if (row.group < 0 && row.choice.kind == Kind::Skill && IsJobCraftTech(row.choice.tech))
            return row.choice;
    }
    return controls.hoveredAction;
}

const Highlight& CurrentHighlight(session::ClientSession& session)
{
    static const Highlight empty;
    auto& battle = session.Tactical();
    auto* controls = battle.controls.get();
    if (!controls) {
        return empty;
    }
    const auto* actor = CommandUnit(session);
    const auto focused = FocusedAction(*controls);
    if (!focused && controls->ready && battle.latest && controls->linkTarget < 0 && controls->inspectedAlly < 0
        && !controls->pointerCaptured && !MercenaryTacticsOpen(*controls) && !controls->highlight.speciesThreat) {
        const auto& state = *battle.latest;
        const Unit* inspected = nullptr;
        if (controls->gamepadEnemy >= 0) {
            inspected = FindUnit(state, controls->gamepadEnemy);
        } else if (const auto* mouse = session.UiFrame().mouse.state.get()) {
            const int x = mouse->mouseX.Peek(), y = mouse->mouseY.Peek();
            if (!NativeWindowsObscure(session, x, y, x + 1, y + 1))
                inspected = controls->statusDetail.Contains(x, y) ? FindUnit(state, controls->statusUnit)
                    : HoveredBoardUnit(session, state, *controls, x, y);
        }
        if (inspected) PreviewSpeciesThreat(controls->highlight, state, *inspected);
    }
    if (actor && !controls->selection && focused && focused->kind == Kind::Skill) {
        const auto& state = *ResolveControl(session).commandSession->Tactical().latest;
        const auto selection = ReadSelection(state, *actor, *focused);
        if (IsSelfCenteredCraft(focused->tech) && ActionAvailable(session, *focused)) {
            controls->highlight = {};
            UpdateHighlight(controls->highlight, state, *actor, *focused, actor->cell, actor->id);
        } else if (selection.command == kSelfDestructCommand) {
            auto& highlight = controls->highlight;
            highlight.friendly = false;
            highlight.hoverCell = actor->cell;
            highlight.areaCenter = actor->cell;
            highlight.circleRadius = TacticalCircleRadius(selection.area, selection.legacyRadius);
            const auto area = TacticalAreaCells(selection.area, actor->cell, actor->cell, selection.reach);
            for (const auto& unit : state.units) {
                const auto footprint = Footprint(unit);
                if (unit.enemy != actor->enemy && EligibleRecipient(unit, false)
                    && (area & footprint).any()) highlight.area |= footprint;
            }
        } else if (selection.aim == Aim::Automatic && (selection.recipients == Recipients::Self
            || selection.recipients == Recipients::All || selection.area.shape == Shape::All)) {
            auto& highlight = controls->highlight;
            highlight.friendly = selection.recipients == Recipients::Ally || selection.recipients == Recipients::Self;
            for (const auto& unit : state.units) {
                const bool recipient = selection.recipients == Recipients::Self ? unit.id == actor->id
                    : selection.recipients == Recipients::All || (unit.enemy == actor->enemy) == highlight.friendly;
                if (recipient && EligibleRecipient(unit, selection.revive)) {
                    const auto footprint = Footprint(unit);
                    highlight.area |= footprint;
                    if (selection.revive) highlight.reviveTargets |= footprint;
                }
            }
        }
    }
    return controls->highlight;
}

bool IsTargeting(session::ClientSession& session)
{
    const auto& controls = session.Tactical().controls;
    return controls && controls->selection.has_value() && CommandFrameReady(session);
}

static void DrawGamepadHints(session::ClientSession& session, const ControlsState& controls)
{
    const bool show = platform::GamepadBattleShortcutsVisible(session);
    const bool notice = controls.gamepadNoticeUntil > platform::ReadTickCount64();
    const bool enemy = controls.gamepadEnemy >= 0;
    const bool timeline = controls.gamepadTimelineRow >= 0;
    if (!show && !notice && !enemy && !timeline) return;
    auto* source = CommandSession(session);
    const auto* actor = source ? CommandUnit(session) : nullptr;
    const bool shortcutsAvailable = actor && CanUseGamepadSkillSlots(*source->Tactical().latest, *actor);
    const bool showSlots = show && shortcutsAvailable;

    const std::wstring_view help = notice ? std::wstring_view(controls.gamepadNotice)
        : enemy ? L"敌情    左右或 LB / RB 切换    上下查看状态    B 返回"
        : timeline ? L"AT 顺序    上下选择    B 返回"
        : !actor ? L"等待本方行动"
        : !shortcutsAvailable ? L"使用战技或魔法菜单选招"
        : controls.skills ? L"按住 View + A / B / X / Y 绑定当前技能，再按同一组合解除"
        : L"在战技或魔法列表中绑定快捷技能，选目标后按 A 确认";
    const int width = std::min(platform::gWindowWidth - 16, show ? 524 : render::TextMeasure(help, 12) + 36);
    const int height = showSlots ? 79 : show ? 48 : 26;
    const int x = (platform::gWindowWidth - width) / 2;
    const int y = TacticalPartyTop() - height - (controls.selection ? 34 : 10);
    if (width < 100 || y < 0) return;

    render::ClearTextQueueTail_456D50(5);
    const auto first = render::gGraphicQueue.count;
    const auto text = [&](int left, int top, int span, std::wstring_view line, int color = 0x80) {
        const auto label = PartyName(std::wstring(line), span - 4);
        const std::array<std::int32_t,4> clip{left, top, left + span, top + 16};
        const int start = left + (span - render::TextMeasure(label, 12)) / 2;
        render::DrawText2_456670(static_cast<std::int16_t>(start), static_cast<std::int16_t>(top), 5,
            12, static_cast<std::int8_t>(color), label, 0, &clip);
    };
    Box(x, y, width, height, 0xFF61462Cu, 199);
    Box(x + 1, y + 1, width - 2, height - 2, 0xFFF3D59Du);
    Box(x + 2, y + 2, width - 4, height - 4, 0xFF244A52u, 201);
    if (show) {
        text(x, y + 6, width, controls.mercenaryAuto ?
            L"View  ↑ AT  ↓ 敌情  ← 人物  → 宠物  LB 指令  RB 主控  R3 按钮列  Start 战斗战术" :
            L"View    ↑ AT    ↓ 敌情    ← 人物    → 宠物    LB 收放指令    RB 返回主控");
    }
    if (showSlots) {
        const bool pet = !IsBattleCharacter(*actor);
        const auto slots = ReadGamepadSkills(*source, pet);
        const int span = (width - 54) / 4;
        text(x + 3, y + 32, 42, pet ? L"宠物" : L"人物");
        for (int i = 0; i < 4; ++i) {
            const int left = x + 46 + i * span;
            Box(left, y + 25, span - 3, 26, 0xFFBD975Cu, 202);
            Box(left + 1, y + 26, span - 5, 24, 0xFFF8E5C3u, 203);
            Box(left + 3, y + 28, 20, 20, 0xFF336975u, 204);
            text(left + 3, y + 32, 20, kSkillSlotNames[i]);
            const auto name = slots[i] ? GamepadSkillName(*source, *actor, *slots[i]) : L"未绑定";
            text(left + 24, y + 32, span - 28, name, slots[i] ? 0x8C : 0xFB);
        }
    }
    text(x, y + height - 19, width, help);
    render::ClearTextQueueTail_456D50(5);
    render::QueueWindowStackRange(first, render::gGraphicQueue.count, 0x0FFE);
}

void DrawControls(session::ClientSession& session, const Snapshot& visual, const Snapshot& schedule)
{
    auto& battle = session.Tactical();
    auto* controls = battle.controls.get();
    const int bottom = TacticalPartyTop();
    const auto* award = LatestAtBonusAward(visual);
    const int atNode = visual.atBonus ? visual.atBonus->current : -1;
    const int current = visual.action ? visual.action->unit : atNode >= 0 ? atNode : visual.active;
    const Unit* actor = FindUnit(visual, current);
    const Prediction* forecast = nullptr;
    const Timing* timing = nullptr;
    if (auto* source = CommandSession(session)) {
        const auto& state = *source->Tactical().latest;
        const auto choice = FocusedAction(*controls);
        if (choice && state.traitChoices.empty() && ActionAvailable(session, *choice)) {
            if (choice->kind == Kind::Item) {
                timing = &ItemForSlot(session, choice->tech)->timing;
            } else if (choice->kind == Kind::Pet) {
                timing = &FindPetAction(state, choice->petOut, choice->tech)->timing;
            } else if ((forecast = Forecast(state, *choice))) {
                timing = &forecast->timing;
            }
        }
    }
    const auto layout = ReadTacticalLayout();
    const int timelineRight = TimelineRight();
    const int detailLeft = timelineRight + 4;
    // 小窗口的时间线详情停在指令窗左缘。菜单可拖动，按实际位置而非固定宽度计算。
    int detailWidth=std::min(224,platform::gWindowWidth-detailLeft-8);
    for (const int id : {ui::WindowId_BattleCommand, ui::WindowId_Skill, ui::WindowId_BattlePets, ui::WindowId_BattleItems}) {
        const auto* menu=VisibleNativeWindow(session,id);
        if (menu && menu->x>detailLeft) detailWidth=std::min(detailWidth,menu->x-detailLeft-4);
    }
    const bool browsing = controls && controls->gamepadTimelineRow >= 0;
    const bool expanded = controls && (controls->timelineExpanded || browsing) && detailWidth >= 56;
    if (controls) {
        controls->timeline = {};
        controls->timelineDetail = {};
    }
    const auto* mouse = session.UiFrame().mouse.state.get();
    const int mouseX = mouse ? mouse->mouseX.Peek() : -1;
    const int mouseY = mouse ? mouse->mouseY.Peek() : -1;
    int y = kTimelineTop + kTimelineHeadingHeight;
    const auto drawNode = [&](const Unit& unit, std::uint64_t at, std::wstring_view phase, std::wstring_view badge,
                              AtBonusKind bonus, int ordinal) {
        const bool acting = ordinal == 0;
        const bool selected = browsing && controls->gamepadTimelineRow == ordinal;
        const int height = layout.timelineRowHeight;
        const int width = layout.timelineWidth;
        const int edge = acting || selected ? 3 : 1;
        const auto frame = selected ? 0xFF25C57Du : unit.enemy ? (acting ? 0xFFB66B58u : 0xFF9A6659u)
                                      : (acting ? 0xFFB28C50u : 0xFF9A7848u);
        Box(kTimelineLeft, y, width, height - 1, frame, 199);
        Box(kTimelineLeft + edge, y + edge, width - edge * 2, height - 1 - edge * 2, 0xFFF8E5C3u);
        DrawTacticalPortrait(session, unit, kTimelineLeft + 4, y + 4, width - 8, height - 9);

        const auto icon = badge.empty() && acting ? L"行" : badge;
        if (!icon.empty()) {
            Box(kTimelineLeft + 3, y + 3, 16, 15, 0xFF926433u, 202);
            Label(kTimelineLeft + 5, y + 3, 14, icon);
        }
        const auto bonusLabel = AtBonusLabel(bonus);
        if (!bonusLabel.empty()) {
            const int tagWidth = render::TextMeasure(bonusLabel, 12) + 6;
            const int tagX = timelineRight - tagWidth - 3;
            Box(tagX, y + height - 19, tagWidth, 15, 0xFF665425u, 202);
            Label(tagX + 3, y + height - 19, tagWidth - 3, bonusLabel, 4);
        }

        const ControlBounds node{kTimelineLeft, y, timelineRight, y + height};
        const bool hovered = node.Contains(mouseX, mouseY)
            && !NativeWindowsObscure(session, mouseX, mouseY, mouseX + 1, mouseY + 1);
        if (detailWidth >= 56 && (expanded || hovered)) {
            const int detailY = expanded ? y : std::clamp(y, kTimelineTop, std::max(kTimelineTop, bottom - height));
            Box(detailLeft, detailY, detailWidth, height - 1, selected ? 0xFF25C57Du : 0xFF9A7848u, 205);
            Box(detailLeft + 1, detailY + 1, detailWidth - 2, height - 3, selected ? 0xFFE2F4D8u : 0xFFF8E5C3u, 206);
            auto shortName=DisplayName(unit);
            if (unit.mercenary) shortName = L"[佣兵] " + shortName;
            if (render::TextMeasure(shortName,12)>detailWidth-12) {
                while(!shortName.empty() && render::TextMeasure(shortName,12)>detailWidth-24) shortName.pop_back();
                shortName+=L"…";
            }
            Label(detailLeft + 6, detailY + 1, detailWidth - 12, shortName,static_cast<std::int8_t>(0x8C));
            auto description = L"AT " + std::to_wstring(at);
            if (!phase.empty() && detailWidth >= 96) {
                description += L"  ";
                description += phase;
            }
            Label(detailLeft + 6, detailY + 14, detailWidth - 12, description,static_cast<std::int8_t>(0xFB));
            const auto hint=AtBonusHint(bonus);
            if(detailWidth<96)
                Label(detailLeft+6,detailY+27,detailWidth-12,AtBonusLabel(bonus),static_cast<std::int8_t>(0x93));
            else if(render::TextMeasure(hint,12)<=detailWidth-12)
                Label(detailLeft+6,detailY+27,detailWidth-12,hint,static_cast<std::int8_t>(0x93));
            else
                Label(detailLeft+6,detailY+27,detailWidth-12,L"奖励  "+std::wstring(AtBonusLabel(bonus)),static_cast<std::int8_t>(0x93));
            if (controls && !expanded) {
                controls->timelineDetail = {detailLeft, detailY, detailLeft + detailWidth, detailY + height - 1};
            }
        }
        y += height;
    };
    if (!visual.opening && y <= bottom) {
        Box(kTimelineLeft, kTimelineTop, layout.timelineWidth, kTimelineHeadingHeight - 1, 0xFF113F49u,199);
        Box(kTimelineLeft + 1, kTimelineTop + 1, layout.timelineWidth - 2, kTimelineHeadingHeight - 3, expanded ? 0xFF244A52u : 0xFF336975u);
        const std::wstring_view title = expanded ? L"AT -" : L"AT +";
        const int titleWidth = render::TextMeasure(title, 12);
        Label(kTimelineLeft + (layout.timelineWidth-titleWidth)/2, kTimelineTop + (kTimelineHeadingHeight-12)/2,
            titleWidth+2, title);
    }
    if (actor && !visual.opening && y + layout.timelineRowHeight <= bottom) {
        std::wstring_view phase = battle.view && battle.view->rehearsal ? L"战技演练"
            : CommandFrameReady(session) ? L"当前输入" : L"当前行动";
        std::wstring_view badge;
        if (!visual.action && current == atNode) {
            const auto cast = std::ranges::find(visual.casts, current, &Cast::unit);
            if (cast != visual.casts.end()) {
                const bool physical = cast->prepare == Preparation::Physical;
                phase = physical ? L"准备完成" : L"咏唱释放";
                badge = physical ? L"备" : L"咏";
            }
        }
        if (visual.action && visual.action->escape) {
            switch (*visual.action->escape) {
            case EscapeResult::Failed: phase = L"逃跑失败"; break;
            case EscapeResult::Escaped: phase = L"逃跑成功"; break;
            case EscapeResult::Feigned: phase = L"虚死为上"; break;
            }
        } else if (visual.action && visual.action->kind == Kind::Defend) {
            phase = L"防御";
        } else if (visual.action && visual.action->kind == Kind::Transform) {
            phase = visual.action->transformMode == 1 ? L"精灵变身" : L"解除变身";
        } else if (visual.action && visual.action->item) {
            switch (visual.action->item->type) {
            case ItemKind::Recovery: phase = L"使用恢复道具"; break;
            case ItemKind::Bomb: phase = L"投掷炸弹"; break;
            case ItemKind::Seal: phase = visual.action->item->captured ? L"封印成功" : L"封印失败"; break;
            }
        } else if (visual.action && visual.action->pet) {
            const auto& pet = *visual.action->pet;
            phase = pet.added ? (pet.removed ? L"更换宠物" : L"召唤宠物")
                : pet.removed ? L"收回宠物" : L"宠物指令已执行";
        } else if (visual.action && visual.action->kind == Kind::Wait) {
            phase = L"待命";
        } else if (visual.action && visual.action->phase == Phase::Cast) {
            const bool physical = visual.action->prepare == Preparation::Physical;
            phase = physical ? L"正在准备" : L"正在咏唱";
            badge = physical ? L"备" : L"咏";
        } else if (visual.action && visual.action->phase == Phase::Release) {
            phase = L"正在释放";
            badge = L"释";
        }
        const bool showAward = award && award->unit == current && (visual.action || current == atNode);
        drawNode(*actor, visual.now, phase, badge, showAward ? award->kind : AtBonusKind::None, 0);
    }
    if (!visual.opening && kTimelineTop + kTimelineHeadingHeight <= bottom) {
        const auto rows = Timeline(schedule, timing);
        const int visible = std::clamp((bottom - y) / layout.timelineRowHeight, 0, layout.forecastRows);
        const int size = static_cast<int>(rows.size());
        if (browsing && visible > 0) {
            auto& row = controls->gamepadTimelineRow;
            row = std::min(row, size);
            controls->timelineScroll = std::clamp(controls->timelineScroll, std::max(0, row - visible), std::max(0, row - 1));
        }
        const int scroll = std::clamp(controls ? controls->timelineScroll : 0, 0, std::max(0, size - visible));
        const int end = std::min(size, scroll + visible);
        for (int index = scroll; index < end; ++index) {
            const auto& entry = rows[index];
            drawNode(*entry.unit, entry.at, entry.mark, entry.badge, entry.bonus, index + 1);
        }
        if (controls) {
            controls->timelineScroll = scroll;
            controls->timeline = {kTimelineLeft, kTimelineTop, timelineRight, y};
        }
        if (expanded) {
            const auto count = L"后续 " + std::to_wstring(size) + (detailWidth<96 ? L"" : L" 个节点");
            Box(detailLeft, kTimelineTop, detailWidth, kTimelineHeadingHeight - 1, 0xFF336975u, 205);
            Label(detailLeft + 6, kTimelineTop + 2, detailWidth - 12, count);
            controls->timelineDetail = {detailLeft, kTimelineTop, detailLeft + detailWidth, y};
        }
    }
    const Cost cost=forecast?ReadCost(*forecast):Cost{};
    DrawParty(session, visual, current, cost);
    if (controls && MercenaryTacticsOpen(*controls) && battle.latest) {
        DrawTimer(session, *controls);
        DrawTactics(session, *controls, *battle.latest);
        return;
    }
    DrawStatusDetails(session, visual, current, cost);
    if (controls) {
        DrawTimer(session, *controls);
        controls->skipPetTrait = {};
        if (IsTargeting(session)) {
            const auto& highlight = controls->highlight;
            const Unit* target = battle.latest ? FindUnit(*battle.latest, highlight.targetUnit) : nullptr;
            auto hint = target ? DisplayName(*target)
                : controls->selection->kind == Kind::Move && battle.latest && battle.latest->ground &&
                    battle.latest->ground->passAllies ? L"选择空格 · 可借过一名友军"
                : controls->selection->kind == Kind::Move ? L"请选择移动落点"
                : highlight.ground ? L"请选择地面落点" : L"请选择目标";
            if (battle.latest && actor && ReadSelection(*battle.latest, *actor, *controls->selection).melee) {
                if (battle.latest->openingSteps)
                    hint += L" · 开场突进 +" + std::to_wstring(battle.latest->openingSteps) + L" 格";
                if (!target && !actor->speciesTravel && battle.latest->strikePass) hint += L" · 可借过一名友军";
            }
            if (controls->selection->kind == Kind::Skill) {
                if (const int tech = controls->selection->tech; IsNewCraft(tech)) {
                    if (controls->selection->stepTarget >= 0)
                        hint = tech == 97127 ? L"点原敌格尝试跟进，点自己留在原地，右键重选"
                            : L"点亮格选择击后落点，点自己留在原地，右键重选";
                    else if (tech == kPurifyTech) hint = L"选择亮起的友方或自己，立即解除可净化状态";
                    else if (tech == 97102) hint = L"沿八方向选空地，亮线为冲锋路径，亮框为推开位置";
                    else if (tech == 97101) hint = L"选 2～4 格内的空地跃斩，亮框为内圈";
                    else if (tech == 97108) hint = L"选择自己的出战宠物，攻击其周围敌人";
                    else if (tech == 97112) hint = L"选择友军身旁可到达的空地，震开近敌";
                    else if (tech == 97120) hint = L"选择八方向之一，打击直线上的前两名敌人";
                    else if (IsSelfCenteredCraft(tech)) hint = L"点自己攻击周围敌人";
                    else if (NewCraft(tech).landing) hint = L"选择亮起的空地，先移动再攻击";
                    else if (NewCraft(tech).aim == CraftAim::Ally) hint = L"选择友军或自己，攻击周围敌人";
                    else if (NewCraft(tech).aim == CraftAim::Ground) hint = L"选择范围内能覆盖敌人的地点";
                    if (HasCraftStep(tech) && controls->selection->stepTarget < 0) hint += L" · 随后选择是否移动";
                }
                switch (controls->selection->tech) {
                case kArrowRainTech: hint = L"选择固定落点 · 亮色内圈 115%，外圈 90%"; break;
                case kRallyOrderTech:
                    if (!target) hint = L"选择友军或自己 · 可点击下方队伍栏";
                    break;
                case kMarchOrderTech:
                    hint = L"点击自己发令 · 青圈标出可提前行动的同伴";
                    break;
                case kSmokeVeilTech:
                    hint = L"点击自己展开烟幕 · 青圈内同伴获得回避和移动加成";
                    break;
                case kOathGuardTech:
                    if (!target) hint = L"选择另一名友军 · 在 3 格内代挡一次";
                    break;
                case kMountainCleaverTech:
                    if (!target) hint = L"原地蓄力后接近 · 追不上时改选敌人";
                    break;
                case kMountainPalmTech:
                    if (!target) hint = L"选择敌人 · 受阻、免疫或代挡时不击退";
                    break;
                case kQuickPrayerTech:
                    if (!target) hint = L"选择存活友军或自己 · 可点击下方队伍栏";
                    else if (static_cast<std::int64_t>(target->hp) * 100 <= static_cast<std::int64_t>(target->maxHp) * 30)
                        hint += L" · 濒危，回复量提高 25%";
                    break;
                case kShadowBindTech:
                    hint = highlight.affected.any() ? L"点击落点施放 · 圈内敌人分别判定抵抗" : L"缚影咒的范围须覆盖敌人";
                    break;
                case kLanceWallTech:
                    hint = L"点击自己布阵 · 青圈内的同伴共享 3 次代挡";
                    break;
                case kPiercingFistTech:
                    hint = !highlight.affected.any() ? L"沿八个方向选择有敌人的直线 · 贯穿 5 格"
                        : ValidCell(highlight.linkedCell) ? L"首个敌人 85% · 第二个敌人 120%"
                        : L"直线上只有一个敌人 · 伤害 85%";
                    break;
                case kPincerStrikeTech:
                    if (target) hint += highlight.craftSupport.any() ? L" · 可夹击 125%" : L" · 无夹击 95%";
                    break;
                case kReliefBladeTech:
                    hint = highlight.affected.any() ? L"点击青圈友军 · 攻击其周围八格的敌人"
                        : L"选择有敌人贴身的友军 · 可选择自己";
                    break;
                case kBloodOathTech:
                    if (const auto* acting = CommandUnit(session))
                        hint += std::format(L" · 出手消耗 {} HP，未命中也扣除", BloodOathCost(*acting));
                    break;
                case kSoulReturnTech:
                    if (const auto* acting = CommandUnit(session))
                        hint += static_cast<std::int64_t>(acting->hp) * 2 <= acting->maxHp
                            ? L" · 吸收上限 30% 最大生命" : L" · 吸收上限 20% 最大生命";
                    break;
                case kHomeHymnTech:
                    hint = target ? DisplayName(*target) + L" · 复苏至 20% 生命"
                        : L"选择可复苏的倒地队友 · 可点击下方队伍栏";
                    break;
                case kLeafWardTech:
                    if (!target) hint = L"选择友军或自己 · 圈内友军各获 1 次护盾";
                    break;
                case kResonanceTech:
                    hint = target && highlight.resonanceElement
                        ? std::format(L"预计{}系 · 锁定{}，圈内敌人同系结算", MagicSchoolName(highlight.resonanceElement - 1), DisplayName(*target))
                        : L"选择主目标 · 预览七系中有效率最高的一系";
                    break;
                case kDualFormTech:
                    hint = controls->selection->key == 1 ? L"点击自己进入攻姿 · 攻击 +15%，防御 −10%"
                        : L"点击自己进入守姿 · 防御 +20%，攻击 −10%";
                    break;
                case kReturnOriginTech:
                    if (const auto* acting = CommandUnit(session))
                        hint = acting->dualForm == 1 ? L"点击自己解除攻姿 · 圈内其他友军攻击 +12%"
                            : L"点击自己解除守姿 · 圈内其他友军防御 +15%";
                    break;
                case kInsightTech:
                    if (target && target->insightTurns) hint += L" · " + AffinityHint(target->affinityMask);
                    else hint = L"选择敌人 · 向全队揭示有利属性，并尝试降低闪避";
                    break;
                case kSacredSwapTech: {
                    hint = L"选择友军 · 射程等于当前移动力 · 锁人攻击仍追踪原目标";
                    if (!target || !battle.latest) break;
                    const auto* knight = FindUnit(*battle.latest, battle.latest->active);
                    if (!knight) break;
                    bool allyDanger = false, knightDanger = false, tracks = false;
                    for (const auto& cast : battle.latest->casts) {
                        const auto* foe = FindUnit(*battle.latest, cast.unit);
                        if (!foe || !foe->enemy) continue;
                        allyDanger |= cast.warningCells.test(knight->cell);
                        knightDanger |= cast.warningCells.test(target->cell);
                        tracks |= cast.aim == Aim::Enemy && (cast.target == knight->id || cast.target == target->id);
                    }
                    hint = allyDanger && knightDanger ? L"换位后双方仍在范围内" :
                        allyDanger ? L"换位后队友进入预警区" : knightDanger ? L"换位后骑士进入预警区" : L"双方互换位置";
                    if (tracks) hint += L" · 锁人攻击仍会追踪该目标";
                    break;
                }
                case kRadiantVerdictTech:
                    hint = !target ? L"选择敌人 · 实伤的40%回复出手格3格内的伤员" :
                        highlight.craftSupport.any() ? L"青圈为预计受益者 · 回复上限为其最大生命的15%" : L"当前无可治疗目标 · 仍可攻击";
                    break;
                case kEarlyWarningTech:
                    hint = target ? std::format(L"预警区内 {} 名友军 · 防御、魔防 +20% · 不打断敌人", highlight.craftSupport.count())
                        : L"选择正在准备的敌人 · 固定落区内须有存活友军";
                    break;
                case kBladeStormTech:
                case kGaleSlashTech:
                    if (highlight.craftSupport.any()) hint += L" · 青圈标出可能获得支援的同伴";
                    else if (!target && controls->selection->tech == kBladeStormTech) hint = L"原地蓄力后接近 · 以出手时的目标为中心";
                    break;
                default: break;
                }
            } else if (controls->selection->kind == Kind::Item) {
                const auto* item = ItemForSlot(session, controls->selection->tech);
                if (item && item->type == ItemKind::Recovery && item->range == 5)
                    hint = (item->diameter == 3 ? L"群体施药 · 射程 5 格 · 目标与上下左右" : L"远程施药 · 射程 5 格")
                        + (target ? L" · " + DisplayName(*target) : std::wstring(L" · 选择存活友军或自己"));
                else if (item && item->type == ItemKind::Recovery && !target)
                    hint = L"选择存活友军或自己 · 可点击下方队伍栏";
            }
            const auto* aimingActor = CommandUnit(session);
            if (controls->selection->kind == Kind::Link) {
                hint = highlight.linkHint;
            } else if (const auto* volley = aimingActor ? SpiracleVolley(*aimingActor, *controls->selection) : nullptr) {
                if (target) {
                    hint = std::format(L"{} · {}～{} 发 · 金圈主目标，青圈随机候选", DisplayName(*target),
                        highlight.shotsMin, highlight.shotsMax);
                } else {
                    hint = controls->selection->key ? L"已定出手格 · 选择敌人 · 右键恢复自动走位"
                        : L"点敌人自动走位，或先点可走格指定出手位置";
                }
                if (volley->shotsEstimated) hint += L" · 弹数为预估";
            } else if (aimingActor && aimingActor->speciesShape && controls->selection->kind == Kind::Attack) {
                const int shape = aimingActor->speciesShape;
                hint = target && highlight.shotsMax > 0
                    ? std::format(L"{} · 选中 {} 名敌人 · 主目标 100% · 副目标 {}%",
                        kSpeciesShapes[shape], highlight.shotsMax, kSpeciesSecondaryPct[shape])
                    : std::format(L"选择主目标 · 射程 {} 格 · {} · 副目标 {}%",
                        aimingActor->range, kSpeciesShapes[shape], kSpeciesSecondaryPct[shape]);
            } else if (aimingActor && aimingActor->knife && controls->selection->kind == Kind::Attack) {
                hint = target ? std::format(L"纵列选中 {} 名敌人 · 整次投掷共用 50%～80% 倍率", highlight.shotsMax)
                    : L"选主目标 · 穿透射程内后方最近的 1 名敌人";
            } else if (aimingActor && aimingActor->boomerang && controls->selection->kind == Kind::Attack) {
                hint = target ? std::format(L"横线选中 {} 名敌人 · 整次投掷共用 10%～60% 倍率", highlight.shotsMax)
                    : L"选主目标 · 垂直于出手方向的整条横线 · 共用 10%～60% 倍率";
            }
            const bool extra = battle.latest && !battle.latest->traitChoices.empty();
            if (extra) {
                const auto* actingPet=FindUnit(*battle.latest,battle.latest->active);
                hint=actingPet ? std::wstring(PetTrait(actingPet->petTrait).name) : std::wstring{};
                hint+=controls->selection->kind==Kind::Move ? L" · 选择高亮落点" : L" · 选择追击目标";
                hint += ValidCell(controls->gamepadAimCell) ? L" · A 确认 / B 放弃" : L" · 右键放弃";
            } else if (controls->selection->kind == Kind::Link) {
                const bool gamepad = controls->gamepadAimStarted && !controls->gamepadPointerMode;
                if (controls->linkTarget >= 0)
                    hint += gamepad ? L" · A 确认 / B 重选目标" : L" · 右键重选目标";
                else if (gamepad && !OtherPanelInFront(session, false))
                    hint += L" · LB/RB 切换目标 / A 选择 / B 返回";
            } else if (ValidCell(controls->gamepadAimCell) && !OtherPanelInFront(session, false)) {
                hint += highlight.ground || controls->selection->kind == Kind::Move
                    ? L" · 方向选格 / A 确认 / B 返回"
                    : L" · LB/RB 切换目标 / A 确认 / B 返回";
            }
            if (!extra && battle.latest) {
                const auto* optionPet=FindUnit(*battle.latest,battle.latest->active);
                if (optionPet && PetTraitOption(optionPet->petTrait,controls->selection->kind,controls->selection->tech))
                    hint=std::wstring(PetTrait(optionPet->petTrait).name)+L" · 按住 Shift 确认启用，直接确认照常出手";
            }
            if (!extra && target && target->enemy && target->showRates && target->elementRates && aimingActor) {
                int school = controls->selection->kind == Kind::Attack ? aimingActor->attackSchool : -1;
                if (controls->selection->kind == Kind::Skill) {
                    if (const auto* selectedSkill = FindSkill(*aimingActor, controls->selection->tech))
                        school = selectedSkill->hitSchool;
                    if (controls->selection->tech == kResonanceTech && highlight.resonanceElement > 0)
                        school = highlight.resonanceElement;
                }
                if (school == 0) hint = L"无属性 100% · " + hint;
                else if (school >= 1 && school <= 7) {
                    const auto rate = (*target->elementRates)[static_cast<std::size_t>(school - 1)];
                    const auto label = rate < 0 ? std::format(L"吸收{}%", -rate)
                        : rate == 0 ? std::wstring(L"免疫") : std::format(L"{}%", rate);
                    hint = std::format(L"{}系 {} · {}", MagicSchoolName(school - 1), label, hint);
                }
            }
            if (!extra && battle.latest && aimingActor && controls->selection->kind == Kind::Move) {
                const int travel = aimingActor->speciesTravel;
                if (travel) hint = std::format(L"{} · {} · 只可落在空格", kSpeciesTravel[travel], kSpeciesPassage[travel]);
                const int cell = controls->inspectCell;
                if (ValidCell(cell) && battle.latest->blocked.test(cell)) {
                    const bool low = battle.latest->lowObstacles.test(cell);
                    const bool cross = battle_species::traversable(travel, true, low, false);
                    hint = std::format(L"{} · {} · {}", low ? L"低矮障碍" : L"高墙或封闭地形",
                        kSpeciesTravel[travel], cross ? L"可穿越，不能停留" : L"无法穿越");
                }
            }
            if (!extra && battle.latest && aimingActor && ValidCell(highlight.hoverCell)
                && (controls->selection->kind == Kind::Move || controls->selection->kind == Kind::Attack
                    || controls->selection->kind == Kind::Skill || controls->selection->kind == Kind::Interrupt)) {
                const auto warning = ProtectionMoveHint(*battle.latest, *aimingActor, highlight.originCell);
                if (!warning.empty()) hint = warning + L" · " + hint;
            }
            const int hintWidth = std::min(platform::gWindowWidth-timelineRight-16-(extra ? 60 : 0),render::TextMeasure(hint,12)+20);
            if (hintWidth>20) {
                const int left=timelineRight+8;
                Box(left,bottom-26,hintWidth,23,0xFF916737u,204);
                Box(left+1,bottom-25,hintWidth-2,21,0xFFFFEBC0u,205);
                Box(left+3,bottom-23,hintWidth-6,17,0xFF336975u,206);
                Label(left+10,bottom-21,hintWidth-18,hint);
                if (extra) {
                    const int bx = left + hintWidth + 4;
                    controls->skipPetTrait = {bx, bottom - 26, bx + 54, bottom - 3};
                    const bool hover = controls->skipPetTrait.Contains(mouseX, mouseY);
                    Box(bx, bottom - 26, 54, 23, hover ? 0xFF8B5035u : 0xFF664934u, 206);
                    Label(bx + 14, bottom - 21, 32, L"放弃", 4);
                }
            }
        }
    }
    const auto control = ResolveControl(session);
    const int x = timelineRight + 8;
    const int width = std::max(0, platform::gWindowWidth - timelineRight - CurrentCommandMenuLayout(session).width - 16);
    if (controls) controls->returnToController = {};
    if (control.centralized && !visual.opening) {
        if (!control.isController) {
            constexpr int buttonWidth = 70;
            const int labelWidth = std::max(0, width - buttonWidth - 4);
            const auto label = control.controllerName.empty() ? L"主控切换中"
                : L"由" + std::wstring(control.controllerName) + L"主控";
            Label(x, 5, labelWidth, label);
            if (controls && control.controllerId && width >= buttonWidth) {
                const int buttonX = x + width - buttonWidth;
                controls->returnToController = {buttonX, 3, buttonX + buttonWidth, 21};
                const bool hovered = controls->returnToController.Contains(mouseX, mouseY);
                Box(buttonX, 3, buttonWidth, 18, hovered ? 0xFF66513Au : 0xF447382Cu);
                Label(buttonX + 8, 5, buttonWidth - 14, L"返回主控", 4);
            }
        } else if (const auto* unit = CommandUnit(session)) {
            Label(x, 5, width, L"当前操作 " + DisplayName(*unit), 4);
        } else {
            auto* source = control.commandSession;
            const auto status = !source ? L"等待其他行动者" : !control.synchronized ? L"正在同步行动者"
                : source->Tactical().submitted ? L"已提交，等待战斗结果" : L"等待当前演出完成";
            Label(x, 5, width, status);
        }
    }
    int warningTop = control.centralized ? 22 : 5;
    if (controls) {
        controls->swapConsent = {};
        controls->linkConsent = {};
        controls->linkPanel = controls->linkConfirm = controls->linkBack = {};
    }
    if (controls && battle.latest && !battle.ending && !visual.opening && width >= 110) {
        const auto& live = *battle.latest;
        const auto* owner = FindUnit(live, live.owner);
        std::wstring_view consentHint;
        if (live.linkEnabled && owner && owner->linkLearned >= 0 && std::ranges::any_of(live.units, [&](const Unit& member) {
            return !member.enemy && !member.escaped && member.owner == member.id && member.id != live.owner;
        })) {
            for (int i = 0; i < 2; ++i) {
                const bool allowed = (owner->linkConsent & (1 << i)) != 0;
                const int left = x + (width >= 224 ? i * 114 : 0);
                auto& box = controls->linkConsent[i];
                box = {left, warningTop, left + 110, warningTop + 19};
                const auto label = std::format(L"授权{}连携 {}", i ? L"宠物" : L"人物", allowed ? L"开" : L"关");
                if (box.Contains(mouseX, mouseY)) consentHint = allowed ? L"点击关闭连携授权" : L"开启后全队可用连携";
                ui::detail::arcaneButtonSkin::DrawTextButton(left, warningTop, 110, 19,
                    label, box.Contains(mouseX, mouseY), allowed, false);
                if (width < 224 || i == 1) warningTop += 21;
            }
        }
        if (live.knightCrafts && owner && std::ranges::any_of(live.units, [&](const Unit& member) {
            return !member.enemy && !member.escaped && member.owner == member.id && member.id != live.owner;
        })) {
            controls->swapConsent = {x, warningTop, x + 110, warningTop + 19};
            const bool hovered = controls->swapConsent.Contains(mouseX,mouseY);
            Box(x,warningTop,110,19,hovered ? 0xFF66513Au : owner->swapConsent ? 0xF4256454u : 0xF447382Cu);
            Label(x + 5,warningTop + 2,102,owner->swapConsent ? L"允许队友换位：开" : L"允许队友换位：关",4);
            warningTop += 21;
        } else if (!live.knightCrafts && live.professionCrafts) {
            Label(x,warningTop,width,L"旧版队伍 · 教团骑士沿用骑士战技",4);
            warningTop += 17;
        }
        if (!consentHint.empty()) {
            const int span = render::TextMeasure(consentHint, 12) + 12;
            Box(x, warningTop, span, 19, 0xf4353029u);
            Label(x + 6, warningTop + 2, span - 12, consentHint, 4);
            warningTop += 21;
        }
    }
    if (auto* source = control.commandSession; source && !source->Tactical().feedback.empty()) {
        Label(x, warningTop, width, source->Tactical().feedback, 4);
        warningTop += 17;
    }
    // 跟随演出帧而非最新的网络状态，重发同一修订号不会重复提示。
    const auto now = platform::ReadTickCount64();
    if (battle.traitNoticeLease != visual.lease) {
        battle.traitNoticeLease = visual.lease;
        battle.traitNoticeRevision = 0;
        battle.traitNoticeUntil = 0;
        battle.traitNotice.clear();
    }
    if (!visual.traitEvents.empty() && (battle.traitNotice.empty() || visual.revision > battle.traitNoticeRevision)) {
        battle.traitNoticeRevision = visual.revision;
        battle.traitNoticeUntil = now + 2200;
        battle.traitNotice = visual.wallShared > 0
            ? std::format(L"铜墙铁壁 · 共分担 {} 点伤害", visual.wallShared) : L"天性触发";
        for (const int base : visual.traitEvents) {
            const auto name = PetTrait(base).name;
            if (battle.traitNotice.find(name) == std::wstring::npos)
                battle.traitNotice += std::format(L" · {}", name);
        }
    }
    if (now < battle.traitNoticeUntil && width > 32) {
        const int span = std::min(width, render::TextMeasure(battle.traitNotice, 12) + 16);
        Box(x, warningTop, span, 20, 0xFF265F57u, 205);
        Label(x + 8, warningTop + 3, span - 14, PartyName(battle.traitNotice, span - 14), 4);
        warningTop += 22;
    }
    if (controls && control.commandSession && control.commandSession->Tactical().latest) {
        const auto& sourceState = *control.commandSession->Tactical().latest;
        if (!controls->selection && controls->hoveredAction && controls->hoveredAction->kind == Kind::Link) {
            const auto reason = link::StartIssue(sourceState);
            Label(x, warningTop, width, reason.empty() ? L"连携 · 选择同类同伴，共同攻击射程内的敌人" : reason, 4);
            warningTop += 17;
        }
        if (controls->selection && controls->selection->kind == Kind::Link && controls->linkTarget >= 0)
            DrawLinkConfirmation(*controls, sourceState, mouseX, mouseY);
    }
    DrawBossWarning(session, visual, x, warningTop, bottom);
    if (controls) DrawGamepadHints(session, *controls);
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
