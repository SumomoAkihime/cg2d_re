#include "cg/tactical/TacticalBattleView.hpp"

#include "../resource/AnimationRuntimeState.hpp"
#include "WorldMapState.hpp"
#include "WorldUpdateDependencies.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/platform/KeyState.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/render/Canvas.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/resource/AnimationRuntime.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicRead.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/ui/WindowRuntime.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <span>
#include <utility>

namespace cg::tactical {
namespace {

using namespace cg::yobi;
using resource::animation::detail::ActionEntry;
using render::CanvasPoint;
using render::CanvasShape;
using render::CanvasShapeType;

constexpr int kStepTime = 150;
constexpr int kActionTime = 500;
constexpr int kHitHold = 380;
constexpr int kMagicHitHold = 600;
constexpr int kPushTime = 240;
constexpr std::uint64_t kWipeTime = 280;
constexpr float kHalfTileWidth = 32.0f;
constexpr float kHalfTileHeight = 24.0f;

ViewPoint operator+(ViewPoint a, ViewPoint b) { return {a.x + b.x, a.y + b.y}; }
ViewPoint operator-(ViewPoint a, ViewPoint b) { return {a.x - b.x, a.y - b.y}; }
ViewPoint operator*(ViewPoint p, float factor) { return {p.x * factor, p.y * factor}; }
ViewPoint Between(ViewPoint a, ViewPoint b, float fraction) { return a + (b - a) * fraction; }

bool BoardCell(int cell) { return cell >= 0 && cell < kBoardCells; }
bool BoardXY(int x, int y)
{
    return x >= 0 && x < kBoardWidth && y >= 0 && y < kBoardWidth;
}

ViewPoint TilePoint(float x, float y)
{
    return {(x - y) * kHalfTileWidth, (x + y) * kHalfTileHeight};
}

ViewPoint CellPoint(int cell)
{
    return TilePoint(static_cast<float>(cell % kBoardWidth), static_cast<float>(cell / kBoardWidth));
}

struct Viewport {
    int left, top, right, bottom;

