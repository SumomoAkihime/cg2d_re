#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/tactical/TacticalBattleView.hpp"
#include "cg/tactical/StatusPresentation.hpp"

#include "WindowRuntimeInternal.hpp"
#include "WindowComponents.hpp"
#include "WindowComponentHost.hpp"
#include "../world/PlayerState.hpp"
#include "TacticalBattleWindows.hpp"
#include "TacticalMenuInput.hpp"
#include "cg/tactical/TacticalSkillMenu.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "cg/platform/LegacyMouse.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/text/Encoding.hpp"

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

constexpr int kTimelineLeft = 8;
constexpr int kTimelineTop = 8;
constexpr int kTimelineHeadingHeight = 22;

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
    return {100, 64, 48, 3};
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
        return CircleContainsOffset(std::max(1, area.diameter), offset.x, offset.y);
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
            skill->command};
    } else {
        result.reach = choice.kind == Kind::Attack ? actor.range : 0;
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

struct Paths {
    std::array<int, kBoardCells> distance, previous;
};

Paths FindPaths(const Snapshot& state, const Unit& actor, int limit)
{
    Paths paths;
    paths.distance.fill(-1);
    paths.previous.fill(-1);
    auto occupied = state.blocked;
    for (const Unit& unit : state.units) {
        if (unit.id != actor.id && EligibleRecipient(unit, false)) occupied |= Footprint(unit);
    }
    const auto [startX, startY] = Grid(actor.cell);
    if (!CanPlaceFootprint(startX, startY, actor.size, occupied)) return paths;
    paths.distance[actor.cell] = 0;
    if (limit <= 0) return paths;

    std::bitset<kBoardCells> traversable;
    for (int cell = 0; cell < kBoardCells; ++cell) {
        const auto [x, y] = Grid(cell);
        traversable.set(cell, CanPlaceFootprint(x, y, actor.size, occupied));
    }
    std::array<int, kBoardCells> queue {};
    int tail = 1;
    queue[0] = actor.cell;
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
                if (paths.distance[next] != -1 || !traversable.test(next)) {
                    continue;
                }
                if (nx != x && ny != y
                    && (!traversable.test(y * kBoardWidth + nx) || !traversable.test(ny * kBoardWidth + x))) {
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

bool InRange(int origin, int originSize, int target, int targetSize, const Selection& selection)
{
    if (!selection.unlimited && FootprintDistance(origin, originSize, target, targetSize) > selection.reach) {
        return false;
    }
    if (!Directional(selection.area)) return true;
    if (origin == target) return false;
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
        if (cost >= 0 && (best < 0 || cost < paths.distance[best])
            && InRange(cell, originSize, target, targetSize, selection)) {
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

void HighlightCraftSupport(Highlight& highlight, const Snapshot& state, const Unit& actor, int tech)
{
    // 只预告当前站位下可受益的同伴。实伤、已有增益和蓄力期间的变化由服务端结算。
    const Unit* lowest = nullptr;
    for (const auto& unit : state.units) {
        if (unit.id == actor.id || unit.enemy != actor.enemy || !EligibleRecipient(unit, false)
            || FootprintDistance(highlight.originCell, actor.size, unit.cell, unit.size) != 1) continue;
        if (tech == kBladeStormTech) {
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
        for (int step = 1; step <= reach; ++step) {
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
                && FootprintDistance(unit.cell, unit.size, highlight.originCell, actor.size) == 1)
            || (unit.stance->command == 2502 && unit.hp > actor.hp));
        if (cycle ? (returning & footprint).any() : guard) highlight.returnRisk |= footprint;
    }
}

int UpdateHighlight(Highlight& highlight, const Snapshot& state, const Unit& actor, ActionChoice choice, int hover,
    int preferredUnit = -1)
{
    const Selection selection = ReadSelection(state, actor, choice);
    const bool moveOnly = choice.kind == Kind::Move;
    const bool centered = choice.kind == Kind::Skill && IsSelfCenteredCraft(choice.tech);
    const bool relief = choice.kind == Kind::Skill && choice.tech == kReliefBladeTech;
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
        ? state.movement + selection.moveBonus : 0;
    const Paths paths = FindPaths(state, actor, limit);
    highlight.originCell = actor.cell;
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
                return EligibleRecipient(unit, selection.revive) && Footprint(unit).test(hover)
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
            origin = BestOrigin(paths, actor.cell, highlight.ground ? 1 : actor.size,
                selectedUnit ? selectedUnit->cell : hover, selectedUnit ? selectedUnit->size : 1, selection);
        }
    }
    if (origin >= 0) {
        highlight.hoverCell = hover;
        highlight.areaCenter = selectedUnit ? selectedUnit->cell : hover;
        highlight.targetUnit = selectedUnit ? selectedUnit->id : -1;
        if (selectedUnit) highlight.targetCells = Footprint(*selectedUnit);
        else if (moveOnly) highlight.targetCells = Footprint(origin, actor.size);
        highlight.originCell = origin;
        for (int cell = origin; cell >= 0; cell = paths.previous[cell]) {
            highlight.path.push_back(cell);
        }
        std::ranges::reverse(highlight.path);
        if (!moveOnly) {
            const int radius = highlight.ground ? selection.legacyRadius : 0;
            const int reach = selection.unlimited ? kBoardWidth - 1 : selection.reach;
            const int aimed = highlight.areaCenter;
            highlight.area = TacticalAreaCells(selection.area, origin, aimed, reach, -1, radius);
            if (choice.kind == Kind::Skill) {
                if (choice.tech == kArrowRainTech) {
                    const Area inner{.shape = Shape::Circle, .diameter = 3, .fromTemplate = true};
                    highlight.craftCore = highlight.area & TacticalAreaCells(inner, origin, aimed, reach);
                } else if (choice.tech == kGaleSlashTech || choice.tech == kBladeStormTech) {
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
                    if (recipient && affected) {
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
    if (piercing) {
        highlight.range = PiercingFistRange(state, actor, selection.reach);
    } else if (warning || resonance) {
        for (const auto& unit : state.units) {
            if (unit.enemy == actor.enemy || !EligibleRecipient(unit, false)
                || (warning ? !EarlyWarningCast(state, actor, unit) : !state.resonancePreview[unit.id])) continue;
            if (BestOrigin(paths, actor.cell, actor.size, unit.cell, unit.size, selection) >= 0)
                highlight.range |= Footprint(unit);
        }
    } else if (selection.command == kCopyCommand || selection.command == kGuardCommand
        || selection.command == JobCraftCommand(kOathGuardTech) || centered || relief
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
            if (!excluded.test(cell) && (movingRange ? BestOrigin(paths, actor.cell, originSize, cell, 1, selection) >= 0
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
                    && BestOrigin(paths, actor.cell, actor.size, unit.cell, unit.size, selection) >= 0) {
                    reachableUnits |= footprint;
                }
            }
            highlight.range = (highlight.range & ~unitCells) | reachableUnits;
        }
    }
    if (!confirmCenter || (choice.kind == Kind::Skill && (choice.tech == kShadowBindTech || piercing || relief || otherAllies || warning)
        && highlight.affected.none()))
        return -1;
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

void PositionMenus(session::ClientSession& session, ControlsState& controls, const Unit& unit)
{
    const int width = platform::gWindowWidth;
    const int height = platform::gWindowHeight;
    const int bottom = TacticalPartyTop();
    const int timelineRight = TimelineRight();
    // 主环只在一级指令出现；窗口矩形包含透明中心，阻止点击穿透。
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
                const auto layout = CurrentCommandMenuLayout(session);
                command->width = layout.width;
                command->height = layout.height;
                command->x = anchorX - layout.width / 2;
                command->y = anchorY - layout.anchorLift - layout.height / 2;
            }
        } else {
            CloseWindow(session, ui::WindowId_BattleCommand);
            controls.commands = false;
        }
    }
    if (controls.optionMenu && !VisibleNativeWindow(session, OptionWindow(*controls.optionMenu)))
        controls.optionMenu.reset();
    // 收起仅改变主环的可见性，不暂停回合的输入确认与倒计时。
    if (controls.commands || controls.commandsCollapsed || controls.skills || controls.optionMenu)
        (void)AcknowledgeInputReady(session);
    if (!controls.skills) return;
    const auto* opened = VisibleNativeWindow(session, ui::WindowId_Skill);
    const bool opening = !opened || !ui::detail::IsTacticalSkillWindow(*opened);
    if (opening) ui::detail::OpenTacticalSkills(session);
    if (auto* skills = VisibleNativeWindow(session, ui::WindowId_Skill)) {
        const auto layout = ReadSkillMenuLayout(width, height);
        // 初次打开或布局变化时居中，其余帧保留原生标题栏拖动的位置。
        if (!opening && skills->width == layout.width && skills->height == layout.height) return;
        skills->width = layout.width;
        skills->height = layout.height;
        skills->x = std::clamp((width + timelineRight - layout.width) / 2,
            0, std::max(0, width - layout.width));
        skills->y = std::clamp((bottom - layout.height) / 2,
            0, std::max(0, bottom - layout.height));
    }
}

bool Send(session::ClientSession& session, ControlsState& controls, ActionChoice choice, int target)
{
    if (!SubmitAction(session, choice.kind, target, choice.tech, choice.key)) return false;
    if (session.Tactical().controls.get() == &controls) {
        if (UsesOption(choice.kind)) controls.retryMenu = choice.kind;
        controls.selection.reset();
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

void Label(int x, int y, int width, std::wstring_view text, std::int8_t color = 0)
{
    if (width <= 0 || text.empty()) {
        return;
    }
    const std::array<std::int32_t, 4> clip {x, y, x + width, y + 16};
    render::DrawText2_456670(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        0, 12, color, text, 0, &clip);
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
    const auto text = MeterReadout(label, value, maximum, width);
    Label(x, y, width, text, static_cast<std::int8_t>(value > 0 ? 0xFB : 0xFC));
    if (spend > 0) {
        const auto cost = L"-" + std::to_wstring(spend);
        const int costWidth = render::TextMeasure(cost, 12);
        if (render::TextMeasure(text, 12) + costWidth + 3 <= width)
            Label(x + width - costWidth, y, costWidth, cost, static_cast<std::int8_t>(0x8D));
    }
    // 直接按屏幕像素画槽沿、高光和消耗预览，最少留一像素表示非零数值。
    Box(x, y + 15, width, 6, 0xFF96734Au, 201);
    Box(x + 1, y + 16, bar, 4, 0xFFD4BB8Fu, 202);
    Box(x + 1, y + 16, after, 4, fill, 203);
    Box(x + 1, y + 16, after, 1, light, 204);
    Box(x + 1 + after, y + 16, used - after, 4, 0xFF99643Bu, 204);
    Box(x, y + 21, width, 1, 0xFFFFF4D8u, 201);
}

struct PartyMember {
    const Unit* owner;
    const Unit* pet;
};

struct PartyLayout {
    static constexpr int gap = 6, inset = 4, rowHeight = 40;
    static constexpr int portraitWidth = 218, portraitHeight = 88;
    static constexpr int pairWidth = 2 * portraitWidth + gap;
    std::vector<PartyMember> members;
    std::array<ControlBounds, 5> cards{};
    bool portraits = false;

    // 画面与治疗、复活和打开明细使用相同的分栏。肖像卡之间的空隙不属于任一成员。
    const Unit* At(int x, int y) const
    {
        for (std::size_t i = 0; i < members.size(); ++i) {
            const auto& card = cards[i];
            if (!card.Contains(x, y)) continue;
            const auto& member = members[i];
            if (!member.pet) return member.owner;
            if (!portraits) return y < card.top + inset + rowHeight ? member.owner : member.pet;
            if (x < card.left + portraitWidth) return member.owner;
            return x >= card.right - portraitWidth ? member.pet : nullptr;
        }
        return nullptr;
    }
};

bool IsPartyUnit(const Unit& unit)
{
    return !unit.enemy && !unit.escaped && (unit.hp != 0 || unit.graphic != 0 || unit.revivable);
}

PartyLayout ReadPartyLayout(const Snapshot& state)
{
    PartyLayout party;
    for (const Unit& unit : state.units) {
        if (!IsPartyUnit(unit) || unit.id != unit.owner) continue;
        const auto pet = std::ranges::find_if(state.units, [&](const Unit& member) {
            return IsPartyUnit(member) && member.id != unit.id && member.owner == unit.id;
        });
        party.members.push_back({&unit, pet == state.units.end() ? nullptr : &*pet});
    }
    std::ranges::sort(party.members, {}, [](const PartyMember& member) { return member.owner->id; });
    const int count = std::min(5, static_cast<int>(party.members.size()));
    if (count == 0) return party;
    party.members.resize(count);
    const int width = platform::gWindowWidth;
    const int top = TacticalPartyTop() + 4;
    // 固定给右下两枚按钮留位，避免切换菜单时多人队伍栏来回跳动。
    const auto toggle = CommandToggleBounds();
    const int pets = static_cast<int>(std::ranges::count_if(party.members,
        [](const PartyMember& member) { return member.pet != nullptr; }));
    const int right = (top + PartyLayout::portraitHeight > toggle.top ? toggle.left : width) - 8;
    const int fullSpan = (count + pets) * (PartyLayout::portraitWidth + PartyLayout::gap) - PartyLayout::gap;
    party.portraits = fullSpan <= right - 8;
    const int compactWidth = std::min(416, (right - 8 - (count - 1) * PartyLayout::gap) / count);
    const int span = party.portraits ? fullSpan : compactWidth * count + (count - 1) * PartyLayout::gap;
    int left = std::min((width - span) / 2, right - span);
    for (int i = 0; i < count; ++i) {
        const bool pet = party.members[i].pet != nullptr;
        const int w = party.portraits ? (pet ? PartyLayout::pairWidth : PartyLayout::portraitWidth) : compactWidth;
        const int h = party.portraits || pet ? PartyLayout::portraitHeight : PartyLayout::rowHeight + 2 * PartyLayout::inset;
        party.cards[i] = {left, top, left + w, top + h};
        left += w + PartyLayout::gap;
    }
    return party;
}

const Unit* PartyCardRecipient(const Snapshot& state, int x, int y)
{
    return ReadPartyLayout(state).At(x, y);
}

void InspectPartyMember(session::ClientSession& session, ControlsState& controls, const Snapshot& state, const Unit& unit)
{
    auto& frame = session.UiFrame();
    auto& hud = frame.tacticalHud;
    const bool pet = unit.id != unit.owner;
    // 战斗站位与宠物栏下标无关。队友和无法核对的宠物只能查看当前战斗快照。
    int row = -1;
    if (unit.owner == state.owner && pet && session.WorldScene().petRecords) {
        const auto& world = session.WorldScene();
        for (int i = 0; i < 5; ++i) {
            const auto slot = world.petPairs[i].index;
            if (slot >= 5) continue;
            const auto& record = (*world.petRecords)[slot];
            if (!record.used || record.flags6AA != 2) continue;
            if (row >= 0) { row = -1; break; }
            row = i;
        }
    }
    if (unit.owner != state.owner || (pet && row < 0)) {
        controls.inspectedAlly = controls.inspectedAlly == unit.id ? -1 : unit.id;
        return;
    }
    controls.inspectedAlly = -1;
    if (pet) {
        hud.battlePetRow = row;
        frame.native.business.selectedPetCC3E5C = row;
    }
    const int id = pet ? ui::WindowId_PetAttributes : ui::WindowId_PlayerAttributes;
    if (auto* window = VisibleNativeWindow(session, id)) {
        window->state |= ui::component_detail::WIN_STATE_FOCUS;
    } else if (!ui::WindowRuntime_CreateAnimation(session, id, 1, 0, nullptr)) {
        if (pet) hud.battlePetRow = -1;
        controls.inspectedAlly = unit.id;
    }
}

bool NativeWindowsObscure(session::ClientSession& session, int left, int top, int right, int bottom)
{
    return ui::WindowRuntime_TacticalHudObscures(session, left, top, right, bottom);
}

// 键盘跟随最前方的浮窗；鼠标返回只由指针命中的最前窗口处理。
// 与 MergeWindowOrder 使用相同的层和置顶次序，不能把战斗菜单自身当作遮挡物。
bool OtherPanelInFront(session::ClientSession& session, bool atPointer)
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
        if (!atPointer && panel->id < ui::WindowId_PlayerProfile) continue;
        int l,t,r,b;
        if (!ui::WindowRuntime_HudWindowRect(session,*panel,l,t,r,b)) continue;
        if (atPointer && (mouse->mouseX.Peek()<l || mouse->mouseX.Peek()>=r ||
            mouse->mouseY.Peek()<t || mouse->mouseY.Peek()>=b)) continue;
        if (!first || panel->layer<first->layer ||
            (panel->layer==first->layer && rank(panel->id)>rank(first->id))) first=panel;
    }
    if (!first) return false;
    return first->id!=ui::WindowId_BattleCommand && first->id!=ui::WindowId_BattleItems &&
        first->id!=ui::WindowId_BattlePets && !ui::detail::IsTacticalSkillWindow(*first);
}

int PartySpend(const Unit& unit, int active, const Cost& cost)
{
    if (cost.free || !cost.known) return 0;
    const int payer = cost.cp && cost.owner >= 0 ? cost.owner : active;
    return payer == unit.id ? cost.amount : 0;
}

void DrawPartyFrame(const ControlBounds& card)
{
    // 左右端固定 8px，中段只裁切，避免多人队伍缩放边框。
    const int width = card.right - card.left;
    const int height = card.bottom - card.top;
    const int sourceY = height == 88 ? 0 : 88;
    if (width <= 16) return;
    const auto strip = [&](int x, int offset, int size) {
        const render::PngRectangle src{offset, sourceY, offset + size, sourceY + height};
        return render::DrawPngImage(L"effects/arcane-ui/battle-party-trim.png", &src,
            x, card.top, size, height, 0xFFFFFFFFu, 198);
    };
    if (strip(card.left, 0, width - 8) < 0 || strip(card.right - 8, 408, 8) < 0)
        Box(card.left, card.top, width, height, 0xFF9D7543u, 198);
}

constexpr auto kPartyTexture = L"effects/arcane-ui/battle-party-rows.png";

void DrawPartyPortrait(session::ClientSession& session, const Unit& unit, bool localPlayer, int x, int y)
{
    // 本人使用人物简介中的原始头像。其他参战者没有对应头像图号时使用自己的站姿。
    const auto* player = session.WorldScene().player.get();
    if (localPlayer && player && !unit.transformed && player->value17C > 0) {
        int index = 0;
        static_cast<void>(resource::GetGraphicMapNoIndex(player->value17C, &index));
        const auto* image = index > 0 ? resource::gGraphicInfo.Find(static_cast<std::uint32_t>(index)) : nullptr;
        if (image && image->w > 0 && image->h > 0) {
            const float scale = std::min(54.0f / image->w, 60.0f / image->h);
            render::GraphicDescriptor16 paint{};
            paint.color = 0xFFFFFFFFu;
            paint.mixFlags = render::GraphicMixFlag_OriginalPalette;
            if (render::DrawZoomedGraphic(x + 34 - std::round(image->w * scale / 2),
                    y + 34 - std::round(image->h * scale / 2), scale, 201, index, paint) >= 0) return;
        }
    }
    DrawTacticalPortrait(session, unit, x + 10, y + 10, 48, 48, true);
}

void DrawPortraitMeter(int x, int y, int row, std::wstring_view label, int value, int maximum, int spend)
{
    constexpr int bar = 136;
    const auto pixels = [=](int units) {
        if (units <= 0 || maximum <= 0) return 0;
        return std::max(1, static_cast<int>(static_cast<std::int64_t>(bar) * std::min(units, maximum) / maximum));
    };
    const int used = pixels(value);
    const int after = spend > 0 ? pixels(std::max(0, value) - spend) : used;
    const auto numbers = std::format(L"{}/{}", value, maximum);
    const int size = render::TextMeasure(numbers, 12);
    y += 24 + row * 20;
    Label(x + 81, y - 1, 18, label, static_cast<std::int8_t>(0x8C));
    if (size <= 108) {
        Label(x + 206 - size, y - 1, size + 2, numbers, static_cast<std::int8_t>(value > 0 ? 0xFB : 0xFC));
        if (spend > 0) {
            const auto price = L"-" + std::to_wstring(spend);
            if (render::TextMeasure(price, 12) + size + 5 <= 108)
                Label(x + 98, y - 1, 108 - size, price, static_cast<std::int8_t>(0x8D));
        }
    } else {
        Label(x + 98, y - 1, 108, MeterReadout(L"", value, maximum, 108), static_cast<std::int8_t>(0xFB));
    }
    if (after > 0) {
        const int sourceY = 440 + row * 6;
        const render::PngRectangle barSrc{0, sourceY, after, sourceY + 4};
        render::DrawPngImage(kPartyTexture, &barSrc, x + 70, y + 13, after, 4, 0xFFFFFFFFu, 202);
    }
    if (used > after) Box(x + 70 + after, y + 13, used - after, 4, 0xFF975639u, 203);
}

std::wstring PartyName(std::wstring name, int width)
{
    if (render::TextMeasure(name, 12) <= width) return name;
    const int available = width - render::TextMeasure(L"…", 12);
    while (!name.empty() && render::TextMeasure(name, 12) > available)
        name.resize(cg::text::Previous(name, name.size()));
    return name + L"…";
}

void DrawPartyMember(session::ClientSession& session, const Unit& unit, int x, int y, int width,
    int active, bool pet, bool revive, bool hovered, bool portraits, bool localPlayer, const Cost& cost)
{
    const bool selected = unit.id == active;
    const bool revivable = revive && EligibleRecipient(unit, true);
    const auto state = unit.hp == 0 ? (revivable ? L"可复活" : L"倒地") : selected ? L"行动中" : L"待命";
    auto name = DisplayName(unit);
    std::wstring mark;
    if (unit.oathGuard >= 0 && unit.hp > 0) mark += unit.lanceCharges ? L"阵" : L"护";
    if (unit.dualForm) mark += unit.dualForm == 1 ? L"攻" : L"守";
    if (!mark.empty()) name = mark + L" " + name;
    const int spend = PartySpend(unit, active, cost);
    if (portraits) {
        const int sourceY = (int(selected) + 2 * int(hovered)) * PartyLayout::portraitHeight;
        const render::PngRectangle face{0, sourceY, width, sourceY + PartyLayout::portraitHeight};
        if (render::DrawPngImage(kPartyTexture, &face, x, y, width, PartyLayout::portraitHeight, 0xFFFFFFFFu, 199) >= 0) {
            DrawPartyPortrait(session, unit, localPlayer, x, y);
            const int sourceX = pet ? 68 : 0;
            const render::PngRectangle bezel{sourceX, 352, sourceX + 68, 440};
            render::DrawPngImage(kPartyTexture, &bezel, x, y, 68, 88, 0xFFFFFFFFu, 203);
            Label(x + 27, y + 65, 27, pet ? L"宠物" : L"角色");
            Label(x + 68, y + 8, 91, PartyName(name, 91));
            const int stateWidth = render::TextMeasure(state, 12);
            Label(x + 186 - stateWidth / 2, y + 8, stateWidth + 2, state,
                static_cast<std::int8_t>(selected ? 0x8C : 0));
            DrawPortraitMeter(x, y, 0, L"HP", unit.hp, unit.maxHp, 0);
            DrawPortraitMeter(x, y, 1, L"MP", unit.mp, unit.maxMp, cost.cp ? 0 : spend);
            DrawPortraitMeter(x, y, 2, L"CP", unit.cp, unit.maxCp, cost.cp ? spend : 0);
            return;
        }
    }
    // 多人窄屏保留上下配对和完整的三条资源槽，标题色与大卡对应。
    // 缺失外部素材时也能区分两张卡片并显示全部资源。
    const int row = portraits ? PartyLayout::portraitHeight : PartyLayout::rowHeight;
    Box(x, y, width, row, hovered ? 0xFF37BC87u : 0xFF9D7947u, 199);
    Box(x + 1, y + 1, width - 2, row - 2, hovered ? 0xFFE5EAC1u : 0xFFF8E5C3u);
    Box(x + 1, y + 1, width - 2, 14, selected ? 0xFF246372u : 0xFF3F566Fu, 201);
    const int stateWidth = std::min(width / 2, render::TextMeasure(state, 12));
    const int nameWidth = width - stateWidth - 10;
    Label(x + 4, y + 2, nameWidth, PartyName((pet ? L"宠 " : L"") + name, nameWidth));
    Label(x + width - stateWidth - 4, y + 2, stateWidth, state, selected ? 4 : 0);
    if (portraits) {
        Meter(x + 7, y + 17, width-14, L"HP", unit.hp, unit.maxHp, 0xFFC44338u, 0xFFFF9180u, 0);
        Meter(x + 7, y + 40, width-14, L"MP", unit.mp, unit.maxMp, 0xFF397EBFu, 0xFF8BCDFBu, cost.cp ? 0 : spend);
        Meter(x + 7, y + 63, width-14, L"CP", unit.cp, unit.maxCp, 0xFFCB8625u, 0xFFFFDC71u, cost.cp ? spend : 0);
        return;
    }
    const int pitch = (width - 5) / 3;
    Meter(x + 4, y + 16, pitch-3, L"HP", unit.hp, unit.maxHp, 0xFFC44338u, 0xFFFF9180u, 0);
    Meter(x + 4 + pitch, y + 16, pitch-3, L"MP", unit.mp, unit.maxMp, 0xFF397EBFu, 0xFF8BCDFBu, cost.cp ? 0 : spend);
    Meter(x + 4 + pitch*2, y + 16, pitch-3, L"CP", unit.cp, unit.maxCp, 0xFFCB8625u, 0xFFFFDC71u, cost.cp ? spend : 0);
}

void DrawParty(session::ClientSession& session, const Snapshot& visual, int active, const Cost& cost)
{
    const auto party = ReadPartyLayout(visual);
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
    const Unit* hovered = party.At(mouseX, mouseY);
    if (hovered && (NativeWindowsObscure(session, mouseX, mouseY, mouseX + 1, mouseY + 1)
        || ui::WindowRuntime_PointerDragBlocksMouse(session))) hovered = nullptr;
    if (controls) controls->partyCards = party.cards;
    for (std::size_t index = 0; index < party.members.size(); ++index) {
        const auto& member = party.members[index];
        const auto& card = party.cards[index];
        if (!party.portraits) DrawPartyFrame(card);
        const int inset = party.portraits ? 0 : PartyLayout::inset;
        const int width = party.portraits ? PartyLayout::portraitWidth : card.right - card.left - 2 * inset;
        const int x = card.left + inset, y = card.top + inset;
        DrawPartyMember(session, *member.owner, x, y, width, active, false, revive, hovered == member.owner,
            party.portraits, member.owner->id == visual.owner, cost);
        if (member.pet) {
            const int petX = party.portraits ? card.right - width : x;
            const int petY = party.portraits ? y : y + PartyLayout::rowHeight;
            DrawPartyMember(session, *member.pet, petX, petY, width, active, true, revive, hovered == member.pet,
                party.portraits, false, cost);
        }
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

// 选目标时把信息卡停在战场边缘。检查裁剪后的实际矩形，鼠标、单位和操作区都优先。
std::optional<ControlBounds> FindStatusBounds(session::ClientSession& session, const ControlsState& controls,
    const Snapshot& visual, const Unit& unit, int width, int height, int mouseX, int mouseY,
    bool fromParty, const ControlBounds& previous)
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
            && !controls.returnToController.Overlaps(rect) && !timer.Overlaps(rect)
            && !NativeWindowsObscure(session, rect.left, rect.top, rect.right, rect.bottom);
    };
    if (!targeting && previous.Contains(mouseX, mouseY) && previous.right - previous.left == width
        && previous.bottom - previous.top == height && available(previous)) return previous;

    const ControlBounds cursor{mouseX - 18, mouseY - 18, mouseX + 24, mouseY + 26};
    const auto subject = BattleUnitScreenBounds(session, unit);
    const auto clear = [&](const ControlBounds& rect) {
        return !rect.Overlaps(cursor) && !subject.Overlaps(rect) && available(rect);
    };
    if (!targeting) {
        if (fromParty) {
            const auto above = box(mouseX - width / 2, maxY);
            if (clear(above)) return above;
        }
        for (auto candidate : {box(mouseX + 36, mouseY - height / 2), box(mouseX - width - 36, mouseY - height / 2),
                               box(mouseX - width / 2, mouseY + 32), box(mouseX - width / 2, mouseY - height - 58)})
            if (clear(candidate)) return candidate;
    }
    // 先尝试远离指针的一侧。满场时宁可暂时不显示，也不盖住其他可选目标。
    std::array<ControlBounds, kBattleSlots> actors{};
    int count = 0;
    if (targeting) {
        for (const auto& member : visual.units) {
            if (member.id == unit.id || member.escaped || count == kBattleSlots) continue;
            actors[count++] = BattleUnitScreenBounds(session, member);
        }
    }
    const int left = TimelineRight() + 8;
    const bool rightFirst = mouseX < platform::gWindowWidth / 2;
    for (int x : {rightFirst ? maxX : left, rightFirst ? left : maxX, 8, (platform::gWindowWidth - width) / 2}) {
        for (int y : {40, maxY, maxY / 2, 6}) {
            const auto candidate = box(x, y);
            if (clear(candidate) && std::none_of(actors.begin(), actors.begin() + count,
                [&](const auto& actor) { return actor.Overlaps(candidate); })) return candidate;
        }
    }
    return std::nullopt;
}

void DrawStatusFrame(const ControlBounds& bounds)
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
                dx[col+1] - dx[col], dy[row+1] - dy[row], 0xFFFFFFFFu, 226) < 0;
        }
        if (!failed) return;
    }
    Box(bounds.left, bounds.top, width, height, 0xFF936B3Au, 226);
    Box(bounds.left+1, bounds.top+1, width-2, height-2, 0xFFF9E7C2u, 227);
    Box(bounds.left+1, bounds.top+1, width-2, 17, 0xFF285D66u, 228);
}

void DrawStatusDetails(session::ClientSession& session, const Snapshot& visual, int active, const Cost& cost)
{
    auto* controls = session.Tactical().controls.get();
    const auto* mouse = session.UiFrame().mouse.state.get();
    if (!controls) return;
    const auto previous = controls->statusDetail;
    controls->statusDetail = {};
    if (!mouse || platform::gWindowWidth < 160) return;
    const int mouseX = mouse->mouseX.Peek();
    const int mouseY = mouse->mouseY.Peek();
    if (NativeWindowsObscure(session,mouseX,mouseY,mouseX+1,mouseY+1)) return;
    const bool pinned = !controls->selection && previous.Contains(mouseX, mouseY);
    // 队伍栏悬停只高亮卡片。点击查看队友时仍可用战斗快照，场上单位按格子悬停。
    const auto* partyUnit = controls->inspectedAlly >= 0 && !controls->selection
        ? FindUnit(visual, controls->inspectedAlly) : nullptr;
    if (partyUnit && partyUnit->owner == visual.owner) {
        const auto open = [&](int id) {
            return VisibleNativeWindow(session, id) && !ui::WindowRuntime_HidesHudWindow(session, id);
        };
        if (partyUnit->id == visual.owner ? std::ranges::any_of(ui::detail::kPlayerInfoPages, open)
                                        : open(ui::WindowId_PetAttributes)) return;
    }
    const Unit* unit = partyUnit;
    if (!unit && pinned) unit=FindUnit(visual,controls->statusUnit);
    if (!unit && ValidCell(controls->inspectCell)) {
        const auto found=std::ranges::find_if(visual.units,[&](const auto& member) {
            return EligibleRecipient(member,false) && Footprint(member).test(controls->inspectCell);
        });
        if (found!=visual.units.end()) unit=&*found;
    }
    if (!unit) return;
    if (!partyUnit && !pinned && unit->oathGuard < 0 && !unit->dualForm && !unit->insightTurns &&
        !unit->intel && !unit->darkness && !unit->combatAttributes && !unit->statusResistances &&
        (!unit->unifiedStatus || unit->effects.empty())) return;
    const auto statuses = OrderedStatuses(*unit);
    const int spend = PartySpend(*unit, active, cost);
    const int width = std::min(platform::gWindowWidth - 16, statuses.empty() && !unit->intel ? 168 : 202);
    constexpr int meterPitch = 15;
    constexpr int statsPitch = 16;
    constexpr int effectPitch = 21;
    constexpr int statsTop = 22 + 3 * meterPitch + 3;

    // 魔攻、魔防固定成对。仅列出已知且非零的抗性，不用十个零值撑宽浮窗。
    struct Stat { std::wstring_view label; int value; };
    std::array<Stat, kStatusResistanceCount + 2> stats{};
    int statCount = 0;
    if (unit->combatAttributes) {
        stats[statCount++] = {L"魔攻", unit->combatAttributes->magicAttack};
        stats[statCount++] = {L"魔防", unit->combatAttributes->magicDefense};
    }
    if (unit->statusResistances) for (std::size_t i = 0; i < kStatusResistanceCount; ++i) {
        const bool known = i < kAilmentResistanceCount ||
            (i == kInstantDeathResistance && unit->instantDeathResistanceKnown) ||
            (i == kAttributeDownResistance && unit->attributeDownResistanceKnown);
        const int value = (*unit->statusResistances)[i];
        if (known && value != 0) stats[statCount++] = {kAilmentNames[i], value};
    }
    std::vector<std::wstring> notes;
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
        notes.push_back(std::format(L"Lv{}  攻{}  防{}  敏{}", intel.level, intel.attack, intel.defense, intel.agility));
        notes.push_back(std::format(L"移动{} 射程{} 行动{}次{}", intel.movement, unit->range, unit->actions,
            unit->pushImmune ? L" 免击退" : L""));
    }
    if (unit->darkness) notes.push_back(std::format(L"黑暗 命中-30 余{}回合", unit->darkness));
    if (spend > 0) notes.push_back(std::format(L"预计 {} -{}", cost.cp ? L"CP" : L"MP", spend));
    const int noteTop = statsTop + ((statCount + 1) / 2) * statsPitch;
    const int effectTop = noteTop + static_cast<int>(notes.size()) * statsPitch;
    const int count = static_cast<int>(statuses.size());
    const int visible = std::min(count, controls->selection ? 3 : 5);
    const int maximumScroll = count - visible;
    const bool scrollable = maximumScroll > 0 && !controls->selection;
    if (controls->statusUnit != unit->id || !scrollable) controls->statusScroll = 0;
    if (pinned && scrollable) {
        const auto wheel = std::bit_cast<std::int32_t>(platform::ReadSessionMouseWheelDelta(session));
        controls->statusScroll += (wheel < 0) - (wheel > 0);
    }
    controls->statusScroll = std::clamp(controls->statusScroll, 0, maximumScroll);
    const int height = effectTop + visible * effectPitch + (maximumScroll ? 16 : 0) + 5;
    const auto placement = FindStatusBounds(session, *controls, visual, *unit, width, height,
        mouseX, mouseY, partyUnit != nullptr, previous);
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
    meter(2, L"CP", unit->cp, unit->maxCp, 0xFFCD8B23u, 0xFFFFDC71u);
    if (statCount || !notes.empty() || visible) {
        Box(x + 8, y + statsTop - 3, width - 16, 1, 0xFFC7A670u, 228);
        Box(x + 8, y + statsTop - 2, width - 16, 1, 0xFFFFF4CEu, 228);
    }
    for (int i = 0; i < statCount; ++i) {
        const int left = x + 9 + (i % 2) * (width / 2);
        const int top = y + statsTop + (i / 2) * statsPitch;
        const auto value = std::to_wstring(stats[i].value);
        const int size = render::TextMeasure(value, 12);
        paperLabel(left, top, 32, stats[i].label, 4);
        paperLabel(left + width / 2 - 18 - size, top, size + 1, value, 1);
        if (i % 2) Box(x + width / 2, top + 2, 1, 11, 0xFFC7A670u, 228);
    }
    for (int i = 0; i < static_cast<int>(notes.size()); ++i)
        paperLabel(x + 9, y + noteTop + i * statsPitch, width - 18, PartyName(notes[i], width - 18), 4);
    for (int i = 0; i < visible; ++i) {
        const auto& effect = *statuses[static_cast<std::size_t>(controls->statusScroll + i)];
        const int top = y + effectTop + i * effectPitch;
        if (!DrawStatusIcon(effect, x + 8, top + 1, 18, 229))
            paperLabel(x + 10, top + 3, 16, StatusName(effect).substr(0, 1), 4);
        paperLabel(x + 31, top + 3, width - 39, PartyName(StatusDescription(effect), width - 39),
            effect.value < 0 ? 7 : 0);
    }
    if (maximumScroll) {
        const auto summary = scrollable
            ? std::format(L"滚轮查看  {}–{} / {}", controls->statusScroll + 1, controls->statusScroll + visible, count)
            : std::format(L"另有 {} 个状态", maximumScroll);
        paperLabel(x + 9, y + height - 20, width - 18, summary, 4);
    }
    render::ClearTextQueueTail_456D50(5);
    render::QueueWindowStackRange(first,render::gGraphicQueue.count,0x0FFE);
    controls->statusUnit=unit->id;
    if (scrollable) controls->statusDetail = bounds;
}