    [[nodiscard]] int Width() const { return right - left; }
    [[nodiscard]] int Height() const { return bottom - top; }
    [[nodiscard]] ViewPoint Center() const
    {
        return {static_cast<float>(left + right) * 0.5f, static_cast<float>(top + bottom) * 0.5f};
    }
    [[nodiscard]] bool Contains(int x, int y) const
    {
        return x >= left && x < right && y >= top && y < bottom;
    }
    [[nodiscard]] bool Intersects(float x, float y, float w, float h) const
    {
        return x < right && y < bottom && x + w > left && y + h > top;
    }
};

Viewport BattleViewport()
{
    return {kTimelineWidth, 0, platform::gWindowWidth,
        std::max(1, platform::gWindowHeight - kPartyHeight)};
}

ViewPoint ScreenPoint(const ViewState& view, const Viewport& board, ViewPoint point)
{
    return board.Center() + (point - view.camera) * view.zoom;
}

ViewPoint ScreenCell(const ViewState& view, const Viewport& board, int cell)
{
    return ScreenPoint(view, board, CellPoint(cell));
}

ViewPoint GridPoint(ViewPoint point)
{
    return {(point.y / kHalfTileHeight + point.x / kHalfTileWidth) * 0.5f,
        (point.y / kHalfTileHeight - point.x / kHalfTileWidth) * 0.5f};
}

int HoverCell(const ViewState& view, const Viewport& board, int x, int y)
{
    if (!board.Contains(x, y)) {
        return -1;
    }
    const auto center = board.Center();
    const auto grid = GridPoint(view.camera + ViewPoint{
        (static_cast<float>(x) - center.x) / view.zoom, (static_cast<float>(y) - center.y) / view.zoom});
    const int gx = static_cast<int>(std::lround(grid.x));
    const int gy = static_cast<int>(std::lround(grid.y));
    return BoardXY(gx, gy) ? gy * kBoardWidth + gx : -1;
}

const Unit* FindUnit(const Snapshot& snapshot, int id)
{
    const auto found = std::ranges::find(snapshot.units, id, &Unit::id);
    return found == snapshot.units.end() ? nullptr : &*found;
}

int UnitCell(const Snapshot& snapshot, int id)
{
    const auto* unit = FindUnit(snapshot, id);
    return unit ? unit->cell : -1;
}

int DirectionFromGrid(int dx, int dy)
{
    const float angle = std::atan2(-static_cast<float>(dy), -static_cast<float>(dx));
    return (static_cast<int>(std::lround(angle * (4.0f / std::numbers::pi_v<float>))) + 8) % 8;
}

int Direction(int from, int to, int fallback = 0)
{
    if (!BoardCell(from) || !BoardCell(to) || from == to) {
        return fallback;
    }
    return DirectionFromGrid(to % kBoardWidth - from % kBoardWidth, to / kBoardWidth - from / kBoardWidth);
}

int StandingDirection(const Snapshot& state, const Unit& unit)
{
    const Unit* rival = nullptr;
    int distance = std::numeric_limits<int>::max();
    for (const auto& other : state.units) {
        if (unit.enemy == other.enemy || other.hp <= 0) {
            continue;
        }
        const int dx = other.cell % kBoardWidth - unit.cell % kBoardWidth;
        const int dy = other.cell / kBoardWidth - unit.cell / kBoardWidth;
        const int candidate = dx * dx + dy * dy;
        if (rival == nullptr || candidate < distance || (candidate == distance && other.id < rival->id)) {
            rival = &other;
            distance = candidate;
        }
    }
    const int fallback = unit.enemy ? YobiDirection_Up : YobiDirection_Down;
    return rival ? Direction(unit.cell, rival->cell, fallback) : fallback;
}

const ActionEntry* Animation(int graphic, int facing, int pose, bool fallback = true)
{
    using namespace resource::animation;
    if (graphic < 100000 || gAnimateRecords9A4A58 == nullptr) {
        return nullptr;
    }
    const int index = GetIndex_45B400(static_cast<std::uint32_t>(graphic - 100000));
    if (index < 0 || AnimeLoadAction_45B760(index) == 0) {
        return nullptr;
    }
    const auto& record = gAnimateRecords9A4A58[index];
    const ActionEntry* stand = nullptr;
    const ActionEntry* alternate = nullptr;
    for (std::uint16_t i = 0; i < record.count; ++i) {
        const auto& action = record.actionList[i];
        if (action.frames == nullptr || action.frameCount == 0) {
            continue;
        }
        if (action.direction == facing && action.action == pose) {
            return &action;
        }
        if (action.action == CharacterAnimation_Stand) {
            if (action.direction == facing) {
                stand = &action;
            } else if (alternate == nullptr) {
                alternate = &action;
            }
        }
    }
    return fallback ? (stand ? stand : alternate) : nullptr;
}

int FrameTime(const ActionEntry& anime)
{
    return static_cast<int>(std::clamp(anime.duration, 1u, 4096u) * 16u);
}

int Duration(const ActionEntry* anime)
{
    return anime ? static_cast<int>(std::min<std::uint64_t>(
        static_cast<std::uint64_t>(anime->frameCount) * FrameTime(*anime), 12000u)) : 0;
}

int AnimationMark(const ActionEntry* anime, bool firing = false)
{
    if (anime != nullptr) {
        for (std::uint32_t i = 0; i < anime->frameCount; ++i) {
            const auto flag = anime->frames[i].flag;
            if (flag >= 10000 && (!firing || flag < 20000)) {
                return static_cast<int>(i) * FrameTime(*anime);
            }
        }
    }
    return -1;
}

int MarkSound(const ActionEntry* anime, int mark)
{
    if (anime == nullptr || mark < 0) {
        return 0;
    }
    const auto frame = static_cast<std::uint32_t>(mark / FrameTime(*anime));
    if (frame >= anime->frameCount) {
        return 0;
    }
    const auto flag = anime->frames[frame].flag;
    return flag >= 10000 && flag < 30000 ? flag % 10000 : 0;
}

int GraphicIndex(int mapNo)
{
    int index = 0;
    if (mapNo > 999) {
        static_cast<void>(resource::GetGraphicMapNoIndex(mapNo, &index));
    }
    return index;
}

render::GraphicDescriptor16 GraphicStyle(std::uint32_t color = 0xffffffffu)
{
    render::GraphicDescriptor16 descriptor {};
    descriptor.color = color;
    return descriptor;
}

void DrawPose(const Viewport& board, ViewPoint at, float zoom, std::uint8_t layer,
    int graphic, int direction, int pose, int elapsed, bool loop, bool windup = false,
    std::uint32_t color = 0xffffffffu, bool middle = false)
{
    const auto* anime = Animation(graphic, direction, pose);
    auto descriptor = GraphicStyle(color);
    ViewPoint shift;
    int image = 0;
    if (anime != nullptr) {
        auto frame = static_cast<std::uint32_t>(std::max(0, elapsed) / FrameTime(*anime));
        auto count = anime->frameCount;
        if (windup) {
            const int mark = AnimationMark(anime, true);
            if (mark >= 0) {
                count = std::max(1u, static_cast<std::uint32_t>(mark / FrameTime(*anime)));
            }
        }
        frame = loop && !windup ? frame % count : std::min(frame, count - 1);
        const auto& picture = anime->frames[frame];
        image = static_cast<int>(picture.graphicIndex);
        shift = {static_cast<float>(picture.x), static_cast<float>(picture.y)};
        descriptor.mixFlags = static_cast<std::uint8_t>(anime->revert);
        descriptor.paletteIndex = resource::ResolveAnimationPalette(
            anime->paletteIndex, static_cast<std::uint32_t>(graphic));
        if (color == 0xffffffffu) {
            descriptor.color = anime->value14;
        }
    } else {
        image = GraphicIndex(graphic);
        if (direction >= YobiDirection_UpRight && direction < YobiDirection_Down) {
            descriptor.mixFlags = render::GraphicMixFlag_FlipX;
        }
    }
    if (image <= 0) {
        return;
    }
    const auto* info = resource::gGraphicInfo.Find(static_cast<std::uint32_t>(image));
    if (info == nullptr) {
        return;
    }
    shift = shift + ViewPoint{static_cast<float>(info->x), static_cast<float>(info->y)};
    if ((descriptor.mixFlags & render::GraphicMixFlag_FlipX) != 0) {
        shift.x = -(shift.x + info->w);
    }
    if ((descriptor.mixFlags & render::GraphicMixFlag_FlipY) != 0) {
        shift.y = -(shift.y + info->h);
    }
    if (middle) {
        shift.y -= 24.0f;
    }
    const auto start = at + shift * zoom;
    if (board.Intersects(start.x, start.y, info->w * zoom, info->h * zoom)) {
        static_cast<void>(render::DrawZoomedGraphic(start.x, start.y, zoom, layer, image, descriptor));
    }
}

void PlaySound(session::ClientSession& session, const ViewState& view, const Viewport& board, int sound, int cell)
{
    if (sound <= 0 || sound >= 10000) {
        return;
    }
    const float x = BoardCell(cell) ? ScreenCell(view, board, cell).x : board.Center().x;
    static_cast<void>(audio::PlaySe_52C450(session, sound, static_cast<int>(x)));
}

void AnimationSounds(session::ClientSession& session, const ViewState& view, const Viewport& board,
    const ActionEntry* anime, int previous, int elapsed, int cell)
{
    if (anime == nullptr || elapsed < 0 || previous >= elapsed) {
        return;
    }
    const int time = FrameTime(*anime);
    const int first = previous < 0 ? 0 : previous / time + 1;
    const int last = std::min(elapsed / time, static_cast<int>(anime->frameCount) - 1);
    for (int frame = first; frame <= last; ++frame) {
        PlaySound(session, view, board, anime->frames[frame].flag, cell);
    }
}

int SkillLevel(const Effect& effect)
{
    if (effect.tech >= 0x320C8) {
        return std::clamp(effect.level, 1, 15) - 1;
    }
    int level = effect.tech % 100;
    if (level >= 30) {
        level %= level >= 50 ? 50 : 30;
    }
    return std::clamp(level, 0, 14);
}

int LevelTier(int level) { return level < 12 ? 3 - level / 3 : -1; }

int EffectCommand(const Action& action)
{
    if (action.kind != Kind::Skill) {
        return -1;
    }
    if (action.effectCommand >= 0) {
        return action.effectCommand;
    }
    switch (action.tech) {
    case 2300:
    case 2301: return 0x17;
    case 2530: return 0x19;
    case 6100: return 0x3D;
    default: return -1;
    }
}

bool IsHealing(int command) { return command >= 0x3D && command <= 0x3F; }

int MagicGraphic(int command, int level)
{
    const int tier = LevelTier(level);
    switch (command) {
    case 0x13: case 0x17: case 0x1B: return tier >= 0 ? 0x1ADD0 + 3 * tier : 0x1B19A;
    case 0x14: case 0x18: case 0x1C: return tier >= 0 ? 0x1ADC4 + 3 * tier : 0x1B19D;
    case 0x15: case 0x19: case 0x1D: return tier >= 0 ? 0x1AE3C + 3 * tier : 0x1B1A0;
    case 0x16: case 0x1A: case 0x1E: return tier >= 0 ? 0x1ADDC + tier : 0x1B1A3;
    case 0x1F: case 0xBDD: return tier >= 0 ? 0x1ADEF + tier : 0x1B1A4;
    case 0x3D: case 0x3E: case 0x3F: return 0x1AE29;
    case 0x807: case 0x808: case 0x809: return 0x1B23C + (command - 0x807);
    case 0x814: case 0x816: return 0x1B249;
    case 0x815: return 0x1B24A;
    case 0x817: case 0x818: case 0x819: return 0x1B24F + (command - 0x817);
    case 0x81A: case 0x81C: return 0x1B252;
    case 0x81B: return 0x1B253;
    case 0x81D: case 0x81F: return 0x1B255;
    case 0x81E: return 0x1B256;
    default: return 0;
    }
}

int CasterGraphic(const Effect& effect)
{
    const int tier = LevelTier(SkillLevel(effect));
    const bool healing = effect.command == 45 || effect.tech == 6100 || IsHealing(effect.effectCommand);
    if (healing) {
        return tier >= 0 ? 0x1AE01 + tier : 0x1B1A6;
    }
    return tier >= 0 ? 0x1ADE4 + tier : 0x1B199;
}

int PhysicalVisual(const Action& action)
{
    if (action.kind != Kind::Skill) {
        return -1;
    }
    switch (action.command) {
    case 16: return 0;
    case 17: return 1;
    case 24: return 0x5F;
    default: break;
    }
    const int visual = action.tech / 100;
    return visual == 0 || visual == 1 || visual == 0x5F ? visual : -1;
}

int HitGraphic(int kind, int level)
{
    if (kind == 0) {
        return level < 12 ? 0x1AE35 : 0x1B1B5;
    }
    if (kind == 1) {
        return level < 12 ? 0x1AE36 : 0x1B1C7;
    }
    return 0x1ADB1;
}

void AddEffect(ViewPlayback& play, int graphic, int unit, int cell, int at,
    bool middle, ViewPoint flight = {}, int flightTime = 0)
{
    const auto* anime = Animation(graphic, 0, CharacterAnimation_Stand);
    const auto length = Duration(anime);
    if (!BoardCell(cell) || (length == 0 && GraphicIndex(graphic) <= 0)) {
        return;
    }
    const int duration = flightTime > 0 ? std::max(length, flightTime + 80) : std::max(160, length);
    play.effects.push_back({graphic, unit, cell, at, duration, flightTime, flight, middle});
    play.duration = std::max(play.duration, at + duration);
}

int TargetCell(const Snapshot& before, const Action& action)
{
    if (BoardCell(action.cell)) {
        return action.cell;
    }
    if (action.aim == Aim::Ground && !action.area.unitTarget) {
        return BoardCell(action.target) ? action.target : -1;
    }
    return UnitCell(before, action.target);
}

void RememberHitCell(ViewPlayback& play, int cell)
{
    if (BoardCell(cell) && std::ranges::find(play.hitCells, cell) == play.hitCells.end()) {
        play.hitCells.push_back(cell);
    }
}

void PrepareMagic(ViewPlayback& play, const Snapshot& before, const Unit* actor, const Action& action,
    int command, int graphic)
{
    const auto* cast = actor ? Animation(actor->graphic, play.direction, CharacterAnimation_Cast, false) : nullptr;
    const int marker = AnimationMark(cast, true);
    const int windup = action.phase == Phase::Release ? 0 : (marker >= 0 ? marker : 220);
    const int release = play.travel + windup;
    play.pose = CharacterAnimation_Cast;
    play.poseOffset = action.phase == Phase::Release ? std::max(0, marker) : 0;
    play.rate = 0.65f;
    play.cameraLead = release - std::min(windup / 2, 143);
    play.duration = std::max(play.duration, play.travel + Duration(cast) - play.poseOffset);
    if (action.phase == Phase::Release) {
        AddEffect(play, CasterGraphic(action), action.unit, play.endCell, release, false);
    }
    ViewPoint flight;
    int flightMs = 0;
    if ((command == 0x13 || command == 0x17) && BoardCell(play.endCell) && BoardCell(play.targetCell)) {
        const auto direction = CellPoint(play.targetCell) - CellPoint(play.endCell);
        const auto length = std::hypot(direction.x, direction.y);
        flight = length > 0.0f ? direction * (-100.0f / length) : ViewPoint{};
        flight.y -= 200.0f;
        flightMs = static_cast<int>(std::ceil(std::sqrt(4.0f * std::hypot(flight.x, flight.y)))) * 16;
    }
    const bool healing = IsHealing(command);
    const auto* effect = Animation(graphic, 0, CharacterAnimation_Stand);
    const int effectMark = AnimationMark(effect);
    play.impact = release + (flightMs > 0 ? flightMs : std::max(0, effectMark));
    const int sound = flightMs > 0 ? (graphic >= 0x1ADD9 ? 0x83 : 0x107)
        : (effectMark >= 0 ? MarkSound(effect, effectMark) : 0x84);
    for (const auto& unit : play.after.units) {
        const auto* prior = FindUnit(before, unit.id);
        if (prior == nullptr || (healing ? unit.hp <= prior->hp : unit.hp >= prior->hp)) {
            continue;
        }
        AddEffect(play, graphic, unit.id, prior->cell, release, healing || flightMs > 0, flight, flightMs);
        RememberHitCell(play, prior->cell);
    }
    if (play.hitCells.empty() && BoardCell(play.targetCell)) {
        AddEffect(play, graphic, -1, play.targetCell, release, healing || flightMs > 0, flight, flightMs);
        RememberHitCell(play, play.targetCell);
    }
    if (!healing) {
        play.contacts.push_back({-1, play.targetCell, play.direction, CharacterAnimation_Cast,
            play.travel, release, play.impact, play.impact, sound, true});
    }
    play.duration = std::max(play.duration, play.impact + kMagicHitHold);
}

void PreparePhysical(ViewPlayback& play, const Snapshot& before, const Unit* actor, const Action& action)
{
    auto contacts = action.contacts;
    const int physical = PhysicalVisual(action);
    if (contacts.empty()) {
        for (const auto& unit : play.after.units) {
            const auto* prior = FindUnit(before, unit.id);
            if (prior != nullptr && unit.id != action.unit && unit.hp < prior->hp) {
                const auto at = unit.id == action.target ? contacts.begin() : contacts.end();
                contacts.insert(at, Contact{unit.id, true});
            }
        }
        if (contacts.empty() && BoardCell(play.targetCell)) {
            const auto* target = FindUnit(before, action.target);
            contacts.push_back({target ? target->id : -1, false});
        }
    }
    int cursor = play.travel;
    play.pose = CharacterAnimation_Attack;
    if (actor != nullptr && (physical == 0 || physical == 1)
        && (action.phase != Phase::Release || action.prepare != Preparation::Physical)) {
        play.pose = CharacterAnimation_BeginRun;
        cursor += Duration(Animation(actor->graphic, play.direction, play.pose, false));
    }
    bool targetPushed = false;
    for (const auto& contact : contacts) {
        const int priorCell = UnitCell(before, contact.unit);
        const bool pushedUnit = action.push && action.push->unit == contact.unit;
        const int cell = pushedUnit && targetPushed ? action.push->to
            : (BoardCell(priorCell) ? priorCell : play.targetCell);
        targetPushed = targetPushed || (pushedUnit && contact.hit);
        const int direction = Direction(play.endCell, cell, play.direction);
        const int desired = physical == 0x5F ? CharacterAnimation_Throw : CharacterAnimation_Attack;
        const auto* anime = actor ? Animation(actor->graphic, direction, desired, false) : nullptr;
        const int pose = anime ? desired : CharacterAnimation_Attack;
        if (anime == nullptr && actor != nullptr) {
            anime = Animation(actor->graphic, direction, pose, false);
        }
        const float speed = physical == 0x5F ? 0.33f : 1.0f;
        const int length = std::max(250, static_cast<int>(std::ceil(Duration(anime) / speed)));
        const int mark = AnimationMark(anime);
        const int launch = cursor + (mark >= 0 ? static_cast<int>(std::lround(mark / speed)) : length / 2);
        int impact = launch;
        if (physical == 0x5F && BoardCell(cell) && BoardCell(play.endCell)) {
            const auto flight = CellPoint(play.endCell) - CellPoint(cell);
            const int flightTime = static_cast<int>(std::ceil(std::hypot(flight.x, flight.y) / 10.0f)) * 16;
            const float angle = std::atan2(-flight.y, -flight.x) * (8.0f / std::numbers::pi_v<float>);
            const int arrow = (static_cast<int>(std::lround(angle)) + 16) % 16;
            AddEffect(play, 0x5632 + arrow, -1, cell, launch, false, flight, flightTime);
            impact += flightTime;
        }
        const int end = std::max(cursor + length, impact);
        play.contacts.push_back({contact.unit, cell, direction, pose, cursor, launch, impact, end,
            MarkSound(anime, mark), contact.hit, speed});
        RememberHitCell(play, cell);
        if (contact.hit) {
            AddEffect(play, HitGraphic(physical, SkillLevel(action)), contact.unit, cell, impact, true);
        }
        cursor = end;
        play.impact = std::max(play.impact, impact);
    }
    play.cameraLead = play.contacts.empty() ? play.travel : std::max(0, play.contacts.front().impact - 176);
    play.duration = std::max({play.duration, cursor, play.impact + kHitHold});
}

ViewPlayback StartPlayback(const Snapshot& before, Snapshot next)
{
    ViewPlayback play;
    play.after = std::move(next);
    const auto& action = *play.after.action;
    const auto* actor = FindUnit(before, action.unit);
    play.startCell = actor ? actor->cell : UnitCell(play.after, action.unit);
    play.endCell = UnitCell(play.after, action.unit);
    if (BoardCell(play.startCell)) {
        play.path.push_back(play.startCell);
    }
    for (const int cell : action.path) {
        if (BoardCell(cell) && (play.path.empty() || play.path.back() != cell)) {
            play.path.push_back(cell);
        }
    }
    if (action.kind == Kind::Move && BoardCell(play.endCell)
        && (play.path.empty() || play.path.back() != play.endCell)) {
        play.path.push_back(play.endCell);
    }
    if (!play.path.empty()) {
        play.endCell = play.path.back();
        play.travel = (static_cast<int>(play.path.size()) - 1) * kStepTime;
    }
    play.targetCell = TargetCell(before, action);
    const int natural = actor ? StandingDirection(before, *actor) : YobiDirection_Down;
    play.direction = Direction(play.endCell, play.targetCell, natural);
    if (action.direction >= 0 && action.direction <= 8 && action.direction != 4
        && (action.area.shape == Shape::Line || action.area.shape == Shape::Fan)) {
        play.direction = DirectionFromGrid(action.direction % 3 - 1, action.direction / 3 - 1);
    }
    play.impact = play.travel;
    play.duration = play.travel + kStepTime;
    if (action.phase == Phase::Cast) {
        play.pose = action.prepare == Preparation::Physical ? CharacterAnimation_BeginRun : CharacterAnimation_Cast;
        play.duration = play.travel + kActionTime;
        if (action.area.unitTarget) {
            RememberHitCell(play, play.targetCell);
        }
        play.cameraLead = play.travel;
    } else if (action.phase == Phase::Fizzle) {
        play.duration = play.travel + kHitHold;
    } else if (action.kind == Kind::Attack || action.kind == Kind::Skill || action.kind == Kind::Interrupt) {
        const int command = EffectCommand(action);
        const int fx = MagicGraphic(command, SkillLevel(action));
        if (fx > 0) {
            PrepareMagic(play, before, actor, action, command, fx);
        } else {
            PreparePhysical(play, before, actor, action);
        }
    }
    if (action.push) {
        RememberHitCell(play, action.push->from);
        RememberHitCell(play, action.push->to);
        play.duration = std::max(play.duration, play.impact + kPushTime + kHitHold);
    }
    return play;
}

void ApplyVisual(ViewState& view, Snapshot snapshot, std::uint64_t now)
{
    if (snapshot.ground) {
        const auto& next = *snapshot.ground;
        if (!view.ground || next.mapType != view.ground->mapType || next.mapId != view.ground->mapId
            || next.originX != view.ground->originX || next.originY != view.ground->originY) {
            view.ground = next;
            view.nextTerrainRead = 0;
        }
    }
    std::array<std::uint64_t, kBattleSlots> casts {};
    for (const auto& cast : snapshot.casts) {
        const auto previous = std::ranges::find(view.visual.casts, cast.unit, &Cast::unit);
        casts[cast.unit] = previous != view.visual.casts.end() && previous->tech == cast.tech
            && previous->releaseOrder == cast.releaseOrder ? view.castStarts[cast.unit] : now;
    }
    view.castStarts = casts;
    snapshot.action.reset();
    view.visual = std::move(snapshot);
}

void AdvancePlayback(session::ClientSession& session, ViewState& view, const Viewport& board, float delta)
{
    if (!view.playback) {
        return;
    }
    auto& play = *view.playback;
    const auto& action = *play.after.action;
    const auto* actor = FindUnit(view.visual, action.unit);
    play.clock += delta * play.rate;
    play.elapsed = std::min(play.duration, static_cast<int>(play.clock));

    if (actor != nullptr) {
        for (std::size_t step = 1; step < play.path.size(); ++step) {
            const int start = static_cast<int>(step - 1) * kStepTime;
            const int from = play.path[step - 1];
            const int to = play.path[step];
            AnimationSounds(session, view, board,
                Animation(actor->graphic, Direction(from, to), CharacterAnimation_Walk, false),
                play.previous - start, std::min(play.elapsed - start, kStepTime - 1), from);
        }
        if (play.contacts.empty() || play.pose == CharacterAnimation_Cast) {
            AnimationSounds(session, view, board, Animation(actor->graphic, play.direction, play.pose, false),
                play.previous - play.travel + play.poseOffset, play.elapsed - play.travel + play.poseOffset, play.endCell);
        } else {
            if (play.contacts.front().start > play.travel) {
                AnimationSounds(session, view, board, Animation(actor->graphic, play.direction, play.pose, false),
                    play.previous - play.travel, std::min(play.elapsed, play.contacts.front().start) - play.travel,
                    play.endCell);
            }
            for (const auto& contact : play.contacts) {
                const int previous = play.previous - contact.start;
                const int elapsed = std::min(play.elapsed, contact.end) - contact.start;
                AnimationSounds(session, view, board, Animation(actor->graphic, contact.direction, contact.pose, false),
                    previous < 0 ? -1 : static_cast<int>(previous * contact.speed),
                    elapsed < 0 ? -1 : static_cast<int>(elapsed * contact.speed), play.endCell);
            }
        }
    }
    for (const auto& contact : play.contacts) {
        const int soundAt = play.pose == CharacterAnimation_Cast ? contact.impact : contact.launch;
        if (play.previous < soundAt && play.elapsed >= soundAt) {
            PlaySound(session, view, board, contact.sound, contact.cell);
        }
        if (contact.hit && play.pose != CharacterAnimation_Cast
            && play.previous < contact.impact && play.elapsed >= contact.impact) {
            PlaySound(session, view, board, 0x84, contact.cell);
        }
    }
    for (const auto& effect : play.effects) {
        if (effect.graphic >= 0x1ADB1 && effect.graphic <= 0x1ADB3) {
            continue;
        }
        AnimationSounds(session, view, board, Animation(effect.graphic, 0, CharacterAnimation_Stand),
            play.previous - effect.start, std::min(play.elapsed, effect.start + effect.duration) - effect.start, effect.cell);
    }
    if (action.phase == Phase::Cast && action.prepare != Preparation::Physical
        && play.previous < play.travel && play.elapsed >= play.travel) {
        const bool healing = action.command == 45 || action.tech == 6100 || IsHealing(action.effectCommand);
        PlaySound(session, view, board, healing ? 0x105 : 0x103, play.endCell);
    }
    play.previous = play.elapsed;
}

void ConsumeFrames(session::ClientSession& session, ViewState& view, const Viewport& board, float delta, std::uint64_t now)
{
    auto& battle = session.Tactical();
    AdvancePlayback(session, view, board, delta);
    if (view.playback && view.playback->elapsed >= view.playback->duration) {
        const auto& play = *view.playback;
        const auto& action = *play.after.action;
        if (action.kind != Kind::Wait && action.phase != Phase::Fizzle) {
            int facing = play.direction;
            if (!play.contacts.empty()) {
                facing = play.contacts.back().direction;
            } else if (action.kind == Kind::Move && play.path.size() > 1) {
                facing = Direction(play.path[play.path.size() - 2], play.path.back(), facing);
            }
            view.directions[action.unit] = facing;
        }
        ApplyVisual(view, std::move(view.playback->after), now);
        view.playback.reset();
    }
    while (!view.playback && !battle.frames.empty()) {
        Snapshot next = std::move(battle.frames.front());
        battle.frames.pop_front();
        if (next.action && next.revision > view.visual.revision) {
            view.playback = StartPlayback(view.visual, std::move(next));
            view.hitFramed = false;
            view.manual = false;
            AdvancePlayback(session, view, board, 0.0f);
        } else {
            ApplyVisual(view, std::move(next), now);
        }
    }
    if (!view.playback && battle.latest && battle.latest->lease == view.visual.lease
        && battle.latest->revision == view.visual.revision) {
        view.visual.remaining = battle.latest->remaining;
        view.visual.timeout = battle.latest->timeout;
        view.visual.opening = battle.latest->opening;
    }
}

float BaseZoom(const Viewport& board)
{
    return std::clamp(static_cast<float>(board.Height()) / (2.0f * kBoardWidth * kHalfTileHeight * 0.85f), 0.55f, 2.30f);
}

int OwnerCell(const Snapshot& snapshot)
{
    const auto* active = FindUnit(snapshot, snapshot.active);
    if (active != nullptr && active->hp > 0 && !active->enemy && active->owner == snapshot.owner) {
        return active->cell;
    }
    const auto* owner = FindUnit(snapshot, snapshot.owner);
    if (owner != nullptr && owner->hp > 0) {
        return owner->cell;
    }
    const auto candidate = std::ranges::find_if(snapshot.units, [](const Unit& unit) { return !unit.enemy && unit.hp > 0; });
    return candidate == snapshot.units.end() ? (kBoardCells - 1) / 2 : candidate->cell;
}

ViewPoint ClampCamera(ViewPoint center)
{
    return {std::clamp(center.x, -512.0f, 512.0f), std::clamp(center.y, 0.0f, 768.0f)};
}

// 优先维持原取景；只有焦点超出安全区或被原生窗口挡住才重新构图。
void FrameCells(session::ClientSession& session, ViewState& view, const Viewport& board,
    std::span<const int> cells, bool hit)
{
    if (cells.empty()) {
        return;
    }
    const float marginX = std::min(42.0f, static_cast<float>(board.Width()) * 0.16f);
    const float marginY = std::min(hit ? 72.0f : 52.0f, static_cast<float>(board.Height()) * 0.21f);
    const auto middle = board.Center();
    const auto fits = [&](ViewPoint camera) {
        return std::ranges::all_of(cells, [&](int cell) {
            const auto pixel = middle + (CellPoint(cell) - camera) * view.zoomGoal;
            return pixel.x >= board.left + marginX && pixel.x <= board.right - marginX
                && pixel.y >= board.top + marginY && pixel.y <= board.bottom - marginY
                && !ControlsCover(session, static_cast<int>(pixel.x), static_cast<int>(pixel.y))
                && !ControlsCover(session, static_cast<int>(pixel.x), static_cast<int>(pixel.y - marginY * 0.5f));
        });
    };
    if (fits(view.cameraGoal)) {
        return;
    }
    auto low = CellPoint(cells.front());
    auto high = low;
    for (int cell : cells) {
        const auto p = CellPoint(cell);
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }
    auto center = Between(low, high, 0.5f);
    constexpr std::array<ViewPoint, 8> windowOffsets {{
        {-64, 0}, {64, 0}, {0, -52}, {0, 52}, {-96, -44}, {96, -44}, {-96, 44}, {96, 44}
    }};
    if (!fits(center)) {
        for (const auto offset : windowOffsets) {
            const auto next = center + offset * (1.0f / view.zoomGoal);
            if (fits(next)) {
                view.cameraGoal = ClampCamera(next);
                return;
            }
        }
    }
    // 目标跨出整屏时以首个命中对象为主，避免两个都只留下边缘。
    if (!fits(center) && hit) {
        center = CellPoint(cells.front());
    }
    view.cameraGoal = ClampCamera(center);
}

bool CameraKeyboardAllowed(session::ClientSession& session)
{
    const auto& ui = session.UiFrame();
    return platform::IsSessionInputTarget(session) && ui.ime.composition.empty()
        && ui.ime.candidateList == nullptr && ui.focusedInput.windowId < 0
        && (ui.inputState.currentContext == nullptr
            || (ui.inputState.currentContext == &ui.native.inputs.chat
                && ui.native.inputs.chat.empty() && ui.native.pointer.focusedElementData == nullptr))
        && (platform::ReadSessionKeyState(session, 0x11) & 2u) == 0
        && (platform::ReadSessionKeyState(session, 0x12) & 2u) == 0;
}

ViewPoint CameraKeys(session::ClientSession& session)
{
    if (!CameraKeyboardAllowed(session)) {
        return {};
    }
    const auto held = [&session](int key) { return (platform::ReadSessionKeyState(session, key) & 2u) != 0; };
    return {static_cast<float>((held('D') || held(0x27)) - (held('A') || held(0x25))),
        static_cast<float>((held('S') || held(0x28)) - (held('W') || held(0x26)))};
}

void UpdateCamera(session::ClientSession& session, ViewState& view, const Viewport& board,
    int mx, int my, bool interactive, float delta)
{
    const auto& battle = session.Tactical();
    const bool targeting = interactive && IsTargeting(session);
    const bool resized = view.viewportWidth != board.Width() || view.viewportHeight != board.Height();
    const bool targetChanged = view.targeting != targeting;
    const auto range = targeting ? CurrentHighlight(session).range : std::bitset<kBoardCells>{};
    const bool rangeChanged = view.targetRange != range;
    view.targetRange = range;
    view.targeting = targeting;
    if (targetChanged) {
        view.wheelZoom = 1.0f;
    }
    const bool pointer = interactive && board.Contains(mx, my) && !ControlsCover(session, mx, my);
    if (pointer) {
        const auto wheel = std::bit_cast<std::int32_t>(platform::ReadSessionMouseWheelDelta(session));
        if (wheel != 0) {
            view.wheelZoom = std::clamp(view.wheelZoom * std::pow(1.10f,
                static_cast<float>(wheel) / 120.0f), targeting ? 0.75f : 0.60f, 1.60f);
        }
    }
    const float factor = targeting ? 1.20f : (view.playback ? 1.50f * 0.90f : 1.50f);
    view.zoomGoal = std::clamp(BaseZoom(board) * factor * view.wheelZoom, 0.55f, 2.30f);
    if (view.zoom == 0.0f) {
        view.camera = view.cameraGoal = CellPoint(OwnerCell(view.visual));
        view.zoom = view.zoomGoal;
    }
    view.viewportWidth = board.Width();
    view.viewportHeight = board.Height();

    if (view.playback) {
        auto& play = *view.playback;
        if (!view.manual && play.elapsed >= play.cameraLead && !play.hitCells.empty()) {
            std::vector<int> together = play.hitCells;
            if (BoardCell(play.endCell)) {
                together.push_back(play.endCell);
            }
            if (!view.hitFramed || resized) {
                FrameCells(session, view, board, together, true);
                view.hitFramed = true;
            }
        } else if (!view.manual && !view.hitFramed) {
            std::vector<int> travel;
            if (BoardCell(play.startCell)) {
                travel.push_back(play.startCell);
            }
            if (BoardCell(play.endCell)) {
                if (play.elapsed >= play.travel / 2) {
                    travel.clear();
                }
                travel.push_back(play.endCell);
            }
            FrameCells(session, view, board, travel, false);
        }
    } else if (battle.latest && (view.turnSequence != battle.latest->sequence || targetChanged || resized
            || (rangeChanged && !view.manual))) {
        if (view.turnSequence != battle.latest->sequence || targetChanged) {
            view.manual = false;
        }
        view.turnSequence = battle.latest->sequence;
        const int owner = OwnerCell(view.visual);
        if (BoardCell(owner)) {
            if (targeting) {
                std::vector<int> cells {owner};
                for (int cell = 0; cell < kBoardCells; ++cell) {
                    if (range.test(cell)) {
                        cells.push_back(cell);
                    }
                }
                FrameCells(session, view, board, cells, true);
            } else {
                FrameCells(session, view, board, std::span(&owner, 1), false);
            }
        }
    }

    auto keyboard = interactive ? CameraKeys(session) : ViewPoint{};
    ViewPoint edge;
    if (pointer && keyboard.x == 0.0f && keyboard.y == 0.0f) {
        constexpr float width = 24.0f;
        edge.x = mx < board.left + width ? (mx - board.left - width) / width
            : std::max(0.0f, (mx - board.right + width) / width);
        edge.y = my < board.top + width ? (my - board.top - width) / width
            : std::max(0.0f, (my - board.bottom + width) / width);
    }
    const auto sign = [](float value) { return (value > 0.0f) - (value < 0.0f); };
    if ((edge.x == 0.0f && edge.y == 0.0f) || sign(edge.x) != sign(view.edgeDirection.x)
        || sign(edge.y) != sign(view.edgeDirection.y)) {
        view.edgeTime = 0.0f;
    }
    view.edgeDirection = edge;
    view.edgeTime = std::min(150.0f, view.edgeTime + delta);
    if (keyboard.x == 0.0f && keyboard.y == 0.0f && view.edgeTime >= 150.0f) {
        keyboard = edge;
    }
    const float motion = std::hypot(keyboard.x, keyboard.y);
    if (motion > 0.0f) {
        view.manual = true;
        view.cameraGoal = view.camera = ClampCamera(view.camera
            + keyboard * (delta * 0.48f / (view.zoom * std::max(1.0f, motion))));
    }
    const auto blend = 1.0f - std::exp(-delta / 72.0f);
    view.zoom += (view.zoomGoal - view.zoom) * blend;
    view.camera = Between(view.camera, view.cameraGoal, blend);
}

CanvasPoint Canvas(ViewPoint p) { return {p.x, p.y}; }

void AddTriangle(CanvasShape& shape, ViewPoint a, ViewPoint b, ViewPoint c)
{
    shape.triangles.push_back(Canvas(a));
    shape.triangles.push_back(Canvas(b));
    shape.triangles.push_back(Canvas(c));
}

std::array<ViewPoint, 4> Diamond(ViewPoint p, float x, float y)
{
    return {p + ViewPoint{0, -y}, p + ViewPoint{x, 0}, p + ViewPoint{0, y}, p + ViewPoint{-x, 0}};
}

void AddDiamond(CanvasShape& shape, ViewPoint p, float x, float y)
{
    const auto d = Diamond(p, x, y);
    AddTriangle(shape, d[0], d[1], d[2]);
    AddTriangle(shape, d[0], d[2], d[3]);
}

CanvasShape ShapeStyle(CanvasShapeType type, std::uint32_t color)
{
    CanvasShape shape;
    shape.type = type;
    shape.color = color;
    return shape;
}

void AddLine(std::vector<CanvasShape>& shapes, ViewPoint from, ViewPoint to, std::uint32_t color, int thickness = 1)
{
    auto line = ShapeStyle(CanvasShapeType::Line, color);
    line.x1 = from.x;
    line.y1 = from.y;
    line.x2 = to.x;
    line.y2 = to.y;
    line.thickness = thickness;
    shapes.push_back(std::move(line));
}

void QueueCanvas(const Viewport& board, std::uint8_t layer, std::span<const CanvasShape> shapes)
{
    const render::CanvasRectangle clip {static_cast<std::int16_t>(board.left), static_cast<std::int16_t>(board.top),
        static_cast<std::int16_t>(board.right), static_cast<std::int16_t>(board.bottom)};
    // 原图形队列层内倒序，逐块从末尾入队保持画出顺序。
    constexpr std::size_t shapesPerBatch = 512;
    for (std::size_t end = shapes.size(); end > 0;) {
        const std::size_t count = std::min(shapesPerBatch, end);
        end -= count;
        static_cast<void>(render::DrawCanvasClipped(0, 0, platform::gWindowWidth,
            platform::gWindowHeight, layer, shapes.subspan(end, count), &clip));
    }
}

int TerrainIndex(int x, int y)
{
    constexpr int first = TerrainSample::first;
    constexpr int size = TerrainSample::size;
    if (x < first || y < first || x >= first + size || y >= first + size) {
        return -1;
    }
    return (y - first) * size + x - first;
}

const resource::GraphicInfo* TerrainGraphic(std::uint16_t tile)
{
    if (tile <= 999) {
        return nullptr;
    }
    const int image = GraphicIndex(world::ResolveMapGraphicNumber_46CF00(tile));
    return image > 0 ? resource::gGraphicInfo.Find(static_cast<std::uint32_t>(image)) : nullptr;
}

void DrawFloor(const ViewState& view, const Viewport& board)
{
    static_cast<void>(render::DrawRectangle(0, 0, static_cast<std::int16_t>(platform::gWindowWidth),
        static_cast<std::int16_t>(platform::gWindowHeight), 1, 0xff514d3fu));
    std::array floor {ShapeStyle(CanvasShapeType::Path, 0xff625d4bu),
        ShapeStyle(CanvasShapeType::Path, 0xff66614eu),
        ShapeStyle(CanvasShapeType::Path, 0xff514d3fu),
        ShapeStyle(CanvasShapeType::Path, 0xff555041u)};
    const float halfW = kHalfTileWidth * view.zoom;
    const float halfH = kHalfTileHeight * view.zoom;
    const ViewPoint first = view.camera - ViewPoint{
        static_cast<float>(board.Width()) * 0.5f / view.zoom, static_cast<float>(board.Height()) * 0.5f / view.zoom};
    const ViewPoint last = view.camera + ViewPoint{
        static_cast<float>(board.Width()) * 0.5f / view.zoom, static_cast<float>(board.Height()) * 0.5f / view.zoom};
    const int top = static_cast<int>(std::floor(first.y / kHalfTileHeight)) - 3;
    const int left = static_cast<int>(std::floor(first.x / kHalfTileWidth)) - 3;
    const int bottom = static_cast<int>(std::ceil(last.y / kHalfTileHeight)) + 3;
    const int right = static_cast<int>(std::ceil(last.x / kHalfTileWidth)) + 3;
    // 本层按等角行、列采样，棋盘之外保留同一地图的连续地板。
    for (int row = bottom; row >= top; --row) {
        for (int column = right - ((right - row) & 1); column >= left; column -= 2) {
            const int gx = (row + column) / 2;
            const int gy = (row - column) / 2;
            const auto p = ScreenPoint(view, board, TilePoint(static_cast<float>(gx), static_cast<float>(gy)));
            const bool inside = BoardXY(gx, gy);
            if (board.Intersects(p.x - halfW, p.y - halfH, 2.0f * halfW, 2.0f * halfH)) {
                AddDiamond(floor[(inside ? 0 : 2) + (gx & 1)], p, halfW, halfH);
            }
            const int index = TerrainIndex(gx, gy);
            if (index < 0 || view.terrain.attributes[index] == 0) {
                continue;
            }
            const auto* info = TerrainGraphic(view.terrain.tiles[index]);
            if (info == nullptr || info->w <= 0 || info->h <= 0) {
                continue;
            }
            const ViewPoint anchor {p.x - info->y * view.zoom * (32.0f / 24.0f),
                p.y + info->x * view.zoom * (24.0f / 32.0f)};
            const float w = info->h * view.zoom * (32.0f / 24.0f);
            const float h = info->w * view.zoom * (24.0f / 32.0f);
            if (board.Intersects(anchor.x - w, anchor.y, w, h)) {
                const auto style = GraphicStyle(inside ? 0xffffffffu : 0xffc4c4c4u);
                static_cast<void>(render::DrawZoomedGraphic(anchor.x, anchor.y, view.zoom,
                    4, static_cast<int>(info->seqNo), style, true));
            }
        }
    }
    QueueCanvas(board, 3, floor);
}

struct Wall {
    int cell;
    const resource::GraphicInfo* picture;
    ViewPoint offset;
};

std::vector<Wall> FindWalls(const ViewState& view, std::bitset<kBoardCells>& covered)
{
    std::vector<Wall> walls;
    for (int cell = 0; cell < kBoardCells; ++cell) {
        const int x = cell % kBoardWidth;
        const int y = cell / kBoardWidth;
        const int index = TerrainIndex(x, y);
        if (!view.visual.blocked.test(cell) || view.terrain.attributes[index] == 0) {
            continue;
        }
        const auto* info = TerrainGraphic(view.terrain.objects[index]);
        if (info == nullptr || info->flag % 100 != 0 || info->sx == 0 || info->sy == 0
            || info->w <= 0 || info->h <= 0 || !BoardXY(x + info->sx - 1, y - info->sy + 1)) {
            continue;
        }
        std::bitset<kBoardCells> footprint;
        for (int row = y - info->sy + 1; row <= y; ++row) {
            for (int column = x; column < x + info->sx; ++column) {
                if (view.terrain.attributes[TerrainIndex(column, row)] != 0) {
                    footprint.set(row * kBoardWidth + column);
                }
            }
        }
        if (footprint.count() != static_cast<std::size_t>(info->sx) * info->sy
            || (footprint & view.visual.blocked) != footprint) {
            continue;
        }
        const float hx = (info->sx - 1) * 0.5f;
        const float hy = (info->sy - 1) * -0.5f;
        const ViewPoint native {static_cast<float>(info->x) - (hx + hy) * kHalfTileWidth,
            static_cast<float>(info->y) - (hy - hx) * kHalfTileHeight};
        const float reach = static_cast<float>(info->sx + info->sy) * 0.5f;
        if (native.x < -reach * kHalfTileWidth - 8.0f || native.x + info->w > reach * kHalfTileWidth + 8.0f
            || native.y < -reach * kHalfTileHeight - 36.0f || native.y + info->h > reach * kHalfTileHeight + 4.0f
            || native.y + info->h < -reach * kHalfTileHeight * 0.5f) {
            continue;
        }
        const auto offset = TilePoint(hx, hy) + native;
        const auto base = CellPoint(cell) + offset;
        const std::array corners {base, base + ViewPoint{static_cast<float>(info->w), 0},
            base + ViewPoint{0, static_cast<float>(info->h)},
            base + ViewPoint{static_cast<float>(info->w), static_cast<float>(info->h)}};
        if (std::ranges::any_of(corners, [](ViewPoint p) {
                const auto g = GridPoint(p);
                return g.x < -0.5f || g.y < -0.5f || g.x >= kBoardWidth - 0.5f || g.y >= kBoardWidth - 0.5f;
            })) {
            continue;
        }
        walls.push_back({cell, info, offset});
        covered |= footprint;
    }
    return walls;
}

void AddRing(std::vector<CanvasShape>& shapes, ViewPoint center, float rx, float ry, std::uint32_t color)
{
    auto shape = ShapeStyle(CanvasShapeType::PathBorder, color);
    shape.thickness = 2;
    shape.closed = true;
    for (int i = 0; i < 36; ++i) {
        const auto angle = 2.0f * std::numbers::pi_v<float> * i / 36.0f;
        shape.points.push_back({center.x + rx * std::cos(angle), center.y + ry * std::sin(angle)});
    }
    shapes.push_back(std::move(shape));
}

void AddCastWarning(const ViewState& view, const Viewport& board, const Cast& cast,
    std::bitset<kBoardCells>& cells, std::vector<CanvasShape>& lines)
{
    const auto* caster = FindUnit(view.visual, cast.unit);
    if (caster == nullptr || caster->hp <= 0) {
        return;
    }
    const bool ground = !cast.area.unitTarget && (cast.aim == Aim::Ground || cast.prepare == Preparation::Magic);
    const int origin = BoardCell(cast.origin) ? cast.origin : caster->cell;
    const int target = ground ? (BoardCell(cast.cell) ? cast.cell : cast.target) : UnitCell(view.visual, cast.target);
    const auto* skill = [&]() -> const Skill* {
        const auto entry = std::ranges::find(caster->skills, cast.tech, &Skill::tech);
        return entry == caster->skills.end() ? nullptr : &*entry;
    }();
    if (!BoardCell(target)) {
        return;
    }
    cells |= TacticalAreaCells(cast.area, origin, target,
        skill ? skill->range : caster->range, cast.direction, ground ? cast.radius : 0);
    const auto start = ScreenCell(view, board, caster->cell);
    const auto end = ScreenCell(view, board, target);
    constexpr auto warning = 0xffffad68u;
    const auto span = end - start;
    const float length = std::hypot(span.x, span.y);
    for (float step = 0.0f; step < length; step += 11.0f) {
        AddLine(lines, Between(start, end, step / length), Between(start, end, std::min(1.0f, (step + 6.0f) / length)),
            0xc0f89a75u);
    }
    const float halfW = kHalfTileWidth * view.zoom;
    const float halfH = kHalfTileHeight * view.zoom;
    const float radius = ground ? TacticalCircleRadius(cast.area, cast.radius) : -1.0f;
    if (radius >= 0.0f) {
        const float factor = std::max(0.40f, radius) * std::numbers::sqrt2_v<float>;
        AddRing(lines, end, factor * halfW, factor * halfH, warning);
    } else {
        AddRing(lines, end, halfW * 0.63f, halfH * 0.48f, warning);
    }
}

void AddArrow(std::vector<CanvasShape>& lines, ViewPoint start, ViewPoint end, std::uint32_t color, bool dashed)
{
    const auto span = end - start;
    const float distance = std::hypot(span.x, span.y);
    if (distance < 1.0f) {
        return;
    }
    const auto direction = span * (1.0f / distance);
    if (dashed) {
        for (float at = 0.0f; at < distance; at += 9.0f) {
            AddLine(lines, start + direction * at, start + direction * std::min(distance, at + 5.0f), color, 2);
        }
    } else {
        AddLine(lines, start, end, color, 2);
    }
    const auto tip = end - direction * 8.0f;
    const ViewPoint side {-direction.y * 4.0f, direction.x * 4.0f};
    AddLine(lines, tip + side, end, color, 2);
    AddLine(lines, tip - side, end, color, 2);
}

void BoardText(const Viewport& board, ViewPoint point, std::wstring_view text, std::int8_t color)
{
    const std::array clip {board.left, board.top, board.right, board.bottom};
    static_cast<void>(render::DrawText2_456670(static_cast<std::int16_t>(point.x),
        static_cast<std::int16_t>(point.y), 0, 12, color, text, 0, &clip));
}

void DrawPushPreview(session::ClientSession& session, const ViewState& view, const Viewport& board,
    const Highlight& highlight, std::vector<CanvasShape>& lines)
{
    const auto& battle = session.Tactical();
    if (!battle.latest || !battle.controls || !battle.controls->selection || highlight.ground
        || !BoardCell(highlight.originCell)) {
        return;
    }
    const auto& state = *battle.latest;
    const auto& choice = *battle.controls->selection;
    const auto* actor = FindUnit(state, state.active);
    const auto* target = FindUnit(state, highlight.targetUnit);
    if (actor == nullptr || target == nullptr || actor->id == target->id) {
        return;
    }
    int amount = 0;
    if (choice.kind == Kind::Attack && state.preview) {
        amount = state.preview->attack.push;
    } else if (choice.kind == Kind::Skill) {
        const auto skill = std::ranges::find(actor->skills, choice.tech, &Skill::tech);
        if (skill != actor->skills.end() && skill->area.shape == Shape::Single && skill->radius == 0) {
            amount = skill->push;
        }
    }
    if (amount == 0) {
        return;
    }
    const auto start = ScreenCell(view, board, target->cell);
    const auto label = start + ViewPoint{8, -24};
    if (target->pushImmune) {
        BoardText(board, label, L"击退免疫", 4);
        return;
    }
    const int origin = highlight.originCell;
    const int targetX = target->cell % kBoardWidth;
    const int targetY = target->cell / kBoardWidth;
    const auto sign = [](int n) { return (n > 0) - (n < 0); };
    const int dx = sign(targetX - origin % kBoardWidth);
    const int dy = sign(targetY - origin / kBoardWidth);
    if (dx == 0 && dy == 0) {
        return;
    }
    auto occupied = state.blocked;
    occupied.set(origin);
    for (const auto& unit : state.units) {
        if (unit.hp > 0 && unit.id != actor->id && unit.id != target->id) {
            occupied.set(unit.cell);
        }
    }
    int x = targetX;
    int y = targetY;
    int steps = 0;
    for (; steps < amount; ++steps) {
        const int nx = x + dx;
        const int ny = y + dy;
        if (!BoardXY(nx, ny) || occupied.test(ny * kBoardWidth + nx)
            || (dx != 0 && dy != 0 && (occupied.test(y * kBoardWidth + nx) || occupied.test(ny * kBoardWidth + x)))) {
            break;
        }
        x = nx;
        y = ny;
    }
    if (steps > 0) {
        AddArrow(lines, start, ScreenCell(view, board, y * kBoardWidth + x), 0xff8ae1d1u, true);
    } else {
        AddArrow(lines, start, start + TilePoint(static_cast<float>(dx), static_cast<float>(dy)) * (view.zoom * 0.48f),
            0xfff4ca79u, true);
    }
    const auto caption = steps == 0 ? L"击退受阻" : (steps < amount ? L"命中可推，后方受阻" : L"命中可推");
    BoardText(board, label, caption, 4);
}

int PushTime(const ViewPlayback& play, int unitId);

void DrawBoardMarks(session::ClientSession& session, const ViewState& view, const Viewport& board,
    const Highlight& highlight, const std::bitset<kBoardCells>& covered, bool interactive)
{
    const float halfW = kHalfTileWidth * view.zoom;
    const float halfH = kHalfTileHeight * view.zoom;
    std::array fills {ShapeStyle(CanvasShapeType::Path, 0x802396cfu),
        ShapeStyle(CanvasShapeType::Path, 0x706ea2ffu),
        ShapeStyle(CanvasShapeType::Path, 0x80ffbb62u),
        ShapeStyle(CanvasShapeType::Path, 0xdd483a2cu),
        ShapeStyle(CanvasShapeType::Path, 0x70963f20u)};
    std::vector<CanvasShape> lines;
    std::bitset<kBoardCells> casts;
    for (const auto& cast : view.visual.casts) {
        if (view.playback) {
            const auto& play = *view.playback;
            const auto& action = *play.after.action;
            if ((action.interrupted == cast.unit && play.elapsed >= play.impact)
                || (action.unit == cast.unit && (action.phase == Phase::Release || action.phase == Phase::Fizzle)
                    && play.elapsed >= play.travel)) {
                continue;
            }
        }
        AddCastWarning(view, board, cast, casts, lines);
    }
    if (view.playback && view.playback->after.action->phase == Phase::Cast
        && view.playback->elapsed >= view.playback->travel) {
        const auto& next = view.playback->after;
        const auto added = std::ranges::find(next.casts, next.action->unit, &Cast::unit);
        if (added != next.casts.end()) {
            AddCastWarning(view, board, *added, casts, lines);
        }
    }
    for (int cell = 0; cell < kBoardCells; ++cell) {
        const auto p = ScreenCell(view, board, cell);
        if (!board.Intersects(p.x - halfW, p.y - halfH, 2.0f * halfW, 2.0f * halfH)) {
            continue;
        }
        const auto d = Diamond(p, halfW, halfH);
        const int x = cell % kBoardWidth;
        const int y = cell / kBoardWidth;
        const std::array neighbors {y > 0 ? cell - kBoardWidth : -1, x + 1 < kBoardWidth ? cell + 1 : -1,
            y + 1 < kBoardWidth ? cell + kBoardWidth : -1, x > 0 ? cell - 1 : -1};
        for (std::size_t edge = 0; edge < d.size(); ++edge) {
            if (edge < 2 || neighbors[edge] < 0) {
                AddLine(lines, d[edge], d[(edge + 1) % d.size()],
                    neighbors[edge] < 0 ? 0x90756844u : 0x33322d25u);
            }
            const bool range = interactive && highlight.range.test(cell)
                && (neighbors[edge] < 0 || !highlight.range.test(neighbors[edge]));
            if (range) {
                AddLine(lines, d[edge], d[(edge + 1) % d.size()], 0xffffdf71u, 2);
            }
            const bool castEdge = casts.test(cell) && (neighbors[edge] < 0 || !casts.test(neighbors[edge]));
            if (castEdge) {
                AddLine(lines, d[edge], Between(d[edge], d[(edge + 1) % d.size()], 0.75f), 0xffffad68u);
            }
        }
        if (view.visual.blocked.test(cell) && !covered.test(cell)) {
            AddDiamond(fills[3], p, halfW * 0.76f, halfH * 0.76f);
            for (const float xOffset : {-0.18f, 0.18f}) {
                const auto a = p + ViewPoint{halfW * (xOffset - 0.12f), halfH * 0.20f};
                const auto b = p + ViewPoint{halfW * (xOffset + 0.12f), -halfH * 0.20f};
                AddLine(lines, a, b, 0xffc6a779u, 2);
            }
        }
        if (interactive && highlight.movement.test(cell)) {
            AddDiamond(fills[0], p, halfW - 1.0f, halfH - 1.0f);
        }
        if (casts.test(cell)) {
            AddDiamond(fills[4], p, halfW - 1.0f, halfH - 1.0f);
        }
        if (interactive && highlight.area.test(cell)) {
            AddDiamond(fills[highlight.friendly ? 1 : 2], p, halfW - 1.0f, halfH - 1.0f);
        }
        if (interactive && highlight.hoverCell == cell) {
            for (std::size_t edge = 0; edge < d.size(); ++edge) {
                AddLine(lines, d[edge], d[(edge + 1) % d.size()], highlight.friendly ? 0xffb5e5ffu : 0xffffdf71u, 2);
            }
        }
    }
    if (interactive) {
        for (std::size_t i = 1; i < highlight.path.size(); ++i) {
            AddLine(lines, ScreenCell(view, board, highlight.path[i - 1]),
                ScreenCell(view, board, highlight.path[i]), 0xffa5e3ffu, 2);
        }
        if (BoardCell(highlight.hoverCell) && highlight.ground && highlight.circleRadius >= 0.0f) {
            const auto p = ScreenCell(view, board, highlight.hoverCell);
            const float radius = std::max(0.4f, highlight.circleRadius) * std::numbers::sqrt2_v<float>;
            AddRing(lines, p, radius * halfW, radius * halfH, highlight.friendly ? 0xffb5e5ffu : 0xffffdf71u);
        }
        const int target = UnitCell(view.visual, highlight.targetUnit);
        if (BoardCell(target)) {
            AddRing(lines, ScreenCell(view, board, target), halfW * 0.63f, halfH * 0.48f,
                highlight.friendly ? 0xffb5e5ffu : 0xffffdf71u);
        }
        DrawPushPreview(session, view, board, highlight, lines);
    }
    if (view.playback) {
        const auto& play = *view.playback;
        const auto& action = *play.after.action;
        if (action.push && play.elapsed >= PushTime(play, action.push->unit)) {
            const auto start = ScreenCell(view, board, action.push->from);
            const auto end = ScreenCell(view, board, action.push->to);
            AddArrow(lines, start, end, 0xff68e6ffu, false);
            BoardText(board, end + ViewPoint{8, -24}, L"击退", 4);
        }
        if (action.interrupted >= 0 && play.elapsed >= play.impact) {
            const auto cell = UnitCell(view.visual, action.interrupted);
            const auto cast = std::ranges::find(view.visual.casts, action.interrupted, &Cast::unit);
            if (BoardCell(cell)) {
                const auto label = cast != view.visual.casts.end() && cast->prepare == Preparation::Physical
                    ? L"准备打断" : L"咏唱打断";
                BoardText(board, ScreenCell(view, board, cell) + ViewPoint{8, -38}, label, 4);
            }
        }
    }
    QueueCanvas(board, 5, fills);
    QueueCanvas(board, 6, lines);
}

struct ActorPose {
    const Unit* unit = nullptr;
    ViewPoint point;
    int direction = 0;
    int pose = CharacterAnimation_Stand;
    int elapsed = 0;
    int impact = -1;
    int amount = 0;
    int castGraphic = 0;
    int castElapsed = 0;
    bool loop = true;
    bool windup = false;
};

int ResultTime(const ViewPlayback& play, int unitId)
{
    int result = -1;
    for (const auto& contact : play.contacts) {
        if (contact.unit == unitId && contact.hit) {
            result = std::max(result, contact.impact);
        }
    }
    return result >= 0 ? result : play.impact;
}

int PushTime(const ViewPlayback& play, int unitId)
{
    const auto hit = std::ranges::find_if(play.contacts,
        [unitId](const ViewContact& contact) { return contact.unit == unitId && contact.hit; });
    return hit == play.contacts.end() ? play.impact : hit->impact;
}

const Cast* CastFor(const Snapshot& state, int unitId)
{
    const auto cast = std::ranges::find(state.casts, unitId, &Cast::unit);
    return cast == state.casts.end() ? nullptr : &*cast;
}

ActorPose PoseActor(const ViewState& view, const Unit& unit, std::uint64_t now)
{
    ActorPose pose;
    pose.unit = &unit;
    pose.point = CellPoint(unit.cell);
    pose.direction = view.directions[unit.id] >= 0 ? view.directions[unit.id] : StandingDirection(view.visual, unit);
    pose.elapsed = static_cast<int>(now % 1000000u);
    pose.castElapsed = static_cast<int>((now - view.castStarts[unit.id]) % 1000000u);
    const auto* cast = CastFor(view.visual, unit.id);
    if (view.playback) {
        const auto& play = *view.playback;
        const auto& action = *play.after.action;
        const auto* result = FindUnit(play.after, unit.id);
        const int elapsed = play.elapsed;
        int hit = -1;
        for (const auto& contact : play.contacts) {
            if (contact.hit && contact.unit == unit.id && elapsed >= contact.impact) {
                hit = std::max(hit, contact.impact);
            }
        }
        const int resultAt = ResultTime(play, unit.id);
        const bool resultVisible = result != nullptr && elapsed >= resultAt;
        if (resultVisible && result->hp != unit.hp) {
            pose.impact = elapsed - resultAt;
            pose.amount = result->hp - unit.hp;
            if (pose.amount < 0) {
                hit = std::max(hit, resultAt);
            }
        }
        const bool castInterrupted = action.interrupted == unit.id && elapsed >= play.impact;
        if (castInterrupted || (action.unit == unit.id && (action.phase == Phase::Release || action.phase == Phase::Fizzle)
                && elapsed >= play.travel)) {
            cast = nullptr;
        }
        if (action.unit == unit.id) {
            if (elapsed < play.travel && play.path.size() > 1) {
                const auto index = static_cast<std::size_t>(elapsed / kStepTime);
                const int from = play.path[index];
                const int to = play.path[index + 1];
                pose.point = Between(CellPoint(from), CellPoint(to), static_cast<float>(elapsed % kStepTime) / kStepTime);
                pose.direction = Direction(from, to, pose.direction);
                pose.pose = CharacterAnimation_Walk;
                pose.elapsed = elapsed % kStepTime;
            } else if (BoardCell(play.endCell)) {
                pose.point = CellPoint(play.endCell);
                pose.direction = play.direction;
                pose.pose = play.pose;
                pose.elapsed = elapsed - play.travel + play.poseOffset;
                pose.loop = play.pose == CharacterAnimation_Stand;
                pose.windup = action.phase == Phase::Cast;
                if (action.phase == Phase::Cast && cast == nullptr) {
                    cast = CastFor(play.after, unit.id);
                    pose.castElapsed = elapsed - play.travel;
                }
                if (!play.contacts.empty() && play.pose != CharacterAnimation_Cast && elapsed >= play.contacts.front().start) {
                    const ViewContact* active = &play.contacts.front();
                    for (const auto& contact : play.contacts) {
                        if (elapsed >= contact.start) {
                            active = &contact;
                        }
                    }
                    pose.direction = active->direction;
                    pose.pose = elapsed < active->end ? active->pose : CharacterAnimation_Stand;
                    pose.elapsed = static_cast<int>((elapsed - active->start) * active->speed);
                }
            }
        }
        const int pushAt = action.push && action.push->unit == unit.id ? PushTime(play, unit.id) : -1;
        if (pushAt >= 0 && elapsed >= pushAt) {
            const float t = std::clamp(static_cast<float>(elapsed - pushAt) / kPushTime, 0.0f, 1.0f);
            pose.point = Between(CellPoint(action.push->from), CellPoint(action.push->to), 1.0f - (1.0f - t) * (1.0f - t));
        }
        if (castInterrupted || (hit >= 0 && elapsed - hit < kHitHold)) {
            pose.pose = CharacterAnimation_Damage;
            pose.elapsed = elapsed - (castInterrupted ? play.impact : hit);
            pose.loop = false;
            pose.windup = false;
        }
        if (resultVisible && result->hp <= 0) {
            pose.pose = CharacterAnimation_Down;
            pose.elapsed = elapsed - resultAt;
            pose.loop = false;
            pose.windup = false;
        }
    }
    if (unit.hp <= 0) {
        pose.pose = CharacterAnimation_Down;
        pose.loop = false;
        pose.windup = false;
        cast = nullptr;
    }
    if (cast != nullptr) {
        if (pose.pose == CharacterAnimation_Stand) {
            pose.pose = cast->prepare == Preparation::Physical ? CharacterAnimation_BeginRun : CharacterAnimation_Cast;
            pose.elapsed = pose.castElapsed;
            pose.windup = true;
        }
        if (cast->prepare != Preparation::Physical) {
            pose.castGraphic = CasterGraphic(*cast);
        }
    }
    return pose;
}

void DrawImpactText(const Viewport& board, ViewPoint at, int amount, int elapsed)
{
    if (elapsed < 0 || elapsed > 700 || amount == 0) {
        return;
    }
    const auto text = amount > 0 ? L"+" + std::to_wstring(amount) : std::to_wstring(amount);
    BoardText(board, at + ViewPoint{-static_cast<float>(text.size()) * 4.0f,
        -38.0f - static_cast<float>(elapsed) / 24.0f}, text, amount > 0 ? 4 : 1);
}

void DrawActors(const ViewState& view, const Viewport& board, const std::vector<Wall>& walls, const Snapshot& shown,
    std::uint64_t now)
{
    std::vector<ActorPose> actors;
    actors.reserve(view.visual.units.size());
    for (const auto& unit : view.visual.units) {
        actors.push_back(PoseActor(view, unit, now));
    }
    struct DepthEntry {
        float depth;
        const Wall* wall;
        const ActorPose* actor;
    };
    std::vector<DepthEntry> depth;
    std::vector<CanvasShape> rings;
    for (const auto& wall : walls) {
        depth.push_back({CellPoint(wall.cell).y, &wall, nullptr});
    }
    for (const auto& actor : actors) {
        depth.push_back({actor.point.y, nullptr, &actor});
        const auto at = ScreenPoint(view, board, actor.point);
        const auto* visible = FindUnit(shown, actor.unit->id);
        if (visible != nullptr && visible->hp > 0) {
            const auto color = actor.unit->id == shown.active ? 0xfff5d078u
                : (actor.unit->enemy ? 0xc0ee9c86u : 0xc092caffu);
            AddRing(rings, at, 12.0f * view.zoom, 6.0f * view.zoom, color);
            BoardText(board, at + ViewPoint{-18, 8}, actor.unit->name, actor.unit->enemy ? 7 : 0);
            if (actor.unit->pushImmune) {
                BoardText(board, at + ViewPoint{8, 22}, L"免推", 4);
            }
        }
    }
    QueueCanvas(board, 7, rings);
    // 层内序号倒序提交，因此这里从近到远排队。
    std::ranges::stable_sort(depth, std::greater<>{}, &DepthEntry::depth);
    for (const auto& entry : depth) {
        if (entry.wall != nullptr) {
            const auto& wall = *entry.wall;
            const auto p = ScreenPoint(view, board, CellPoint(wall.cell) + wall.offset);
            if (board.Intersects(p.x, p.y, wall.picture->w * view.zoom, wall.picture->h * view.zoom)) {
                static_cast<void>(render::DrawZoomedGraphic(p.x, p.y, view.zoom, 10,
                    static_cast<int>(wall.picture->seqNo), GraphicStyle()));
            }
            continue;
        }
        const auto& actor = *entry.actor;
        const auto at = ScreenPoint(view, board, actor.point);
        DrawPose(board, at, view.zoom, 10, actor.unit->graphic, actor.direction, actor.pose,
            actor.elapsed, actor.loop, actor.windup);
        if (actor.castGraphic > 0) {
            DrawPose(board, at, view.zoom * (actor.unit->enemy ? 1.0f : 1.25f), 11,
                actor.castGraphic, 0, CharacterAnimation_Stand, actor.castElapsed, true);
        }
        DrawImpactText(board, at, actor.amount, actor.impact);
    }
    if (!view.playback) {
        return;
    }
    const auto& play = *view.playback;
    snapshot.action = play.after.action;
    for (const auto& effect : play.effects) {
        const int elapsed = play.elapsed - effect.start;
        if (elapsed < 0 || elapsed >= effect.duration) {
            continue;
        }
        auto point = CellPoint(effect.cell);
        if (effect.flightTime > 0 && elapsed < effect.flightTime) {
            float time = static_cast<float>(elapsed) / effect.flightTime;
            if (effect.graphic > 0x10000) {
                time *= time;
            }
            point = point + effect.flightOffset * (1.0f - time);
        } else if (effect.unit >= 0) {
            const auto found = std::ranges::find_if(actors,
                [&effect](const ActorPose& actor) { return actor.unit->id == effect.unit; });
            if (found != actors.end()) {
                point = found->point;
            }
        }
        DrawPose(board, ScreenPoint(view, board, point), view.zoom, 12, effect.graphic, 0,
            CharacterAnimation_Stand, elapsed, false, false, 0xffffffffu, effect.middle);
    }
}

Snapshot RenderSnapshot(const ViewState& view)
{
    auto snapshot = view.visual;
    if (!view.playback) {
        return snapshot;
    }
    const auto& play = *view.playback;
    for (auto& unit : snapshot.units) {
        const auto* after = FindUnit(play.after, unit.id);
        if (after != nullptr && play.elapsed >= ResultTime(play, unit.id)) {
            unit.hp = after->hp;
            unit.mp = after->mp;
            unit.cp = after->cp;
        }
    }
    return snapshot;
}

void DrawWipe(float amount, bool horizontal)
{
    const auto w = static_cast<std::int16_t>(platform::gWindowWidth);
    const auto h = static_cast<std::int16_t>(platform::gWindowHeight);
    constexpr int strips = 12;
    const auto thickness = static_cast<std::int16_t>((horizontal ? h : w) * std::clamp(amount, 0.0f, 1.0f));
    if (thickness <= 0) {
        return;
    }
    // 奇偶条带对向推进，覆盖场地和所有原生窗口。
    for (int i = 0; i < strips; ++i) {
        const int extent = horizontal ? w : h;
        const auto begin = static_cast<std::int16_t>(extent * i / strips);
        const auto end = static_cast<std::int16_t>(extent * (i + 1) / strips);
        const auto offset = static_cast<std::int16_t>((i & 1) == 0 ? 0 : (horizontal ? h : w) - thickness);
        if (horizontal) {
            static_cast<void>(render::DrawRectangle(begin, offset, static_cast<std::int16_t>(end - begin),
                thickness, 255, 0xff000000u));
        } else {
            static_cast<void>(render::DrawRectangle(offset, begin, thickness,
                static_cast<std::int16_t>(end - begin), 255, 0xff000000u));
        }
    }
}

float WipeProgress(const ViewState& view, std::uint64_t now)
{
    return std::min(1.0f, static_cast<float>(now - view.stageStart) / static_cast<float>(kWipeTime));
}

void BeginView(session::ClientSession& session, std::uint64_t now)
{
    auto& battle = session.Tactical();
    auto view = std::make_unique<ViewState>();
    view->directions.fill(-1);
    view->tick = view->stageStart = now;
    if (!battle.frames.empty()) {
        ApplyVisual(*view, std::move(battle.frames.front()), now);
        battle.frames.pop_front();
    } else if (battle.latest) {
        ApplyVisual(*view, *battle.latest, now);
    }
    view->mapMusic = audio::ReadBgmRecordIndex58D4F8(session);
    view->mapFloor = session.WorldScene().map.floor;
    auto& movement = session.WorldScene().movement;
    movement.pathCount = 0;
    movement.pendingDirectionCount = 0;
    movement.pathRebuildPending = 0;
    movement.leftHoldDurationMs = 0;
    movement.leftPressTick = 0;
    movement.targetLeftHeld = 0;
    movement.targetLeftClick = 0;
    movement.targetRightHeld = 0;
    movement.targetInteractionClick = 0;
    movement.continuousMovementActive = 0;
    static_cast<void>(world::detail::ResetPendingPathEvent_46A9E0(session));
    // 原窗口分类1/2/4包含背包、NPC对话和地图工具，保留聊天及默认栏。
    session.UiFrame().native.dialog.message.closeCallbackPending = 0;
    ui::WindowRuntime_CloseByCategory(session, 7);
    world::detail::ResetCurrentDialogType_4D3170(session);
    static_cast<void>(audio::PlaySe_52C450(session, 0xC9, platform::gWindowWidth / 2));
    const int floor = view->mapFloor;
    const std::uint32_t music = floor >= 1457 && floor <= 1480 ? 16u
        : (session.WorldScene().map.resourceMode == 1 ? 25u : 13u);
    static_cast<void>(audio::LoadAndPlayBGM(session, music));
    battle.view = std::move(view);
}

} // namespace

bool DrawTacticalBattle(session::ClientSession& session)
{
    auto& battle = session.Tactical();
    if (!battle.Active()) {
        return false;
    }
    const auto now = platform::ReadTickCount64();
    if (battle.view && battle.latest && battle.latest->lease != battle.view->visual.lease) {
        ResetControls(session);
        battle.view.reset();
    }
    if (!battle.view) {
        if (battle.frames.empty() && !battle.latest) {
            battle.ending = false;
            ResetControls(session);
            return false;
        }
        BeginView(session, now);
    }
    auto& view = *battle.view;
    const auto board = BattleViewport();
    const bool foreground = session::GetClientHost().CurrentSession() == &session;
    const auto delta = static_cast<float>(std::min<std::uint64_t>(now - view.tick, 100));
    view.tick = now;
    if (view.stage == ViewState::Stage::CoverMap) {
        if (now - view.stageStart < kWipeTime) {
            session.WorldScene().frameBackgroundMode = 2;
            if (foreground) {
                DrawWipe(WipeProgress(view, now), true);
            }
            return true;
        }
        view.stage = ViewState::Stage::RevealBoard;
        view.stageStart = now;
    } else if (view.stage == ViewState::Stage::RevealBoard && now - view.stageStart >= kWipeTime) {
        view.stage = ViewState::Stage::Playing;
    }
    session.WorldScene().frameBackgroundMode = 0;
    if (view.stage == ViewState::Stage::Playing) {
        ConsumeFrames(session, view, board, delta, now);
        if (battle.ending && !view.playback && battle.frames.empty() && !session.TacticalProtocol().acknowledgeExit) {
            view.stage = ViewState::Stage::CoverBoard;
            view.stageStart = now;
            static_cast<void>(audio::PlaySe_52C450(session, 0x3C, platform::gWindowWidth / 2));
        }
    }
    if (view.stage == ViewState::Stage::CoverBoard && now - view.stageStart >= kWipeTime) {
        ResetControls(session);
        battle.latest.reset();
        battle.ending = false;
        battle.announced = false;
        battle.submitted = false;
        battle.feedback.clear();
        view.stage = ViewState::Stage::RevealMap;
        view.stageStart = now;
        if (view.mapFloor == session.WorldScene().map.floor
            && session.WorldScene().mapBgmChangePending == 0) {
            if (view.mapMusic == -1) {
                audio::ResetBgmPlayback_52B940(session);
            } else {
                static_cast<void>(audio::LoadAndPlayBGM(session, static_cast<std::uint32_t>(view.mapMusic)));
            }
        }
        return false;
    }

    const bool interactive = foreground && view.stage == ViewState::Stage::Playing && !battle.ending;
    int mouseX = -1;
    int mouseY = -1;
    if (interactive && platform::IsSessionInputTarget(session) && session.UiFrame().mouse.state) {
        mouseX = session.UiFrame().mouse.state->mouseX.Peek();
        mouseY = session.UiFrame().mouse.state->mouseY.Peek();
    }
    UpdateCamera(session, view, board, mouseX, mouseY, interactive, delta);
    const bool ready = interactive && !view.playback && battle.latest
        && battle.latest->revision == view.visual.revision && battle.frames.empty();
    const int hover = ready && !ControlsCover(session, mouseX, mouseY) ? HoverCell(view, board, mouseX, mouseY) : -1;
    UpdateControls(session, ready, hover);
    if (view.stage == ViewState::Stage::Playing) {
        input::ProcessKeyInput_4596D0(session);
        input::BrowseChatHistory_44A1B0(session);
        static_cast<void>(ui::WindowRuntime_Render(session));
        world::detail::RenderInput_4590E0(session);
        input::DrawAndAdvanceInputCaret_44A410(session);
    }
    if (!foreground) {
        return true;
    }
    if (view.ground && now >= view.nextTerrainRead && view.stage != ViewState::Stage::CoverBoard
        && (!battle.ending || view.nextTerrainRead == 0)) {
        ReadTacticalTerrain(session, *view.ground, view.terrain);
        view.nextTerrainRead = now + 1500u;
    }
    DrawFloor(view, board);
    std::bitset<kBoardCells> covered;
    const auto walls = FindWalls(view, covered);
    DrawBoardMarks(session, view, board, CurrentHighlight(session), covered, ready);
    const auto adjusted = view.playback ? std::optional(RenderSnapshot(view)) : std::nullopt;
    const auto& shown = adjusted ? *adjusted : view.visual;
    DrawActors(view, board, walls, shown, now);
    // 盖住超出场地的图块，文字另由原文本队列裁剪。
    static_cast<void>(render::DrawRectangle(0, 0, static_cast<std::int16_t>(board.left),
        static_cast<std::int16_t>(board.Height()), 13, 0xff22222bu));
    static_cast<void>(render::DrawRectangle(0, static_cast<std::int16_t>(board.bottom),
        static_cast<std::int16_t>(platform::gWindowWidth), static_cast<std::int16_t>(kPartyHeight), 13, 0xff22222bu));
    DrawControls(session, shown);
    if (view.stage == ViewState::Stage::RevealBoard) {
        DrawWipe(1.0f - WipeProgress(view, now), true);
    } else if (view.stage == ViewState::Stage::CoverBoard) {
        DrawWipe(WipeProgress(view, now), false);
    }
    return true;
}

void DrawTacticalReturnOverlay(session::ClientSession& session)
{
    auto& view = session.Tactical().view;
    if (!view || view->stage != ViewState::Stage::RevealMap) {
        return;
    }
    const auto now = platform::ReadTickCount64();
    if (session.WorldScene().sceneState != 3 || session.WorldScene().worldEntryRepliesPendingMask != 0) {
        view->stageStart = now;
        if (session::GetClientHost().CurrentSession() == &session) {
            DrawWipe(1.0f, false);
        }
    } else if (now - view->stageStart >= kWipeTime) {
        view.reset();
    } else if (session::GetClientHost().CurrentSession() == &session) {
        DrawWipe(1.0f - WipeProgress(*view, now), false);
    }
}

bool ConsumeTacticalCameraCharacter(session::ClientSession& session, wchar_t character)
{
    const auto& battle = session.Tactical();
    if (!battle.latest || !battle.view || battle.view->stage != ViewState::Stage::Playing
        || !CameraKeyboardAllowed(session)) {
        return false;
    }
    int key;
    switch (character) {
    case L'w': case L'W': key = 'W'; break;
    case L'a': case L'A': key = 'A'; break;
    case L's': case L'S': key = 'S'; break;
    case L'd': case L'D': key = 'D'; break;
    default: return false;
    }
    return (platform::ReadSessionKeyState(session, key) & 2u) != 0;
}

} // namespace cg::tactical