void DrawBossWarning(session::ClientSession& session, const Snapshot& visual, int left, int top, int bottom)
{
    const Cast* next = nullptr;
    const Unit* marked = nullptr;
    for (const auto& cast : visual.casts) {
        const auto* target = BossWarningTarget(visual, cast);
        if (!target || (next && std::tie(next->releaseAt, next->releaseOrder)
            <= std::tie(cast.releaseAt, cast.releaseOrder))) continue;
        next = &cast;
        marked = target;
    }
    if (!next || !marked) return;

    const auto* caster = FindUnit(visual, next->unit);
    const int distance = FootprintDistance(next->origin, caster->size, marked->cell, marked->size);
    const bool outside = distance < next->bossWarning->inner || distance > next->bossWarning->outer;
    const bool duel = next->bossWarning->kind == BossWarning::Kind::Duel;
    const std::wstring title = duel ? L"锁阵重击" : L"金羽弹幕";
    const auto remaining = next->releaseAt > visual.now ? next->releaseAt - visual.now : 0;
    auto name = DisplayName(*marked);
    if (name.size() > 7) {
        name.resize(6);
        if (name.back() >= 0xD800 && name.back() <= 0xDBFF) name.pop_back();
        name += L"…";
    }
    const auto text = title + L"  点名 " + name + L"  剩余 " + std::to_wstring(remaining) + L" AT";
    const std::wstring_view hint = outside ? L"已脱离，释放前别回红区"
        : duel ? L"离将军至少两格" : L"点名者走出红区可化解整波";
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
    // 倒计时固定在右上角，避开角色、目标提示和指令环。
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
    if (Distance(delta) > reach || (delta.x && delta.y && std::abs(delta.x) != std::abs(delta.y))) return picks;
    const int dx = std::clamp(delta.x, -1, 1), dy = std::clamp(delta.y, -1, 1);
    auto [x, y] = Grid(actor.cell);
    for (int step = 1; step <= reach && picks[1] < 0; ++step) {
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

static bool HasCraftTarget(const Snapshot& state, const Unit& actor, const Skill& skill)
{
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
    if (state.active != state.owner) return false;
    return kind == Kind::Item ? state.items.has_value() : kind == Kind::Pet && state.pets.has_value();
}

const ItemOption* ItemForSlot(session::ClientSession& session, int slot)
{
    auto* source = CommandSession(session);
    if (!source) return nullptr;
    const auto& battle = source->Tactical();
    const auto& state = *battle.latest;
    if (state.active != state.owner || battle.pendingBagPage
        || state.bagPage != source->UiFrame().native.business.bagCurrentPage) return nullptr;
    const auto* item = FindOption(state.items, slot);
    return item && (item->type != ItemKind::Bomb
        || ui::detail::TacticalBombAvailable(*source, slot, FindUnit(state, state.active)->mp)) ? item : nullptr;
}

const PetOption* PetForSlot(session::ClientSession& session, int slot)
{
    auto* source = CommandSession(session);
    if (!source) return nullptr;
    const auto& state = *source->Tactical().latest;
    return state.active == state.owner ? FindOption(state.pets, slot) : nullptr;
}

void HoverOption(session::ClientSession& session, ActionChoice choice)
{
    auto* controls = session.Tactical().controls.get();
    if (!controls || controls->optionMenu != choice.kind || !ActionAvailable(session, choice)) return;
    controls->hoveredAction = choice;
    if (choice.kind == Kind::Pet) {
        const auto* pet = PetForSlot(session, choice.tech);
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
    if (choice.kind == Kind::Item) {
        const auto* option = ItemForSlot(session, choice.tech);
        return option && option->key == choice.key && state.bagPage == choice.bagPage;
    }
    if (choice.kind == Kind::Pet) {
        const auto* option = PetForSlot(session, choice.tech);
        return option && option->key == choice.key;
    }
    if (choice.kind == Kind::Transform) {
        return CopyCharacter(*actor) && actor->transformMode >= 0;
    }
    const auto* forecast = Forecast(state, choice);
    if (choice.kind == Kind::Escape && actor->id != actor->owner) {
        return false;
    }
    if ((state.preview || choice.kind == Kind::Defend || choice.kind == Kind::Escape) &&
        (!forecast || !forecast->available)) {
        return false;
    }
    if (choice.kind == Kind::Interrupt) {
        return actor->id == actor->owner && actor->hasInterrupt && actor->maxCp > 0 && forecast
            && Affordable(ReadCost(*forecast), state, *actor);
    }
    if (choice.kind != Kind::Skill) {
        return true;
    }
    const auto* skill = FindSkill(*actor, choice.tech);
    if (IsJobCraftTech(choice.tech) && (!JobCraftEnabled(state, choice.tech) || !CopyCharacter(*actor)
        || !forecast || !skill || !HasCraftTarget(state, *actor, *skill))) return false;
    if (choice.tech == kDualFormTech) {
        if (choice.key < 1 || choice.key > 2 || static_cast<int>(choice.key) == actor->dualForm) return false;
    } else if (choice.key) return false;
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
    if (choice.kind == Kind::Skill && !skill) return L"技能列表已更新";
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
        const bool magic = skill && IsMagicMenuSkill(*skill);
        for (const auto* effect : OrderedStatuses(*actor)) {
            if ((magic && effect->kind == 11) || (!magic && effect->kind == 1))
                return std::wstring(StatusName(*effect)) + L"中";
        }
    }
    if (choice.kind == Kind::Interrupt && forecast) {
        if (forecast->cp > actor->cp) return L"CP 不足";
        return L"范围内没有可打断的魔法吟唱";
    }
    if (skill && skill->tech == kMarchOrderTech && forecast && !forecast->available)
        return L"当前没有可提前行动的同伴";
    if (skill && skill->tech == kBloodOathTech && actor->hp <= BloodOathCost(*actor))
        return L"生命不足，支付后须保留 1 HP";
    if (skill && forecast && (!forecast->available || !HasCraftTarget(state, *actor, *skill))) {
        if (skill->tech == kLanceWallTech) return L"相邻四格没有可保护的同伴";
        if (skill->tech == kHomeHymnTech) return L"范围内没有可复苏的队友";
        if (skill->tech == kReliefBladeTech) return L"范围内没有需要解围的友军";
        if (skill->tech == kPiercingFistTech) return L"八个方向的直线上没有敌人";
        if (skill->tech == kReturnOriginTech) return L"范围内没有其他存活友军";
        if (skill->tech == kEarlyWarningTech) return L"射程内没有覆盖友军的固定预警";
        if (skill->tech == kResonanceTech || skill->tech == kInsightTech) return L"范围内没有可选的敌人";
    }
    if (choice.kind == Kind::Escape && actor->id != actor->owner) return L"宠物不能发起逃跑";
    if (choice.kind == Kind::Transform && !CopyCharacter(*actor)) return L"当前行动者不能使用精灵变身";
    return L"当前状态或目标条件不满足";
}

std::wstring ActionScopeText(session::ClientSession& session, ActionChoice choice)
{
    auto* source = CommandSession(session);
    const auto* actor = CommandUnit(session);
    if (!source || !actor) return L"范围数据待同步";
    const auto selection = ReadSelection(*source->Tactical().latest, *actor, choice);
    std::wstring result = selection.recipients == Recipients::Self ? L"自身"
        : selection.recipients == Recipients::Ally ? L"我方" : selection.recipients == Recipients::Enemy ? L"敌方" : L"双方";
    if (selection.aim == Aim::Ground) result = L"地点 / " + result;
    const bool centered = choice.kind == Kind::Skill && IsSelfCenteredCraft(choice.tech);
    if (centered) result = choice.tech == kSmokeVeilTech ? L"自身周围 · 含自己" : L"自身周围 · 其他友军";
    if (choice.kind == Kind::Skill && choice.tech == kDualFormTech)
        return choice.key == 1 ? L"自身 · 攻姿" : L"自身 · 守姿";
    if (choice.kind == Kind::Skill && choice.tech == kEarlyWarningTech)
        return L"选准备中的敌人 · 保护落区友军 · 射程 " + std::to_wstring(selection.reach);
    if (choice.kind == Kind::Skill && choice.tech == kOathGuardTech) result = L"其他友军";
    if (choice.kind == Kind::Skill && choice.tech == kHomeHymnTech) result = L"可复苏的倒地队友";
    if (choice.kind == Kind::Skill && choice.tech == kReliefBladeTech)
        return L"选友军 · 周围八格敌人 · 射程 " + std::to_wstring(selection.reach);
    if (choice.kind == Kind::Skill && choice.tech == kPiercingFistTech)
        return L"八方向直线 · 前两名敌人 · 长 " + std::to_wstring(selection.area.length) + L" 格";
    result += L" · ";
    switch (selection.area.shape) {
    case Shape::Single: result += !selection.area.fromTemplate && selection.legacyRadius > 0
        ? L"方形半径 " + std::to_wstring(selection.legacyRadius) : L"单体"; break;
    case Shape::Circle: result += selection.area.diameter > 0
        ? L"圆形直径 " + std::to_wstring(selection.area.diameter) : L"圆形模板范围"; break;
    case Shape::Line: result += selection.area.centeredRow ? L"横列" : L"直线"; break;
    case Shape::Fan: result += L"扇形"; break;
    case Shape::All: result += L"全场范围"; break;
    }
    if (!centered) result += selection.unlimited ? L" · 射程不限" : L" · 射程 " + std::to_wstring(selection.reach);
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

bool SubmitControlAction(session::ClientSession& session, ActionChoice choice, int target)
{
    auto* source = CommandSession(session);
    if (!source || !ActionAvailable(session, choice)) return false;
    auto& battle = session.Tactical();
    const auto& state = *source->Tactical().latest;
    const auto& actor = *FindUnit(state, state.active);
    if (!ValidCell(actor.cell)) return false;

    switch (choice.kind) {
    case Kind::Defend:
    case Kind::Escape:
    case Kind::Pet:
        if (target != -1) return false;
        break;
    case Kind::Transform:
        if (target != actor.transformMode) return false;
        break;
    default: {
        const Selection selection = ReadSelection(state, actor, choice);
        if (selection.aim == Aim::Automatic) {
            if (target != -1) return false;
        } else {
            const auto* unit = selection.aim == Aim::Ground ? nullptr : FindUnit(state, target);
            const int cell = selection.aim == Aim::Ground ? target : (unit ? unit->cell : -1);
            Highlight highlight;
            if (!ValidCell(cell) || UpdateHighlight(highlight, state, actor, choice, cell,
                unit ? unit->id : -1) != target) return false;
        }
        break;
    }
    }

    return Send(session, *battle.controls, choice, target);
}

static void SelectActionTarget(session::ClientSession& session, ControlsState& controls, ActionChoice choice)
{
    controls.selection = choice;
    HideMenus(session, controls);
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
    if (choice.kind == Kind::Defend || choice.kind == Kind::Escape || choice.kind == Kind::Pet) {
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
        controls.magicSchool = battle.magicSchool[subject];
        const auto hasSchool = [&](int school) {
            return std::ranges::any_of(actor->skills, [&](const Skill& skill) {
                return IsMagicMenuSkill(skill) && static_cast<int>(skill.school) == school;
            });
        };
        if (!hasSchool(controls.magicSchool)) {
            for (int school = 0; school < 7; ++school)
                if (hasSchool(school)) { controls.magicSchool = school; break; }
        }
        controls.skillScroll = battle.magicSkillScroll[subject][controls.magicSchool];
    } else controls.skillScroll = subject == 0 ? battle.playerSkillScroll : battle.petSkillScroll;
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
        if (kind == Kind::Pet) controls.petPage = 0;
        OpenOptionMenu(session, controls, kind);
    }
}

static void CancelTargetSelection(session::ClientSession& session, ControlsState& controls)
{
    const auto kind = controls.selection->kind;
    controls.selection.reset();
    if (kind == Kind::Skill || kind == Kind::Interrupt) controls.skills = true;
    if (kind == Kind::Item && OptionMenuAvailable(session, kind)) OpenOptionMenu(session, controls, kind);
}

static void BackFromCurrentMenu(session::ClientSession& session, ControlsState& controls)
{
    if (controls.selection) {
        CancelTargetSelection(session, controls);
    } else if (controls.skills) {
        BackFromSkills(session);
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

void ResetControls(session::ClientSession& session)
{
    CloseWindow(session, ui::WindowId_BattleCommand);
    CloseWindow(session, ui::WindowId_Skill);
    CloseWindow(session, ui::WindowId_BattleItems);
    CloseWindow(session, ui::WindowId_BattlePets);
    session.Tactical().controls.reset();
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
        const int inspectedAlly = sameWave ? controls.inspectedAlly : -1;
        const int statusUnit = sameWave ? controls.statusUnit : -1;
        const int statusScroll = sameWave ? controls.statusScroll : 0;
        controls = {};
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
        controls.partyCards = partyCards;
        controls.statusDetail = statusDetail;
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
    const bool pointerWasCaptured = controls.pointerCaptured;
    if (mouse) {
        const int x = mouse->mouseX.Peek();
        const int y = mouse->mouseY.Peek();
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
            if (controls.ShowCommandToggle() && CommandToggleBounds().Contains(x, y) && CommandFrameReady(session)) {
                controls.commandsCollapsed = !controls.commandsCollapsed;
                controls.pointerCaptured = true;
            } else if (const auto* member = PartyCardRecipient(display, x, y)) {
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
    const auto selection = ReadSelection(state, *unit, choice);
    const Unit* cardTarget = nullptr;
    const bool craftAlly = choice.kind == Kind::Skill && IsJobCraftTech(choice.tech);
    const bool medicine = choice.kind == Kind::Item && selection.reach == 5;
    if (mouse && !pointerWasCaptured && (selection.revive || craftAlly || medicine) && selection.aim == Aim::Ally) {
        const int x = mouse->mouseX.Peek();
        const int y = mouse->mouseY.Peek();
        if (const auto* member = PartyCardRecipient(display, x, y);
            member && EligibleRecipient(*member, selection.revive) && !NativeWindowsObscure(session, x, y, x + 1, y + 1)) {
            cardTarget = FindUnit(state, member->id);
        }
    }
    const int target = UpdateHighlight(controls.highlight, state, *unit, choice,
        cardTarget ? cardTarget->cell : hoverCell, cardTarget ? cardTarget->id : -1);
    if (target >= 0 && (edges & platform::LegacyMouseEdge_LDown) != 0) {
        Send(session, controls, choice, target);
    }
}

int TacticalPartyTop() noexcept
{
    return std::max(1, platform::gWindowHeight - ReadTacticalLayout().footer);
}

ControlBounds CommandToggleBounds() noexcept
{
    const auto chat = ui::detail::WindowBottomBar_TacticalRect();
    constexpr int gap = 4;
    return {chat.x, chat.y - gap - chat.height, chat.x + chat.width, chat.y - gap};
}

static bool HudOverlaps(session::ClientSession& session, const ControlBounds& rect)
{
    const auto* controls = session.Tactical().controls.get();
    const int timerLeft = platform::gWindowWidth - 83;
    return (controls && ((controls->ready && ControlBounds{timerLeft, 8, timerLeft + 72, 33}.Overlaps(rect))
            || (controls->ShowCommandToggle() && CommandToggleBounds().Overlaps(rect))
            || controls->timeline.Overlaps(rect) || controls->timelineDetail.Overlaps(rect)
            || (!controls->selection && controls->statusDetail.Overlaps(rect))
            || controls->returnToController.Overlaps(rect)
            || std::ranges::any_of(controls->partyCards, [&](const auto& card) { return card.Overlaps(rect); })));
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
        || HudOverlaps(session, {x, y, x + 1, y + 1})
        || ui::WindowRuntime_TacticalHudObscures(session, x, y, x + 1, y + 1, true);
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
        if (choice && ActionAvailable(session, *choice)) {
            if (choice->kind == Kind::Item) {
                timing = &ItemForSlot(session, choice->tech)->timing;
            } else if (choice->kind == Kind::Pet) {
                timing = &PetForSlot(session, choice->tech)->timing;
            } else if ((forecast = Forecast(state, *choice))) {
                timing = &forecast->timing;
            }
        }
    }
    const auto layout = ReadTacticalLayout();
    const int timelineRight = TimelineRight();
    const int detailLeft = timelineRight + 4;
    // 小窗口的时间线详情停在指令环左缘。菜单可拖动，按实际位置而非固定宽度计算。
    int detailWidth=std::min(224,platform::gWindowWidth-detailLeft-8);
    for (const int id : {ui::WindowId_BattleCommand, ui::WindowId_Skill, ui::WindowId_BattlePets, ui::WindowId_BattleItems}) {
        const auto* menu=VisibleNativeWindow(session,id);
        if (menu && menu->x>detailLeft) detailWidth=std::min(detailWidth,menu->x-detailLeft-4);
    }
    const bool expanded = controls && controls->timelineExpanded && detailWidth >= 56;
    if (controls) {
        controls->timeline = {};
        controls->timelineDetail = {};
    }
    const auto* mouse = session.UiFrame().mouse.state.get();
    const int mouseX = mouse ? mouse->mouseX.Peek() : -1;
    const int mouseY = mouse ? mouse->mouseY.Peek() : -1;
    int y = kTimelineTop + kTimelineHeadingHeight;
    const auto drawNode = [&](const Unit& unit, std::uint64_t at, std::wstring_view phase, std::wstring_view badge,
                              AtBonusKind bonus, bool acting) {
        const int height = layout.timelineRowHeight;
        const int width = layout.timelineWidth;
        const int edge = acting ? 3 : 1;
        const auto frame = unit.enemy ? (acting ? 0xFFB66B58u : 0xFF9A6659u)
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
            Box(detailLeft, detailY, detailWidth, height - 1, 0xFF9A7848u, 205);
            Box(detailLeft + 1, detailY + 1, detailWidth - 2, height - 3, 0xFFF8E5C3u, 206);
            auto shortName=DisplayName(unit);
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
        drawNode(*actor, visual.now, phase, badge, showAward ? award->kind : AtBonusKind::None, true);
    }
    if (!visual.opening && kTimelineTop + kTimelineHeadingHeight <= bottom) {
        const auto rows = Timeline(schedule, timing);
        const int visible = std::clamp((bottom - y) / layout.timelineRowHeight, 0, layout.forecastRows);
        const int size = static_cast<int>(rows.size());
        const int scroll = std::clamp(controls ? controls->timelineScroll : 0, 0, std::max(0, size - visible));
        const int end = std::min(size, scroll + visible);
        for (int index = scroll; index < end; ++index) {
            const auto& entry = rows[index];
            drawNode(*entry.unit, entry.at, entry.mark, entry.badge, entry.bonus, false);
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
    DrawStatusDetails(session, visual, current, cost);
    if (controls) {
        DrawTimer(session, *controls);
        if (IsTargeting(session)) {
            const auto& highlight = controls->highlight;
            const Unit* target = battle.latest ? FindUnit(*battle.latest, highlight.targetUnit) : nullptr;
            auto hint = target ? DisplayName(*target)
                : controls->selection->kind == Kind::Move ? L"请选择移动落点"
                : highlight.ground ? L"请选择地面落点" : L"请选择目标";
            if (controls->selection->kind == Kind::Skill) {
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
                    if (!target) hint = L"选择敌人蓄力 · 释放时不再追身";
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
                    hint = !highlight.affected.any() ? L"沿八个方向选择有敌人的直线 · 最远 4 格"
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
                        : L"选择主目标 · 预览地、水、火、风中最有利的一系";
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
                case kEarlyWarningTech:
                    hint = target ? std::format(L"预警区内 {} 名友军 · 防御、魔防 +20% · 不打断敌人", highlight.craftSupport.count())
                        : L"选择正在准备的敌人 · 固定落区内须有存活友军";
                    break;
                case kBladeStormTech:
                case kGaleSlashTech:
                    if (highlight.craftSupport.any()) hint += L" · 青圈标出可能获得支援的同伴";
                    else if (!target && controls->selection->tech == kBladeStormTech) hint = L"选择敌人 · 蓄力时跟随目标";
                    break;
                default: break;
                }
            } else if (controls->selection->kind == Kind::Item) {
                const auto* item = ItemForSlot(session, controls->selection->tech);
                if (item && item->type == ItemKind::Recovery && item->range == 5)
                    hint = (item->diameter == 3 ? L"群体施药 · 射程 5 格 · 目标与上下左右" : L"远程施药 · 射程 5 格")
                        + (target ? L" · " + DisplayName(*target) : std::wstring(L" · 选择存活友军或自己"));
            }
            const int hintWidth = std::min(platform::gWindowWidth-timelineRight-16,render::TextMeasure(hint,12)+20);
            if (hintWidth>20) {
                const int left=timelineRight+8;
                Box(left,bottom-26,hintWidth,23,0xFF916737u,204);
                Box(left+1,bottom-25,hintWidth-2,21,0xFFFFEBC0u,205);
                Box(left+3,bottom-23,hintWidth-6,17,0xFF336975u,206);
                Label(left+10,bottom-21,hintWidth-18,hint);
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
    if (auto* source = control.commandSession; source && !source->Tactical().feedback.empty()) {
        Label(x, warningTop, width, source->Tactical().feedback, 4);
        warningTop += 17;
    }
    DrawBossWarning(session, visual, x, warningTop, bottom);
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
