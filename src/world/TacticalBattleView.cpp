#include "cg/tactical/TacticalBattleView.hpp"
#include "cg/tactical/CraftPresentation.hpp"

#include "../Yobi/battle_base.hpp"
#include "../Yobi/window.hpp"
#include "../Yobi/battle_effect.hpp"
#include "cg/tactical/SoraPresentation.hpp"
#include "../tactical/TacticalLatency.hpp"
#include "cg/tactical/StatusPresentation.hpp"
#include "../Yobi/battle_skill.hpp"
#include "../resource/AnimationRuntimeState.hpp"
#include "ChatHistory.hpp"
#include "WorldMapState.hpp"
#include "WorldUpdateDependencies.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/platform/KeyState.hpp"
#include "cg/platform/LegacyCursor.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/render/Canvas.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/resource/AnimationRuntime.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicRead.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/tactical/TacticalSkillMenu.hpp"
#include <yaml-cpp/yaml.h>
#include <fstream>
#include "cg/ui/WindowRuntime.hpp"
#include "cg/world/PlayerRuntimeSlots.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <functional>
#include <limits>
#include <numbers>
#include <random>
#include <span>
#include <utility>

namespace cg::tactical {

struct StatusRoll {
    std::uint64_t at = 0, elapsed = 0, keys = 0;
    bool paused = false;
};

struct StonePoses {
    struct Frame {
        StatusRoll statusRoll{};
        int graphic = 0, owner = -1, master = -1, petSlot = -1;
        std::wstring name;
        std::string petTag;
        int direction = 0, pose = 0, elapsed = 0;
        bool loop = false, windup = false, active = false;
        std::uint64_t changedAt = 0, resumeAt = 0;
        float coverage = 0.0f, initial = 0.0f;
        int image = 0;
        std::shared_ptr<render::PixelImage> gray;
    };
    std::array<Frame, kBattleSlots> frames {};
};

namespace {

using namespace cg::yobi;
using enum cg::yobi::detail::BattleSkillDispatchId;
using resource::animation::detail::ActionEntry;
using render::CanvasPoint;
using render::CanvasShape;
using render::CanvasShapeType;

constexpr int kStepTime = 150;
constexpr int kWalkStepTime = 185;
constexpr int kActionTime = 500;
constexpr int kHitHold = 380;
constexpr int kLinkedImpactDelay = 240;
constexpr int kLinkedReturnTime = 160;
constexpr int kMagicHitHold = 600;
constexpr std::int8_t kCpRecoveryColor = 116;
constexpr int kCleanseParticleGraphic = 110011;
constexpr int kReviveParticleGraphic = 110060;
constexpr int kReversalStateGraphic = 110152;
constexpr int kCastingStatusGraphic = 210100;
constexpr int kPhysicalReadyGraphic = 210103; // v999 紫色双环，和法术的蓝色咏唱分开。
constexpr float kCastingStatusScale = 0.75f;
constexpr int kBattleCenterCell = kBoardCells / 2;
constexpr int kPoisonStrikeMainSkill = 1003;
constexpr std::array<int, 6> kAilmentGraphics {110075, 110076, 110077, 110078, 110079, 110080};
constexpr int kGuardApproach = 240;
constexpr int kGuardRetreat = 150;
constexpr int kMagicWindupMinimum = 180;
constexpr int kEarthquakeContactGap = 280;
constexpr int kEarthquakeShakeTime = 260;
constexpr int kDownHold = 260;
constexpr int kDefeatFade = 200;
constexpr int kAnimationTick = 16;
constexpr int kAssassinWait = 30 * kAnimationTick;
constexpr int kAssassinRush = 16 * kAnimationTick;
constexpr int kAssassinFlash = 4 * kAnimationTick;
constexpr int kAssassinAfterimageStep = 2 * kAnimationTick;
constexpr int kAssassinAfterimageLife = 12 * kAnimationTick;
constexpr int kAssassinReactionGraphic = 22403;
constexpr int kFirstAttackAfterimageStep = 2 * kAnimationTick;
constexpr int kFirstAttackAfterimageLife = 12 * kAnimationTick;
constexpr int kEscapeWindup = 300;
constexpr int kEscapeRunTime = 550;
constexpr int kEscapeBlinkTime = 640;
constexpr int kEscapeBlinkInterval = 100;
constexpr int kEscapeBubbleGraphic = 110004;
constexpr int kPetScaleTime = 50 * kAnimationTick;
constexpr int kSealCardScaleTime = 51 * kAnimationTick;
constexpr int kReactionRiseTicks = 19;
constexpr int kReactionTime = (kReactionRiseTicks + 60) * kAnimationTick;
constexpr int kItemUseGraphic = 110104;
constexpr int kItemHealGraphic = 110088;
constexpr int kSealCardGraphic = 110095;
constexpr int kSealGraphic = 110097;
constexpr int kSummonGraphic = 110096;
constexpr int kBarrierGraphic = 110474;
constexpr int kPushTime = 240;
constexpr int kCameraLeadTime = 176;
constexpr int kContactHoldMs = 180;
constexpr int kFeedbackHoldMs = 800;
constexpr std::uint64_t kWipeTime = 280;
constexpr float kHalfTileWidth = 32.0f;
constexpr float kHalfTileHeight = 24.0f;

struct PresentationPreferences {
    bool automaticCamera = true;
    bool reducedMotion = false;
    float speed = 1.0f;
    bool lowEffects = false;
};

const PresentationPreferences& PresentationOptions()
{
    // 可选 UTF-8 YAML；独立读取，错误不影响 BinLoader 或原用户字体/设置。
    static const auto options = [] {
        PresentationPreferences result;
        try {
            std::ifstream stream("cgmsv.yml", std::ios::binary);
            if (!stream) return result;
            const auto config = YAML::Load(stream)["TacticalPresentation"];
            if (!config || !config.IsMap()) return result;
            const bool automatic = config["AutomaticCamera"].as<bool>(true);
            const bool reduced = config["ReducedMotion"].as<bool>(false);
            const float speed = config["Speed"].as<float>(1.0f);
            if (!std::isfinite(speed) || speed < 0.5f || speed > 2.0f) return result;
            result = {automatic, reduced, speed, config["LowEffects"].as<bool>(false)};
        } catch (const YAML::Exception&) {
            // 整组回退默认值；不发布半组无效偏好，不写回用户配置。
        }
        return result;
    }();
    return options;
}

ViewPoint operator+(ViewPoint a, ViewPoint b) { return {a.x + b.x, a.y + b.y}; }
ViewPoint operator-(ViewPoint a, ViewPoint b) { return {a.x - b.x, a.y - b.y}; }
ViewPoint operator*(ViewPoint p, float factor) { return {p.x * factor, p.y * factor}; }
ViewPoint Between(ViewPoint a, ViewPoint b, float fraction) { return a + (b - a) * fraction; }

bool BoardCell(int cell) { return cell >= 0 && cell < kBoardCells; }
bool BoardXY(int x, int y)
{
    return x >= 0 && x < kBoardWidth && y >= 0 && y < kBoardWidth;
}

// 与普通地图 ProjectWorldToScreen_46CE30 一致。格号和网络坐标保持不变，
// 地图 +X 指向屏幕右上，+Y 指向右下。该变换也用于格子间的位移向量。
constexpr ViewPoint TilePoint(float x, float y)
{
    return {(x + y) * kHalfTileWidth, (y - x) * kHalfTileHeight};
}

ViewPoint CellPoint(int cell)
{
    return TilePoint(static_cast<float>(cell % kBoardWidth), static_cast<float>(cell / kBoardWidth));
}

// 在棋盘坐标中裁剪，投影后再画。偏移量为光带中心线两侧的垂直格距。
bool BeamSegment(int origin, int target, float offset, ViewPoint& start, ViewPoint& end)
{
    if (!BoardCell(origin) || !BoardCell(target) || origin == target) return false;
    const float dx = static_cast<float>(target % kBoardWidth - origin % kBoardWidth);
    const float dy = static_cast<float>(target / kBoardWidth - origin / kBoardWidth);
    const float scale = offset / std::hypot(dx, dy);
    const float x = static_cast<float>(origin % kBoardWidth) - scale * dy;
    const float y = static_cast<float>(origin / kBoardWidth) + scale * dx;
    float nearT = 0.0f, farT = static_cast<float>(kBoardWidth);
    const auto clip = [&](float coord, float velocity) {
        constexpr float low = -0.5f, high = kBoardWidth - 0.5f;
        if (velocity == 0.0f) return coord >= low && coord <= high;
        const float a = (low - coord) / velocity, b = (high - coord) / velocity;
        nearT = std::max(nearT, std::min(a, b));
        farT = std::min(farT, std::max(a, b));
        return nearT < farT;
    };
    if (!clip(x, dx) || !clip(y, dy)) return false;
    start = TilePoint(x + nearT * dx, y + nearT * dy);
    end = TilePoint(x + farT * dx, y + farT * dy);
    return true;
}

ViewPoint UnitCenterOffset(int size)
{
    const float shift = size % 2 == 0 ? 0.5f : 0.0f;
    return TilePoint(shift, shift);
}

ViewPoint UnitPoint(int cell, int size)
{
    return CellPoint(cell) + UnitCenterOffset(size);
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

Viewport BattleViewport(session::ClientSession& session)
{
    return {0, 0, platform::gWindowWidth, TacticalBoardBottom(session)};
}

ViewPoint ScreenPoint(const ViewState& view, const Viewport& board, ViewPoint point)
{
    return board.Center() + (point - view.camera) * view.zoom;
}

ViewPoint PlaybackActorPoint(const ViewState& view, int unit);
void RecordPlaybackSummary(session::ClientSession& session, const ViewState& view);
ViewPoint EffectWorldPoint(const ViewState& view, const ViewEffect& effect, int elapsed);
sora::NativeInput SoraInputForEffect(const ViewState& view, const ViewEffect& effect, int elapsed);

ViewPoint ScreenCell(const ViewState& view, const Viewport& board, int cell)
{
    return ScreenPoint(view, board, CellPoint(cell));
}

ViewPoint GridPoint(ViewPoint point)
{
    const float column = point.x / kHalfTileWidth;
    const float row = point.y / kHalfTileHeight;
    return {(column - row) * 0.5f, (column + row) * 0.5f};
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

int UnitCell(const Snapshot& snapshot, int id)
{
    const auto* unit = FindUnit(snapshot, id);
    return unit ? unit->cell : -1;
}

ViewPoint UnitCenterOffset(const Snapshot& snapshot, int id)
{
    const auto* unit = FindUnit(snapshot, id);
    return unit ? UnitCenterOffset(unit->size) : ViewPoint{};
}

int DirectionFromGrid(int dx, int dy)
{
    const float angle = std::atan2(static_cast<float>(dy), static_cast<float>(dx));
    const int turns = static_cast<int>(std::lround(angle * (4.0f / std::numbers::pi_v<float>)));
    return (YobiDirection_UpRight + turns + 8) % 8;
}

int Direction(int from, int to, int fallback = 0)
{
    if (!BoardCell(from) || !BoardCell(to) || from == to) {
        return fallback;
    }
    return DirectionFromGrid(to % kBoardWidth - from % kBoardWidth, to / kBoardWidth - from / kBoardWidth);
}

bool IsFirstAttack(const Action& action)
{
    return action.kind == Kind::Skill && (action.command == 17 || action.command == 2503)
        && action.tech >= 26200 && action.tech <= 26214;
}

bool FirstAttackRoute(const ViewPlayback& play, ViewPoint& from, ViewPoint& to, int& direction,
    int& start, int& impact, int& finish)
{
    const int sourceCell = !play.path.empty() ? play.path.back() : play.startCell;
    if (!play.after.action || !IsFirstAttack(*play.after.action) || !BoardCell(sourceCell)) return false;
    const auto contact = std::ranges::find_if(play.contacts, [&](const ViewContact& item) {
        return !item.counter && item.source == play.after.action->unit && BoardCell(item.cell);
    });
    if (contact == play.contacts.end()) return false;

    const int sx = sourceCell % kBoardWidth;
    const int sy = sourceCell / kBoardWidth;
    const int tx = contact->cell % kBoardWidth;
    const int ty = contact->cell / kBoardWidth;
    const int dx = tx - sx;
    const int dy = ty - sy;
    const int distance = std::max(std::abs(dx), std::abs(dy));
    if (distance == 0) return false;

    from = CellPoint(sourceCell);
    // 实际移动已经播放；命中前在出手格内冲刺，贴身时也保留拖影。
    to = Between(from, CellPoint(contact->cell), 0.45f / static_cast<float>(distance));
    direction = Direction(sourceCell, contact->cell, play.direction);
    start = play.travel;
    impact = std::max(start + kAnimationTick, contact->impact);
    finish = std::min(impact + kStepTime, play.duration);
    if (finish <= impact) finish = impact + 1;
    return true;
}

ViewPoint FirstAttackPoint(ViewPoint from, ViewPoint to, int elapsed, int start, int impact, int finish)
{
    const float fraction = elapsed < impact
        ? static_cast<float>(elapsed - start) / static_cast<float>(impact - start)
        : static_cast<float>(finish - elapsed) / static_cast<float>(finish - impact);
    return Between(from, to, std::clamp(fraction, 0.0f, 1.0f));
}

int StandingDirection(const Snapshot& state, const Unit& unit)
{
    if (unit.facing >= 0) {
        return DirectionFromGrid(unit.facing % 3 - 1, unit.facing / 3 - 1);
    }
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

const ActionEntry* Animation(int graphic, int facing, int pose, bool fallback = true, bool load = true)
{
    using namespace resource::animation;
    if (graphic < 100000 || gAnimateRecords9A4A58 == nullptr) {
        return nullptr;
    }
    const int index = GetIndex_45B400(static_cast<std::uint32_t>(graphic - 100000));
    if (index < 0 || (load && AnimeLoadAction_45B760(index) == 0)) {
        return nullptr;
    }
    const auto& record = gAnimateRecords9A4A58[index];
    if (record.actionList == nullptr) return nullptr;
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

const ActionEntry* TravelAnimation(int graphic, int facing)
{
    // 部分造型的奔跑只有一帧，沿用同方向的行走循环，避免平移时定格。
    const auto* run = Animation(graphic, facing, CharacterAnimation_Run, false);
    if (run && run->frameCount > 1) return run;
    const auto* walk = Animation(graphic, facing, CharacterAnimation_Walk, false, false);
    return walk ? walk : run;
}

int FrameTime(const ActionEntry& anime)
{
    return static_cast<int>(std::clamp(anime.duration, 1u, 4096u) * kAnimationTick);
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

struct PoseSprite {
    int image;
    ViewPoint offset;
    float width;
    float height;
    render::GraphicDescriptor16 descriptor;
};

std::optional<PoseSprite> ResolvePoseSprite(const ActionEntry* anime, int graphic, int direction,
    int elapsed, bool loop, bool windup, std::uint32_t color)
{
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
    if (graphic == 110016 || graphic == 111055 || graphic == 114177 || graphic == 114196
        || graphic == kCleanseParticleGraphic
        || graphic == kReviveParticleGraphic || std::ranges::find(kAilmentGraphics, graphic) != kAilmentGraphics.end()) {
        descriptor.mixFlags |= render::GraphicMixFlag_OriginalPalette;
    }
    if (image <= 0) return std::nullopt;
    const auto* info = resource::gGraphicInfo.Find(static_cast<std::uint32_t>(image));
    if (info == nullptr || info->w <= 0 || info->h <= 0) return std::nullopt;
    shift = shift + ViewPoint{static_cast<float>(info->x), static_cast<float>(info->y)};
    if ((descriptor.mixFlags & render::GraphicMixFlag_FlipX) != 0) {
        shift.x = -(shift.x + info->w);
    }
    if ((descriptor.mixFlags & render::GraphicMixFlag_FlipY) != 0) {
        shift.y = -(shift.y + info->h);
    }
    return PoseSprite {image, shift, static_cast<float>(info->w), static_cast<float>(info->h), descriptor};
}

std::optional<PoseSprite> ResolvePoseSprite(int graphic, int direction, int pose, int elapsed = 0,
    bool loop = false, bool windup = false, std::uint32_t color = 0xffffffffu, bool load = true)
{
    return ResolvePoseSprite(Animation(graphic, direction, pose, true, load),
        graphic, direction, elapsed, loop, windup, color);
}

void DrawPoseSprite(const Viewport& board, ViewPoint at, float zoom, std::uint8_t layer,
    const PoseSprite& sprite, bool middle = false, StonePoses::Frame* stone = nullptr)
{
    const auto start = at + (sprite.offset - ViewPoint{0.0f, middle ? 24.0f : 0.0f}) * zoom;
    if (!board.Intersects(start.x, start.y, sprite.width * zoom, sprite.height * zoom)) return;
    if (stone && stone->coverage > 0.0f) {
        // 只复制当前单位的帧；不改原图、独立色表以及其他同图号的角色。
        if (!stone->gray || stone->image != sprite.image) {
            stone->gray.reset(render::CreateGrayscaleGraphic(sprite.image, sprite.descriptor), render::ReleasePixelImage);
            stone->image = sprite.image;
        }
        if (stone->gray) {
            const int x = static_cast<int>(start.x), y = static_cast<int>(start.y);
            const int w = std::max(1, static_cast<int>(sprite.width * zoom));
            const int h = std::max(1, static_cast<int>(sprite.height * zoom));
            const int rows = static_cast<int>(std::lround(h * stone->coverage));
            const auto tint = (sprite.descriptor.color & 0xff000000u) | 0x00ffffffu;
            if (rows >= h && render::DrawPixelImage(stone->gray.get(), x, y, w, h, tint, layer) >= 0) return;
            if (rows > 0 && rows < h) {
                static_cast<void>(render::DrawZoomedGraphic(start.x, start.y, zoom, layer, sprite.image, sprite.descriptor));
                const render::PngRectangle clip{x, y + h - rows, x + w, y + h};
                static_cast<void>(render::DrawPixelImage(stone->gray.get(), x, y, w, h, tint, layer, &clip));
                return;
            }
        }
    }
    static_cast<void>(render::DrawZoomedGraphic(start.x, start.y, zoom, layer, sprite.image, sprite.descriptor));
}

void DrawPose(const Viewport& board, ViewPoint at, float zoom, std::uint8_t layer,
    int graphic, int direction, int pose, int elapsed, bool loop, bool windup = false,
    std::uint32_t color = 0xffffffffu, bool middle = false, StonePoses::Frame* stone = nullptr)
{
    const auto sprite = ResolvePoseSprite(graphic, direction, pose, elapsed, loop, windup, color);
    if (sprite) DrawPoseSprite(board, at, zoom, layer, *sprite, middle, stone);
}

void PlaySoraSound(session::ClientSession& session, const ViewState& view, const Viewport& board, int sound, ViewPoint point)
{
    if (!view.playback || view.playback->after.presentationSoundEpoch==0
        || view.playback->after.presentationSoundEpoch!=audio::FileSoundEpoch(session)) return;
    if (const auto* asset = sora::FindSound(sound)) {
        const auto pixel = ScreenPoint(view,board,point);
        static_cast<void>(audio::PlayFileSound(session,asset->path,static_cast<int>(pixel.x),asset->volume));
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
    const ActionEntry* anime, int previous, int elapsed, int cell, bool loop = false)
{
    if (anime == nullptr || elapsed < 0 || previous >= elapsed) {
        return;
    }
    const int time = FrameTime(*anime);
    const int first = previous < 0 ? 0 : previous / time + 1;
    const int count = static_cast<int>(anime->frameCount);
    const int last = loop ? elapsed / time : std::min(elapsed / time, count - 1);
    for (int frame = first; frame <= last; ++frame) {
        PlaySound(session, view, board, anime->frames[frame % count].flag, cell);
    }
}

int SkillLevel(const Effect& effect)
{
    return cg::yobi::detail::BattleSkillAnimationLevel(effect.tech, effect.level);
}

int AnimationGroup(const Effect& effect)
{
    return cg::yobi::detail::BattleSkillAnimationGroup(effect.tech, effect.effectCommand);
}

int LevelTier(int level) { return level < 12 ? 3 - level / 3 : -1; }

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

bool IsHealGroup(int group)
{
    return group >= BattleSkill_HealMagic && group <= BattleSkill_HealMagicSuper;
}

bool IsDrainGroup(int group)
{
    return group == BattleSkill_Dorain || group == 3037;
}

int MagicVisual(const Effect& effect)
{
    if (effect.command == 18) return -1;

    const auto matches = [&](int group) {
        if (effect.command == 45) return IsHealGroup(group);
        if (effect.command == 47) return IsDrainGroup(group);
        return !IsHealGroup(group) || effect.command < 0;
    };
    const int level = SkillLevel(effect);
    const int group = AnimationGroup(effect);
    if (matches(group) && MagicGraphic(group, level) > 0) return group;
    if (matches(effect.effectCommand) && MagicGraphic(effect.effectCommand, level) > 0) return effect.effectCommand;
    if (effect.command == 45) return BattleSkill_HealMagic;
    if (effect.command == 47) return BattleSkill_Dorain;
    return -1;
}

bool IsHealing(const Effect& effect)
{
    return effect.command == 45 || (effect.command < 0 && IsHealGroup(MagicVisual(effect)));
}

bool IsStatusSpell(const Effect& effect)
{
    return effect.command >= 48 && effect.command <= 50;
}

bool UsesEarthquakeVisual(const Effect& effect)
{
    return effect.command == kEarthquakeCommand
        || (effect.command == 46 && effect.tech >= 9770 && effect.tech <= 9772);
}

bool UsesCastPose(const Effect& effect)
{
    return effect.prepare != Preparation::Physical || UsesEarthquakeVisual(effect)
        || effect.command == kMonWindCommand || effect.command == kBarrierCommand
        || effect.command == kAcidCommand;
}

int CasterGraphic(const Effect& effect)
{
    const int tier = LevelTier(SkillLevel(effect));
    if (UsesEarthquakeVisual(effect) || effect.command == kMagicMissileCommand
        || effect.command == kDeathCommand || effect.command == kMonWindCommand || effect.command == kBarrierCommand) {
        return tier >= 0 ? 110052 + tier : 111001;
    }
    if (effect.command == 48 || effect.command == 49 || effect.command == 59) {
        return tier >= 0 ? 110056 + tier : 111018;
    }
    if (effect.command == 50 || effect.command == kAcidCommand) {
        return tier >= 0 ? 110081 + tier : 111014;
    }
    if (IsHealing(effect) || effect.command == 57) {
        return tier >= 0 ? 0x1AE01 + tier : 0x1B1A6;
    }
    return tier >= 0 ? 0x1ADE4 + tier : 0x1B199;
}

bool IsPhysicalGroup(int group)
{
    switch (group) {
    case BattleSkill_ContinuationAttack:
    case BattleSkill_Parameter_DoubleEdgedBlade:
    case BattleSkill_Parameter_AllOrNothing:
    case BattleSkill_GuardBreak:
    case BattleSkill_Forcecut:
    case BattleSkill_BloodAttack:
    case BattleSkill_EnergyDrain:
    case BattleSkill_GoldAttack:
    case BattleSkill_RandomShot:
    case BattleSkill_Ranbu:
    case BattleSkill_DelayAttack257:
    case BattleSkill_DelayAttack258:
        return true;
    default:
        return false;
    }
}

int PhysicalVisual(const Action& action)
{
    if (action.kind != Kind::Skill) return -1;

    if (IsFirstAttack(action)) return BattleSkill_FirstAttack;
    if (action.command == 25) return -1;
    if (action.command == kWattackCommand) return kWattackCommand;
    if (action.command == kTauntCommand) return BattleSkill_Taunt;
    if (action.command == kStealCommand) return AnimationGroup(action);
    if (action.command == 74) return action.effectCommand == kPoisonStrikeMainSkill ? kPoisonStrikeMainSkill : 74;
    if (action.command == 24) return BattleSkill_RandomShot;
    if (action.command == kEquipBreakCommand) return -1;

    const int group = AnimationGroup(action);
    if (IsPhysicalGroup(group)) return group;
    if (IsPhysicalGroup(action.effectCommand)) return action.effectCommand;

    switch (action.command) {
    case 16: return BattleSkill_ContinuationAttack;
    case 17: return BattleSkill_Parameter_DoubleEdgedBlade;
    case 22:
    case 4003: return BattleSkill_GuardBreak;
    case 23: return BattleSkill_Forcecut;
    case 27: return BattleSkill_Ranbu;
    case 80: return BattleSkill_BloodAttack;
    default: return -1;
    }
}

int HitGraphic(int kind, int level)
{
    if (kind == BattleSkill_EnergyDrain) return 110175;
    if (kind == BattleSkill_GoldAttack) return 110160;
    if (kind == 0) {
        return level < 12 ? 0x1AE35 : 0x1B1B5;
    }
    if (kind == 1) {
        return level < 12 ? 0x1AE36 : 0x1B1C7;
    }
    if (kind == BattleSkill_Parameter_AllOrNothing) {
        return level < 12 ? 110135 : 111046;
    }
    if (kind == BattleSkill_DelayAttack257 && level >= 9 && level < 12) {
        return 110014;
    }
    if (kind == 5) {
        return level < 12 ? 110139 : 111052;
    }
    if (kind == 6) {
        return level < 12 ? 110137 : 111050;
    }
    if (kind == 74) {
        return 110074;
    }
    if (kind == 81) {
        return 110174;
    }
    if (kind == kWattackCommand) {
        return level < 12 ? 110473 : 111054;
    }
    if (kind == 105) {
        return 110135;
    }
    return 0x1ADB1;
}

int AddEffect(ViewPlayback& play, int graphic, int unit, int cell, int at,
    bool middle, ViewPoint flight = {}, int flightTime = 0, int direction = 0, int pose = CharacterAnimation_Stand)
{
    const auto* anime = Animation(graphic, direction, pose);
    const auto length = Duration(anime);
    if (!BoardCell(cell) || (length == 0 && GraphicIndex(graphic) <= 0)) {
        return 0;
    }
    const int duration = flightTime > 0 ? std::max(length, flightTime + 80) : std::max(160, length);
    play.effects.push_back({.graphic = graphic, .unit = unit, .cell = cell, .start = at, .duration = duration,
        .flightTime = flightTime, .flightOffset = flight, .middle = middle, .direction = direction, .pose = pose});
    play.duration = std::max(play.duration, at + duration);
    return duration;
}

void RememberHitCell(ViewPlayback& play, int cell);

bool IsProtectionSpell(const Effect& effect) { return effect.command >= 51 && effect.command <= 56; }

bool IsReadyStance(int command)
{
    return command == 40 || command == 42 || command == 43 || command == 44 || command == 2502;
}

constexpr std::array<int, 6> kProtectionGraphics {110109, 110117, 110125, 110121, 110113, 110129};

bool HasSpecialContact(const Contact& contact)
{
    return contact.counter || contact.guard >= 0 || contact.reaction != Reaction::None;
}

int ContactTarget(const Contact& contact)
{
    if (contact.guard >= 0) return contact.guard;
    return contact.reaction == Reaction::Reflect && contact.intended >= 0 ? contact.intended : contact.unit;
}

bool HasGuard(const Contact& contact)
{
    return !contact.oathGuard && contact.guard >= 0 && contact.intended >= 0 && contact.guard != contact.intended;
}

ViewPoint GuardApproach(const Snapshot& before, const ViewPlayback& play, const Contact& contact, int intended)
{
    const auto& action = *play.after.action;
    const int source = contact.source < 0 || contact.source == action.unit
        ? play.endCell : UnitCell(before, contact.source);
    const int guard = UnitCell(before, contact.guard);
    if (!BoardCell(intended) || !BoardCell(guard)) return {};
    const auto intendedPoint = CellPoint(intended) + UnitCenterOffset(before, contact.intended);
    const int sourceUnit = contact.source >= 0 ? contact.source : action.unit;
    auto approach = BoardCell(source) ? CellPoint(source) + UnitCenterOffset(before, sourceUnit) - intendedPoint
        : ViewPoint{};
    if (std::hypot(approach.x, approach.y) < 1.0f) {
        approach = CellPoint(guard) + UnitCenterOffset(before, contact.guard) - intendedPoint;
    }
    return approach * (1.0f / std::max(1.0f, std::hypot(approach.x, approach.y)));
}

ViewPoint GuardOffset(const Snapshot& before, const ViewPlayback& play, const Contact& contact, int cell, int intended)
{
    if (!HasGuard(contact) || !BoardCell(cell) || !BoardCell(intended)) return {};
    return CellPoint(intended) + UnitCenterOffset(before, contact.intended)
        + GuardApproach(before, play, contact, intended) * 12.0f
        - (CellPoint(cell) + UnitCenterOffset(before, contact.guard));
}

int GuardReady(const Contact& contact, int earliest)
{
    return HasGuard(contact) ? earliest + kGuardApproach : earliest;
}

int AddContact(ViewPlayback& play, const Snapshot& before, const Contact& contact,
    ViewContact visual, bool magic, int intendedCell = -1, int reflectAfter = -1)
{
    const auto& action = *play.after.action;
    visual.source = contact.source >= 0 ? contact.source : action.unit;
    visual.guard = contact.guard;
    visual.oathGuard = contact.oathGuard;
    visual.counter = contact.counter;
    visual.damagePose = contact.reaction != Reaction::Absorb && contact.reaction != Reaction::Nullify;
    if (!BoardCell(intendedCell)) intendedCell = UnitCell(before, contact.intended);
    RememberHitCell(play, intendedCell);
    RememberHitCell(play, visual.cell);

    int guardEnd = visual.impact;
    if (HasGuard(contact) && BoardCell(intendedCell) && BoardCell(visual.cell)) {
        const auto approach = GuardApproach(before, play, contact, intendedCell);
        auto aside = ViewPoint{-approach.y, approach.x};
        const auto origin = CellPoint(visual.cell) - CellPoint(intendedCell);
        if (aside.x * origin.x + aside.y * origin.y > 0.0f) aside = aside * -1.0f;
        const int retreat = visual.impact + 100;
        guardEnd = retreat + kGuardRetreat;
        visual.cover = ViewGuard{contact.intended, intendedCell, visual.impact - kGuardApproach,
            visual.impact - 70, retreat, guardEnd, CellPoint(visual.cell) + GuardOffset(before, play, contact, visual.cell, intendedCell),
            aside * 28.0f};
        play.duration = std::max(play.duration, guardEnd);
    }

    if (contact.reaction != Reaction::None) {
        const std::size_t index = magic && !contact.physicalProtection
            ? (contact.reaction == Reaction::Reflect ? 4 : contact.reaction == Reaction::Absorb ? 3 : 5)
            : (contact.reaction == Reaction::Reflect ? 0 : contact.reaction == Reaction::Absorb ? 1 : 2);
        const int protectedUnit = ContactTarget(contact);
        if (action.command == kMagicMissileCommand && contact.reaction == Reaction::Reflect && contact.unit == protectedUnit) {
            visual.damagePose = false;
        }
        const int graphic = kProtectionGraphics[index];
        const int duration = AddEffect(play, graphic, protectedUnit, visual.cell, visual.impact, true);
        if (contact.reaction == Reaction::Reflect && contact.unit != protectedUnit) {
            // 原攻击抵达保护者后才有返伤。两个接触分别交给镜头和结算。
            auto arrival = visual;
            arrival.unit = -1;
            arrival.hit = false;
            arrival.ailment = -1;
            play.contacts.push_back(arrival);
            const int targetCell = visual.unit == action.unit ? play.endCell : UnitCell(before, visual.unit);
            if (BoardCell(targetCell)) {
                const auto origin = (visual.cover ? visual.cover->intercept : CellPoint(visual.cell))
                    + UnitCenterOffset(before, protectedUnit);
                const auto flight = origin - (CellPoint(targetCell) + UnitCenterOffset(before, visual.unit));
                const int depart = std::max(reflectAfter, visual.impact + std::min(180, duration));
                const int returnTime = std::max({160, guardEnd + 80 - depart,
                    static_cast<int>(std::ceil(std::hypot(flight.x, flight.y) / 10.0f)) * 16});
                AddEffect(play, graphic, visual.unit, targetCell, depart, true, flight, returnTime);
                visual.cell = targetCell;
                visual.start = depart;
                visual.launch = depart;
                visual.impact = depart + returnTime;
                visual.end = visual.impact;
                visual.sound = 0;
                visual.source = protectedUnit;
                visual.guard = -1;
                visual.oathGuard = false; // 返伤者不再次亮盾。
                visual.cover.reset();
                visual.counter = false;
                visual.attackPose = false;
                RememberHitCell(play, targetCell);
            } else {
                visual.ailment = -1;
            }
        }
    }
    play.contacts.push_back(visual);
    play.focusContacts = play.focusContacts || HasSpecialContact(contact);
    return visual.impact;
}

int ContactSettled(const ViewPlayback& play, int impact)
{
    for (auto contact = play.contacts.rbegin(); contact != play.contacts.rend() && contact->impact <= impact; ++contact) {
        if (contact->cover) return std::max(impact, contact->cover->end);
        if (contact->impact < impact && contact->hit) break;
    }
    return impact;
}

int TargetCell(const Snapshot& before, const Action& action)
{
    if (action.item) {
        return UnitCell(before, action.target);
    }
    if (action.pet) {
        const int prior = UnitCell(before, action.pet->unit);
        return action.pet->removed && BoardCell(prior) ? prior : -1;
    }
    if (action.aim == Aim::Automatic && action.recipients == Recipients::Self) {
        return UnitCell(before, action.unit);
    }
    if (action.kind != Kind::Move && (action.aim == Aim::Enemy || action.aim == Aim::Ally)) {
        const int target = UnitCell(before, action.target);
        if (BoardCell(target)) {
            return target;
        }
    }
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

int AddStatusParticles(ViewPlayback& play, bool revive, int cell, int start)
{
    constexpr std::array<float, 16> x {48, 44, 34, 18, 0, -18, -34, -44, -48, -44, -34, -18, 0, 18, 34, 44};
    constexpr std::array<float, 16> y {0, 14, 26, 44, 47, 44, 26, 14, 0, -14, -26, -44, -47, -44, -26, -14};
    constexpr int travel = 15 * kAnimationTick;
    for (int i = 0; i < static_cast<int>(x.size()); ++i) {
        const int index = revive ? static_cast<int>(x.size()) - 1 - i : i;
        const int at = start + i * kAnimationTick;
        const int graphic = revive ? kReviveParticleGraphic : kCleanseParticleGraphic;
        if (AddEffect(play, graphic, -1, cell, at, true, {0.0f, revive ? -100.0f : 100.0f}, travel) > 0) {
            auto& particle = play.effects.back();
            particle.offset = {x[index], y[index] - (revive ? 0.0f : 100.0f)};
            particle.duration = travel;
            particle.loop = true;
        }
    }
    return start + travel + (static_cast<int>(x.size()) - 1) * kAnimationTick;
}

const sora::Recipe* SoraRecipeForAction(const Snapshot& before, const Action& action);

void PrepareStatusMagic(ViewPlayback& play, const Snapshot& before, const Action& action, int release, int graphic)
{
    const bool debuff = action.command == 48;
    const bool revive = action.command == 50;
    const auto* anime = debuff ? Animation(graphic, 0, CharacterAnimation_Stand) : nullptr;
    const int mark = AnimationMark(anime);
    const auto* sourceRecipe = SoraRecipeForAction(before,action);
    const bool nativePresentation = sourceRecipe && sourceRecipe->native;
    int start = release + (nativePresentation ? sourceRecipe->impactDelay : 0);
    play.impact = start;
    if (action.phase != Phase::Release) {
        play.sounds.push_back({revive ? 261 : 260, play.endCell, release});
    }
    for (const auto& contact : action.contacts) {
        const auto* prior = FindUnit(before, contact.unit);
        if (!prior || !BoardCell(prior->cell)) continue;

        int impact = start;
        int sound = 0;
        int reviveCell = -1;
        bool hit = contact.hit;
        if (revive && hit) {
            const auto* revived = FindUnit(play.after, contact.unit);
            hit = EligibleRecipient(*prior, true) && revived && EligibleRecipient(*revived, false) && BoardCell(revived->cell);
            if (hit) reviveCell = revived->cell;
        }
        if (debuff) {
            AddEffect(play, graphic, contact.unit, prior->cell, start, false);
            if (!nativePresentation) impact += std::max(0, mark);
        } else if (hit) {
            if (!nativePresentation) play.sounds.push_back({revive ? 280 : 281, prior->cell, start});
            if (!nativePresentation) impact = AddStatusParticles(play, revive, prior->cell, start);
        }
        if (debuff && mark < 0) sound = 0x84;
        play.contacts.push_back({.unit = contact.unit, .cell = prior->cell, .direction = play.direction,
            .pose = CharacterAnimation_Cast, .start = play.travel, .launch = start, .impact = impact,
            .end = impact, .sound = sound, .hit = hit, .damagePose = false, .attackPose = false,
            .ailment = hit ? contact.ailment : -1, .reviveCell = reviveCell});
        RememberHitCell(play, prior->cell);
        RememberHitCell(play, reviveCell);
        play.impact = impact;
        start = nativePresentation ? impact : impact + 180;
    }
    if (play.contacts.empty() && action.aim == Aim::Ground && BoardCell(play.targetCell)) {
        if (debuff) AddEffect(play, graphic, -1, play.targetCell, release, false);
        RememberHitCell(play, play.targetCell);
    }
    play.focusContacts = !play.contacts.empty();
    play.cameraLead = std::max(play.travel, release - kCameraLeadTime);
    play.duration = std::max(play.duration, play.impact + kMagicHitHold);
}

bool IsMissileLine(const Effect& effect)
{
    return effect.command == kMagicMissileCommand && effect.area.shape == Shape::Line;
}

void PrepareMissileLine(ViewPlayback& play, const Snapshot& before, const Action& action, int release)
{
    const int origin = action.origin;
    const bool precise = action.area.extended && BoardCell(play.targetCell) && play.targetCell != origin;
    const int dx = precise ? play.targetCell % kBoardWidth - origin % kBoardWidth : action.direction % 3 - 1;
    const int dy = precise ? play.targetCell / kBoardWidth - origin / kBoardWidth : action.direction / 3 - 1;
    const int axis = dx * dx + dy * dy;
    const auto along = [origin, dx, dy](int cell) {
        return (cell % kBoardWidth - origin % kBoardWidth) * dx
            + (cell / kBoardWidth - origin / kBoardWidth) * dy;
    };
    const auto area = TacticalAreaCells(action.area, origin, play.targetCell, 24, action.direction, 0);
    int farthest = 0;
    for (int cell = 0; cell < kBoardCells; ++cell) {
        if (area.test(cell)) farthest = std::max(farthest, along(cell));
    }
    const auto step = TilePoint(static_cast<float>(dx), static_cast<float>(dy));
    const float stepDuration = std::hypot(step.x, step.y) * 16.0f / 10.0f;
    const auto timeAt = [axis, stepDuration](int projection) {
        return static_cast<int>(std::lround(stepDuration * projection / axis));
    };
    // 以出手格为锚，偏移投射终点，让图档越过整条有效范围的末端。
    const int end = farthest + (precise ? std::max(std::abs(dx), std::abs(dy)) : axis);
    const auto offset = step * (static_cast<float>(end) / axis);
    const int duration = std::max(1, timeAt(end));
    const int graphic = SkillLevel(action) < 12 ? 114177 : 114196;
    if (AddEffect(play, graphic, -1, origin, release, true, offset * -1.0f, duration) > 0) {
        auto& projectile = play.effects.back();
        projectile.duration = duration;
        projectile.offset = offset;
        projectile.loop = true;
    }

    struct Arrival {
        const Contact* contact;
        int cell;
        int impact;
    };
    std::vector<Arrival> arrivals;
    for (const auto& contact : action.contacts) {
        const int cell = UnitCell(before, ContactTarget(contact));
        if (BoardCell(cell)) {
            arrivals.push_back({&contact, cell, release + timeAt(std::max(0, along(cell)))});
        }
    }
    std::ranges::sort(arrivals, {}, [](const Arrival& arrival) {
        return std::pair{arrival.impact, ContactTarget(*arrival.contact)};
    });
    play.impact = release;
    if (!arrivals.empty()) {
        const int reflectAfter = arrivals.back().impact + 80;
        for (const auto& arrival : arrivals) {
            const auto& contact = *arrival.contact;
            const bool damaged = contact.hit && contact.reaction == Reaction::None;
            if (damaged) AddEffect(play, 110477, contact.unit, arrival.cell, arrival.impact, true);
            const ViewContact visual {.unit = contact.unit, .cell = arrival.cell, .direction = play.direction,
                .pose = CharacterAnimation_Cast, .start = play.travel, .launch = release, .impact = arrival.impact,
                .end = arrival.impact, .sound = damaged ? 255 : 0, .hit = contact.hit, .attackPose = false};
            play.impact = std::max(play.impact, AddContact(play, before, contact, visual, true, -1, reflectAfter));
        }
        std::ranges::stable_sort(play.contacts, {}, &ViewContact::impact);
        play.cameraLead = std::max(release, arrivals.front().impact - kCameraLeadTime);
        play.focusContacts = true;
    }
    play.duration = std::max({play.duration, release + duration, play.impact + kMagicHitHold});
}

void PrepareDeathMagic(ViewPlayback& play, const Snapshot& before, const Action& action, int release)
{
    constexpr int graphic = 110156;
    const int mark = AnimationMark(Animation(graphic, 0, CharacterAnimation_Stand));
    const int impactOffset = mark >= 0 ? mark : 180;
    AddEffect(play, CasterGraphic(action), action.unit, play.endCell, play.travel, false);
    play.impact = release;
    int start = release;
    for (const auto& contact : action.contacts) {
        const int cell = UnitCell(before, contact.unit);
        if (!BoardCell(cell)) continue;
        AddEffect(play, graphic, contact.unit, cell, start, true);
        const int impact = start + impactOffset;
        play.contacts.push_back({.unit = contact.unit, .cell = cell, .direction = play.direction,
            .pose = CharacterAnimation_Cast, .start = play.travel, .launch = start, .impact = impact,
            .end = impact, .hit = contact.hit, .source = contact.source >= 0 ? contact.source : action.unit,
            .attackPose = false});
        RememberHitCell(play, cell);
        play.impact = impact;
        start += 180;
    }
    play.focusContacts = !play.contacts.empty();
    play.cameraLead = release;
    play.duration = std::max(play.duration, play.impact + kMagicHitHold);
}

int MonWindGraphic(const Effect& effect)
{
    const int tier = LevelTier(SkillLevel(effect));
    return tier >= 0 ? 110044 + tier : 111011;
}

void PrepareMonWind(ViewPlayback& play, const Snapshot& before, const Action& action, int release)
{
    AddEffect(play, CasterGraphic(action), action.unit, play.endCell, play.travel, false);
    const int graphic = MonWindGraphic(action);
    const int launchSound = graphic == 111011 || graphic == 110044 ? 269 : 268;
    const int hitSound = graphic == 110046 || graphic == 110047 ? 268 : 269;
    play.impact = release;
    int depart = release;
    for (const auto& contact : action.contacts) {
        const int cell = UnitCell(before, contact.unit);
        if (!BoardCell(cell) || !BoardCell(play.endCell)) continue;
        const auto offset = UnitCenterOffset(before, contact.unit);
        const auto flight = CellPoint(play.endCell) + UnitCenterOffset(before, action.unit) - (CellPoint(cell) + offset);
        const int travel = std::clamp(static_cast<int>(std::ceil(std::hypot(flight.x, flight.y) / 10.0f)) * 16, 100, 440);
        const int impact = depart + travel;
        if (AddEffect(play, graphic, -1, cell, depart, true, flight, travel) > 0) {
            auto& effect = play.effects.back();
            effect.duration = travel + (contact.hit ? 0 : 240);
            effect.loop = true;
            effect.offset = offset;
            play.duration = std::max(play.duration, depart + effect.duration);
        }
        play.sounds.push_back({launchSound, play.endCell, depart});
        if (contact.rebirthGuard) {
            play.effects.push_back({.graphic = 22459, .unit = contact.unit, .cell = cell,
                .start = impact, .duration = kReactionTime, .offset = {0.0f, -24.0f}, .floating = true});
            play.duration = std::max(play.duration, impact + kReactionTime);
        }
        play.contacts.push_back({.unit = contact.unit, .cell = cell, .direction = play.direction,
            .pose = CharacterAnimation_Cast, .start = play.travel, .launch = depart, .impact = impact,
            .end = impact, .sound = contact.hit || contact.rebirthGuard ? hitSound : 0, .hit = contact.hit,
            .source = contact.source >= 0 ? contact.source : action.unit, .damagePose = false, .attackPose = false,
            .rebirthGuard = contact.rebirthGuard});
        RememberHitCell(play, cell);
        play.impact = impact;
        depart = impact + 100;
    }
    for (const int id : action.recalledPets) RememberHitCell(play, UnitCell(before, id));
    play.focusContacts = !play.hitCells.empty();
    play.cameraLead = release;
    play.duration = std::max(play.duration, play.impact + kMagicHitHold);
}

const sora::Recipe* SoraRecipeForAction(const Snapshot& before, const Action& action)
{
    std::bitset<kBattleSlots> recipients;
    for (const auto& contact : action.contacts) {
        const int unit = ContactTarget(contact);
        if (unit>=0 && unit<kBattleSlots && BoardCell(UnitCell(before,unit))) recipients.set(static_cast<std::size_t>(unit));
    }
    if (recipients.none() && action.aim!=Aim::Ground && action.target>=0 && action.target<kBattleSlots
        && BoardCell(UnitCell(before,action.target))) recipients.set(static_cast<std::size_t>(action.target));
    return sora::FindRecipe(action.tech,static_cast<int>(recipients.count()));
}

void PrepareMagic(ViewPlayback& play, const Snapshot& before, const Unit* actor, const Action& action,
    int command, int graphic)
{
    const auto* cast = actor ? Animation(actor->graphic, play.direction, CharacterAnimation_Cast, false) : nullptr;
    const int marker = AnimationMark(cast, true);
    const bool releaseCast = action.phase == Phase::Release;
    const int originalWindup = releaseCast ? 0 : (marker >= 0 ? marker : 220);
    // 释放帧很短的魔法给镜头留出一拍，同时把施法动作标记对齐到效果发出时刻。
    const auto* sourceRecipe = SoraRecipeForAction(before,action);
    const int windup = std::max({originalWindup, kMagicWindupMinimum, sourceRecipe ? sourceRecipe->windup : 0});
    const int release = play.travel + windup;
    play.pose = CharacterAnimation_Cast;
    play.poseOffset = (releaseCast ? std::max(0, marker) : 0) - (windup - originalWindup);
    play.rate = 0.65f;
    play.simultaneous = true;
    play.duration = std::max(play.duration, play.travel + Duration(cast) - play.poseOffset);
    if (action.command == kDeathCommand) {
        PrepareDeathMagic(play, before, action, release);
        return;
    }
    if (action.command == kMonWindCommand) {
        PrepareMonWind(play, before, action, release);
        return;
    }
    if (action.command == kAcidCommand) {
        play.impact = release;
        play.acidWaterUntil = release;
        const int casterEffect = AddEffect(play, CasterGraphic(action), action.unit, play.endCell, play.travel, false);
        if (casterEffect > 0) {
            const int duration = std::min(casterEffect, release - play.travel);
            play.effects.back().duration = duration;
            play.acidWaterUntil = play.travel + duration;
        }
        int contactAt = release;
        for (const auto& contact : action.contacts) {
            const int cell = UnitCell(before, contact.unit);
            if (!BoardCell(cell)) continue;
            if (contact.hit && AddEffect(play, 110074, contact.unit, cell, contactAt, true) > 0) {
                play.effects.back().offset.y = -23.0f;
            }
            play.contacts.push_back({.unit = contact.unit, .cell = cell, .direction = play.direction,
                .pose = CharacterAnimation_Cast, .start = play.travel, .launch = release, .impact = contactAt,
                .end = contactAt, .hit = contact.hit, .source = action.unit, .damagePose = false, .attackPose = false,
                .acidGuard = contact.acidGuard, .acidWear = contact.acidWear});
            RememberHitCell(play, cell);
            play.impact = contactAt;
            contactAt += 180;
        }
        play.focusContacts = !play.contacts.empty();
        play.cameraLead = release;
        play.duration = std::max(play.duration, play.impact + kMagicHitHold);
        return;
    }
    if (action.command == kBarrierCommand) {
        play.impact = release;
        AddEffect(play, CasterGraphic(action), action.unit, play.endCell, play.travel, false);
        if (action.barrierSide) {
            for (const auto& unit : before.units) {
                if (unit.enemy != (*action.barrierSide == 1) || unit.escaped
                    || unit.graphic <= 0 || !BoardCell(unit.cell)) continue;
                AddEffect(play, kBarrierGraphic, unit.id, unit.cell, release, true);
                RememberHitCell(play, unit.cell);
            }
        }
        play.sounds.push_back({MarkSound(cast, marker), play.endCell, release});
        play.duration = std::max(play.duration, release + kMagicHitHold);
        return;
    }
    if (UsesEarthquakeVisual(action)) {
        play.simultaneous = false;
        int impact = release;
        int groundGraphic = 110006;
        for (const auto& contact : action.contacts) {
            const auto* target = FindUnit(before, contact.unit);
            if (!contact.hit || target == nullptr || !BoardCell(target->cell)) continue;

            AddEffect(play, groundGraphic, -1, target->cell, impact, false);
            groundGraphic = groundGraphic == 110006 ? 110007 : 110006;
            play.contacts.push_back({.unit = contact.unit, .cell = target->cell, .direction = play.direction,
                .pose = CharacterAnimation_Cast, .start = play.travel, .launch = release, .impact = impact,
                .end = impact, .hit = true, .attackPose = false});
            RememberHitCell(play, target->cell);
            play.impact = impact;
            impact += kEarthquakeContactGap;
        }
        if (!play.contacts.empty()) {
            play.sounds.push_back({5, -1, release});
            play.sounds.push_back({262, -1, release});
            play.sounds.push_back({263, -1, impact});
            play.cameraLead = release - kCameraLeadTime;
            play.duration = std::max(play.duration, play.impact + kMagicHitHold);
        }
        return;
    }
    if (action.command == 58) {
        play.impact = release;
        if (play.after.elementField && play.after.elementField->until > play.after.now) {
            play.sounds.push_back({275, kBattleCenterCell, release});
        }
        play.duration = std::max(play.duration, release + kMagicHitHold);
        return;
    }
    if (action.command == 59) {
        AddEffect(play, CasterGraphic(action), action.unit, play.endCell, play.travel, false);
        // 原受术效果先于成功结果，抵抗时也播放这一段。
        play.impact = release;
        const int mark = AnimationMark(Animation(graphic, YobiDirection_UpLeft, CharacterAnimation_Stand));
        for (const auto& contact : action.contacts) {
            const auto* recipient = FindUnit(before, contact.unit);
            if (!recipient || !BoardCell(recipient->cell)) continue;
            AddEffect(play, graphic, recipient->id, recipient->cell, release, false);
            if (contact.hit) play.impact = release + std::max(0, mark);
            RememberHitCell(play, recipient->cell);
        }
        play.duration = std::max(play.duration, play.impact + kMagicHitHold);
        return;
    }
    if (action.command == kMagicMissileCommand) {
        AddEffect(play, CasterGraphic(action), action.unit, play.endCell, play.travel, false);
        if (IsMissileLine(action) && BoardCell(action.origin) && action.direction >= 0
            && action.direction <= 8 && action.direction != 4) {
            play.sounds.push_back({MarkSound(cast, marker), action.origin, release});
            PrepareMissileLine(play, before, action, release);
            return;
        }
        play.impact = release;
        const int projectile = SkillLevel(action) < 12 ? 114177 : 114196;
        for (const auto& contact : action.contacts) {
            const int recipient = ContactTarget(contact);
            const int cell = UnitCell(before, recipient);
            if (!BoardCell(cell) || !BoardCell(play.endCell)) continue;

            const auto offset = UnitCenterOffset(before, recipient);
            const auto flight = CellPoint(play.endCell) + UnitCenterOffset(before, action.unit) - (CellPoint(cell) + offset);
            const auto distance = std::hypot(flight.x, flight.y);
            const int flightTime = std::max(80, static_cast<int>(std::ceil(distance / 10.0f)) * 16);
            if (AddEffect(play, projectile, -1, cell, release, true, flight, flightTime) > 0) {
                auto& effect = play.effects.back();
                effect.duration = flightTime;
                effect.loop = true;
                effect.offset = offset;
                effect.flightArc = std::clamp(distance * 0.08f, 6.0f, 30.0f);
            }
            const int impact = release + flightTime;
            const bool damaged = contact.hit && contact.reaction == Reaction::None;
            if (damaged) AddEffect(play, 110477, recipient, cell, impact, true);
            const ViewContact visual {.unit = contact.unit, .cell = cell, .direction = play.direction,
                .pose = CharacterAnimation_Cast, .start = play.travel, .launch = release, .impact = impact,
                .end = impact, .sound = damaged ? 255 : 0, .hit = contact.hit, .attackPose = false};
            play.impact = std::max(play.impact, AddContact(play, before, contact, visual, true));
            play.cameraLead = std::max(release, impact - kCameraLeadTime);
        }
        if (!play.contacts.empty()) {
            play.sounds.push_back({MarkSound(cast, marker), play.endCell, release});
            play.focusContacts = true;
        }
        play.duration = std::max(play.duration, play.impact + kMagicHitHold);
        return;
    }
    const bool recoverySpell = action.command == 57;
    if (releaseCast || action.command == 45 || action.command == 46 || action.command == 47
        || (action.command < 0 && graphic > 0) || recoverySpell || IsStatusSpell(action) || IsProtectionSpell(action)) {
        AddEffect(play, CasterGraphic(action), action.unit, play.endCell, play.travel, false);
    }
    if (IsStatusSpell(action)) {
        PrepareStatusMagic(play, before, action, release, graphic);
        return;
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
    const bool healing = IsHealing(action);
    const bool protectionSpell = IsProtectionSpell(action);
    const bool native = action.command == 45 || action.command == 46 || action.command == 47
        || (action.command < 0 && graphic > 0) || recoverySpell || protectionSpell;
    const bool recorded = native && !action.contacts.empty();
    const auto* effect = Animation(graphic, 0, CharacterAnimation_Stand);
    const int effectMark = AnimationMark(effect);
    play.impact = release + (sourceRecipe && sourceRecipe->impactDelay > 0 ? sourceRecipe->impactDelay
        : flightMs > 0 ? flightMs : std::max(0, effectMark));
    const int showCaster = std::min(60, windup / 3);
    play.cameraLead = std::max(play.travel + showCaster, std::min(release, play.impact - kCameraLeadTime));
    const int sound = flightMs > 0 ? (graphic >= 0x1ADD9 ? 0x83 : 0x107)
        : (effectMark >= 0 ? MarkSound(effect, effectMark) : 0x84);
    if (std::ranges::any_of(action.contacts, HasSpecialContact)) {
        const int initialImpact = play.impact;
        int cursor = initialImpact;
        int guardSettled = play.travel;
        for (const auto& contact : action.contacts) {
            const int recipient = ContactTarget(contact);
            const int cell = UnitCell(before, recipient);
            if (!BoardCell(cell)) continue;
            cursor = std::max(cursor, GuardReady(contact, guardSettled));
            const int start = release + cursor - initialImpact;
            AddEffect(play, graphic, recipient, cell, start, healing || recoverySpell || flightMs > 0, flight, flightMs);
            const ViewContact visual {contact.unit, cell, play.direction, CharacterAnimation_Cast,
                play.travel, start, cursor, cursor, sound, contact.hit};
            const int impact = AddContact(play, before, contact, visual, true);
            play.impact = std::max(play.impact, impact);
            if (HasGuard(contact)) guardSettled = ContactSettled(play, impact);
            if (contact.reaction == Reaction::Reflect || HasGuard(contact)) cursor = std::max(guardSettled, impact) + 80;
        }
        play.duration = std::max(play.duration, play.impact + kMagicHitHold);
        return;
    }
    int primaryCell = -1;
    const bool groundTarget = action.aim == Aim::Ground;
    for (const auto& unit : play.after.units) {
        const auto* prior = FindUnit(before, unit.id);
        if (prior == nullptr) {
            continue;
        }
        const auto contact = std::ranges::find(action.contacts, unit.id, &Contact::unit);
        const bool changed = healing ? unit.hp > prior->hp : unit.hp < prior->hp;
        if (recoverySpell ? contact == action.contacts.end() || !contact->hit
            : recorded ? contact == action.contacts.end() : protectionSpell || !changed) {
            continue;
        }
        AddEffect(play, graphic, unit.id, prior->cell, release, healing || recoverySpell || flightMs > 0, flight, flightMs);
        RememberHitCell(play, prior->cell);
        if (recorded && !healing && !recoverySpell && !protectionSpell && contact->hit) {
            play.contacts.push_back({unit.id, prior->cell, play.direction, CharacterAnimation_Cast,
                play.travel, release, play.impact, play.impact, 0, true});
        }
        if (!groundTarget && unit.id == action.target) {
            primaryCell = prior->cell;
        }
    }
    if (!play.hitCells.empty() && BoardCell(play.targetCell)) {
        const auto preferred = std::ranges::min_element(play.hitCells, {}, [&](int cell) {
            const auto delta = CellPoint(cell) - CellPoint(play.targetCell);
            return cell == primaryCell ? -1.0f : delta.x * delta.x + delta.y * delta.y;
        });
        std::rotate(play.hitCells.begin(), preferred, preferred + 1);
    }
    if (!recoverySpell && play.hitCells.empty() && BoardCell(play.targetCell) && (!native || action.aim == Aim::Ground)) {
        AddEffect(play, graphic, -1, play.targetCell, release, healing || flightMs > 0, flight, flightMs);
        RememberHitCell(play, play.targetCell);
    }
    if (!healing && !recoverySpell) {
        play.contacts.push_back({-1, play.targetCell, play.direction, CharacterAnimation_Cast,
            play.travel, release, play.impact, play.impact, sound, true});
    }
    play.duration = std::max(play.duration, play.impact + kMagicHitHold);
}

// 原法术只替换可见的主体效果；护卫、反射、吸收、无效及 HP 时点仍由已有接触链决定。
void PrepareSoraPresentation(ViewPlayback& play, const Snapshot& before, const Action& action, int graphic)
{
    const auto* recipe = SoraRecipeForAction(before,action);
    if (!recipe || !BoardCell(play.endCell)) return;
    struct Anchor { int unit, cell, impact; bool middle; };
    std::vector<Anchor> anchors;
    for (const auto& contact : play.contacts) {
        if (contact.equipBreakPrimary) continue;
        const int cell = BoardCell(contact.cell) ? contact.cell : UnitCell(before, contact.unit);
        if (!BoardCell(cell)) continue;
        if (std::ranges::none_of(anchors, [&](const Anchor& anchor) {
            return anchor.unit == contact.unit && anchor.cell == cell && anchor.impact == contact.impact;
        })) anchors.push_back({contact.unit, cell, contact.impact, false});
    }
    if (recipe->native && !action.contacts.empty()) {
        std::vector<Anchor> nativeAnchors;
        for (const auto& contact : action.contacts) {
            const int unit = ContactTarget(contact);
            const auto found = std::ranges::find(anchors,unit,&Anchor::unit);
            const int cell = found!=anchors.end() ? found->cell : UnitCell(before,unit);
            if (!BoardCell(cell) || unit<0 || unit>=kBattleSlots) continue;
            if (std::ranges::none_of(nativeAnchors,[unit](const Anchor& anchor) { return anchor.unit==unit; }))
                nativeAnchors.push_back({unit,cell,found!=anchors.end() ? found->impact : play.impact,false});
        }
        if (!nativeAnchors.empty()) anchors = std::move(nativeAnchors);
    }
    if (anchors.empty()) {
        for (const auto& effect : play.effects) {
            if (graphic > 0 && effect.graphic == graphic && BoardCell(effect.cell))
                anchors.push_back({effect.unit, effect.cell, play.impact, effect.middle});
        }
    }
    if (anchors.empty() && BoardCell(play.targetCell)) anchors.push_back({-1, play.targetCell, play.impact, false});
    if (anchors.empty() || anchors.size() > static_cast<std::size_t>(kBattleSlots) * 16) return;
    if (recipe->native && !recipe->recipientImpacts.empty()) {
        const int baseImpact = std::ranges::min(anchors,{},&Anchor::impact).impact;
        for (std::size_t index=0; index<anchors.size() && index<recipe->recipientImpacts.size(); ++index) {
            auto& anchor = anchors[index];
            if (std::ranges::any_of(play.contacts,[&](const ViewContact& contact) {
                return contact.unit==anchor.unit && (contact.cover || contact.counter);
            })) continue;
            const int wanted = baseImpact + recipe->recipientImpacts[index]-recipe->impactDelay;
            const int shift = wanted-anchor.impact;
            for (auto& contact : play.contacts) if (contact.unit==anchor.unit) {
                contact.impact += shift; contact.end += shift;
            }
            anchor.impact = wanted;
        }
        for (const auto& anchor : anchors) play.impact = std::max(play.impact,anchor.impact);
    }
    std::size_t plannedTracks = 0;
    for (int trackIndex : recipe->tracks) {
        if (const auto* track = sora::FindTrack(trackIndex))
            plannedTracks += track->scope == sora::Scope::Target ? anchors.size() : 1;
        if (plannedTracks > 4096) return; // 保留原效果，拒绝超出本次行动预算的扩张。
    }
    const int casterGraphic = CasterGraphic(action);
    std::erase_if(play.effects, [graphic, casterGraphic](const ViewEffect& effect) {
        return (graphic > 0 && effect.graphic == graphic) || effect.graphic == casterGraphic;
    });
    const auto first = std::ranges::min_element(anchors, {}, &Anchor::impact);
    const int firstImpact = first->impact;
    const int firstCell = first->cell;
    const auto source = CellPoint(play.endCell) + UnitCenterOffset(before, action.unit);
    ViewPoint minimum = CellPoint(firstCell), maximum = minimum;
    for (const auto& anchor : anchors) {
        const auto p = CellPoint(anchor.cell) + UnitCenterOffset(before, anchor.unit);
        minimum = {std::min(minimum.x, p.x), std::min(minimum.y, p.y)};
        maximum = {std::max(maximum.x, p.x), std::max(maximum.y, p.y)};
    }
    const bool global = recipe->presentation == sora::Presentation::Global;
    const auto region = global ? CellPoint(kBattleCenterCell)
        : action.aim == Aim::Ground && BoardCell(play.targetCell) ? CellPoint(play.targetCell)
        : Between(minimum, maximum, 0.5f);
    const float radius = std::max(0.0f, TacticalCircleRadius(action.area, action.radius));
    const float areaWidth = (2.0f + 2.0f * std::numbers::sqrt2_v<float> * radius) * kHalfTileWidth;
    const float areaHeight = (2.0f + 2.0f * std::numbers::sqrt2_v<float> * radius) * kHalfTileHeight;
    const float wantedWidth = global ? 2.0f * kBoardWidth * kHalfTileWidth
        : std::max({96.0f, maximum.x - minimum.x + 96.0f, areaWidth});
    const float wantedHeight = global ? 2.0f * kBoardWidth * kHalfTileHeight
        : std::max({72.0f, maximum.y - minimum.y + 72.0f, areaHeight});
    float naturalWidth = 1.0f, naturalHeight = 1.0f;
    for (int index : recipe->tracks) {
        if (const auto* track = sora::FindTrack(index); track && track->fitArea) {
            const float scale = std::max(track->scale[0], track->scale[1]);
            naturalWidth = std::max(naturalWidth, track->width * scale * std::max(track->scaleX[0], track->scaleX[1])
                + 2.0f * std::max(std::abs(track->from[0]), std::abs(track->to[0])));
            naturalHeight = std::max(naturalHeight, track->height * scale * std::max(track->scaleY[0], track->scaleY[1])
                + 2.0f * std::max(std::abs(track->from[1]), std::abs(track->to[1])));
        }
    }
    const float areaScale = std::clamp(std::max(wantedWidth / naturalWidth, wantedHeight / naturalHeight), 0.75f, 3.0f);
    if (recipe->native) {
        play.soraPlayback = sora::CreateNativePlayback(play.after.lease ^ (play.after.sequence * 0x9e3779b97f4a7c15ull));
        play.soraInput = std::make_shared<sora::NativeInput>();
        const auto* zero = FindUnit(before,0);
        const auto fallback = zero && BoardCell(zero->cell)
            ? CellPoint(zero->cell) + UnitCenterOffset(before,0) : source;
        play.soraInput->fallbackTarget = {fallback.x,fallback.y};
        for (const auto& anchor : anchors) {
            if (anchor.unit<0) continue;
            const auto target = CellPoint(anchor.cell) + UnitCenterOffset(before,anchor.unit);
            if (std::ranges::none_of(play.soraInput->targets,[&](const sora::NativeRecipient& recipient) {
                return recipient.unit == anchor.unit && recipient.point == std::array<float,2>{target.x,target.y};
            })) play.soraInput->targets.push_back({anchor.unit,{target.x,target.y}});
        }
    }
    bool fallbackAssigned = false;
    for (int trackIndex : recipe->tracks) {
        const auto* track = sora::FindTrack(trackIndex);
        if (!track) continue;
        const std::size_t count = track->scope == sora::Scope::Target ? anchors.size() : 1;
        for (std::size_t index = 0; index < count; ++index) {
            const auto& anchor = track->native && track->nativeRecipient>=0
                && static_cast<std::size_t>(track->nativeRecipient)<anchors.size() ? anchors[static_cast<std::size_t>(track->nativeRecipient)]
                : track->scope == sora::Scope::Target ? anchors[index] : *first;
            const int impact = track->scope == sora::Scope::Target ? anchor.impact : firstImpact;
            auto target = CellPoint(anchor.cell) + UnitCenterOffset(before, anchor.unit);
            ViewEffect effect;
            effect.soraTrack = trackIndex;
            effect.soraRecipient = anchor.unit;
            effect.soraScale = track->fitArea ? areaScale : 1.0f;
            effect.graphic = graphic;
            effect.unit = anchor.unit;
            effect.cell = anchor.cell;
            const int originalStart = impact + track->at;
            effect.start = std::max(play.travel, originalStart);
            effect.soraSampleOffset = track->projectile ? 0 : effect.start - originalStart;
            effect.soraSampleDuration = track->projectile ? std::max(1, impact + track->arrival - effect.start) : track->duration;
            effect.duration = effect.soraSampleDuration - effect.soraSampleOffset;
            if (effect.duration <= 0) continue; // 已完全过去的前段不能推迟重放。
            effect.loop = true;
            effect.middle = anchor.middle;
            switch (track->anchor) {
            case sora::Anchor::Caster:
                effect.unit = action.unit; effect.cell = play.endCell; target = source; break;
            case sora::Anchor::Location:
                target = BoardCell(play.targetCell) ? CellPoint(play.targetCell) : region;
                effect.unit = -1; effect.fixedAnchor = target; break;
            case sora::Anchor::Area:
            case sora::Anchor::Screen:
                target = region; effect.unit = -1; effect.fixedAnchor = target; break;
            case sora::Anchor::Center:
                target = CellPoint(kBattleCenterCell); effect.unit = -1; effect.fixedAnchor = target; break;
            case sora::Anchor::Recipients:
                target = {};
                for (const auto& recipient : anchors)
                    target = target + CellPoint(recipient.cell) + UnitCenterOffset(before,recipient.unit);
                target = target * (1.0f/static_cast<float>(anchors.size()));
                effect.unit = -1; effect.fixedAnchor = target; break;
            default: break;
            }
            if (track->beam && action.area.extended && action.area.shape == Shape::Line) {
                ViewPoint beamStart{}, beamEnd{};
                if (BeamSegment(play.endCell, play.targetCell, 0.0f, beamStart, beamEnd)) {
                    target = beamEnd;
                    effect.unit = -1;
                    effect.fixedAnchor = target;
                }
            }
            if (!track->followAnchor) effect.fixedAnchor = target;
            if (track->projectile || track->beam) {
                const auto flight = source - target;
                if (track->projectile) effect.flightTime = effect.duration;
                effect.flightOffset = flight;
                effect.soraDirection = std::atan2(-flight.y, -flight.x) * 180.0 / std::numbers::pi;
            }
            if (!fallbackAssigned && track->layer != sora::Layer::Ground) {
                effect.soraFallback = true;
                fallbackAssigned = true;
            }
            play.duration = std::max(play.duration, effect.start + effect.duration);
            play.effects.push_back(effect);
        }
    }
    for (auto& contact : play.contacts) contact.sound = 0;
    for (const auto& cue : recipe->sounds) {
        const int at = std::max(play.travel, firstImpact + cue.at);
        if (std::ranges::any_of(play.sounds, [&cue, at](const ViewSound& sound) {
            return sound.soraSound == cue.sound && std::abs(sound.at - at) < 80;
        })) continue;
        play.sounds.push_back({0, firstCell, at, cue.sound});
        play.duration = std::max(play.duration, at + 1);
    }
    play.duration = std::max(play.duration,play.impact+kMagicHitHold);
}

void PrepareConcentration(ViewPlayback& play, const Unit* actor, const Action& action)
{
    const auto* cast = actor ? Animation(actor->graphic, play.direction, CharacterAnimation_Cast, false) : nullptr;
    const int level = SkillLevel(action);
    play.pose = CharacterAnimation_Cast;
    play.impact = play.travel + std::max(kMagicWindupMinimum, AnimationMark(cast, true));
    play.sounds.push_back({256, play.endCell, play.impact});
    AddEffect(play, level < 12 ? 110180 + LevelTier(level) : 111017,
        action.unit, play.endCell, play.travel, true);
    play.duration = std::max({play.duration, play.travel + Duration(cast), play.impact + kMagicHitHold});
}

void PrepareLinkAttack(ViewPlayback& play, const Snapshot& before, const Action& action)
{
    // 每人只起手一次。副目标共享本段到达帧，受击数字由已有 ResultTime 汇总。
    play.pose = CharacterAnimation_Stand;
    play.focusContacts = true;
    play.targetCell = action.cell;
    int cursor = play.travel;
    std::array<int, kBattleSlots> strikes;
    strikes.fill(-1);
    for (const auto& contact : action.contacts) {
        const auto* source = FindUnit(before, contact.source);
        const int cell = UnitCell(before, ContactTarget(contact));
        if (!source || !BoardCell(source->cell) || !BoardCell(cell)) continue;
        const bool first = contact.counter || strikes[source->id] < 0;
        const int aim = contact.counter ? cell : action.cell;
        const int dir = Direction(source->cell, aim, play.direction);
        const auto* anime = Animation(source->graphic, dir, CharacterAnimation_Attack, false);
        const int length = std::max(250, Duration(anime));
        const int mark = AnimationMark(anime);
        const int windup = mark < 0 ? length / 2 : mark;
        const int start = first ? cursor : strikes[source->id];
        const int impact = std::max(first ? start + windup : start, GuardReady(contact, start));
        if (first && !contact.counter) strikes[source->id] = impact;
        ViewContact visual{contact.unit, cell, dir, CharacterAnimation_Attack, start, impact, impact,
            first ? start + length : impact, first ? MarkSound(anime, mark) : 0, contact.hit};
        visual.attackPose = first;
        visual.barrierBlocked = contact.barrierBlocked;
        const int finish = AddContact(play, before, contact, visual, false);
        if (first) {
            AddEffect(play, 110153, source->id, source->cell, start, true);
            if (contact.source == action.unit && !contact.counter) play.direction = dir;
        }
        if (contact.hit && contact.reaction == Reaction::None)
            AddEffect(play, HitGraphic(-1, 1), contact.unit, cell, impact, true);
        play.impact = std::max(play.impact, finish);
        cursor = std::max({cursor, visual.end, finish + 70, ContactSettled(play, finish)});
    }
    play.duration = std::max({play.duration, cursor, play.impact + kHitHold});
}

// 原版远程素材的前 16 张是投影，弹体从基图号 + 16 开始，按实际飞行方向选帧。
int WeaponProjectileGraphic(int base, ViewPoint flight)
{
    const auto angle = world::GetVectorAngleDegrees_46F970(-flight.x, -flight.y);
    return base + 16 + (static_cast<int>((angle + 11.25) * (2.0 / 45.0)) + 16) % 16;
}

void PreparePhysicalProjectiles(ViewPlayback& play, const Snapshot& before, const Unit* actor, const Action& action)
{
    // 飞刀乱舞和气功弹共用指令 18，只有 170～184 使用飞刀素材。
    const bool knives = action.command == 18 && action.effectCommand == 400 && IsKnifeVolleyTech(action.tech);
    play.pose = knives ? CharacterAnimation_Throw : CharacterAnimation_Attack;
    play.simultaneous = true;
    if (!action.contacts.empty()) {
        const auto& first = action.contacts.front();
        play.direction = Direction(play.endCell, UnitCell(before, HasGuard(first) ? first.intended : ContactTarget(first)), play.direction);
    }
    const auto* anime = actor ? Animation(actor->graphic, play.direction, play.pose, false) : nullptr;
    if (knives && AnimationMark(anime, true) < 0) {
        play.pose = CharacterAnimation_Attack;
        anime = actor ? Animation(actor->graphic, play.direction, play.pose, false) : nullptr;
    }
    const int length = std::max(250, Duration(anime));
    const int mark = AnimationMark(anime, knives);
    const int launch = play.travel + (mark >= 0 ? mark : length / 2);
    const bool blastWave = action.command == 4000;
    const int level = SkillLevel(action);
    const int graphic = blastWave ? (level < 12 ? 104222 : 111030) : (level < 12 ? 110016 : 111055);
    if (!blastWave || !action.contacts.empty()) {
        const int sound = knives ? MarkSound(anime, mark) : (blastWave ? 268 : 254);
        play.sounds.push_back({sound, play.endCell, launch});
    }
    int firstImpact = std::numeric_limits<int>::max();
    // 同一个攻击帧向全部实际受体发射，分别按飞行距离抵达。
    const bool special = std::ranges::any_of(action.contacts, HasSpecialContact);
    int previousImpact = launch;
    int guardSettled = play.travel;
    for (const auto& contact : action.contacts) {
        const int cell = UnitCell(before, ContactTarget(contact));
        if (!BoardCell(cell) || !BoardCell(play.endCell)) {
            continue;
        }
        const auto offset = GuardOffset(before, play, contact, cell, UnitCell(before, contact.intended))
            + UnitCenterOffset(before, ContactTarget(contact));
        const auto flight = CellPoint(play.endCell) + UnitCenterOffset(before, action.unit) - (CellPoint(cell) + offset);
        const int flightTime = std::max(16, static_cast<int>(std::ceil(std::hypot(flight.x, flight.y) / 10.0f)) * 16);
        int projectile = knives ? WeaponProjectileGraphic(22090, flight) : graphic;
        if (blastWave) {
            const auto angle = world::GetVectorAngleDegrees_46F970(-flight.x, -flight.y);
            projectile += (static_cast<int>((angle + 11.25) * (2.0 / 45.0)) + 16) % 16;
        }
        const int impact = special ? std::max({previousImpact, launch + flightTime, GuardReady(contact, guardSettled)})
            : launch + flightTime;
        const int depart = impact - flightTime;
        if (AddEffect(play, projectile, -1, cell, depart, !blastWave && !knives, flight, flightTime) > 0) {
            auto& effect = play.effects.back();
            effect.duration = flightTime;
            effect.loop = true;
            effect.offset = offset;
        }
        firstImpact = std::min(firstImpact, impact);
        ViewContact visual {contact.unit, cell, play.direction, play.pose, play.travel, depart, impact,
            play.travel + length, 0, contact.hit};
        if (knives) visual.hitSound = 141;
        if (special) {
            previousImpact = AddContact(play, before, contact, visual, false);
            if (HasGuard(contact)) guardSettled = ContactSettled(play, previousImpact);
        } else {
            play.contacts.push_back(visual);
            RememberHitCell(play, cell);
        }
        if (contact.hit && contact.reaction == Reaction::None) {
            AddEffect(play, HitGraphic(-1, level), contact.unit, cell, impact, true);
        }
        play.impact = std::max(play.impact, special ? previousImpact : impact);
    }
    if (!play.contacts.empty()) {
        play.cameraLead = std::max(play.travel, firstImpact - kCameraLeadTime);
    }
    play.impact = std::max(play.impact, launch);
    play.duration = std::max({play.duration, play.travel + length, play.impact + kHitHold});
}

void AddThrownFlight(ViewPlayback& play, int graphic, ViewPoint from, int cell, ViewPoint offset,
    int start, int length)
{
    if (length > 0 && AddEffect(play, graphic, -1, cell, start, true,
        from - (CellPoint(cell) + offset), length) > 0) {
        auto& effect = play.effects.back();
        effect.duration = length;
        effect.loop = true;
        effect.offset = offset;
    }
}

int ThrownTravel(ViewPoint delta)
{
    return std::max(80, static_cast<int>(std::ceil(std::hypot(delta.x, delta.y) / 10.0f)) * 16);
}

void PrepareThrownWeapon(ViewPlayback& play, const Snapshot& before, const Unit* actor, const Action& action)
{
    if (!BoardCell(play.endCell)) return;
    const bool cycle = action.command == kKarmaCycleCommand;
    const bool knife = action.knifePct > 0;
    const int graphic = cycle ? 111141 : 103000;
    const int level = std::clamp(action.level, 1, 15) - 1;
    const int hitGraphic = cycle ? 111136 + level / 3 : (level >= 12 ? 111028 : level >= 9 ? 110014 : -1);
    int pose = CharacterAnimation_Throw;
    const auto* anime = actor ? Animation(actor->graphic, play.direction, pose, false) : nullptr;
    int mark = AnimationMark(anime, true);
    if (mark < 0) {
        pose = CharacterAnimation_Attack;
        anime = actor ? Animation(actor->graphic, play.direction, pose, false) : nullptr;
        mark = AnimationMark(anime, true);
    }
    const int length = std::max(250, Duration(anime));
    const int launch = play.travel + (mark >= 0 ? mark : length / 2);
    play.sounds.push_back({MarkSound(anime, mark), play.endCell, launch});
    play.pose = pose;

    const auto cellOf = [&](int unit) { return unit == action.unit ? play.endCell : UnitCell(before, unit); };
    int cursor = launch;
    int flightCell = play.endCell;
    ViewPoint flightOffset = knife ? UnitCenterOffset(before, action.unit) : ViewPoint{};
    bool thrown = false;
    for (const auto& contact : action.contacts) {
        const int cell = cellOf(ContactTarget(contact));
        if (!BoardCell(cell)) continue;
        const int intended = cellOf(contact.intended);
        int impact = cursor;
        if (contact.counter) {
            const auto* source = FindUnit(before, contact.source);
            const int sourceCell = cellOf(contact.source);
            const int direction = Direction(sourceCell, HasGuard(contact) ? intended : cell, play.direction);
            const auto* attack = source ? Animation(source->graphic, direction, CharacterAnimation_Attack, false) : nullptr;
            const int attackLength = std::max(250, Duration(attack));
            const int attackMark = AnimationMark(attack);
            const int windup = attackMark >= 0 ? attackMark : attackLength / 2;
            const int start = std::max(cursor, GuardReady(contact, cursor) - windup);
            const int strike = start + windup;
            const ViewContact visual {contact.unit, cell, direction, CharacterAnimation_Attack, start, strike, strike,
                start + attackLength, MarkSound(attack, attackMark), contact.hit};
            impact = AddContact(play, before, contact, visual, false, intended);
            if (source) AddEffect(play, 110153, source->id, sourceCell, strike, true);
            if (contact.hit && contact.reaction == Reaction::None) {
                AddEffect(play, HitGraphic(-1, level), contact.unit, cell, strike, true);
            }
            const int resume = std::max({start + attackLength, impact + 80, ContactSettled(play, impact)});
            if (thrown && !knife) {
                AddThrownFlight(play, graphic, CellPoint(flightCell) + flightOffset,
                    flightCell, flightOffset, cursor, resume - cursor);
            }
            cursor = resume;
        } else {
            const auto from = CellPoint(flightCell) + flightOffset;
            const auto offset = GuardOffset(before, play, contact, cell, intended)
                + (knife ? UnitCenterOffset(before, ContactTarget(contact)) : ViewPoint{});
            const auto flight = from - (CellPoint(cell) + offset);
            const int travel = ThrownTravel(flight);
            const int arrival = std::max(cursor + travel, GuardReady(contact, cursor));
            AddThrownFlight(play, knife ? WeaponProjectileGraphic(22090, flight) : graphic,
                from, cell, offset, cursor, arrival - cursor);
            const bool throwsNow = !thrown && !contact.returning;
            ViewContact visual {contact.unit, cell, play.direction, pose, throwsNow ? play.travel : cursor,
                cursor, arrival, throwsNow ? play.travel + length : arrival, 0, contact.hit};
            visual.attackPose = throwsNow;
            visual.hitSound = knife ? 141 : 143;
            impact = AddContact(play, before, contact, visual, false, intended);
            if (contact.hit && contact.reaction == Reaction::None) {
                if (knife) AddEffect(play, HitGraphic(-1, level), contact.unit, cell, arrival, true);
                else {
                    if (hitGraphic > 0) AddEffect(play, hitGraphic, contact.unit, cell, arrival, true);
                    if (!cycle) AddEffect(play, 110476, contact.unit, cell, arrival, true);
                }
            }
            cursor = knife && !HasGuard(contact) ? impact : std::max(impact + 80, ContactSettled(play, impact));
            flightCell = cell;
            flightOffset = offset;
            if (!knife) AddThrownFlight(play, graphic, CellPoint(cell) + offset, cell, offset, arrival, cursor - arrival);
            thrown = true;
        }
        play.impact = std::max(play.impact, impact);
    }
    if (thrown && !knife) {
        const auto from = CellPoint(flightCell) + flightOffset;
        const auto delta = CellPoint(play.endCell) - from;
        if (std::hypot(delta.x, delta.y) > 1.0f) {
            const int travel = ThrownTravel(delta);
            AddThrownFlight(play, graphic, from, play.endCell, {}, cursor, travel);
            cursor += travel;
        }
    }
    play.focusContacts = true;
    if (!play.contacts.empty()) play.cameraLead = std::max(0, play.contacts.front().impact - kCameraLeadTime);
    play.duration = std::max({play.duration, play.travel + length, cursor, play.impact + kHitHold});
}

void PreparePhysical(ViewPlayback& play, const Snapshot& before, const Unit* actor, const Action& action)
{
    auto contacts = action.contacts;
    const int physical = PhysicalVisual(action);
    const bool equipBreak = action.command == kEquipBreakCommand;
    const bool taunt = physical == BattleSkill_Taunt;
    const bool steal = action.command == kStealCommand;
    const bool resource = IsResourceAttack(action.command);
    if (!resource && !steal && !equipBreak && !taunt && contacts.empty()
        && physical != kWattackCommand && action.command != 27 && action.command != 4003) {
        for (const auto& unit : play.after.units) {
            const auto* prior = FindUnit(before, unit.id);
            if (prior != nullptr && unit.id != action.unit && unit.hp < prior->hp) {
                const auto at = unit.id == action.target ? contacts.begin() : contacts.end();
                contacts.insert(at, Contact{unit.id, true});
            }
        }
    }
    if (!resource && !steal && !equipBreak && !taunt && contacts.empty()
        && physical != kWattackCommand && BoardCell(play.targetCell)) {
        const auto* target = FindUnit(before, action.target);
        contacts.push_back({target ? target->id : -1, false});
    }
    int cursor = play.travel;
    if (resource && std::ranges::any_of(contacts, [](const Contact& contact) { return !contact.counter; })) {
        AddEffect(play, physical == BattleSkill_EnergyDrain ? 22343 : 22342,
            action.target, play.targetCell, cursor, false);
    }
    play.pose = physical == kWattackCommand || equipBreak ? CharacterAnimation_Stand : CharacterAnimation_Attack;
    if (actor != nullptr && (action.command == 16 || action.command == 17
        || physical == BattleSkill_ContinuationAttack || physical == BattleSkill_Parameter_DoubleEdgedBlade
        || physical == BattleSkill_Parameter_AllOrNothing)
        && (action.phase != Phase::Release || action.prepare != Preparation::Physical)) {
        play.pose = CharacterAnimation_BeginRun;
        cursor += Duration(Animation(actor->graphic, play.direction, play.pose, false));
    }
    if (taunt && actor != nullptr) {
        const int level = SkillLevel(action);
        const int band = std::min(4, cg::yobi::detail::GetBattleValueBand_43BF00(level + 1));
        cursor += AddEffect(play, level < 12 ? 110133 : 111029, action.unit, play.endCell, cursor, true);
        cursor += AddEffect(play, 0x1B1E0 + band, action.unit, play.endCell, cursor, true);
    }
    if (steal) {
        play.pose = CharacterAnimation_Stand;
        if (physical == BattleSkill_ShadowHand) {
            const int level = SkillLevel(action);
            const int band = cg::yobi::detail::GetBattleValueBand_43BF00(level + 1);
            const int tier = LevelTier(level);
            cursor += AddEffect(play, tier >= 0 ? 110100 + tier : 111016, action.unit, play.endCell, cursor, true);
            cursor += AddEffect(play, 0x1B210 + band, action.unit, play.endCell, cursor, true);
        }
        if (BoardCell(play.endCell) && BoardCell(play.targetCell)) {
            const auto toward = CellPoint(play.targetCell) - CellPoint(play.endCell);
            constexpr int dash = 16 * kAnimationTick;
            auto& motion = play.steal.emplace(ViewSteal{toward * 0.35f, cursor, cursor + dash, cursor + 2 * dash});
            play.sounds.push_back({110, play.endCell, motion.start});
            play.sounds.push_back({110, play.endCell, motion.reach});
            cursor = motion.finish;
        }
    }
    const bool finishCombo = play.after.sixSeatRules && action.command == 16 && action.effectCommand == 0
        && actor && IsBattleCharacter(*actor);
    // 一次横扫、喷吐等只播一次出手。出现代挡、反击或反射时，保持服务器给出的接触顺序。
    const bool speciesArea = action.kind == Kind::Attack && actor && actor->speciesShape
        && contacts.size() > 1 && contacts.front().unit == action.target && play.contacts.empty()
        && std::ranges::none_of(contacts, [&](const Contact& hit) {
            return HasSpecialContact(hit) || hit.linked || hit.oathGuard || hit.barrierBlocked
                || (hit.source >= 0 && hit.source != action.unit);
        });
    bool targetPushed = false;
    int primaryImpact = -1;
    for (const auto& contact : contacts) {
        const bool equipBreakPrimary = equipBreak && IsEquipBreakPrimary(action, contact);
        if (equipBreak && !contact.counter && (!equipBreakPrimary || primaryImpact >= 0)) continue;
        const int recipient = ContactTarget(contact);
        const auto* attacker = contact.source < 0 || contact.source == action.unit ? actor : FindUnit(before, contact.source);
        const int sourceCell = attacker && attacker->id != action.unit
            ? (action.push && action.push->unit == attacker->id && targetPushed ? action.push->to : attacker->cell)
            : play.endCell;
        const int priorCell = recipient == action.unit ? play.endCell : UnitCell(before, recipient);
        const bool pushedUnit = action.push && action.push->unit == recipient;
        const int cell = pushedUnit && targetPushed ? action.push->to
            : (BoardCell(priorCell) ? priorCell : play.targetCell);
        const int intendedCell = action.push && targetPushed && action.push->unit == contact.intended
            ? action.push->to : UnitCell(before, contact.intended);
        targetPushed = targetPushed || (!finishCombo && !equipBreakPrimary && pushedUnit && contact.hit
            && contact.reaction == Reaction::None);
        const int approachCell = HasGuard(contact) ? intendedCell : cell;
        const int direction = Direction(sourceCell, approachCell, play.direction);
        const bool linked = contact.linked;
        const bool secondary = speciesArea && !play.contacts.empty() && contact.unit != action.target;
        const bool speciesShot = !secondary && action.kind == Kind::Attack && attacker && attacker->id == action.unit
            && attacker->speciesProjectile && !contact.counter && !linked;
        const bool projectile = !contact.counter
            && (speciesShot || action.command == 24 || (action.command < 0 && physical == BattleSkill_RandomShot));
        // 原弓动作 18 使用攻击姿势。播放率 33 表示每帧持续原时长的 33%。
        const int pose = CharacterAnimation_Attack;
        const auto* anime = attacker && !linked ? Animation(attacker->graphic, direction, pose, false) : nullptr;
        const float speed = projectile && !speciesShot ? 100.0f / 33.0f : 1.0f;
        const int length = std::max(projectile ? 100 : 250, static_cast<int>(std::ceil(Duration(anime) / speed)));
        const int mark = AnimationMark(anime, projectile);
        const int windup = mark >= 0 ? static_cast<int>(std::lround(mark / speed)) : length / 2;
        const int start = secondary ? play.contacts.front().start : linked ? (primaryImpact >= 0 ? primaryImpact : cursor)
            : std::max(cursor, GuardReady(contact, cursor) - windup);
        // 按原动作 209，在首目标受击后退时播放追击。
        const int launch = secondary ? play.contacts.front().launch
            : linked ? std::max(start + kLinkedImpactDelay, GuardReady(contact, start)) : start + windup;
        int impact = secondary ? play.contacts.front().impact : launch;
        if (linked && primaryImpact >= 0 && BoardCell(play.targetCell) && BoardCell(approachCell)) {
            const auto recoil = (CellPoint(approachCell) - CellPoint(play.targetCell)) * 0.42f;
            play.linkedStrike = ViewLinkedStrike{action.target, start, impact, recoil};
            play.focusContacts = true;
        }
        if (projectile && BoardCell(cell) && BoardCell(sourceCell)) {
            const auto offset = GuardOffset(before, play, contact, cell, intendedCell) + UnitCenterOffset(before, recipient);
            const auto flight = CellPoint(sourceCell) + (attacker ? UnitCenterOffset(attacker->size) : ViewPoint{})
                - (CellPoint(cell) + offset);
            const int flightTime = static_cast<int>(std::ceil(std::hypot(flight.x, flight.y) / 10.0f)) * 16;
            if (AddEffect(play, WeaponProjectileGraphic(22050, flight), -1, cell, launch, false, flight, flightTime) > 0) {
                play.effects.back().duration = flightTime;
                play.effects.back().offset = offset;
            }
            impact += flightTime;
        }
        const int end = secondary ? play.contacts.front().end : linked ? impact : std::max(start + length, impact);
        ViewContact visual {contact.unit, cell, direction, pose, start, launch, impact, end,
            MarkSound(anime, mark), contact.hit, speed};
        if (projectile) visual.hitSound = 142;
        visual.ailment = contact.ailment;
        visual.attackPose = !linked && !secondary;
        if (secondary) visual.sound = 0;
        if (physical == kWattackCommand && primaryImpact < 0 && !contact.counter && !linked
            && (recipient == action.target || contact.intended == action.target)) {
            primaryImpact = impact;
        }
        if (equipBreakPrimary) {
            if (!BoardCell(priorCell)) continue;
            primaryImpact = impact;
            play.direction = direction;
            visual.source = action.unit;
            visual.damagePose = false;
            visual.equipBreakPrimary = true;
            visual.equipBreak = contact.equipBreak;
            play.contacts.push_back(visual);
            RememberHitCell(play, cell);
            play.focusContacts = true;
        } else if (linked || HasSpecialContact(contact)) {
            impact = AddContact(play, before, contact, visual, false, intendedCell);
        } else {
            play.contacts.push_back(visual);
            RememberHitCell(play, cell);
        }
        if (contact.counter && attacker) {
            AddEffect(play, 110153, attacker->id, sourceCell, launch, true);
        }
        if (contact.hit && contact.reaction == Reaction::None) {
            const int level = SkillLevel(action);
            const int graphic = equipBreakPrimary ? 110159 : linked && level < 9 ? HitGraphic(-1, level)
                : HitGraphic(contact.counter ? -1 : physical, level);
            AddEffect(play, graphic, contact.unit, cell, impact, true);
            if (!contact.counter && physical == kPoisonStrikeMainSkill) {
                AddEffect(play, 110470, contact.unit, cell, impact, true);
            } else if (!contact.counter && physical == BattleSkill_DelayAttack257) {
                AddEffect(play, level >= 12 ? 111051 : 110476, contact.unit, cell, impact, true);
            } else if (!contact.counter && physical == BattleSkill_DelayAttack258) {
                AddEffect(play, 110477, contact.unit, cell, impact, true);
            }
        }
        if (!finishCombo && action.push && action.push->unit == contact.unit && contact.hit
            && contact.reaction == Reaction::Reflect) targetPushed = true;
        // 乱射在射出帧后即可搭下一箭，护卫、反射和击退仍等待受击动作结算。
        if (projectile && !speciesShot && !HasSpecialContact(contact) && !pushedUnit) {
            cursor = launch + kAnimationTick;
            play.duration = std::max(play.duration, end);
        } else {
            cursor = std::max({cursor, end, HasGuard(contact) ? ContactSettled(play, impact) : impact});
        }
        play.impact = std::max(play.impact, impact);
    }
    if (action.steal && play.steal) {
        play.steal->reactionAt = cursor;
        const bool success = action.steal->result == 746;
        play.sounds.push_back({success ? 257 : 258, play.endCell, cursor});
        play.effects.push_back({.graphic = success ? 22332 : 22333, .unit = action.unit, .cell = play.endCell,
            .start = cursor, .duration = kReactionTime, .offset = {0.0f, -24.0f}, .floating = true});
        play.duration = std::max(play.duration, cursor + kReactionTime);
    }
    play.cameraLead = play.contacts.empty() ? play.travel : std::max(0, play.contacts.front().impact - kCameraLeadTime);
    play.duration = std::max({play.duration, cursor, play.impact + kHitHold});
}

void PrepareSeal(ViewPlayback& play, const Action& action, const Unit* actor, const Unit& target, int start)
{
    auto& seal = play.seal.emplace();
    seal.unit = target.id;
    const bool captured = action.item->captured;
    const int pulseAt = start + kSealCardScaleTime;
    seal.pulse.push_back({pulseAt, 1.0f});
    play.sounds.push_back({212, target.cell, start});
    play.sounds.push_back({213, target.cell, pulseAt});

    // 原版按战斗正文与双方战位播种。TcState 用修订号与双方战位复现同样的演出取值范围。
    using SealRandom = std::linear_congruential_engine<std::uint32_t, 0x343FDu, 0x269EC3u, 0>;
    const auto seed = static_cast<std::uint32_t>(play.after.revision) * (1u + static_cast<std::uint32_t>(action.unit + target.id));
    SealRandom random(seed);
    const auto roll = [&](int first, int last) { return std::uniform_int_distribution<int>(first, last)(random); };
    const int firstScale = roll(1, 9);
    random.seed(seed);
    const int total = roll(5, 9);
    int time = pulseAt;
    int scale = 10;
    int nextScale = firstScale;
    for (int count = 1; count <= total; ++count) {
        const bool growing = nextScale >= scale;
        // 原角色缩放步长为每拍 0.01，随机目标缩放以 0.1 为单位。
        time += std::max(1, std::abs(nextScale - scale) * 10) * kAnimationTick;
        scale = nextScale;
        seal.pulse.push_back({time, scale / 10.0f});
        if (count < total - 1) {
            nextScale = growing ? roll(1, scale) : roll(scale, 9);
            play.sounds.push_back({213, target.cell, time});
        } else if (count == total - 1) {
            nextScale = captured ? 0 : 10;
            if (captured == growing) {
                play.sounds.push_back({213, target.cell, time});
            }
        }
    }
    const int collapseAt = time + kAnimationTick;
    if (captured) {
        seal.pulse.back().at = collapseAt;
    }
    play.sounds.push_back({212, target.cell, collapseAt});
    play.effects.push_back({.graphic = kSealGraphic, .cell = target.cell, .start = pulseAt,
        .duration = collapseAt - pulseAt, .offset = UnitCenterOffset(target.size), .loop = true, .opacity = 204});
    seal.reactionAt = collapseAt + kSealCardScaleTime;
    play.effects.push_back({.graphic = kSealCardGraphic, .cell = target.cell, .start = start,
        .duration = seal.reactionAt - start, .offset = UnitCenterOffset(target.size),
        .growTime = kSealCardScaleTime, .shrinkTime = kSealCardScaleTime, .loop = true});
    seal.reactionPose = captured ? CharacterAnimation_Joy : CharacterAnimation_Angry;
    seal.reactionLength = actor ? Duration(Animation(actor->graphic, play.direction, seal.reactionPose, false)) : 0;
    seal.reactionCount = captured ? 3 : 2;
    play.effects.push_back({.graphic = captured ? 28880 : 22333, .cell = play.endCell, .start = seal.reactionAt,
        .duration = kReactionTime, .offset = {0.0f, -24.0f}, .floating = true});
    play.duration = std::max(play.duration,
        seal.reactionAt + std::max(seal.reactionLength * seal.reactionCount, kReactionTime));
}

void PrepareItem(ViewPlayback& play, const Snapshot& before, const Unit* actor, const Action& action)
{
    play.rate = 1.0f;
    play.simultaneous = true;
    const auto type = action.item->type;
    const bool bomb = type == ItemKind::Bomb;
    const int useAt = play.travel + kCameraLeadTime;
    if (bomb) {
        const auto* throwing = actor ? Animation(actor->graphic, play.direction, CharacterAnimation_Throw, false) : nullptr;
        if (throwing != nullptr) {
            play.pose = CharacterAnimation_Throw;
            play.duration = std::max(play.duration, play.travel + Duration(throwing));
        }
        const int mark = AnimationMark(throwing);
        const int release = play.travel + (mark >= 0 ? mark : kCameraLeadTime);
        const int sound = MarkSound(throwing, mark);
        play.sounds.push_back({sound, play.endCell, release});
        static constexpr std::array bombGraphics {110103, 110102, 110101, 110100};
        const auto graphic = bombGraphics[std::clamp((action.item->diameter - 1) / 2, 0, 3)];
        const int detonate = std::max(useAt, release);
        AddEffect(play, graphic, -1, play.targetCell, detonate, true);
        play.impact = detonate + std::max(0, AnimationMark(Animation(graphic, 0, CharacterAnimation_Stand)));
        RememberHitCell(play, play.targetCell);
    } else {
        const int use = AddEffect(play, kItemUseGraphic, action.unit, play.endCell, play.travel, false);
        play.impact = std::max(useAt, play.travel + use);
    }

    const int receiveAt = play.impact;
    for (const auto& contact : action.contacts) {
        const auto* recipient = FindUnit(before, contact.unit);
        if (recipient == nullptr || !BoardCell(recipient->cell)) {
            continue;
        }
        RememberHitCell(play, recipient->cell);
        if (type == ItemKind::Recovery) {
            const int length = AddEffect(play, kItemHealGraphic, recipient->id, recipient->cell, receiveAt, false);
            play.impact = std::max(play.impact, receiveAt + length);
        } else if (type == ItemKind::Seal) {
            PrepareSeal(play, action, actor, *recipient, receiveAt);
        } else {
            play.contacts.push_back({.unit = recipient->id, .cell = recipient->cell,
                .direction = play.direction, .impact = play.impact, .hit = contact.hit});
        }
    }
    const int settle = type == ItemKind::Recovery ? 60 * kAnimationTick : kHitHold;
    play.duration = std::max(play.duration, play.impact + settle);
    play.cameraLead = std::max(play.travel, receiveAt - kCameraLeadTime);
}

void PreparePet(ViewPlayback& play, const Snapshot& before, const Action& action)
{
    auto& pet = play.pet.emplace();
    play.rate = 1.0f;
    const auto& change = *action.pet;
    pet.oldCell = change.removed ? UnitCell(before, change.unit) : -1;
    pet.newCell = change.added ? UnitCell(play.after, change.unit) : -1;
    pet.changeAt = play.travel;
    if (BoardCell(pet.oldCell)) {
        play.direction = Direction(play.endCell, pet.oldCell, play.direction);
        play.sounds.push_back({205, pet.oldCell, play.travel});
        play.effects.push_back({.graphic = kSealGraphic, .cell = pet.oldCell, .start = play.travel,
            .duration = kPetScaleTime, .loop = true, .opacity = 204});
        RememberHitCell(play, pet.oldCell);
        pet.changeAt += kPetScaleTime;
    }
    if (BoardCell(pet.newCell)) {
        if (!BoardCell(pet.oldCell)) {
            play.direction = Direction(play.endCell, pet.newCell, play.direction);
        }
        play.sounds.push_back({204, pet.newCell, pet.changeAt});
        play.effects.push_back({.graphic = kSummonGraphic, .cell = pet.newCell, .start = pet.changeAt,
            .duration = kPetScaleTime, .loop = true, .opacity = 204});
        RememberHitCell(play, pet.newCell);
    }
    play.cameraLead = play.travel;
    play.impact = pet.changeAt;
    play.duration = std::max(play.duration, pet.changeAt + (BoardCell(pet.newCell) ? kPetScaleTime : 0));
}

void PrepareSummon(ViewPlayback& play, const Unit* actor, const Action& action)
{
    play.pose = CharacterAnimation_Cast;
    play.rate = 1.0f;
    play.direction = Direction(play.endCell, UnitCell(play.after, action.summoned.front()), play.direction);
    const auto* cast = actor ? Animation(actor->graphic, play.direction, play.pose, false) : nullptr;
    const int marker = AnimationMark(cast, true);
    const int windup = std::max(240, marker);
    play.poseOffset = marker >= 0 ? marker - windup : 0;
    play.impact = play.travel + windup;
    play.cameraLead = play.impact - kCameraLeadTime / 2;
    play.focusContacts = true;
    play.duration = std::max({play.duration, play.impact + kPetScaleTime,
        play.travel + Duration(cast) - play.poseOffset});
    play.effects.push_back({.graphic = 22338, .unit = action.unit, .cell = play.endCell, .start = play.travel,
        .duration = std::min(kReactionTime, play.duration - play.travel), .offset = {0.0f, -24.0f}, .floating = true});
    for (const int unit : action.summoned) {
        const int cell = UnitCell(play.after, unit);
        play.sounds.push_back({204, cell, play.impact});
        play.effects.push_back({.graphic = kSummonGraphic, .cell = cell, .start = play.impact,
            .duration = kPetScaleTime, .offset = UnitCenterOffset(play.after, unit), .loop = true, .opacity = 204});
        RememberHitCell(play, cell);
    }
}

int ResultTime(const ViewPlayback& play, int unitId)
{
    if (play.craftTrack && play.craftTrack->tech) {
        // 吸收可能改变生命但 hit 为假。最后一次实际接触到达前只使用已展示的段后 HP。
        int at = unitId == play.craftTrack->actor ? play.craftTrack->costAt : -1;
        for (const auto& stamp : play.craftTrack->impacts) {
            const auto& contact = play.contacts[stamp.contact];
            if (contact.unit == unitId) at = std::max(at, contact.impact);
        }
        const auto& allies = play.after.action->craftAllies;
        if (std::ranges::find(allies, unitId) != allies.end()
            || (unitId == play.craftTrack->actor && play.after.action->craftDrain > 0))
            at = std::max(at, play.craftTrack->supportAt);
        if (at >= 0) return at;
    }
    if (play.recoveryAt >= 0 && unitId == play.after.action->unit) {
        return play.recoveryAt;
    }
    int result = -1;
    for (const auto& contact : play.contacts) {
        if (contact.unit == unitId && contact.hit && !contact.equipBreakPrimary) {
            result = std::max(result, contact.impact);
        }
    }
    return result >= 0 ? result : play.impact;
}

// 普通连击按行动合计，职业战技按段显示。都只在正生命降到零时补一次溢出伤害。
int DisplayHpChange(const Action& action, int unit, int before, int after)
{
    if (before > 0 && after == 0 && unit >= 0 && unit < kBattleSlots) {
        const int extra = std::min(action.overkill[unit], (std::numeric_limits<int>::max)() - before);
        return -before - extra;
    }
    return after - before;
}

int ActionHp(const ViewPlayback& play, const Unit& result)
{
    const auto& action = *play.after.action;
    return result.id == action.unit && action.statusRecovery ? action.statusRecovery->before : result.hp;
}

const CpRecovery* CpRecoveryFor(const Action& action, int unit)
{
    const auto recovery = std::ranges::find(action.cpRecoveries, unit, &CpRecovery::unit);
    return recovery == action.cpRecoveries.end() || recovery->after <= recovery->before ? nullptr : &*recovery;
}

int FirstHitTime(const ViewPlayback& play, int unitId)
{
    const auto hit = std::ranges::find_if(play.contacts,
        [unitId](const ViewContact& contact) {
            return contact.unit == unitId && contact.hit && !contact.equipBreakPrimary;
        });
    return hit == play.contacts.end() ? -1 : hit->impact;
}

const Push* UnitPush(const Action& action, int unit)
{
    if (action.push && action.push->unit == unit) return &*action.push;
    if (action.dance) {
        const auto move = std::ranges::find(action.dance->moves, unit, &DanceMove::unit);
        if (move != action.dance->moves.end()) return &*move;
    }
    const auto found = std::ranges::find(action.pushes, unit, &Push::unit);
    return found == action.pushes.end() ? nullptr : &*found;
}

int PushTime(const ViewPlayback& play, int unitId)
{
    const auto& action = *play.after.action;
    if (play.after.sixSeatRules && action.command == 16 && action.effectCommand == 0
        && action.push && action.push->unit == unitId) {
        const auto* actor = FindUnit(play.after, action.unit);
        if (actor && IsBattleCharacter(*actor)) return play.impact;
    }
    const int hitAt = FirstHitTime(play, unitId);
    return hitAt < 0 ? play.impact : hitAt;
}

int RecallTime(const ViewPlayback& play, const Unit& pet)
{
    const auto& recalled = play.after.action->recalledPets;
    if (std::ranges::find(recalled, pet.id) == recalled.end()) return -1;
    const int ownerHit = FirstHitTime(play, PetMaster(pet));
    return ownerHit >= 0 ? ownerHit : play.impact;
}

int InterruptionTime(const ViewPlayback& play, int unitId)
{
    const auto& action = *play.after.action;
    if (action.interrupted == unitId) {
        return play.impact;
    }
    if (std::ranges::find(action.interruptedUnits, unitId) != action.interruptedUnits.end()) {
        return FirstHitTime(play, unitId);
    }
    return -1;
}

void PrepareEscape(ViewPlayback& play, const Unit& actor, EscapeResult result)
{
    play.direction = DirectionFromGrid(1, 0);
    play.pose = CharacterAnimation_BeginRun;
    play.impact = kEscapeWindup;
    play.cameraLead = 0;
    RememberHitCell(play, actor.cell);
    play.effects.push_back({22320, -1, actor.cell, 0, kEscapeWindup, 0, {}, true, {0.0f, -46.0f}});
    if (result == EscapeResult::Escaped) {
        play.duration = play.impact + kEscapeRunTime;
        return;
    }

    const auto* down = Animation(actor.graphic, play.direction, CharacterAnimation_Down, false);
    play.escapeDownEnd = play.impact + std::max(kDownHold, Duration(down));
    if (result == EscapeResult::Failed) {
        play.duration = play.escapeDownEnd + kDownHold;
        return;
    }

    play.duration = play.escapeDownEnd + kEscapeBlinkTime;
    constexpr int riseTime = 420;
    constexpr std::array<float, 8> offsets {-18.0f, 9.0f, -6.0f, 20.0f, -23.0f, 3.0f, -12.0f, 15.0f};
    for (std::size_t index = 0; index < offsets.size(); ++index) {
        const int start = play.escapeDownEnd + static_cast<int>(index) * 45;
        const float rise = 40.0f + static_cast<float>(index % 3) * 10.0f;
        play.effects.push_back({kEscapeBubbleGraphic, -1, actor.cell, start, riseTime, riseTime,
            {0.0f, rise}, true, {offsets[index], -10.0f - rise}});
        play.duration = std::max(play.duration, start + riseTime);
    }
}

void PrepareAssassin(ViewPlayback& play, const Action& action)
{
    const auto& strike = *action.assassin;
    const int dx = strike.facing % 3 - 1;
    const int dy = strike.facing / 3 - 1;
    const int x = strike.targetCell % kBoardWidth + dx;
    const int y = strike.targetCell / kBoardWidth + dy;
    const auto target = CellPoint(strike.targetCell);
    const auto offset = TilePoint(static_cast<float>(dx), static_cast<float>(dy)) * 0.30f;
    auto& assassin = play.assassin.emplace();
    assassin.rear = BoardCell(strike.rear) ? CellPoint(strike.rear) : target - offset;
    assassin.flashBack = !BoardXY(x, y) || strike.landing != y * kBoardWidth + x;
    assassin.through = assassin.flashBack ? target + offset : CellPoint(strike.landing);
    assassin.direction = DirectionFromGrid(dx, dy);
    assassin.appear = play.travel + 2 * kAssassinWait;
    assassin.rush = assassin.appear + 2 * kAssassinWait;
    play.targetCell = strike.targetCell;
    play.impact = assassin.rush + kAssassinRush;
    play.duration = play.impact + kReactionTime;
    play.cameraLead = assassin.appear - kCameraLeadTime;
    RememberHitCell(play, strike.targetCell);
    RememberHitCell(play, strike.landing);
    RememberHitCell(play, strike.rear);
    play.sounds.push_back({62, play.startCell, play.travel});
    play.sounds.push_back({210, BoardCell(strike.rear) ? strike.rear : strike.targetCell, assassin.rush});
    play.sounds.push_back({133, strike.landing, play.impact});
    play.effects.push_back({.graphic = kAssassinReactionGraphic, .unit = action.unit, .cell = strike.landing,
        .start = play.impact, .duration = kReactionTime, .offset = {0.0f, -24.0f}, .floating = true});
}

ViewPoint AssassinRushPoint(const ViewAssassin& assassin, int elapsed)
{
    return Between(assassin.rear, assassin.through, static_cast<float>(elapsed) / kAssassinRush);
}

void PrepareUltimateAttack(ViewPlayback& play, const Snapshot& before, const Action& action)
{
    if (action.contacts.empty() || !BoardCell(play.endCell) || !BoardCell(play.targetCell)) return;

    constexpr int windup = 200;
    constexpr int charge = 160;
    constexpr int retreat = 140;
    const auto& contact = action.contacts.front();
    const auto flight = CellPoint(play.targetCell) - CellPoint(play.endCell);
    const int start = play.travel + windup;
    const int reach = start + charge;
    play.ultimateRush = ViewUltimateRush{flight * 0.35f, start, reach, reach + retreat};
    AddEffect(play, 111016, -1, play.endCell, play.travel, false);
    if (AddEffect(play, 101031, -1, play.targetCell, start, true, flight * -1.0f, charge,
        play.direction, CharacterAnimation_Run) > 0) {
        auto& lion = play.effects.back();
        lion.loop = true;
        lion.opacity = 160;
        lion.duration = charge + 80;
        lion.shrinkTime = 80;
    }

    ViewContact visual{.unit = contact.unit, .cell = play.targetCell, .direction = play.direction,
        .start = start, .launch = reach, .impact = reach, .end = reach, .hit = contact.hit, .attackPose = false};
    play.impact = AddContact(play, before, contact, visual, false, play.targetCell);
    if (contact.hit) {
        const int cell = contact.reaction == Reaction::Reflect ? play.endCell : play.targetCell;
        AddEffect(play, 110001, -1, cell, play.impact, true);
        play.sounds.push_back({132, cell, play.impact});
    }
    RememberHitCell(play, play.endCell);
    RememberHitCell(play, play.targetCell);
    for (const int id : action.recalledPets) RememberHitCell(play, UnitCell(before, id));
    play.simultaneous = true;
    play.focusContacts = true;
    play.cameraLead = play.travel;
    play.duration = std::max(play.duration, std::max(play.impact + kHitHold, reach + retreat));
}

bool HasSacrificeEffects(const Action& action)
{
    return action.command == kSacrificeCommand && (!action.contacts.empty()
        || !action.bounceOut.empty() || !action.recalledPets.empty());
}

void PrepareSacrifice(ViewPlayback& play, const Snapshot& before, const Action& action,
    int caster, int casterCell, int start)
{
    if (!BoardCell(casterCell)) return;
    play.sacrificeUnit = caster;
    constexpr int windup = 220;
    constexpr int healHold = 220;
    const int castLength = AddEffect(play, 110157, -1, casterCell, start, true);
    int at = start + std::max(windup, castLength);
    int from = casterCell;
    const int healGraphic = 110085 + std::max(0, LevelTier(SkillLevel(action)));
    for (const auto& contact : action.contacts) {
        int cell = UnitCell(before, contact.unit);
        if (!BoardCell(cell)) cell = UnitCell(play.after, contact.unit);
        if (!BoardCell(cell)) continue;
        if (BoardCell(from)) {
            const auto delta = CellPoint(cell) - CellPoint(from);
            const int travel = std::clamp(static_cast<int>(std::hypot(delta.x, delta.y) * 1.4f), 150, 430);
            play.sacrificeRoute.push_back({CellPoint(from), CellPoint(cell), at, at + travel});
            at += travel;
        }
        play.contacts.push_back({.unit = contact.unit, .cell = cell, .direction = play.direction,
            .start = at, .launch = at, .impact = at, .end = at + healHold, .hit = true,
            .source = caster, .damagePose = false, .attackPose = false, .hitSound = 0});
        AddEffect(play, healGraphic, contact.unit, cell, at, true);
        RememberHitCell(play, cell);
        from = cell;
        at += healHold;
    }
    if (action.bounceOut.empty() && BoardCell(from) && BoardCell(casterCell) && from != casterCell) {
        constexpr int retreat = 280;
        play.sacrificeRoute.push_back({CellPoint(from), CellPoint(casterCell), at, at + retreat});
        at += retreat;
        from = casterCell;
    }
    play.impact = at;
    play.sacrificeExitCell = from;
    RememberHitCell(play, from);
    for (const int id : action.recalledPets) RememberHitCell(play, UnitCell(before, id));
    play.focusContacts = true;
    play.cameraLead = play.contacts.empty() ? play.impact : std::max(0, play.contacts.front().impact - kCameraLeadTime);
    play.duration = std::max(play.duration, play.impact + kHitHold);
}

bool HasSelfDestructEffects(const Action& action)
{
    return action.command == kSelfDestructCommand && (!action.contacts.empty()
        || !action.bounceOut.empty() || !action.recalledPets.empty());
}

void PrepareSelfDestruct(ViewPlayback& play, const Snapshot& before, const Action& action,
    int source, int center, int start)
{
    if (!BoardCell(center)) return;
    const int tier = LevelTier(SkillLevel(action));
    const int activation = AddEffect(play, tier >= 0 ? 110100 + tier : 111016, -1, center, start, true);
    const int runAt = start + std::max(180, activation);
    const int spinAt = runAt + 180;
    play.impact = spinAt + 380;
    ViewPoint offset {};
    int closest = -1;
    float closestDistance = std::numeric_limits<float>::max();
    for (const auto& contact : action.contacts) {
        int cell = UnitCell(before, contact.unit);
        if (!BoardCell(cell)) cell = UnitCell(play.after, contact.unit);
        if (!BoardCell(cell)) continue;
        const auto delta = CellPoint(cell) - CellPoint(center);
        const float distance = std::hypot(delta.x, delta.y);
        if (distance > 0.0f && distance < closestDistance) {
            closest = cell;
            closestDistance = distance;
            offset = delta * (std::min(22.0f, distance * 0.35f) / distance);
        }
        play.contacts.push_back({.unit = contact.unit, .cell = cell, .direction = Direction(center, cell, play.direction),
            .start = play.impact, .launch = play.impact, .impact = play.impact, .end = play.impact + kHitHold,
            .hit = true, .source = source, .attackPose = false, .hitSound = 0});
        RememberHitCell(play, cell);
    }
    if (BoardCell(closest)) {
        play.direction = Direction(center, closest, play.direction);
    } else {
        offset.y = -12.0f;
    }
    play.selfDestruct = ViewSelfDestruct{offset, source, center, runAt, spinAt,
        std::ranges::find(action.bounceOut, source, &BounceOut::unit) != action.bounceOut.end()};
    play.sounds.push_back({288, center, play.impact});
    AddEffect(play, 110154, -1, center, play.impact, true);
    RememberHitCell(play, center);
    for (const int id : action.recalledPets) RememberHitCell(play, UnitCell(before, id));
    play.simultaneous = true;
    play.focusContacts = true;
    play.cameraLead = std::max(0, play.impact - kCameraLeadTime);
    play.duration = std::max(play.duration, play.impact + kMagicHitHold);
}

void PrepareDance(ViewPlayback& play, const Snapshot& before, const Action& action)
{
    if (!action.dance) return;
    const auto& dance = *action.dance;
    const int casterCell = BoardCell(play.endCell) ? play.endCell : action.origin;
    constexpr int stepTime = 4 * 90;
    play.danceStepUntil = stepTime;
    const int tier = LevelTier(SkillLevel(action));
    const int activation = AddEffect(play, tier >= 0 ? 110056 + tier : 111018, -1, casterCell, stepTime, true);
    play.sounds.push_back({260, casterCell, stepTime});
    const int begin = stepTime + std::max(180, activation);
    int focusCell = UnitCell(before, dance.focus);
    if (!BoardCell(focusCell)) focusCell = UnitCell(play.after, dance.focus);
    if (!BoardCell(focusCell) && dance.focus == action.unit) focusCell = casterCell;
    if (dance.effect == 12 && BoardCell(focusCell)) {
        PrepareSelfDestruct(play, before, action, dance.focus, focusCell, begin);
        return;
    }
    if (dance.effect == 13 && BoardCell(focusCell)) {
        PrepareSacrifice(play, before, action, dance.focus, focusCell, begin);
        return;
    }

    play.impact = begin;
    int at = begin;
    for (const auto& contact : action.contacts) {
        int cell = UnitCell(before, contact.unit);
        if (!BoardCell(cell)) cell = UnitCell(play.after, contact.unit);
        if (!BoardCell(cell)) continue;
        int impact = at;
        switch (dance.effect) {
        case 6:
            AddEffect(play, 22404, contact.unit, cell, at, false);
            play.sounds.push_back({288, cell, at});
            play.sounds.push_back({168, cell, at + 100});
            break;
        case 9:
            AddEffect(play, 110156, contact.unit, cell, at, true);
            break;
        case 10:
        case 11:
            play.sounds.push_back({dance.effect == 11 ? 280 : 281, cell, at});
            impact = AddStatusParticles(play, dance.effect == 11,
                dance.effect == 11 ? contact.reviveCell : cell, at);
            break;
        case 13:
            AddEffect(play, 110085 + std::max(0, tier), contact.unit, cell, at, true);
            break;
        }
        const bool simultaneous = dance.effect == 7 || dance.effect == 8 || dance.effect == 12;
        play.contacts.push_back({.unit = contact.unit, .cell = cell, .direction = play.direction,
            .start = at, .launch = at, .impact = impact, .end = impact + kHitHold, .hit = true,
            .source = contact.source, .damagePose = dance.effect == 12, .attackPose = false,
            .ailment = dance.effect < 6 ? dance.effect : -1, .reviveCell = contact.reviveCell, .hitSound = 0});
        RememberHitCell(play, cell);
        RememberHitCell(play, contact.reviveCell);
        play.duration = std::max(play.duration, impact + kMagicHitHold);
        if (!simultaneous) at = impact + 190;
    }
    for (const auto& move : dance.moves) {
        RememberHitCell(play, move.from);
        RememberHitCell(play, move.to);
        play.duration = std::max(play.duration, begin + kPushTime + kHitHold);
    }
    for (const int id : action.recalledPets) RememberHitCell(play, UnitCell(before, id));
    play.focusContacts = true;
    play.cameraLead = std::max(0, begin - kCameraLeadTime);
    play.duration = std::max(play.duration, begin + kMagicHitHold);
}

void PrepareAttributeDance(ViewPlayback& play, const Snapshot& before, const Action& action)
{
    const int level = std::clamp(action.level, 1, 15) - 1;
    const int tier = LevelTier(level);
    constexpr int stepTime = 4 * 90;
    play.danceStepUntil = stepTime;
    play.targetCell = action.cell;
    const int activation = AddEffect(play, tier >= 0 ? 110056 + tier : 111018,
        -1, play.endCell, stepTime, true);
    play.sounds.push_back({260, play.endCell, stepTime});
    int at = stepTime + std::max(180, activation);
    play.impact = at;
    RememberHitCell(play, action.cell);
    for (const auto& contact : action.contacts) {
        int cell = UnitCell(before, contact.unit);
        if (!BoardCell(cell)) cell = UnitCell(play.after, contact.unit);
        if (!BoardCell(cell)) continue;
        AddEffect(play, level < 12 ? 110189 : 111057, contact.unit, cell, at, true);
        play.sounds.push_back({AttributeDanceAlly(action.command) ? 253 : 274, cell, at});
        play.contacts.push_back({.unit = contact.unit, .cell = cell, .direction = play.direction,
            .start = at, .launch = at, .impact = at, .end = at + kHitHold, .hit = true,
            .source = action.unit, .damagePose = false, .attackPose = false, .hitSound = 0});
        RememberHitCell(play, cell);
        play.duration = std::max(play.duration, at + kMagicHitHold);
        at += 220;
    }
    play.focusContacts = true;
    play.cameraLead = std::max(0, play.impact - kCameraLeadTime);
    play.duration = std::max(play.duration, play.impact + kMagicHitHold);
}

void PrepareDefeats(ViewPlayback& play, const Snapshot& before, const Action& action)
{
    for (const auto& unit : before.units) {
        if (play.selfDestruct && play.selfDestruct->departed && unit.id == play.selfDestruct->unit) continue;
        if ((play.seal && action.item->captured && unit.id == play.seal->unit)
            || (action.pet && action.pet->removed && unit.id == action.pet->unit) || RecallTime(play, unit) >= 0) {
            continue;
        }
        const auto* result = FindUnit(play.after, unit.id);
        const auto bouncing = std::ranges::find(action.bounceOut, unit.id, &BounceOut::unit);
        const bool flies = bouncing != action.bounceOut.end();
        const bool carried = flies && action.command == kMonWindCommand;
        const bool ultimate = flies && action.command == kUltimateAttackCommand;
        const bool sacrifice = flies && unit.id == play.sacrificeUnit;
        const bool selfDestruct = flies && play.selfDestruct.has_value();
        const bool assassinated = play.assassin && action.target == unit.id;
        const bool danceDeath = action.dance
            && std::ranges::find(action.dance->departed, unit.id) != action.dance->departed.end();
        if (action.command == kStealCommand && FirstHitTime(play, unit.id) < 0) continue;
        if (!sacrifice && !selfDestruct && (unit.hp <= 0 || (!carried && (result ? ActionHp(play, *result) > 0 || result->escaped : !flies && !assassinated && !danceDeath)))) {
            continue;
        }
        const auto source = std::ranges::find_if(play.contacts.rbegin(), play.contacts.rend(),
            [&](const ViewContact& contact) { return contact.unit == unit.id && contact.hit && contact.source >= 0 && !contact.equipBreakPrimary; });
        const int sourceCell = source == play.contacts.rend() || source->source == action.unit
            ? play.endCell : UnitCell(before, source->source);
        const int recipientCell = ultimate && unit.id == action.unit ? play.endCell : unit.cell;
        const int direction = assassinated ? (play.assassin->direction + 4) % 8
            : Direction(recipientCell, sourceCell, StandingDirection(before, unit));
        const auto* hit = Animation(unit.graphic, direction, CharacterAnimation_Damage, false);
        const auto* down = flies ? nullptr : Animation(unit.graphic, direction, CharacterAnimation_Down, false);
        const int hitAt = ResultTime(play, unit.id);
        int downAt = carried || ultimate || sacrifice ? hitAt : hitAt + std::max(kHitHold, Duration(hit));
        if (UnitPush(action, unit.id)) {
            downAt = std::max(downAt, PushTime(play, unit.id) + kPushTime);
        }
        const int fadeAt = downAt + std::max(kDownHold, Duration(down));
        const bool remove = flies || danceDeath || !result || result->graphic <= 0 || (unit.enemy && !result->revivable);
        ViewDefeat defeat {unit.id, direction, hitAt, downAt, fadeAt, down != nullptr, remove};
        if (flies) {
            defeat.bounce.emplace();
            defeat.bounce->source = bouncing->source;
            if (carried) defeat.bounce->windGraphic = MonWindGraphic(action);
        }
        play.defeats.push_back(std::move(defeat));
        play.duration = std::max(play.duration, flies ? downAt + 1 : fadeAt + (remove ? kDefeatFade : 0));
        RememberHitCell(play, unit.cell);
    }
}

void PrepareInspection(ViewPlayback& play, const Snapshot& before, const Unit* actor, const Action& action)
{
    if (action.contacts.size() != 1 || action.target < 0 || action.unit == action.target) return;
    const auto& contact = action.contacts.front();
    if (contact.source != action.unit || contact.unit != action.target || contact.intended != action.target
        || contact.counter || contact.guard >= 0 || contact.reaction != Reaction::None) return;

    const auto* target = FindUnit(play.after, action.target);
    if (!target) return;
    play.targetCell = target->cell;
    play.pose = CharacterAnimation_Stand;
    play.direction = Direction(play.endCell, play.targetCell, play.direction);
    const int duration = AddEffect(play, 110103, action.unit, play.endCell, play.travel, false);
    play.impact = play.travel + duration;
    play.duration = std::max(play.duration, play.impact + kHitHold);
    play.cameraLead = std::max(0, play.travel - kCameraLeadTime);
    RememberHitCell(play, play.targetCell);

    if (play.after.owner >= 0 && before.owner == play.after.owner
        && actor && !actor->enemy && actor->owner == play.after.owner) {
        play.inspectionResult = contact.hit;
    }
}

constexpr int kAppearanceFade = ((255 + 6) / 7) * kAnimationTick;

void PrepareAppearances(ViewPlayback& play, const Snapshot& before)
{
    if (before.lease != play.after.lease || play.after.revision <= before.revision
        || play.after.revision - before.revision != 1) return;

    for (const auto& unit : before.units) {
        const auto* result = FindUnit(play.after, unit.id);
        if (!result || !CopyCharacter(unit) || !CopyCharacter(*result) || result->name != unit.name
            || unit.escaped || result->escaped || unit.graphic <= 0 || result->graphic <= 0) continue;
        const bool copied = (unit.copied || result->copied)
            && (unit.copied != result->copied || unit.graphic != result->graphic);
        const bool transformed = unit.transformed != result->transformed;
        if (!copied && !transformed) continue;

        int start = play.impact;
        const bool down = result->hp == 0;
        if (const auto defeat = std::ranges::find(play.defeats, unit.id, &ViewDefeat::unit);
            defeat != play.defeats.end()) {
            if (defeat->remove) continue;
            start = defeat->fadeAt;
            if (start < 0) start = defeat->downAt;
        }
        play.appearances.push_back({unit.id, result->graphic, start, down});
        const int cell = unit.id == play.after.action->unit && BoardCell(play.endCell) ? play.endCell : result->cell;
        AddEffect(play, 110471, unit.id, cell, start, false);
        play.duration = std::max(play.duration, start + kAppearanceFade);
    }
}

// 在格点空间剔除所有公共边，再按连通轮廓排序。离散落区与孔洞各自起笔，不连跨空格。
std::vector<craft::WarningEdge> WarningBoundary(const std::bitset<kBoardCells>& cells)
{
    constexpr int stride = kBoardWidth + 1;
    constexpr std::array step {1, stride, -1, -stride};
    std::array<unsigned, stride * stride> edges {};
    for (int cell = 0; cell < kBoardCells; ++cell) {
        if (!cells.test(cell)) continue;
        const int x = cell % kBoardWidth, y = cell / kBoardWidth, i = x + y * stride;
        if (y == 0 || !cells.test(cell - kBoardWidth)) edges[i] |= 1u;
        if (x + 1 == kBoardWidth || !cells.test(cell + 1)) edges[i + 1] |= 2u;
        if (y + 1 == kBoardWidth || !cells.test(cell + kBoardWidth)) edges[i + 1 + stride] |= 4u;
        if (x == 0 || !cells.test(cell - 1)) edges[i + stride] |= 8u;
    }
    const auto point = [](int corner) {
        return TilePoint(corner % stride - 0.5f, corner / stride - 0.5f);
    };
    std::vector<craft::WarningEdge> result;
    for (int start = 0; start < stride * stride; ++start) {
        while (edges[start]) {
            int at = start, heading = 0;
            do {
                for (const int turn : {1, 0, 3, 2}) {
                    const int next = (heading + turn) % 4;
                    if (!(edges[at] & (1u << next))) continue;
                    edges[at] &= ~(1u << next);
                    result.push_back({point(at), point(at + step[next])});
                    at += step[next];
                    heading = next;
                    break;
                }
            } while (at != start && edges[at]);
        }
    }
    return result;
}

void PrepareJobCraft(ViewPlayback& play, const Snapshot& before, const Action& action)
{
    if (!BoardCell(play.endCell)) return;
    const bool volley = action.tech == kArrowRainTech;
    const bool piercing = action.tech == kPiercingFistTech;
    const bool ground = volley || action.tech == kShadowBindTech || piercing
        || (IsNewCraft(action.tech) && BoardCell(action.cell));
    if (ground && BoardCell(action.cell)) play.targetCell = action.cell;
    if (IsSelfCenteredCraft(action.tech)) play.targetCell = play.endCell;
    if (action.tech == kSacredSwapTech) play.targetCell = UnitCell(before,action.target);
    if (!BoardCell(play.targetCell)) return;
    const bool followup = action.tech == kGaleSlashTech && std::ranges::any_of(action.contacts,
        [](const Contact& c) { return !c.counter && c.craftStep == 2; });
    const auto& recipe = craft::FindJob(action.tech, followup);
    auto& track = *(play.craftTrack = std::make_shared<craft::Playback>());
    track.tech = action.tech;
    track.recipe = &recipe;
    track.variant.form = action.craftForm; // 主动散功的姿态已经从结果快照中移除，只能取本次回执。
    track.variant.element = action.craftElement;
    if (action.tech == kInsightTech) {
        if (const auto* examined = FindUnit(play.after, action.target); examined && examined->insightTurns > 0)
            track.variant.affinity = examined->affinityMask;
    }
    if (action.tech == kEarlyWarningTech) {
        track.variant.boundary = WarningBoundary(action.warningCells);
        for (int i = 0; i < kBoardCells; ++i) if (action.warningCells.test(i)) RememberHitCell(play, i);
    }
    track.actor = action.unit;
    track.target = action.target;
    track.start = play.travel;
    track.contact = track.start + recipe.impact;
    track.secondContact = followup ? track.start + recipe.secondImpact : 0;
    track.origin = CellPoint(play.endCell) + UnitCenterOffset(before, action.unit);
    track.aim = CellPoint(play.targetCell) + (ground ? ViewPoint{} : UnitCenterOffset(before, action.target));
    track.second = track.aim;
    track.primaryHit = false;
    play.rate = 1.0f;
    play.impact = track.contact;
    play.pose = CharacterAnimation_Stand;
    const auto cellOf = [&](int unit) { return unit == action.unit ? play.endCell : UnitCell(before, unit); };
    RememberHitCell(play, play.targetCell);
    for (const int ally : action.craftAllies) {
        // 复苏落点可能因原格被占而变化。祈祷先看倒地者，白羽与起身只用服务端安置格。
        const bool revived = action.tech == kHomeHymnTech && ally == action.target;
        const int cell = revived ? UnitCell(play.after, ally) : cellOf(ally);
        if (revived) track.revivalCell = cell;
        if (!BoardCell(cell) || (action.tech == kSoulReturnTech && action.craftDrain == 0)) continue;
        track.allies.push_back(CellPoint(cell) + UnitCenterOffset(before, ally));
        RememberHitCell(play, cell);
    }

    for (const int unit : action.craftTriggers) {
        const int cell = cellOf(unit);
        if (!BoardCell(cell)) continue;
        track.triggers.push_back(CellPoint(cell) + UnitCenterOffset(before, unit));
        track.triggerUnits.push_back(unit);
        RememberHitCell(play, cell);
    }

    // 编排只给出到达时点；谁代挡、谁反伤、是否追击由服务器接触列表决定。
    int settled = track.contact;
    std::array<int, kBattleSlots> previousHp, lastAt {};
    previousHp.fill(-1);
    int directCount = 0, firstCell = play.targetCell, secondCell = play.targetCell;
    if (const auto* actor = FindUnit(before, action.unit); actor && (action.craftHpCost > 0 || action.craftDrain > 0)) {
        // 血誓先支付，归魂先回复再反击；反击的段后生命不能减去动作开始前的旧值。
        if (action.craftHpCost > 0) track.costAt = track.start + craft::kBloodCostAt;
        if (action.craftDrain > 0) {
            track.supportAt = track.start + craft::kSoulDrainAt;
            settled = std::max(settled, track.supportAt);
        }
        previousHp[action.unit] = static_cast<int>(std::clamp<std::int64_t>(
            static_cast<std::int64_t>(actor->hp) - action.craftHpCost + action.craftDrain, 0, actor->maxHp));
    }
    for (const auto& c : action.contacts) {
        const int recipient = ContactTarget(c);
        const int cell = cellOf(recipient), intended = cellOf(c.intended);
        if (!BoardCell(cell) || c.unit < 0 || c.unit >= kBattleSlots) continue;
        const int source = c.counter ? cellOf(c.source) : play.endCell;
        const int direction = Direction(source, HasGuard(c) ? intended : cell, play.direction);
        if (!c.counter) ++directCount;
        const bool second = !c.counter && ((followup && c.craftStep == 2) || (piercing && directCount == 2));
        int start = track.start, at = track.contact, end = at, sound = 0;
        if (c.counter) {
            const auto* unit = FindUnit(before, c.source);
            const auto* anime = unit ? Animation(unit->graphic, direction, CharacterAnimation_Attack, false) : nullptr;
            const int mark = AnimationMark(anime), length = std::max(250, Duration(anime));
            const int windup = mark >= 0 ? mark : length / 2;
            start = std::max(settled, GuardReady(c, settled) - windup);
            at = start + windup;
            end = std::max(at, start + length);
            sound = MarkSound(anime, mark);
            if (unit) AddEffect(play, 110153, c.source, source, at, true);
        } else if (action.tech == 97102) {
            // 破阵冲锋沿实际走过的路线逐格命中。侧推失败时，末次接触位于停止格前方。
            const auto cross = std::ranges::find(play.path, BoardCell(intended) ? intended : cell);
            const int step = static_cast<int>(cross - play.path.begin());
            start = std::max(0, (step - 1) * kWalkStepTime);
            at = end = std::max(start + kWalkStepTime / 2, GuardReady(c, start));
            if (c.hit && !c.barrierBlocked && c.reaction == Reaction::None) {
                AddEffect(play, 110153, c.unit, cell, at, true);
                play.sounds.push_back({133, cell, at});
            }
        } else if (second) {
            // 隔山劲两名敌人的 craftStep 都为 1；按服务端直接接触顺序落点，反击不占序号。
            at = track.secondContact = std::max(track.start + recipe.secondImpact, GuardReady(c, settled));
            end = at;
        }
        ViewContact visual {c.unit, cell, direction, CharacterAnimation_Attack, start, at, at, end, sound, c.hit, 1.0f};
        visual.ailment = c.ailment;
        visual.barrierBlocked = c.barrierBlocked;
        visual.attackPose = c.counter;
        if (!c.counter) visual.hitSound = 0;
        const auto first = play.contacts.size();
        // 多个反射体相距不等，返伤仍须按同一受体的服务端生命顺序显示。
        const bool magic = !c.counter && (action.tech == kNeutralOrbTech || action.tech == kResonanceTech
            || NewCraftMagic(action.tech));
        const int impact = AddContact(play, before, c, visual, magic,
            intended, lastAt[c.unit] - 160);
        lastAt[c.unit] = impact;
        if (c.barrierBlocked) AddEffect(play, kBarrierGraphic, c.unit, play.contacts.back().cell, impact, true);
        settled = std::max({settled, end, ContactSettled(play, impact)});
        play.impact = std::max(play.impact, impact);
        play.duration = std::max({play.duration, end, impact + kHitHold});
        if (const auto* prior = FindUnit(before, c.unit); prior && c.hpAfter >= 0) {
            const int hp = previousHp[c.unit] < 0 ? prior->hp : previousHp[c.unit];
            // 反射去程只有保护动画，末个接触才是实际的生命变化。
            track.impacts.push_back({play.contacts.size() - 1, c.hpAfter, DisplayHpChange(action, c.unit, hp, c.hpAfter)});
            previousHp[c.unit] = c.hpAfter;
        }
        if (c.counter) continue;
        const auto& arrival = play.contacts[first];
        const auto point = (arrival.cover ? arrival.cover->intercept : CellPoint(cell)) + UnitCenterOffset(before, recipient);
        const bool landed = c.hit && !c.barrierBlocked && c.reaction == Reaction::None;
        track.hit |= landed;
        if (second) {
            track.second = point;
            secondCell = cell;
            track.secondHit = landed;
        } else {
            if (piercing || (!ground && action.tech != kReliefBladeTech
                && (action.area.shape == Shape::Single || c.intended == action.target || recipient == action.target))) {
                track.aim = point;
                firstCell = cell;
                if (piercing) track.second = point;
                track.primaryHit = landed;
            }
            if (track.targets.size() < kBattleSlots) {
                track.missed.set(track.targets.size(), !landed);
                track.targets.push_back(point);
            }
        }
    }
    if (volley && track.targets.empty()) {
        // 空落区照样完整落箭；不虚构接触、受击或伤害数字。
        track.missed.set(0);
        track.targets.push_back(track.aim);
    }
    if (!track.allies.empty() && track.supportAt < 0) {
        const int at = action.tech == kGaleSlashTech ? 980 : action.tech == kBladeStormTech ? 2770 :
            action.tech == kRadiantVerdictTech ? craft::kSoulDrainAt : recipe.impact;
        track.supportAt = craft::CueTime(track, std::min(recipe.duration, at), play.rate);
    }
    for (const auto& sound : recipe.sounds) {
        if (!craft::Triggered(track, sound.trigger) || (sound.anchor == craft::Anchor::Allies && track.allies.empty())
            || (sound.anchor == craft::Anchor::Triggers && track.triggers.empty())) continue;
        const bool source = sound.anchor == craft::Anchor::Origin || sound.anchor == craft::Anchor::Actor;
        const int cell = sound.anchor == craft::Anchor::Triggers ? cellOf(track.triggerUnits.front())
            : sound.anchor == craft::Anchor::Second ? secondCell
            : sound.anchor == craft::Anchor::Allies && BoardCell(track.revivalCell) ? track.revivalCell
            : sound.anchor == craft::Anchor::Allies && action.tech == kSoulReturnTech ? play.endCell
            : sound.anchor == craft::Anchor::Allies && (IsFourthJobCraftTech(action.tech) || action.tech == kRadiantVerdictTech) && !action.craftAllies.empty()
                ? cellOf(action.craftAllies.front())
            : source ? play.endCell : firstCell;
        play.sounds.push_back({sound.id, cell, craft::CueTime(track, sound.at, play.rate)});
    }
    play.duration = std::max(play.duration, craft::CueTime(track, recipe.duration, play.rate));
}

void PrepareCraftTrack(ViewPlayback& play, const Snapshot& before, const Action& action)
{
    if (action.kind != Kind::Interrupt || action.phase == Phase::Fizzle || !BoardCell(play.endCell)) return;
    const auto* recipe = craft::Find(1);
    if (!recipe) return;
    // 只绑定原发接触。反射去程的受体为 -1，返程、反击也不能当成破咏命中。
    const auto strike = std::ranges::find_if(play.contacts, [&](const ViewContact& c) {
        return !c.counter && c.attackPose && (c.source < 0 || c.source == action.unit);
    });
    if (strike == play.contacts.end() || strike->unit < 0 || strike->unit == action.unit
        || !BoardCell(strike->cell) || strike->impact < play.travel) return;
    auto& track = *(play.craftTrack = std::make_shared<craft::Playback>());
    track.recipe = recipe;
    track.actor = action.unit;
    track.target = strike->unit;
    track.start = play.travel;
    track.contact = strike->impact;
    track.origin = CellPoint(play.endCell) + UnitCenterOffset(before, track.actor);
    track.aim = (strike->cover ? strike->cover->intercept : CellPoint(strike->cell))
        + UnitCenterOffset(before, track.target);
    track.targets.push_back(track.aim);
    track.hit = strike->hit && strike->damagePose && !strike->barrierBlocked;
    track.interrupted = track.hit && InterruptionTime(play, track.target) >= 0;
    for (const auto& sound : recipe->sounds) {
        if (!craft::Triggered(track, sound.trigger)) continue;
        const bool source = sound.anchor == craft::Anchor::Origin || sound.anchor == craft::Anchor::Actor;
        const int cell = strike->cover ? strike->cover->intendedCell : strike->cell;
        play.sounds.push_back({sound.id, source ? play.endCell : cell, craft::CueTime(track, sound.at, play.rate)});
    }
    play.duration = std::max(play.duration, craft::CueTime(track, recipe->duration, play.rate));
}

ViewPlayback StartPlayback(const Snapshot& before, Snapshot next)
{
    ViewPlayback play;
    play.after = std::move(next);
    if (!play.after.action) {
        play.appearanceOnly = true;
        play.after.action.emplace();
        PrepareAppearances(play, before);
        return play;
    }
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
        play.travel = (static_cast<int>(play.path.size()) - 1) * kWalkStepTime;
    }
    const bool afterStrike = HasCraftStep(action.tech) && play.path.size() > 1;
    if (afterStrike) {
        play.endCell = play.startCell;
        play.travel = 0;
    }
    play.targetCell = TargetCell(before, action);
    const int natural = actor ? StandingDirection(before, *actor) : YobiDirection_Down;
    play.direction = Direction(play.endCell, play.targetCell, natural);
    if (IsNewCraft(action.tech) && NewCraft(action.tech).landing)
        play.direction = Direction(play.startCell, play.endCell, natural);
    if (action.direction >= 0 && action.direction <= 8 && action.direction != 4
        && (action.area.shape == Shape::Line || action.area.shape == Shape::Fan || action.command == kKarmaCycleCommand)) {
        play.direction = DirectionFromGrid(action.direction % 3 - 1, action.direction / 3 - 1);
    }
    play.impact = play.travel;
    play.duration = play.travel + kStepTime;
    if (action.assassin) {
        play.path.clear();
        play.travel = 0;
        play.direction = natural;
        PrepareAssassin(play, action);
    } else if (action.item) {
        PrepareItem(play, before, actor, action);
    } else if (action.pet) {
        PreparePet(play, before, action);
    } else if (!action.summoned.empty()) {
        PrepareSummon(play, actor ? actor : FindUnit(play.after, action.unit), action);
    } else if (action.escape && actor != nullptr) {
        PrepareEscape(play, *actor, *action.escape);
    } else if (action.kind == Kind::Link) {
        PrepareLinkAttack(play, before, action);
    } else if (action.kind == Kind::Defend) {
        play.pose = CharacterAnimation_Guard;
        play.duration = kActionTime;
    } else if (action.phase == Phase::Cast) {
        play.pose = UsesCastPose(action) ? CharacterAnimation_Cast : CharacterAnimation_BeginRun;
        play.duration = play.travel + kActionTime;
    } else if (action.phase == Phase::Fizzle) {
        play.duration = play.travel + kHitHold;
    } else if (action.kind == Kind::Skill && IsJobCraftTech(action.tech)
        && (action.phase == Phase::Instant || action.phase == Phase::Release)) {
        PrepareJobCraft(play, before, action);
    } else if (action.command == kCopyCommand) {
        const auto* result = FindUnit(play.after, action.unit);
        if (actor && !actor->copied && result && result->copied) {
            play.pose = CharacterAnimation_Cast;
            const auto* cast = Animation(actor->graphic, play.direction, play.pose, false);
            play.impact = play.travel + Duration(cast);
            play.duration = std::max(play.duration, play.impact);
        }
    } else if (action.command == kSelfDestructCommand) {
        if (HasSelfDestructEffects(action)) PrepareSelfDestruct(play, before, action, action.unit, action.origin, 0);
    } else if (action.command == kSacrificeCommand) {
        if (HasSacrificeEffects(action)) PrepareSacrifice(play, before, action, action.unit,
            BoardCell(play.endCell) ? play.endCell : action.origin, 0);
    } else if (action.command == kDanceCommand) {
        PrepareDance(play, before, action);
    } else if (IsAttributeDance(action.command)) {
        PrepareAttributeDance(play, before, action);
    } else if (action.kind == Kind::Skill && action.command == kDetectEnemyCommand && action.tech == kDetectEnemyTech
        && (action.phase == Phase::Instant || action.phase == Phase::Release)) {
        PrepareInspection(play, before, actor, action);
    } else if (action.kind == Kind::Skill && action.command == kUltimateAttackCommand) {
        PrepareUltimateAttack(play, before, action);
    } else if (action.kind == Kind::Attack || action.kind == Kind::Skill || action.kind == Kind::Interrupt) {
        // 衍生补血共用原补血图档，保留动作中收到的真实主技能 ID。
        const int command = action.command == 60 ? AnimationGroup(action) : MagicVisual(action);
        const int level = SkillLevel(action);
        const int tier = LevelTier(level);
        const int fx = action.command == 48 ? (tier >= 0 ? 110071 + tier : 111063)
            : action.command == 57 ? (tier >= 0 ? 110176 + tier : 111019)
            : action.command == 59 ? (tier >= 0 ? 110161 + tier : 111001)
            : IsProtectionSpell(action) ? (tier >= 0 ? 110105 + tier : 111021) : MagicGraphic(command, level);
        if (IsReadyStance(action.command)) {
            const auto* result = FindUnit(play.after, action.unit);
            if (result && result->stance && result->stance->command == action.command) {
                play.pose = CharacterAnimation_Guard;
                play.duration = play.travel + kActionTime;
            }
        } else if (action.command == 18 || action.command == 4000
            || (action.kind == Kind::Skill && action.command < 0 && AnimationGroup(action) == BattleSkill_SpiracleShot)) {
            PreparePhysicalProjectiles(play, before, actor, action);
        } else if (action.knifePct || action.rollPct || action.command == kMadmaxCommand || action.command == kKarmaCycleCommand) {
            PrepareThrownWeapon(play, before, actor, action);
        } else if (action.command == 60 && (command == BattleSkill_Consentration
            || action.effectCommand == BattleSkill_Consentration)) {
            PrepareConcentration(play, actor, action);
        } else if (action.command == 16 || action.command == 17 || action.command == 22 || action.command == 23
            || action.command == 24 || action.command == 25 || action.command == 27 || action.command == 74
            || action.command == 80 || action.command == 2500 || action.command == 2503
            || action.command == kTauntCommand || action.command == kStealCommand || action.command == 4003
            || action.command == kWattackCommand || action.command == kEquipBreakCommand || IsResourceAttack(action.command)) {
            PreparePhysical(play, before, actor, action);
        } else if (action.kind == Kind::Skill && (fx > 0 || IsStatusSpell(action) || action.command == 4090
            || action.command == 45 || action.command == 46 || action.command == 47 || action.command == 58
            || action.prepare == Preparation::Magic
            || UsesEarthquakeVisual(action) || action.command == kMagicMissileCommand
            || action.command == kDeathCommand || action.command == kMonWindCommand || action.command == kBarrierCommand
            || action.command == kAcidCommand)) {
            PrepareMagic(play, before, actor, action, command, fx);
            PrepareSoraPresentation(play, before, action, fx);
        } else {
            PreparePhysical(play, before, actor, action);
        }
    }
    for (int unit = 0; unit < kBattleSlots; ++unit) {
        // 职业战技已按每一次服务端接触标记屏障，不能把自然闪避误当成同槽的屏障。
        if (!action.barrierBlocks.test(unit) || (play.craftTrack && play.craftTrack->tech)) continue;

        auto blocked = play.contacts.end();
        for (auto contact = play.contacts.begin(); contact != play.contacts.end(); ++contact) {
            if (contact->unit == unit && !contact->hit
                && (blocked == play.contacts.end() || contact->impact < blocked->impact)) {
                blocked = contact;
            }
        }
        const int cell = blocked != play.contacts.end() && BoardCell(blocked->cell)
            ? blocked->cell : UnitCell(before, unit);
        const int at = blocked == play.contacts.end() ? play.impact : blocked->impact;
        if (blocked != play.contacts.end()) blocked->barrierBlocked = true;
        AddEffect(play, kBarrierGraphic, unit, cell, at, true);
        RememberHitCell(play, cell);
    }
    if (action.push) {
        RememberHitCell(play, action.push->from);
        RememberHitCell(play, action.push->to);
        const int pushEnd = PushTime(play, action.push->unit) + kPushTime;
        play.duration = std::max(play.duration, action.tech == kMountainPalmTech ? pushEnd
            : play.impact + kPushTime + kHitHold);
    }
    for (const auto& push : action.pushes) {
        RememberHitCell(play, push.from);
        RememberHitCell(play, push.to);
        play.duration = std::max(play.duration, PushTime(play, push.unit) + kPushTime + kHitHold);
    }
    if (action.kind == Kind::Skill && (action.phase == Phase::Instant || action.phase == Phase::Release)
        && (action.command == 47 || action.command == 80 || (action.command < 0 && IsDrainGroup(MagicVisual(action))))
        && actor != nullptr) {
        const auto* result = FindUnit(play.after, action.unit);
        if (result && ActionHp(play, *result) > actor->hp) {
            play.recoveryAt = play.impact + 4 * kAnimationTick;
            if (action.command == 80) {
                play.sounds.push_back({271, play.endCell, play.recoveryAt});
            } else {
                AddEffect(play, MagicGraphic(MagicVisual(action), SkillLevel(action)),
                    action.unit, play.endCell, play.recoveryAt, true);
            }
            play.duration = std::max(play.duration, play.recoveryAt + kMagicHitHold);
        }
    }
    for (const int id : action.recalledPets) {
        const auto* pet = FindUnit(before, id);
        if (pet) play.duration = std::max(play.duration, RecallTime(play, *pet) + kPetScaleTime);
    }
    PrepareCraftTrack(play, before, action);
    PrepareDefeats(play, before, action);
    PrepareAppearances(play, before);
    const auto firstGuard = std::ranges::find_if(play.contacts, [](const ViewContact& contact) { return contact.cover.has_value(); });
    if (firstGuard == play.contacts.begin() && firstGuard != play.contacts.end()) {
        play.cameraLead = std::max(0, std::min(play.cameraLead, firstGuard->cover->start - kCameraLeadTime / 2));
    }
    if (action.statusRecovery) RememberHitCell(play, play.endCell);
    // 一叶是个人盾，任何技能、普通攻击、反击都可击碎，不能依据阵营屏障或生命差猜测。
    for (const int id : action.leafBreaks) {
        const auto contact = std::ranges::find(play.contacts, id, &ViewContact::unit);
        const auto first = std::ranges::find(play.contacts, true, &ViewContact::hit);
        const int at = contact != play.contacts.end() ? contact->impact
            : first != play.contacts.end() ? first->impact : play.impact;
        play.leafBreakAt[id] = at + 1; // 0 表示本次行动未碎；保留零毫秒触发。
        play.duration = std::max(play.duration, at + 390);
        RememberHitCell(play, id == action.unit ? play.endCell : UnitCell(before, id));
    }
    if (play.cameraLead < 0 && !play.hitCells.empty()) {
        play.cameraLead = std::max(0, play.impact - kCameraLeadTime);
    }
    if (afterStrike) {
        play.exitStart = play.duration;
        play.duration += (static_cast<int>(play.path.size()) - 1) * kWalkStepTime;
    }
    return play;
}

void ApplyVisual(ViewState& view, Snapshot snapshot, std::uint64_t now)
{
    if (snapshot.ground) {
        const auto& next = *snapshot.ground;
        if (!view.ground || next.mapType != view.ground->mapType || next.mapId != view.ground->mapId
            || next.originX != view.ground->originX || next.originY != view.ground->originY
            || next.arena != view.ground->arena || next.theme != view.ground->theme
            || next.bossScene != view.ground->bossScene
            || next.passAllies != view.ground->passAllies || view.visual.lease != snapshot.lease) {
            view.ground = next;
            view.terrainReport = -1;
            view.bossTerrain = false;
            view.sceneryScene = 0;
            view.nextTerrainRead = 0;
        }
    }
    const int changedPet = snapshot.action && snapshot.action->pet ? snapshot.action->pet->unit : -1;
    std::bitset<kBattleSlots> changed;
    if (view.visual.lease == snapshot.lease && view.visual.wave != snapshot.wave) {
        view.directions.fill(-1);
        for (const auto& unit : snapshot.units) {
            if (unit.enemy) changed.set(unit.id);
        }
        view.targetRange.reset();
        view.targeting = false;
        view.wideTargeting = false;
        view.selectionCamera.reset();
        view.edgeDirection = {};
        view.edgeTime = 0.0f;
        view.manual = false;
        view.openingFocus = true;
        view.framingScale = 1.0f;
        view.zoom = 0.0f;
    }
    if (changedPet >= 0 && changedPet < kBattleSlots) changed.set(changedPet);
    if (snapshot.action) {
        for (const int unit : snapshot.action->summoned) changed.set(unit);
    }
    if (view.visual.lease != snapshot.lease) view.stonePoses.reset();
    for (std::size_t id = 0; id < changed.size(); ++id) {
        if (changed.test(id)) {
            view.directions[id] = -1;
            if (view.stonePoses) view.stonePoses->frames[id] = {};
        }
    }
    for (const auto& unit : snapshot.units) {
        if (unit.hp > 0 && unit.facing >= 0) {
            view.directions[unit.id] = StandingDirection(snapshot, unit);
        }
    }
    std::array<std::uint64_t, kBattleSlots> casts {};
    for (const auto& cast : snapshot.casts) {
        const auto previous = std::ranges::find(view.visual.casts, cast.unit, &Cast::unit);
        casts[cast.unit] = !changed.test(cast.unit) && previous != view.visual.casts.end()
            && previous->tech == cast.tech && previous->releaseOrder == cast.releaseOrder ? view.castStarts[cast.unit] : now;
    }
    view.castStarts = casts;
    if (snapshot.playAtAward) view.atAwardStartedMs = now;
    snapshot.action.reset();
    view.visual = std::move(snapshot);
}

float TimeToFlightEdge(float position, float velocity, float low, float high)
{
    if (velocity > 0.0f) {
        return (high - position) / velocity;
    }
    if (velocity < 0.0f) {
        return (low - position) / velocity;
    }
    return std::numeric_limits<float>::infinity();
}

void StartBounceFlight(const ViewState& view, const Viewport& board, const ViewPlayback& play,
    const ViewDefeat& defeat, const Unit& unit, ViewBounceFlight& flight)
{
    const auto& action = *play.after.action;
    const auto* push = UnitPush(action, unit.id);
    const bool sacrifice = unit.id == play.sacrificeUnit;
    const int cell = sacrifice && BoardCell(play.sacrificeExitCell) ? play.sacrificeExitCell
        : push ? push->to : action.command == kUltimateAttackCommand && unit.id == action.unit
        && BoardCell(play.endCell) ? play.endCell : unit.cell;
    const int source = flight.source == action.unit && BoardCell(play.endCell)
        ? play.endCell : UnitCell(view.visual, flight.source);
    auto away = BoardCell(source) && source != cell ? CellPoint(cell) - CellPoint(source)
        : ViewPoint{unit.enemy ? -1.0f : 1.0f, -1.0f};
    if (!flight.windGraphic) away.y = -std::max(std::abs(away.y), std::max(1.0f, std::abs(away.x) * 0.5f));

    const float width = static_cast<float>(std::max(1, platform::gWindowWidth));
    const float height = static_cast<float>(std::max(1, platform::gWindowHeight));
    const float scale = std::max(0.5f, std::max(width / 640.0f, height / 480.0f));
    const float speed = 15.0f * scale / kAnimationTick;
    auto velocity = away * (speed / std::hypot(away.x, away.y));
    const auto* anime = Animation(unit.graphic, defeat.direction, CharacterAnimation_Damage);
    const auto* frame = anime ? &anime->frames[0] : nullptr;
    const auto* picture = frame ? resource::gGraphicInfo.Find(frame->graphicIndex) : nullptr;
    const float side = std::min(width * 0.2f, picture ? picture->w * view.zoom * 0.5f : 18.0f);
    const float top = std::clamp(picture ? -(static_cast<float>(picture->y) + frame->y) * view.zoom : 28.0f,
        0.0f, height * 0.2f);
    auto position = ScreenPoint(view, board, UnitPoint(cell, unit.size));
    if (flight.windGraphic || sacrifice) {
        flight.start = position;
        flight.zoom = view.zoom;
        const float margin = 80.0f * scale;
        const float exit = std::max(1.0f, std::min(TimeToFlightEdge(position.x, velocity.x, -margin, width + margin),
            TimeToFlightEdge(position.y, velocity.y, -margin, height + margin)));
        for (std::size_t index = 0; index < flight.points.size(); ++index) {
            const float step = exit * static_cast<float>(index + 1) / flight.points.size();
            const int previous = index == 0 ? 0 : flight.points[index - 1].time;
            flight.points[index] = {position + velocity * step, std::max(previous + 1, static_cast<int>(std::ceil(step)))};
        }
        flight.started = true;
        return;
    }
    position.x = std::clamp(position.x, side, width - side);
    position.y = std::clamp(position.y, top, height);
    flight.start = position;
    flight.zoom = view.zoom;

    float time = 0.0f;
    const auto save = [&](std::size_t index) {
        const int previous = index == 0 ? 0 : flight.points[index - 1].time;
        flight.points[index] = {position, std::max(previous + 1, static_cast<int>(std::ceil(time)))};
    };
    for (std::size_t index = 0; index + 1 < flight.points.size(); ++index) {
        const float horizontal = TimeToFlightEdge(position.x, velocity.x, side, width - side);
        const float vertical = TimeToFlightEdge(position.y, velocity.y, top, height);
        const float step = std::max(0.0f, std::min(horizontal, vertical));
        position = position + velocity * step;
        time += step;
        if (horizontal <= vertical + 0.01f) {
            position.x = velocity.x > 0.0f ? width - side : side;
            velocity.x = -velocity.x;
        }
        if (vertical <= horizontal + 0.01f) {
            position.y = velocity.y > 0.0f ? height : top;
            velocity.y = -velocity.y;
        }
        save(index);
    }

    const float offscreen = 200.0f * scale;
    const float exit = std::min(TimeToFlightEdge(position.x, velocity.x, -offscreen, width + offscreen),
        TimeToFlightEdge(position.y, velocity.y, -offscreen, height + offscreen));
    position = position + velocity * exit;
    time += exit;
    save(flight.points.size() - 1);
    flight.started = true;
}

ViewPoint BounceFlightPosition(const ViewBounceFlight& flight, int elapsed)
{
    auto start = flight.start;
    int startTime = 0;
    for (const auto& end : flight.points) {
        if (elapsed < end.time) {
            const float fraction = static_cast<float>(elapsed - startTime) / (end.time - startTime);
            return Between(start, end.position, fraction);
        }
        start = end.position;
        startTime = end.time;
    }
    return start;
}

void AdvanceBounceFlights(session::ClientSession& session, const ViewState& view, const Viewport& board,
    ViewPlayback& play)
{
    const auto sound = [&](int number, int at, float x) {
        if (play.previous < at && play.elapsed >= at) {
            const int pan = std::clamp(static_cast<int>(std::lround(x)), 0, std::max(0, platform::gWindowWidth - 1));
            static_cast<void>(audio::PlaySe_52C450(session, number, pan));
        }
    };
    for (auto& defeat : play.defeats) {
        if (!defeat.bounce || play.elapsed < defeat.downAt) {
            continue;
        }
        auto& flight = *defeat.bounce;
        if (!flight.started) {
            const auto* unit = FindUnit(view.visual, defeat.unit);
            if (unit == nullptr) {
                continue;
            }
            StartBounceFlight(view, board, play, defeat, *unit, flight);
            play.duration = std::max(play.duration, defeat.downAt + flight.points.back().time);
            play.elapsed = std::min(play.duration, static_cast<int>(play.clock));
        }
        if (flight.windGraphic || defeat.unit == play.sacrificeUnit) continue;
        sound(207, defeat.downAt, flight.start.x);
        for (std::size_t index = 0; index + 1 < flight.points.size(); ++index) {
            const auto& point = flight.points[index];
            sound(208, defeat.downAt + point.time, point.position.x);
        }
    }
}

bool NeedsLandingPrelude(const ViewPlayback& play)
{
    if (play.pose != CharacterAnimation_Cast || play.after.action->phase == Phase::Cast) return false;
    return std::ranges::any_of(play.effects, [&](const ViewEffect& effect) {
        if (effect.flightTime > 0 || effect.start > play.travel) return false;
        const auto* track = sora::FindTrack(effect.soraTrack);
        return track && track->anchor != sora::Anchor::Caster && track->anchor != sora::Anchor::Projectile;
    });
}

float PlaybackPressure(session::ClientSession& session)
{
    const auto& battle = session.Tactical();
    float factor = battle.frames.size() > 4 ? 3.0f : battle.frames.size() > 1 ? 1.6f : 1.0f;
    const auto control = ResolveControl(session);
    if (control.commandSession) {
        const auto& source = control.commandSession->Tactical();
        const auto* waiting = source.latest ? FindUnit(*source.latest, source.latest->active) : nullptr;
        if (source.latest && waiting && !waiting->enemy && waiting->owner == source.latest->owner
            && !source.latest->inputPending && source.latest->remaining > 0 && !source.submitted) {
            const auto now = platform::ReadTickCount64();
            const auto elapsed = now > source.receivedAtMs ? now - source.receivedAtMs : 0;
            const auto remaining = elapsed >= static_cast<std::uint64_t>(source.latest->remaining)
                ? 0 : source.latest->remaining - static_cast<int>(elapsed);
            if (remaining <= 3000) factor = 4.0f;
            else if (remaining <= 6000) factor = std::max(factor, 2.0f);
        }
    }
    return factor;
}

void AdvancePlayback(session::ClientSession& session, ViewState& view, const Viewport& board, float delta)
{
    if (!view.playback) {
        return;
    }
    auto& play = *view.playback;
    const auto& action = *play.after.action;
    const auto* actor = FindUnit(view.visual, action.unit);
    const auto& options = PresentationOptions();
    const float pressure = PlaybackPressure(session);
    if (!play.focusReady) {
        const bool quiet = play.appearanceOnly || action.kind == Kind::Wait || !BoardCell(play.startCell);
        const bool foreground = session::GetClientHost().CurrentSession() == &session;
        if (!quiet && foreground && options.automaticCamera) {
            play.focusClock += delta;
            const float separation = std::hypot(view.cameraGoal.x - view.camera.x,
                view.cameraGoal.y - view.camera.y) * std::max(0.2f, view.zoom);
            const bool settled = separation <= 8.0f && std::abs(view.zoomGoal - view.zoom) <= 0.035f;
            const bool playerAction = actor && !actor->enemy;
            const float minimum = options.reducedMotion ? 0.0f : playerAction ? (settled ? 0.0f : 80.0f)
                : settled ? 120.0f : pressure > 1.0f ? 360.0f : 480.0f;
            const float maximum = minimum + (playerAction ? 100.0f : 220.0f);
            if (play.focusClock < minimum || (play.focusClock < maximum && separation > 8.0f)) return;
        }
        RecordActionLatency("focus-ready",play.after.lease,play.after.sequence,play.after.revision,
            action.unit,static_cast<std::int64_t>(play.focusClock));
        play.focusReady = true;
        delta = 0.0f; // 聚焦时钟与动作时钟不重复累加延时。
    }
    play.accelerated = play.accelerated || options.speed * pressure > 1.01f;
    const bool exiting = play.exitStart >= 0 && play.elapsed >= play.exitStart;
    const bool walking = play.elapsed < play.travel || exiting;
    // 敌我共用行走速度。积压追赶只加速出手与余效，保持路径和跟随镜头可见。
    const float movementRate = 0.80f;
    const float clockRate = walking ? movementRate : play.rate * pressure;
    float nextClock = play.clock + delta * clockRate * options.speed;
    if (walking) nextClock = std::min(nextClock, static_cast<float>(exiting ? play.duration : play.travel));
    else if (play.exitStart >= 0) nextClock = std::min(nextClock, static_cast<float>(play.exitStart));
    // 即使有积压，也逐个落在真实命中边界，不能一次跨掉全部受击反馈。
    for (const auto& contact : play.contacts) {
        if (contact.impact > play.elapsed && static_cast<float>(contact.impact) < nextClock)
            nextClock = static_cast<float>(contact.impact);
    }
    // 辅助、血誓支付及归魂吸取不是物理接触，积压追帧也应经过各自的生效帧。
    if (play.craftTrack && play.craftTrack->tech) {
        const auto& track = *play.craftTrack;
        for (const int at : {track.costAt, track.contact, track.supportAt})
            if (at > play.elapsed) nextClock = std::min(nextClock, static_cast<float>(at));
    }
    play.clock = nextClock;
    play.elapsed = std::min(play.duration, static_cast<int>(play.clock));
    if (play.craftTrack)
        play.craftTrack->time = craft::ActionTime(*play.craftTrack, play.elapsed, play.rate);
    AdvanceBounceFlights(session, view, board, play);
    if (play.inspectionResult.has_value() && play.previous < play.impact && play.elapsed >= play.impact) {
        if (const auto* target = FindUnit(play.after, action.target)) {
            if (*play.inspectionResult) {
                world::AppendChatMessage_44B050(session,
                    std::format(L"{} 的生命为 {} / {}", target->name, target->hp, target->maxHp), 4, 3);
                world::AppendChatMessage_44B050(session,
                    std::format(L"{} 的魔力为 {} / {}", target->name, target->mp, target->maxMp), 4, 3);
            } else {
                world::AppendChatMessage_44B050(session,
                    std::format(L"无法调查出 {} 的情报", target->name), 4, 3);
            }
        }
    }
    if (action.statusRecovery && play.statusRecoveryAt < 0 && play.elapsed >= play.duration) {
        play.statusRecoveryAt = play.duration;
        play.clock = static_cast<float>(play.statusRecoveryAt);
        AddEffect(play, 110165 + LevelTier(action.statusRecovery->grade),
            action.unit, play.endCell, play.statusRecoveryAt, true);
        play.duration = std::max(play.duration, play.statusRecoveryAt + kMagicHitHold);
    }
    if (play.turnCpRecoveryAt < 0 && play.elapsed >= play.duration && CpRecoveryFor(action, action.unit)) {
        play.turnCpRecoveryAt = play.duration;
        play.clock = static_cast<float>(play.turnCpRecoveryAt);
        play.duration += kMagicHitHold;
    }

    if (actor != nullptr && !play.assassin) {
        const int travelStart = std::max(0, play.exitStart);
        for (std::size_t step = 1; step < play.path.size(); ++step) {
            if (action.tech == 97101 || action.tech == 97104) break;
            const int start = travelStart + static_cast<int>(step - 1) * kWalkStepTime;
            const int end = start + kWalkStepTime;
            if (play.elapsed < start || play.previous >= end) continue;
            const int from = play.path[step - 1];
            const int to = play.path[step];
            // 与画面共用整段路径的动画时钟，攻击后位移从起步时重新计时。
            AnimationSounds(session, view, board, TravelAnimation(actor->graphic, Direction(from, to)),
                std::max(play.previous, start - 1) - travelStart, std::min(play.elapsed, end - 1) - travelStart,
                from, true);
        }
        if (action.item || play.contacts.empty() || play.pose == CharacterAnimation_Cast || play.simultaneous) {
            const auto* seal = play.seal ? &*play.seal : nullptr;
            const int end = seal ? std::min(play.elapsed, seal->reactionAt - 1) : play.elapsed;
            AnimationSounds(session, view, board, Animation(actor->graphic, play.direction, play.pose, false),
                play.previous - play.travel + play.poseOffset, end - play.travel + play.poseOffset, play.endCell);
            if (seal && seal->reactionLength > 0) {
                AnimationSounds(session, view, board, Animation(actor->graphic, play.direction, seal->reactionPose, false),
                    play.previous - seal->reactionAt,
                    std::min(play.elapsed - seal->reactionAt, seal->reactionLength * seal->reactionCount - 1), play.endCell, true);
            }
        } else {
            if (play.contacts.front().start > play.travel) {
                AnimationSounds(session, view, board, Animation(actor->graphic, play.direction, play.pose, false),
                    play.previous - play.travel, std::min(play.elapsed, play.contacts.front().start) - play.travel,
                    play.endCell);
            }
            for (const auto& contact : play.contacts) {
                if (!contact.attackPose) continue;
                const auto* attacker = contact.counter || play.after.action->kind == Kind::Link
                    ? FindUnit(view.visual, contact.source) : actor;
                if (!attacker) continue;
                const int previous = play.previous - contact.start;
                const int elapsed = std::min(play.elapsed, contact.end) - contact.start;
                AnimationSounds(session, view, board, Animation(attacker->graphic, contact.direction, contact.pose, false),
                    previous < 0 ? -1 : static_cast<int>(previous * contact.speed),
                    elapsed < 0 ? -1 : static_cast<int>(elapsed * contact.speed),
                    contact.counter || play.after.action->kind == Kind::Link ? attacker->cell : play.endCell);
            }
        }
    }
    for (const auto& contact : play.contacts) {
        const int soundAt = play.pose == CharacterAnimation_Cast ? contact.impact : contact.launch;
        if (play.previous < soundAt && play.elapsed >= soundAt) {
            PlaySound(session, view, board, contact.sound, contact.cell);
        }
        if (!action.item && contact.hit && contact.damagePose && play.pose != CharacterAnimation_Cast
            && play.previous < contact.impact && play.elapsed >= contact.impact) {
            PlaySound(session, view, board, contact.hitSound, contact.cell);
        }
    }
    if (play.soraPlayback && play.soraInput && play.after.presentationSoundEpoch!=0
        && play.after.presentationSoundEpoch==audio::FileSoundEpoch(session)) for (const auto& effect : play.effects) {
        const auto* track = sora::FindTrack(effect.soraTrack);
        if (!track || !track->native || track->layer!=sora::Layer::Behind || play.elapsed<effect.start
            || play.previous>=effect.start+effect.duration) continue;
        const int elapsed = std::min(play.elapsed-effect.start,effect.duration-1);
        const auto input = SoraInputForEffect(view,effect,elapsed);
        for (const auto& cue : sora::NativeTrackSounds(effect.soraTrack,
            play.previous-effect.start+effect.soraSampleOffset,elapsed+effect.soraSampleOffset,
            effect.soraSampleDuration,input,*play.soraPlayback)) {
            const auto point = cue.point.value_or(input.origin);
            PlaySoraSound(session,view,board,cue.sound,{point[0],point[1]});
        }
    }
    for (const auto& sound : play.sounds) {
        if (play.previous < sound.at && play.elapsed >= sound.at) {
            if (sound.soraSound >= 0) {
                PlaySoraSound(session,view,board,sound.soraSound,CellPoint(sound.cell));
            } else {
                PlaySound(session, view, board, sound.id, sound.cell);
            }
        }
    }
    for (const auto& effect : play.effects) {
        if (effect.soraTrack >= 0 || effect.graphic == kEscapeBubbleGraphic || effect.graphic == kCleanseParticleGraphic
            || effect.graphic == kReviveParticleGraphic || (effect.graphic >= 0x1ADB1 && effect.graphic <= 0x1ADB3)) {
            continue;
        }
        AnimationSounds(session, view, board, Animation(effect.graphic, effect.direction, effect.pose),
            play.previous - effect.start, std::min(play.elapsed - effect.start, effect.duration - 1), effect.cell, effect.loop);
    }
    if (action.escape == EscapeResult::Escaped && play.previous < play.impact && play.elapsed >= play.impact) {
        PlaySound(session, view, board, 211, play.startCell);
    }
    if (action.escape == EscapeResult::Feigned && play.previous < play.escapeDownEnd && play.elapsed >= play.escapeDownEnd) {
        PlaySound(session, view, board, 218, play.startCell);
    }
    if (action.phase == Phase::Cast && action.prepare != Preparation::Physical
        && play.previous < play.travel && play.elapsed >= play.travel) {
        const int sound = action.command == 48 || action.command == 49 ? 260
            : IsHealing(action) || action.command == 50 || action.command == 57 ? 261 : 259;
        PlaySound(session, view, board, sound, play.endCell);
    }
    for (const auto& unit : view.visual.units) {
        if (unit.id < 0 || unit.id >= kBattleSlots) continue;
        int result = ResultTime(play, unit.id);
        if (unit.id == action.unit && play.statusRecoveryAt >= 0) result = std::max(result, play.statusRecoveryAt);
        if (result >= 0 && play.elapsed >= result && (play.resultSeenAt[unit.id] == 0 || play.resultBoundary[unit.id] != result)) {
            play.resultBoundary[unit.id] = result;
            play.resultSeenAt[unit.id] = view.tick;
        }
    }
    // 辅助回复与多人施药没有物理接触，数字仍需与攻击同样的最短可读时间。
    const bool prayer = play.craftTrack && (action.tech == kQuickPrayerTech || action.tech == kHomeHymnTech)
        && !play.craftTrack->allies.empty();
    const bool groupMedicine = action.item && action.item->type == ItemKind::Recovery && action.item->diameter > 1;
    int finalResult = play.contacts.empty() && !prayer && !groupMedicine ? -1 : play.impact;
    for (const auto& note : action.statusNotices)
        finalResult = std::max(finalResult, ResultTime(play, note.unit));
    if (play.craftTrack && action.craftDrain > 0) finalResult = std::max(finalResult, play.craftTrack->supportAt);
    for (const auto& contact : play.contacts) finalResult = std::max(finalResult, contact.impact);
    finalResult = std::max({finalResult, play.recoveryAt, play.statusRecoveryAt, play.turnCpRecoveryAt});
    if (finalResult >= 0 && play.elapsed >= finalResult && play.finalResultBoundary != finalResult) {
        play.finalResultBoundary = finalResult;
        play.finalResultSeenAt = view.tick;
    }
    play.previous = play.elapsed;
}

const AtBonusAward* PlayingAtAward(const ViewState& view, std::uint64_t now)
{
    if (!view.visual.playAtAward || now - view.atAwardStartedMs >= kMagicHitHold) return nullptr;
    const auto* award = LatestAtBonusAward(view.visual);
    return award && award->after > award->before ? award : nullptr;
}

void HoldContactFeedback(ViewPlayback& play)
{
    int lastContact = -1;
    for (const auto& contact : play.contacts) {
        if (contact.unit >= 0 && !contact.equipBreakPrimary) lastContact = std::max(lastContact, contact.impact);
    }
    if (lastContact >= 0) {
        // 职业编排本身已有收势和数字停留，保留统一的 500 ms 现实时间保底。
        const int hold = play.craftTrack && play.craftTrack->tech ? 500
            : static_cast<int>(std::ceil(kFeedbackHoldMs * play.rate));
        play.duration = std::max(play.duration, lastContact + hold);
    }
}

void ConsumeFrames(session::ClientSession& session, ViewState& view, const Viewport& board, float delta, std::uint64_t now)
{
    auto& battle = session.Tactical();
    AdvancePlayback(session, view, board, delta);
    if (view.playback && view.playback->elapsed >= view.playback->duration) {
        const auto& play = *view.playback;
        // 最终反馈按现实时间保底，不能被速度/积压乘数压成一帧。
        const std::uint64_t hold = play.accelerated ? 350u : 500u;
        if (play.finalResultBoundary >= 0 && now - play.finalResultSeenAt < hold) return;
        const auto& action = *play.after.action;
        if (play.accelerated || action.rollPct || action.knifePct || action.retargetFrom >= 0 ||
            (play.after.sixSeatRules && action.command == 18 && IsMobileVolleyTech(action.tech)
                && action.phase == Phase::Instant && action.unit < kBattleSlots / 2))
            RecordPlaybackSummary(session, view);
        if (action.kind != Kind::Wait && action.kind != Kind::Escape && action.phase != Phase::Fizzle) {
            int facing = play.assassin ? play.assassin->direction : play.direction;
            if (!play.contacts.empty() && action.kind != Kind::Link && action.command != kMadmaxCommand && action.command != kKarmaCycleCommand
                && action.command != kEquipBreakCommand) {
                facing = play.contacts.back().direction;
            } else if (action.kind == Kind::Move && play.path.size() > 1) {
                facing = Direction(play.path[play.path.size() - 2], play.path.back(), facing);
            }
            view.directions[action.unit] = facing;
        }
        for (const auto& defeated : play.defeats) {
            if (!defeated.remove) {
                view.directions[defeated.unit] = defeated.direction;
            }
        }
        if (play.appearanceOnly) view.playback->after.action.reset();
        ApplyVisual(view, std::move(view.playback->after), now);
        view.playback.reset();
    }
    while (!view.playback && !battle.frames.empty() && !PlayingAtAward(view, now)) {
        Snapshot next = std::move(battle.frames.front());
        battle.frames.pop_front();
        if (next.wave != view.visual.wave) {
            // 先画一帧新阵容，再用同波的前后状态播放下一次行动。
            next.action.reset();
            ApplyVisual(view, std::move(next), now);
            return;
        }
        const auto* action = next.action ? &*next.action : nullptr;
        const auto* victim = action && action->assassin ? FindUnit(view.visual, action->target) : nullptr;
        const bool contiguous = next.lease == view.visual.lease && next.revision > view.visual.revision
            && next.revision - view.visual.revision == 1;
        const bool skippedAward = AtBonusCursor(next) > AtBonusCursor(view.visual);
        const bool canPlay = action && !skippedAward && (action->cpRecoveries.empty() || contiguous)
            && (!IsEnemyEscape(*action) || (contiguous && FindUnit(view.visual, action->unit)))
            && (!action->assassin || (victim && victim->hp > 0 && FindUnit(view.visual, action->unit)));
        if ((canPlay || !action) && next.revision > view.visual.revision) {
            if (action && (HasSacrificeEffects(*action) || HasSelfDestructEffects(*action) || action->dance || IsAttributeDance(action->command))
                && next.revision - view.visual.revision > 1) {
                auto baseline = next;
                baseline.action.reset();
                ApplyVisual(view, std::move(baseline), now);
            }
            if (action) RecordActionLatency("frame-start",next.lease,next.sequence,next.revision,action->unit);
            view.playback = StartPlayback(view.visual, std::move(next));
            if (battle.frames.size() <= 1 && !battle.ending) HoldContactFeedback(*view.playback);
            if (view.playback->appearanceOnly && view.playback->appearances.empty()) {
                view.playback->after.action.reset();
                ApplyVisual(view, std::move(view.playback->after), now);
                view.playback.reset();
                continue;
            }
            if (PresentationOptions().automaticCamera) view.manual = false;
            view.selectionCamera.reset();
            view.openingFocus = false;
            view.cameraStage = -2;
            view.cameraTogether = false;
            view.framingScale = 1.0f;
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
    return std::clamp(static_cast<float>(board.Height()) / (2.0f * kBoardWidth * kHalfTileHeight * 0.85f),
        0.55f, 2.30f);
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

constexpr ViewPoint kCameraMinimum {TilePoint(0, 0).x, TilePoint(kBoardWidth - 1, 0).y};
constexpr ViewPoint kCameraMaximum {TilePoint(kBoardWidth - 1, kBoardWidth - 1).x, TilePoint(0, kBoardWidth - 1).y};

ViewPoint ClampCamera(ViewPoint center)
{
    return {std::clamp(center.x, kCameraMinimum.x, kCameraMaximum.x),
        std::clamp(center.y, kCameraMinimum.y, kCameraMaximum.y)};
}

// 名字使用屏幕像素，不随镜头缩小。构图、遮挡检测和绘制共用同一套尺寸。
struct BattleNameLayout {
    static constexpr int top = 8;
    int halfWidth;
    int nextLine;
    int bottom;
};

BattleNameLayout MeasureBattleName(const Unit& unit)
{
    const auto& metrics = render::GetFontMetrics(kBattleUnitNameFont);
    const int height = std::max({int(metrics.fontHeight), metrics.sHeight, metrics.doubleHeight});
    const int nextLine = BattleNameLayout::top + height + 2;
    return {(render::TextMeasure(unit.name, kBattleUnitNameFont) + 1) / 2, nextLine,
        nextLine + (unit.pushImmune ? 14 : 0)};
}

struct FramingPoint {
    ViewPoint cell;
    float left;
    float right;
    float above;
    float below;
};

void IncludeUnitBounds(FramingPoint& point, const ViewState& view, const Snapshot& state, const Unit& unit,
    float zoom, bool hit)
{
    const int direction = view.directions[unit.id] >= 0 ? view.directions[unit.id] : StandingDirection(state, unit);
    const auto centerOffset = UnitCenterOffset(unit.size) * zoom;
    if (unit.size > 1 && EligibleRecipient(unit, false)) {
        point.left = std::max(point.left, unit.size * kHalfTileWidth * zoom - centerOffset.x);
        point.right = std::max(point.right, unit.size * kHalfTileWidth * zoom + centerOffset.x);
        point.above = std::max(point.above, unit.size * kHalfTileHeight * zoom - centerOffset.y);
        point.below = std::max(point.below, unit.size * kHalfTileHeight * zoom + centerOffset.y);
    }
    const auto includePose = [&](int facing, int pose, int elapsed, bool loop = false, bool windup = false) {
        const auto sprite = ResolvePoseSprite(unit.graphic, facing, pose, elapsed, loop, windup);
        if (!sprite) return;
        point.left = std::max(point.left, -sprite->offset.x * zoom - centerOffset.x + 8.0f);
        point.right = std::max(point.right, (sprite->offset.x + sprite->width) * zoom + centerOffset.x + 8.0f);
        point.above = std::max(point.above, -sprite->offset.y * zoom - centerOffset.y + 8.0f);
        point.below = std::max(point.below, (sprite->offset.y + sprite->height) * zoom + centerOffset.y + 8.0f);
    };
    includePose(direction, unit.hp > 0 ? CharacterAnimation_Stand : CharacterAnimation_Down, 0);
    if (unit.hp > 0) {
        includePose(direction, CharacterAnimation_Stand, static_cast<int>(view.tick % 1000000u), true);
        const auto cast = std::ranges::find(state.casts, unit.id, &Cast::unit);
        if (cast != state.casts.end()) {
            const int pose = UsesCastPose(*cast) ? CharacterAnimation_Cast : CharacterAnimation_BeginRun;
            const auto castTime = static_cast<int>((view.tick - view.castStarts[unit.id]) % 1000000u);
            includePose(direction, pose, castTime, false, true);
        }
    }
    if (hit) {
        includePose(direction, CharacterAnimation_Damage, 0);
        includePose(direction, CharacterAnimation_Damage, std::numeric_limits<int>::max());
    }
    if (view.playback && unit.id == view.playback->after.action->unit) {
        const auto& play = *view.playback;
        includePose(play.direction, play.pose, std::max(0, play.impact - play.travel + play.poseOffset));
    }
    const auto name = MeasureBattleName(unit);
    point.left = std::max(point.left, name.halfWidth + 8.0f - centerOffset.x);
    point.right = std::max(point.right, name.halfWidth + 8.0f + centerOffset.x);
    point.below = std::max(point.below, name.bottom + 6.0f + centerOffset.y);
}

std::optional<ViewPoint> FindFraming(session::ClientSession& session, const ViewState& view, const Viewport& board,
    std::span<const int> cells, std::span<const int> hits, float zoom, ViewPoint anchor,
    std::span<const ViewPoint> offsets = {})
{
    const auto center = board.Center();
    const auto width = static_cast<float>(board.Width());
    const auto height = static_cast<float>(board.Height());
    auto low = kCameraMinimum;
    auto high = kCameraMaximum;
    std::vector<FramingPoint> points;
    points.reserve(cells.size() + offsets.size());
    const auto include = [&](ViewPoint position, bool hit, int cell) {
        const float sides = std::min(hit ? 56.0f : 42.0f, width * 0.16f);
        FramingPoint point {position, sides, sides,
            std::min(hit ? 96.0f : 54.0f, height * 0.27f),
            std::min(hit ? 42.0f : 30.0f, height * 0.14f)};
        if (BoardCell(cell)) {
            const auto includeUnits = [&](const Snapshot& state) {
                for (const auto& unit : state.units) {
                    if (unit.cell == cell && !unit.escaped && unit.graphic > 0 && (unit.hp > 0 || unit.revivable)) {
                        IncludeUnitBounds(point, view, state, unit, zoom, hit);
                    }
                }
            };
            includeUnits(view.visual);
            if (view.playback) includeUnits(view.playback->after);
        }
        low.x = std::max(low.x, point.cell.x + (center.x - board.right + point.right) / zoom);
        high.x = std::min(high.x, point.cell.x + (center.x - board.left - point.left) / zoom);
        low.y = std::max(low.y, point.cell.y + (center.y - board.bottom + point.below) / zoom);
        high.y = std::min(high.y, point.cell.y + (center.y - board.top - point.above) / zoom);
        points.push_back(point);
    };
    for (const int cell : cells) {
        if (BoardCell(cell)) include(CellPoint(cell), std::ranges::find(hits, cell) != hits.end(), cell);
    }
    for (const auto point : offsets) include(point, true, -1);
    if (low.x > high.x || low.y > high.y) {
        return std::nullopt;
    }
    const auto fitsWindows = [&](ViewPoint camera) {
        return std::ranges::all_of(points, [&](const FramingPoint& point) {
            const auto pixel = center + (point.cell - camera) * zoom;
            return !ControlsObscure(session,
                static_cast<int>(std::floor(pixel.x - point.left)),
                static_cast<int>(std::floor(pixel.y - point.above)),
                static_cast<int>(std::ceil(pixel.x + point.right)),
                static_cast<int>(std::ceil(pixel.y + point.below)));
        });
    };
    // 通常只需在能容纳这些角色的平移区间内夹取当前构图。
    const ViewPoint nearest {std::clamp(anchor.x, low.x, high.x), std::clamp(anchor.y, low.y, high.y)};
    if (fitsWindows(nearest)) {
        return nearest;
    }
    // 原生指令窗口占住最近构图时，比较区间内可避开窗口的候选位置。
    const auto mid = Between(low, high, 0.5f);
    const std::array xCandidates {nearest.x, mid.x, low.x, high.x,
        std::clamp(nearest.x - 64.0f / zoom, low.x, high.x),
        std::clamp(nearest.x + 64.0f / zoom, low.x, high.x)};
    const std::array yCandidates {nearest.y, mid.y, low.y, high.y,
        std::clamp(nearest.y - 64.0f / zoom, low.y, high.y),
        std::clamp(nearest.y + 64.0f / zoom, low.y, high.y)};
    std::optional<ViewPoint> best;
    float distance = std::numeric_limits<float>::max();
    for (float x : xCandidates) {
        for (float y : yCandidates) {
            const ViewPoint candidate {x, y};
            const auto offset = candidate - anchor;
            const float cost = offset.x * offset.x + offset.y * offset.y;
            if (cost < distance && fitsWindows(candidate)) {
                best = candidate;
                distance = cost;
            }
        }
    }
    return best;
}

ViewPoint FormationCenter(std::span<const int> cells, std::span<const ViewPoint> offsets, ViewPoint fallback)
{
    ViewPoint minimum = kCameraMaximum;
    ViewPoint maximum = kCameraMinimum;
    bool found = false;
    const auto include = [&](ViewPoint point) {
        found = true;
        minimum = {std::min(minimum.x, point.x), std::min(minimum.y, point.y)};
        maximum = {std::max(maximum.x, point.x), std::max(maximum.y, point.y)};
    };
    for (const int cell : cells) {
        if (BoardCell(cell)) include(CellPoint(cell));
    }
    for (const auto point : offsets) include(point);
    return found ? Between(minimum, maximum, 0.5f) : fallback;
}

bool FrameCells(session::ClientSession& session, ViewState& view, const Viewport& board,
    std::span<const int> cells, std::span<const int> hits, float zoom, bool retainOwner = false,
    std::span<const ViewPoint> offsets = {}, std::optional<ViewPoint> preferred = std::nullopt)
{
    const auto anchor = preferred ? *preferred : FormationCenter(cells, offsets, view.cameraGoal);
    const auto framed = FindFraming(session, view, board, cells, hits, zoom, anchor, offsets);
    if (!framed) return false;

    auto goal = *framed;
    const int owner = OwnerCell(view.visual);
    if (retainOwner && BoardCell(owner) && std::ranges::find(cells, owner) == cells.end()) {
        std::vector<int> withOwner(cells.begin(), cells.end());
        withOwner.push_back(owner);
        if (const auto alongside = FindFraming(session, view, board, withOwner, hits, zoom, anchor, offsets)) {
            goal = *alongside;
        }
    }
    view.cameraGoal = goal;
    view.zoomGoal = zoom;
    return true;
}

bool FrameWithZoomRoom(session::ClientSession& session, ViewState& view, const Viewport& board,
    std::span<const int> cells, std::span<const int> hits, float nominal, bool retainOwner = false,
    std::optional<ViewPoint> anchor = std::nullopt)
{
    const float start = view.zoomGoal;
    if (FrameCells(session, view, board, cells, hits, start, retainOwner, {}, anchor)) return true;
    if (view.lockedZoom) return false;

    for (const float zoom : {start * 0.90f, start * 0.82f, start * 0.70f, 0.55f}) {
        if (zoom < 0.55f || zoom >= start) continue;
        if (FrameCells(session, view, board, cells, hits, zoom, retainOwner, {}, anchor)) {
            view.framingScale = zoom / nominal;
            return true;
        }
    }
    return false;
}

void KeepClippedLargeUnit(session::ClientSession& session, ViewState& view, const Viewport& board,
    std::span<const int> localCells, float nominal)
{
    const auto center = board.Center();
    int clipped = -1;
    float largestOverflow = 0.0f;
    for (const auto& unit : view.visual.units) {
        if (!unit.enemy || !EligibleRecipient(unit, false) || !BoardCell(unit.cell) || unit.graphic <= 0) continue;
        const auto foot = CellPoint(unit.cell);
        const auto pixel = center + (foot - view.cameraGoal) * view.zoomGoal;
        if (pixel.x < board.left || pixel.x >= board.right || pixel.y < board.top || pixel.y >= board.bottom) continue;

        FramingPoint bounds {foot, 0.0f, 0.0f, 0.0f, 0.0f};
        IncludeUnitBounds(bounds, view, view.visual, unit, view.zoomGoal, false);
        if (bounds.above + bounds.below < board.Height() * 0.22f) continue;
        const float overflow = std::max({board.top - pixel.y + bounds.above, pixel.y + bounds.below - board.bottom,
            board.left - pixel.x + bounds.left, pixel.x + bounds.right - board.right});
        if (overflow > largestOverflow) {
            largestOverflow = overflow;
            clipped = unit.cell;
        }
    }
    if (!BoardCell(clipped)) return;

    std::vector<int> cells(localCells.begin(), localCells.end());
    if (std::ranges::find(cells, clipped) == cells.end()) cells.push_back(clipped);
    FrameWithZoomRoom(session, view, board, cells, {}, nominal, false, view.cameraGoal);
}

std::optional<std::bitset<kBoardCells>> UnlimitedCameraTargets(const Snapshot& state, const Unit& actor,
    const ActionChoice& choice)
{
    if (choice.kind != Kind::Skill) return std::nullopt;
    const auto skill = std::ranges::find(actor.skills, choice.tech, &Skill::tech);
    if (skill == actor.skills.end()) return std::nullopt;

    const Prediction* predicted = nullptr;
    if (state.preview) {
        const auto entry = std::ranges::find(state.preview->skills, choice.tech, &Prediction::tech);
        if (entry != state.preview->skills.end()) predicted = &*entry;
    }
    if (!(predicted ? predicted->unlimitedRange : skill->unlimitedRange)) return std::nullopt;
    const Aim aim = predicted ? predicted->aim : skill->aim;
    const Recipients recipients = predicted ? predicted->recipients : skill->recipients;
    const auto& area = predicted && predicted->area.fromTemplate ? predicted->area : skill->area;
    if (aim == Aim::Automatic || area.shape == Shape::Line || area.shape == Shape::Fan) return std::nullopt;

    std::bitset<kBoardCells> cells;
    for (const auto& unit : state.units) {
        if (!BoardCell(unit.cell) || !EligibleRecipient(unit, TargetsFallenAlly(*skill))) continue;
        const bool enemy = unit.enemy != actor.enemy;
        const bool relevant = aim == Aim::Ground
            ? (recipients == Recipients::All || (recipients == Recipients::Self && unit.id == actor.id)
                || (recipients == Recipients::Enemy && enemy) || (recipients == Recipients::Ally && !enemy))
            : (enemy == (aim == Aim::Enemy) && SelectableSkillRecipient(skill->command, actor, unit));
        if (relevant) cells.set(unit.cell);
    }
    return cells;
}

int NearestEnemyCell(const Snapshot& state, int owner)
{
    const auto ownPosition = CellPoint(owner);
    int nearest = -1;
    float distance = std::numeric_limits<float>::max();
    for (const auto& unit : state.units) {
        if (!unit.enemy || unit.hp <= 0 || unit.escaped || !BoardCell(unit.cell)) continue;
        const auto delta = UnitPoint(unit.cell, unit.size) - ownPosition;
        const float separation = delta.x * delta.x + delta.y * delta.y;
        if (separation < distance) {
            distance = separation;
            nearest = unit.cell;
        }
    }
    return nearest;
}

float ReadableZoom(const ViewState& view, const Viewport& board)
{
    const auto* unit = FindUnit(view.visual, view.playback ? view.playback->after.action->unit : view.visual.active);
    if (!unit) unit = FindUnit(view.visual, view.visual.owner);
    float height = 64.0f;
    if (unit) {
        if (const auto sprite = ResolvePoseSprite(unit->graphic, StandingDirection(view.visual, *unit),
            CharacterAnimation_Stand, 0, false, false, 0xffffffffu, false))
            height = static_cast<float>(std::max(1.0f, sprite->height));
    }
    const float target = std::clamp(board.Height() * 0.17f, 76.0f, 164.0f);
    return std::clamp(target / height, 0.20f, 3.0f);
}

void FramePoint(ViewState& view, const Viewport& board, ViewPoint focus, float zoom, float lift = 38.0f)
{
    const auto center = board.Center();
    // 手动视距只替换倍率。用实际目标倍率计算构图偏移，保留上游各段的追踪焦点。
    zoom = view.lockedZoom.value_or(zoom);
    // AT 固定在左侧；动作中心略向右、脚底稍低，为人物头部与数字留空间。
    const ViewPoint desired {center.x + std::min(36.0f, board.Width() * 0.04f), center.y + lift};
    const auto goal = focus - (desired - center) * (1.0f / zoom);
    view.cameraGoal = {std::clamp(goal.x, kCameraMinimum.x - 192.0f, kCameraMaximum.x + 192.0f),
        std::clamp(goal.y, kCameraMinimum.y - 192.0f, kCameraMaximum.y + 192.0f)};
    view.zoomGoal = zoom;
}

void FrameOverview(ViewState& view, const Viewport& board)
{
    const float width = std::max(1.0f, board.Width() - 132.0f);
    const float height = std::max(1.0f, board.Height() - 88.0f);
    const float zoom = std::clamp(std::min(width / (2.0f * kBoardWidth * kHalfTileWidth),
        height / (2.0f * kBoardWidth * kHalfTileHeight)), 0.20f, 2.30f);
    FramePoint(view, board, CellPoint(kBattleCenterCell), zoom, 14.0f);
}

void FrameOpening(session::ClientSession&, ViewState& view, const Viewport& board)
{
    const int owner = OwnerCell(view.visual);
    const auto* actor = FindUnit(view.visual, view.visual.active);
    const auto menu = ReadCommandMenuLayout(board.Width(), platform::gWindowHeight,
        view.zoomGoal / view.commandReferenceZoom, actor && actor->mercenary,
        actor && actor->mercenary && view.visual.mercenaryActors);
    FramePoint(view, board, actor && !actor->enemy && BoardCell(actor->cell)
        ? UnitPoint(actor->cell, actor->size) : CellPoint(owner), view.zoomGoal,
        static_cast<float>(menu.anchorLift));
}

int PlaybackTicks(const ViewPlayback& play, int milliseconds)
{
    return static_cast<int>(std::ceil(milliseconds * play.rate));
}

int PlaybackCameraStage(const ViewPlayback& play)
{
    if (play.statusRecoveryAt >= 0 && play.elapsed >= play.statusRecoveryAt) {
        return static_cast<int>(play.contacts.size()) + 2;
    }
    if (play.after.action->dance && play.after.action->dance->effect == 7) {
        return play.elapsed >= play.cameraLead ? 0 : -1;
    }
    if (play.selfDestruct) {
        if (play.elapsed >= play.cameraLead) return 0;
        return play.danceStepUntil > 0 && play.elapsed >= play.danceStepUntil ? -3 : -1;
    }
    if (play.sacrificeUnit >= 0 && play.danceStepUntil > 0 && play.elapsed >= play.danceStepUntil
        && play.elapsed < play.cameraLead) return -3;
    if (BoardCell(play.sacrificeExitCell) && play.elapsed >= play.impact) {
        return static_cast<int>(play.contacts.size());
    }
    if (play.cameraLead < 0 || play.elapsed < play.cameraLead || play.hitCells.empty()) {
        return -1;
    }
    if (play.assassin && play.elapsed >= play.impact) {
        return 1;
    }
    if ((play.seal && play.elapsed >= play.seal->reactionAt)
        || (play.pet && BoardCell(play.pet->oldCell) && BoardCell(play.pet->newCell)
            && play.elapsed >= play.pet->changeAt)) {
        return 1;
    }
    int stage = 0;
    if (!play.simultaneous || play.focusContacts) {
        for (std::size_t index = 1; index < play.contacts.size(); ++index) {
            const int previousImpact = play.contacts[index - 1].impact;
            const int impact = play.contacts[index].impact;
            if (impact == previousImpact) continue;
            const auto& previous = play.contacts[index - 1];
            const auto& current = play.contacts[index];
            const int holdUntil = previousImpact + PlaybackTicks(play, kContactHoldMs);
            const int previousEnd = previous.cover ? std::max(previous.cover->end, holdUntil) : holdUntil;
            const int leadAt = std::max(previousEnd, current.cover ? current.cover->start
                : IsStatusSpell(*play.after.action) ? current.launch - kCameraLeadTime : impact - kCameraLeadTime);
            if (play.elapsed < leadAt) {
                break;
            }
            stage = static_cast<int>(index);
        }
    }
    return stage;
}

void FrameLegacyPlayback(session::ClientSession& session, ViewState& view, const Viewport& board,
    float normalZoom, bool resized)
{
    const auto& play = *view.playback;
    const int stage = PlaybackCameraStage(play);
    const bool first = view.cameraStage == -2;
    if (view.manual || (!first && !resized && stage == view.cameraStage)) {
        return;
    }
    const auto contactStage = [&](int value) {
        return value >= 0 && static_cast<std::size_t>(value) < play.contacts.size();
    };
    if (!resized && !view.cameraTogether && contactStage(view.cameraStage) && contactStage(stage)
        && play.elapsed - view.cameraStageStarted < PlaybackTicks(play, kContactHoldMs)) {
        return;
    }
    if (view.cameraStage != stage) view.cameraStageStarted = play.elapsed;
    view.cameraStage = stage;
    const auto& action = *play.after.action;
    if (play.statusRecoveryAt >= 0 && play.elapsed >= play.statusRecoveryAt) {
        const std::array recipient {play.endCell};
        if (!FrameCells(session, view, board, recipient, recipient, view.zoomGoal, true)) {
            view.cameraGoal = ClampCamera(CellPoint(play.endCell));
        }
        return;
    }
    if (play.selfDestruct) {
        const int cell = stage == -1 && BoardCell(play.startCell) ? play.startCell : play.selfDestruct->cell;
        const std::array center {cell};
        if (stage < 0 || !FrameCells(session, view, board, play.hitCells, play.hitCells, view.zoomGoal, true)) {
            if (stage >= 0 && !view.lockedZoom) {
                const float wider = std::max(0.55f, normalZoom * 0.90f);
                if (wider < view.zoomGoal && FrameCells(session, view, board, play.hitCells, play.hitCells, wider, true)) {
                    view.framingScale = wider / normalZoom;
                    return;
                }
            }
            if (!FrameCells(session, view, board, center, center, view.zoomGoal, true)) {
                view.cameraGoal = ClampCamera(CellPoint(cell));
            }
        }
        return;
    }
    if (stage == -3 && action.dance && play.sacrificeUnit >= 0) {
        int cell = UnitCell(view.visual, play.sacrificeUnit);
        if (!BoardCell(cell)) cell = UnitCell(play.after, play.sacrificeUnit);
        if (!BoardCell(cell) && play.sacrificeUnit == action.unit) cell = action.origin;
        if (BoardCell(cell)) {
            const std::array center {cell};
            if (!FrameCells(session, view, board, center, center, view.zoomGoal, true)) {
                view.cameraGoal = ClampCamera(CellPoint(cell));
            }
        }
        return;
    }
    if (BoardCell(play.sacrificeExitCell) && play.elapsed >= play.impact) {
        const std::array focus {play.sacrificeExitCell};
        if (!FrameCells(session, view, board, play.hitCells, focus, view.zoomGoal, true)) {
            FrameCells(session, view, board, focus, focus, view.zoomGoal, true);
        }
        return;
    }
    if (action.kind == Kind::Wait && play.travel == 0 && play.hitCells.empty()) {
        return;
    }
    std::vector<int> origins;
    if (HasSacrificeEffects(action) && !BoardCell(play.startCell) && BoardCell(action.origin)) {
        origins.push_back(action.origin);
    }
    if (BoardCell(play.startCell)) {
        origins.push_back(play.startCell);
    }
    if (!play.assassin && BoardCell(play.endCell) && play.endCell != play.startCell) {
        origins.push_back(play.endCell);
    }
    const float wider = view.lockedZoom.value_or(std::max(0.55f, normalZoom * 0.90f));
    const auto tryWider = [&](std::span<const int> cells, std::span<const int> hits, std::span<const ViewPoint> offsets = {}) {
        if (wider < view.zoomGoal && FrameCells(session, view, board, cells, hits, wider, true, offsets)) {
            view.framingScale = wider / normalZoom;
            return true;
        }
        return false;
    };
    if (first || resized) {
        view.cameraTogether = false;
        if (!play.assassin && !play.pet && !play.seal && !play.hitCells.empty()) {
            auto together = origins;
            together.insert(together.end(), play.hitCells.begin(), play.hitCells.end());
            if (action.aim == Aim::Ground && BoardCell(play.targetCell)) together.push_back(play.targetCell);
            if (action.push) together.push_back(action.push->to);
            for (const auto& push : action.pushes) together.push_back(push.to);
            std::vector<ViewPoint> intercepts;
            for (const auto& contact : play.contacts) {
                if (contact.cover) {
                    intercepts.push_back(contact.cover->intercept);
                    intercepts.push_back(CellPoint(contact.cover->intendedCell) + contact.cover->aside);
                }
            }
            view.cameraTogether = FrameCells(session, view, board, together, play.hitCells, view.zoomGoal, true, intercepts)
                || tryWider(together, play.hitCells, intercepts);
        }
    }
    if (view.cameraTogether) {
        return;
    }
    if (stage < 0) {
        if (!origins.empty() && !FrameCells(session, view, board, origins, {}, view.zoomGoal, true)) {
            FrameCells(session, view, board, std::span(&origins.back(), 1), {}, view.zoomGoal, true);
        }
        return;
    }
    if (!action.summoned.empty()) {
        auto together = origins;
        together.insert(together.end(), play.hitCells.begin(), play.hitCells.end());
        if (FrameCells(session, view, board, together, play.hitCells, view.zoomGoal, true)
            || tryWider(together, play.hitCells)
            || FrameCells(session, view, board, play.hitCells, play.hitCells, view.zoomGoal, true)
            || tryWider(play.hitCells, play.hitCells)) return;
    }
    if (play.assassin) {
        const auto& strike = *action.assassin;
        const std::array focus {strike.targetCell, strike.landing};
        if (stage == 0 && (FrameCells(session, view, board, play.hitCells, play.hitCells, view.zoomGoal, true)
            || tryWider(play.hitCells, play.hitCells))) {
            return;
        }
        if (!FrameCells(session, view, board, focus, focus, view.zoomGoal, true) && !tryWider(focus, focus)) {
            view.cameraGoal = ClampCamera(Between(CellPoint(focus.front()), CellPoint(focus.back()), 0.5f));
        }
        return;
    }
    if (play.seal && stage == 1) {
        const std::array caster {play.endCell};
        FrameCells(session, view, board, caster, {}, view.zoomGoal, true);
        return;
    }
    const bool danceMoves = action.dance && !action.dance->moves.empty();
    if (!play.pet && (!play.focusContacts || danceMoves)
        && (FrameCells(session, view, board, play.hitCells, play.hitCells, view.zoomGoal, true)
        || (play.hitCells.size() > 1 && tryWider(play.hitCells, play.hitCells)))) {
        return;
    }
    int focus = play.pet && stage == 1 ? play.pet->newCell : play.hitCells.front();
    const ViewContact* contact = (!play.simultaneous || play.focusContacts)
        && static_cast<std::size_t>(stage) < play.contacts.size()
        ? &play.contacts[stage] : nullptr;
    if (contact && BoardCell(contact->cell)) {
        focus = contact->cell;
    }
    if (contact) {
        std::vector<int> simultaneous;
        for (const auto& arrival : play.contacts) {
            if (arrival.impact != contact->impact || !BoardCell(arrival.cell)) continue;
            simultaneous.push_back(arrival.cell);
            if (const auto* push = UnitPush(action, arrival.unit)) simultaneous.push_back(push->to);
        }
        if (simultaneous.size() > 1 && (FrameCells(session, view, board, simultaneous, simultaneous, view.zoomGoal, true)
            || tryWider(simultaneous, simultaneous))) return;
    }
    const auto* push = contact ? (contact->equipBreakPrimary ? nullptr : UnitPush(action, contact->unit))
        : action.push ? &*action.push : nullptr;
    if (push) {
        const std::array pushed {push->from, push->to};
        if (FrameCells(session, view, board, pushed, pushed, view.zoomGoal, true)) {
            return;
        }
        focus = push->to;
    }
    const std::span primary(&focus, 1);
    if (play.focusContacts && contact && action.command != kSacrificeCommand) {
        const int sourceCell = contact->source == action.unit ? play.endCell : UnitCell(view.visual, contact->source);
        if (BoardCell(contact->reviveCell) && contact->reviveCell != focus) {
            const std::array pair {focus, contact->reviveCell};
            if (!FrameCells(session, view, board, pair, pair, view.zoomGoal, true) && !tryWider(pair, pair)) {
                const std::span landing(&contact->reviveCell, 1);
                if (!FrameCells(session, view, board, landing, landing, view.zoomGoal, true)) {
                    view.cameraGoal = ClampCamera(CellPoint(contact->reviveCell));
                }
            }
            return;
        }
        const int second = contact->cover ? contact->cover->intendedCell : sourceCell;
        if (BoardCell(second) && second != focus) {
            const std::array pair {focus, second};
            if (contact->cover) {
                const std::array endpoints {contact->cover->intercept, CellPoint(second) + contact->cover->aside};
                if (FrameCells(session, view, board, pair, primary, view.zoomGoal, true, endpoints)
                    || tryWider(pair, primary, endpoints)) return;
                view.cameraGoal = ClampCamera(Between(CellPoint(focus), CellPoint(second), 0.5f));
                view.zoomGoal = std::min(view.zoomGoal, wider);
                return;
            }
            if (FrameCells(session, view, board, pair, primary, view.zoomGoal, true)) return;
        }
    }
    if (!FrameWithZoomRoom(session, view, board, primary, primary, normalZoom, true)) {
        view.cameraGoal = ClampCamera(CellPoint(focus));
    }
}

sora::NativeInput SoraInputForEffect(const ViewState& view, const ViewEffect& effect, int elapsed)
{
    auto input = *view.playback->soraInput;
    const auto point = EffectWorldPoint(view,effect,elapsed);
    input.origin = {point.x,point.y};
    input.scale = effect.soraScale;
    input.camera = {view.camera.x,view.camera.y};
    input.cameraZoom = std::max(0.05f,view.zoom);
    const auto selected = std::ranges::find(input.targets,effect.soraRecipient,&sora::NativeRecipient::unit);
    input.selected = selected == input.targets.end() ? 0 : static_cast<int>(selected-input.targets.begin());
    return input;
}

const craft::Playback* CurrentCraft(const ViewState& view)
{
    const auto* track = view.playback ? view.playback->craftTrack.get() : view.rehearsal.get();
    return track && track->time >= 0 && track->time < track->recipe->duration ? track : nullptr;
}

void FrameCraft(ViewState& view, const Viewport& board, const craft::Playback& track, float normalZoom)
{
    const auto actor = view.rehearsal ? craft::SampleMotion(track, track.time).point : PlaybackActorPoint(view, track.actor);
    auto shot = craft::SampleCamera(track, actor, normalZoom, board.Width(), board.Height(),
        PresentationOptions().reducedMotion);
    if (track.tech == kMountainPalmTech && view.playback && track.time >= track.recipe->impact) {
        const auto& push = view.playback->after.action->push;
        if (push && push->unit == track.target) shot.focus = PlaybackActorPoint(view, push->unit);
    }
    // 返伤可能落在箭雨画面外的射手身上。只在返程期间引导机位，保留落地前的群体构图。
    if (track.tech && view.playback) {
        const auto& play = *view.playback;
        float weight = 0.0f;
        for (const auto& contact : play.contacts) {
            if (contact.unit != track.actor || contact.counter || contact.source == track.actor
                || contact.launch >= contact.impact || play.elapsed < contact.launch) continue;
            const float follow = std::clamp(static_cast<float>(play.elapsed - contact.launch)
                / (contact.impact - contact.launch), 0.0f, 1.0f);
            const float leave = std::clamp((play.elapsed - contact.impact - 240) / 180.0f, 0.0f, 1.0f);
            weight = std::max(weight, follow * (1.0f - leave));
        }
        shot.focus = Between(shot.focus, actor, weight);
    }
    if (shot.shake > 0.0f) {
        const float phase = static_cast<float>(track.time - track.recipe->impact);
        shot.focus = shot.focus + ViewPoint{std::cos(phase * 0.073f), std::sin(phase * 0.107f)}
            * (shot.shake / view.lockedZoom.value_or(shot.zoom));
    }
    FramePoint(view, board, shot.focus, shot.zoom);
}

void FramePlayback(session::ClientSession& session, ViewState& view, const Viewport& board,
    float normalZoom, bool resized)
{
    const auto& options = PresentationOptions();
    if (!options.automaticCamera) return;
    const auto& play = *view.playback;
    const auto& action = *play.after.action;
    if (play.appearanceOnly || !BoardCell(play.startCell)) {
        FrameLegacyPlayback(session, view, board, normalZoom, resized);
        return;
    }
    const auto* recipe = sora::FindRecipe(action.tech);
    const bool global = recipe && recipe->presentation == sora::Presentation::Global;
    const bool area = recipe && recipe->presentation == sora::Presentation::Area;
    const bool landingPrelude = NeedsLandingPrelude(play);
    if (!play.focusReady) {
        if (landingPrelude && play.focusClock >= 480.0f) {
            if (global) FrameOverview(view, board);
            else if (!play.hitCells.empty()) {
                if (!FrameWithZoomRoom(session, view, board, play.hitCells, play.hitCells, normalZoom)) FrameOverview(view, board);
            } else if (BoardCell(play.targetCell)) FramePoint(view, board, CellPoint(play.targetCell), normalZoom);
        } else {
            FramePoint(view, board, UnitPoint(play.startCell, FindUnit(view.visual, action.unit)
                ? FindUnit(view.visual, action.unit)->size : 1), normalZoom);
        }
        return;
    }
    const int lead = play.cameraLead;
    if (global && play.elapsed >= std::max(play.travel, lead)) {
        FrameOverview(view, board);
        return;
    }
    if (options.reducedMotion) {
        if (view.cameraStage != -2 && !resized) return;
        std::vector<int> cells {play.startCell, play.endCell};
        cells.insert(cells.end(), play.hitCells.begin(), play.hitCells.end());
        if (!FrameWithZoomRoom(session, view, board, cells, play.hitCells, normalZoom)) FrameOverview(view, board);
        view.cameraStage = 0;
        return;
    }
    // 誓约守护只在本次真实接触短切骑士；相同槽位的普通护卫继续走旧抢位逻辑。
    if (!view.manual && play.elapsed >= play.travel) {
        for (const auto& contact : play.contacts) {
            if (!contact.oathGuard || contact.guard < 0 || play.elapsed < contact.impact - 110
                || play.elapsed >= contact.impact + 218) continue;
            FramePoint(view, board, PlaybackActorPoint(view, contact.guard), normalZoom);
            return;
        }
    }
    // 保留特殊位移/护卫/反击的原接触构图，不用普通模板抹掉已核语义。
    if (play.assassin || play.pet || play.seal || play.selfDestruct || play.sacrificeUnit >= 0
        || std::ranges::any_of(play.contacts, [&](const ViewContact& contact) {
            if (!play.craftTrack || !play.craftTrack->tech) return contact.cover || contact.counter;
            return contact.counter && play.elapsed >= contact.start && play.elapsed < contact.end;
        })) {
        FrameLegacyPlayback(session, view, board, normalZoom, resized);
        return;
    }
    if (play.elapsed < play.travel || (play.exitStart >= 0 && play.elapsed >= play.exitStart)) {
        FramePoint(view, board, PlaybackActorPoint(view, action.unit), normalZoom);
        return;
    }
    if (const auto* track = CurrentCraft(view); track && !view.manual) {
        FrameCraft(view, board, *track, normalZoom);
        return;
    }
    if (play.soraPlayback && play.soraInput) for (const auto& effect : play.effects) {
        const int elapsed = play.elapsed-effect.start;
        const auto* track = sora::FindTrack(effect.soraTrack);
        if (!track || !track->native || elapsed<0 || elapsed>=effect.duration) continue;
        // 同一受体已进入命中阶段后保持落点构图。
        if (std::ranges::any_of(play.contacts,[&](const ViewContact& contact) {
            return contact.unit==effect.soraRecipient && play.elapsed>=contact.impact;
        })) continue;
        const auto input = SoraInputForEffect(view,effect,elapsed);
        if (const auto focus = sora::NativeTrackFocus(effect.soraTrack,elapsed+effect.soraSampleOffset,
            effect.soraSampleDuration,input,*play.soraPlayback)) {
            FramePoint(view,board,{(*focus)[0],(*focus)[1]},normalZoom,24.0f);
            return;
        }
    }
    // 飞行相机读取与实际特效相同的路径和高度，短弹道留给双方构图。
    std::bitset<kBoardCells> arrivedProjectiles;
    for (const auto& effect : play.effects) {
        if (effect.flightTime >= 240 && BoardCell(effect.cell)
            && play.elapsed >= effect.start + effect.flightTime) arrivedProjectiles.set(effect.cell);
    }
    for (const auto& effect : play.effects) {
        const int elapsed = play.elapsed - effect.start;
        if (effect.flightTime < 240 || elapsed < 0 || elapsed >= effect.flightTime) continue;
        // 同落点连续弹体在首发到达后保留命中构图，后续发射不把镜头带回半途。
        if (BoardCell(effect.cell) && arrivedProjectiles.test(effect.cell)) continue;
        auto focus = EffectWorldPoint(view, effect, elapsed);
        if (const auto* track = sora::FindTrack(effect.soraTrack)) {
            const auto offset = sora::TrackOffset(*track, elapsed + effect.soraSampleOffset, effect.soraSampleDuration);
            focus = focus + ViewPoint{offset[0], offset[1]} * effect.soraScale;
        }
        FramePoint(view, board, focus, normalZoom, 24.0f);
        return;
    }
    if (play.hitCells.empty() || play.elapsed < lead) {
        const auto focus = landingPrelude && BoardCell(play.targetCell)
            ? CellPoint(play.targetCell) : PlaybackActorPoint(view, action.unit);
        FramePoint(view, board, focus, normalZoom);
        return;
    }
    if (area || (play.simultaneous && play.hitCells.size() > 1)) {
        if (!FrameWithZoomRoom(session, view, board, play.hitCells, play.hitCells, normalZoom)) FrameOverview(view, board);
        return;
    }
    const int stage = PlaybackCameraStage(play);
    const auto* contact = stage >= 0 && static_cast<std::size_t>(stage) < play.contacts.size() ? &play.contacts[stage] : nullptr;
    const int target = contact ? contact->unit : -1;
    const int cell = contact && BoardCell(contact->cell) ? contact->cell : play.hitCells.front();
    const auto targetPoint = target >= 0 ? PlaybackActorPoint(view, target) : CellPoint(cell);
    const auto actorPoint = PlaybackActorPoint(view, action.unit);
    const float distance = std::hypot(targetPoint.x - actorPoint.x, targetPoint.y - actorPoint.y) * normalZoom;
    // 近身双方保持同框；落点法术以受体为焦点，不带回远处施术者。
    const std::array targetCells {cell};
    if (play.pose != CharacterAnimation_Cast && distance < board.Width() * 0.46f) {
        const std::array cells {play.endCell, cell};
        const std::array points {actorPoint, targetPoint};
        if (FrameCells(session, view, board, cells, targetCells, view.zoomGoal, false, points,
            Between(actorPoint, targetPoint, 0.55f))) return;
        if (FrameWithZoomRoom(session, view, board, cells, targetCells, normalZoom)) return;
    }
    // 大体型受体沿真实图档轮廓和伤害留白求倍率，不只把脚底居中。
    if (!FrameWithZoomRoom(session, view, board, targetCells, targetCells, normalZoom, false, targetPoint))
        FramePoint(view, board, targetPoint, std::min(normalZoom, 0.55f));
}

bool CameraKeyboardAllowed(session::ClientSession& session)
{
    const auto& ui = session.UiFrame();
    return platform::IsClientWindowForeground() && platform::IsSessionInputTarget(session) && ui.ime.composition.empty()
        && ui.ime.candidateList == nullptr && ui.focusedInput.winId < 0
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

void EaseManualZoom(ViewState& view, float delta)
{
    const float offset = view.zoom - view.zoomGoal;
    if (std::abs(offset) < 0.0001f) {
        view.zoom = view.zoomGoal;
        view.zoomVelocity = 0.0f;
        return;
    }
    // 临界阻尼让缩放在连续输入时保持速度，又能在反向滚动时平稳收住。
    const float response = 1.0f / (PresentationOptions().reducedMotion ? 65.0f : 100.0f);
    const float speedLimit = -offset * response;
    const float velocity = std::clamp(view.zoomVelocity, std::min(0.0f, speedLimit), std::max(0.0f, speedLimit));
    const float tangent = velocity + response * offset;
    const float decay = std::exp(-response * delta);
    view.zoom = view.zoomGoal + (offset + tangent * delta) * decay;
    view.zoomVelocity = (velocity - response * tangent * delta) * decay;
}

void KeepCommandActorInView(ViewState& view, const Viewport& board, const Unit& actor, ViewPoint previousAnchor)
{
    // 浮窗可换到另一侧，滚轮缩放只需保留行动者本身的可见范围。
    const auto anchor = ScreenPoint(view, board, UnitPoint(actor.cell, actor.size));
    const float margin = std::min(32.0f * actor.size * view.zoom, board.Width() * 0.5f);
    const float above = std::min(64.0f * view.zoom, board.Height() * 0.5f);
    const ViewPoint limited {
        std::clamp(anchor.x, std::min(board.left + margin, previousAnchor.x),
            std::max(board.right - margin, previousAnchor.x)),
        std::clamp(anchor.y, std::min(board.top + above, previousAnchor.y),
            std::max(board.bottom - 24.0f, previousAnchor.y))};
    const auto shift = (anchor - limited) * (1.0f / view.zoom);
    view.camera = view.camera + shift;
    view.cameraGoal = view.cameraGoal + shift;
}

void ApplyCameraZoom(ViewState& view, float steps, std::optional<ViewPoint> anchor)
{
    const float start = view.lockedZoom.value_or(view.zoom);
    view.lockedZoom = std::clamp(start * std::pow(1.05f, steps), 0.20f, 3.50f);
    view.zoomGoal = *view.lockedZoom;
    view.wheelAnchor = anchor;
}

void UpdateCamera(session::ClientSession& session, ViewState& view, const Viewport& board,
    int mx, int my, bool interactive, bool ready, float delta)
{
    const auto& battle = session.Tactical();
    const auto gamepadPan = std::exchange(view.gamepadPan, ViewPoint{});
    const int gamepadZoom = std::exchange(view.gamepadZoomDirection, 0);
    const bool targeting = interactive && IsTargeting(session);
    const bool resized = view.viewportWidth != board.Width() || view.viewportHeight != board.Height();
    const auto* active = FindUnit(view.visual, view.visual.active);
    const auto control = ResolveControl(session);
    const auto* source = control.commandSession ? &control.commandSession->Tactical() : nullptr;
    std::optional<std::bitset<kBoardCells>> wideTargets;
    if (targeting && source && source->latest && battle.controls && battle.controls->selection) {
        const auto& state = *source->latest;
        if (const auto* actor = FindUnit(state, state.active)) {
            wideTargets = UnlimitedCameraTargets(state, *actor, *battle.controls->selection);
        }
    }
    const bool enteringTargets = !view.targeting && targeting;
    const bool leavingTargets = view.targeting && !targeting;
    if (enteringTargets) {
        view.selectionCamera = view.cameraGoal;
        view.selectionZoom = view.zoomGoal;
        view.selectionManual = view.manual;
        view.selectionSequence = view.visual.sequence;
        view.manual = false;
    }
    const bool targetChanged = view.targeting != targeting || view.wideTargeting != wideTargets.has_value();
    const auto range = wideTargets ? *wideTargets
        : targeting ? CurrentHighlight(session).range : std::bitset<kBoardCells>{};
    const bool rangeChanged = view.targetRange != range;
    view.targetRange = range;
    view.targeting = targeting;
    view.wideTargeting = wideTargets.has_value();
    const bool localTurn = ready && control.synchronized && source && source->latest && !source->submitted
        && !view.visual.opening && active && active->hp > 0 && !active->enemy
        && active->owner == source->latest->owner;
    const bool turnChanged = localTurn && view.turnSequence != view.visual.sequence;
    if (turnChanged) view.turnSequence = view.visual.sequence;
    const bool centralTurn = turnChanged && control.centralized && BoardCell(active->cell);

    if (interactive && CameraKeyboardAllowed(session)
        && (platform::ReadSessionKeyState(session, 0x24) & 4u) != 0) { // Home 恢复自动构图
        static_cast<void>(ResetTacticalCamera(session));
    }
    const bool reset = std::exchange(view.cameraResetPending, false);
    if (reset) {
        view.manual = false;
        view.lockedZoom.reset();
        view.wheelAnchor.reset();
        view.zoomVelocity = 0.0f;
        view.selectionCamera.reset();
        view.cameraStage = -2;
    }
    if ((turnChanged && !centralTurn) || targetChanged || resized || reset || (wideTargets && rangeChanged)) {
        view.framingScale = 1.0f;
    }

    const float normal = ReadableZoom(view, board);
    view.commandReferenceZoom = std::max(0.55f, normal);
    const float nominal = targeting ? BaseZoom(board) : normal;
    const auto takeManual = [&] {
        if (view.manual) return;
        view.manual = true;
        view.cameraGoal = view.camera;
        view.zoomGoal = view.lockedZoom.value_or(view.zoom > 0.0f ? view.zoom : normal);
        view.zoomVelocity = 0.0f;
    };
    const bool menusOpen = battle.controls && (battle.controls->commands || battle.controls->skills || battle.controls->optionMenu);
    const bool cameraInput = interactive && !view.playback && !view.rehearsal && !menusOpen;
    const int gamepadCell = targeting && battle.controls ? battle.controls->gamepadAimCell : -1;
    const bool pointer = cameraInput && !BoardCell(gamepadCell) && board.Contains(mx, my)
        && !ControlsCover(session, mx, my);
    if (!view.manual) view.zoomGoal = view.lockedZoom.value_or(std::max(0.55f, nominal * view.framingScale));
    const bool initializing = view.zoom == 0.0f;
    const bool initialFraming = view.openingFocus && !targeting;
    if (initializing || (initialFraming && !view.manual
        && ((turnChanged && !centralTurn) || resized || targetChanged || reset))) {
        FrameOpening(session, view, board);
        const int owner = OwnerCell(view.visual);
        const std::array local {owner, NearestEnemyCell(view.visual, owner)};
        KeepClippedLargeUnit(session, view, board, local, nominal);
        if (initializing) {
            view.camera = view.cameraGoal;
            view.zoom = view.zoomGoal;
        }
    }
    view.viewportWidth = board.Width();
    view.viewportHeight = board.Height();

    if (view.playback) {
        FramePlayback(session, view, board, normal, resized);
    } else if (view.rehearsal) {
        if (!view.manual && PresentationOptions().automaticCamera)
            FrameCraft(view, board, *view.rehearsal, normal);
    } else if (centralTurn && !targeting && !resized && !reset) {
        const auto point = ScreenPoint(view, board, UnitPoint(active->cell, active->size));
        const int x = static_cast<int>(point.x);
        const int y = static_cast<int>(point.y);
        if (!board.Contains(x, y) || ControlsObscure(session, x - 12, y - 12, x + 12, y + 12)) {
            const std::array focus{active->cell};
            if (!FrameCells(session, view, board, focus, {}, view.zoomGoal, true)) {
                view.cameraGoal = ClampCamera(CellPoint(active->cell));
            }
        }
    } else if (!initialFraming && !view.manual && (turnChanged || targetChanged || resized || rangeChanged || reset)) {
        const int owner = targeting && control.centralized && active ? active->cell : OwnerCell(view.visual);
        std::vector<int> cells {owner};
        if (targeting) {
            for (int cell = 0; cell < kBoardCells; ++cell) {
                if (cell != owner && range.test(cell)) cells.push_back(cell);
            }
        } else {
            const int nearest = NearestEnemyCell(view.visual, owner);
            if (BoardCell(nearest)) cells.push_back(nearest);
        }
        std::optional<ViewPoint> anchor;
        if (targeting && !wideTargets) anchor = view.cameraGoal;
        const bool framed = wideTargets ? FrameWithZoomRoom(session, view, board, cells, {}, nominal)
            : FrameCells(session, view, board, cells, {}, view.zoomGoal, false, {}, anchor);
        if (!framed && !FrameCells(session, view, board, std::span(&owner, 1), {}, view.zoomGoal, false, {}, anchor)) {
            view.cameraGoal = ClampCamera(CellPoint(owner));
        }
        if (!targeting) KeepClippedLargeUnit(session, view, board, cells, nominal);
    }

    if (!view.playback && !view.rehearsal && !view.manual) {
        if (targeting) {
            // 锁定视距时沿用上方选取范围的焦点，避免高倍率下强行居中整张棋盘。
            if (!view.lockedZoom) FrameOverview(view, board);
        }
        else if (localTurn && (turnChanged || resized || targetChanged || reset || !menusOpen))
            FrameOpening(session, view, board);
    }
    if (leavingTargets && !view.playback && view.selectionCamera && view.selectionSequence == view.visual.sequence) {
        view.cameraGoal = *view.selectionCamera;
        view.zoomGoal = view.lockedZoom.value_or(view.selectionZoom);
        view.manual = view.selectionManual;
        view.selectionCamera.reset();
    }
    if (!view.playback && source && source->submitted && source->pendingSubmission
        && source->pendingSubmission->lease == view.visual.lease
        && source->pendingSubmission->sequence == view.visual.sequence
        && PresentationOptions().automaticCamera && !view.manual) {
        if (const auto* pending = FindUnit(view.visual,source->pendingSubmission->actor); pending && BoardCell(pending->cell))
            FramePoint(view,board,UnitPoint(pending->cell,pending->size),normal);
    }
    // 先算完选目标的全景、退出选目标时的还原和动作构图，再消费本帧滚轮。
    // 单位、障碍及其透明图块都属于地图；只有真实控件、拖动和滚动列表占用滚轮。
    // 滚轮不再接管镜头平移；动作演出只跟踪原本的施法者、弹道和落点。
    const bool tracking = view.playback || view.rehearsal || (source && source->submitted);
    if (tracking || turnChanged || targetChanged || resized) view.wheelAnchor.reset();
    if (interactive && !reset && view.zoom > 0.0f && platform::ReadSessionMouseHeldButtons(session) == 0) {
        const auto wheel = std::bit_cast<std::int32_t>(platform::ReadSessionMouseWheelDelta(session));
        if (gamepadZoom) {
            ApplyCameraZoom(view, 2.0f * static_cast<float>(gamepadZoom),
                tracking ? std::nullopt : std::optional{board.Center()});
        } else if (wheel && board.Contains(mx, my) && !ControlsBlockWheel(session, mx, my)) {
            ApplyCameraZoom(view, -static_cast<float>(wheel) / 120.0f,
                tracking ? std::nullopt : std::optional{ViewPoint{static_cast<float>(mx), static_cast<float>(my)}});
        }
    }
    auto keyboard = cameraInput ? CameraKeys(session) : ViewPoint{};
    if (interactive && !tracking && !reset && (gamepadPan.x != 0.0f || gamepadPan.y != 0.0f))
        keyboard = gamepadPan;
    if (BoardCell(gamepadCell) && !tracking && keyboard.x == 0.0f && keyboard.y == 0.0f) {
        // 保持手柄焦点可见，沿用原视距以及退出选目标后的原镜头位置。
        const auto point = CellPoint(gamepadCell);
        const auto projected = board.Center() + (point - view.cameraGoal) * view.zoomGoal;
        constexpr float margin = 56.0f;
        if (projected.x < board.left + margin || projected.x > board.right - margin
            || projected.y < board.top + margin || projected.y > board.bottom - margin) {
            view.cameraGoal = ClampCamera(point);
            view.wheelAnchor.reset();
        }
    }
    ViewPoint edge;
    if (pointer && keyboard.x == 0.0f && keyboard.y == 0.0f) {
        constexpr float width = 24.0f;
        edge.x = mx < board.left + width ? (mx - board.left - width) / width
            : std::max(0.0f, (mx - board.right + width) / width);
        edge.y = my < board.top + width ? (my - board.top - width) / width
            : std::max(0.0f, (my - board.bottom + width) / width);
    }
    const auto sign = [](float value) { return (value > 0.0f) - (value < 0.0f); };
    if (sign(edge.x) != sign(view.edgeDirection.x) || sign(edge.y) != sign(view.edgeDirection.y)) {
        view.edgeTime = 0.0f;
    }
    view.edgeDirection = edge;
    if (edge.x != 0.0f || edge.y != 0.0f) {
        view.edgeTime = std::min(150.0f, view.edgeTime + delta);
        if (view.edgeTime >= 150.0f && keyboard.x == 0.0f && keyboard.y == 0.0f) keyboard = edge;
    } else {
        view.edgeTime = 0.0f;
    }
    const float motion = std::hypot(keyboard.x, keyboard.y);
    if (motion > 0.0f) {
        takeManual();
        view.wheelAnchor.reset();
        view.cameraGoal = view.camera = ClampCamera(view.camera
            + keyboard * (delta * 0.48f / (view.zoom * std::max(1.0f, motion))));
    }
    const bool following = view.rehearsal || (view.playback && view.playback->focusReady);
    const float smoothing = PresentationOptions().reducedMotion ? 90.0f : following ? 80.0f : 145.0f;
    const auto blend = 1.0f - std::exp(-delta / smoothing);
    const auto* commandActor = ready && active && BoardCell(active->cell) && (view.manual || view.wheelAnchor)
        && view.zoom != view.zoomGoal && motion == 0.0f && battle.controls && battle.controls->commands
        && battle.controls->active == active->id ? active : nullptr;
    const auto previousAnchor = commandActor ? ScreenPoint(view, board, UnitPoint(commandActor->cell, commandActor->size)) : ViewPoint{};
    if (view.manual || view.lockedZoom) {
        const float oldZoom = view.zoom;
        EaseManualZoom(view, delta);
        if (view.wheelAnchor && oldZoom > 0.0f && view.zoom != oldZoom) {
            // 按每帧实际倍率补偿相机，选中的格子不会在缩放中从指针下滑走。
            const auto shift = (*view.wheelAnchor - board.Center()) * (1.0f / oldZoom - 1.0f / view.zoom);
            view.camera = ClampCamera(view.camera + shift);
            view.cameraGoal = ClampCamera(view.cameraGoal + shift);
        }
        if (view.zoom == view.zoomGoal) view.wheelAnchor.reset();
    } else {
        view.zoom += (view.zoomGoal - view.zoom) * blend;
        view.zoomVelocity = 0.0f;
    }
    view.camera = Between(view.camera, view.cameraGoal, blend);
    if (commandActor) KeepCommandActorInView(view, board, *commandActor, previousAnchor);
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

void AddBeamEdges(std::vector<CanvasShape>& lines, const ViewState& view, const Viewport& board,
    int origin, int target, int width, std::uint32_t color)
{
    if (width <= 0) return;
    for (float side : {-0.5f, 0.5f}) {
        ViewPoint start{}, end{};
        if (BeamSegment(origin, target, side * static_cast<float>(width), start, end))
            AddLine(lines, ScreenPoint(view, board, start), ScreenPoint(view, board, end), color, 2);
    }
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

void PrepareFloorUnderlay(TerrainSample& sample)
{
    constexpr int size = TerrainSample::size;
    constexpr int first = TerrainSample::first;
    constexpr int radius = 4;
    std::bitset<size * size> source;
    for (int i = 0; i < size * size; ++i) {
        if (sample.attributes[i] == 0 || world::ResolveMapGraphicNumber_46CF00(sample.tiles[i]) <= 999) continue;
        const auto* info = TerrainGraphic(sample.tiles[i]);
        if (info && info->w > 0 && info->h > 0) source.set(i);
    }
    // 已采样的对象底下若只有地板标记，才用同层近邻原图垫底。
    for (int y = first; y < first + size; ++y) {
        for (int x = first; x < first + size; ++x) {
            const int i = TerrainIndex(x, y);
            if (sample.attributes[i] == 0 || sample.tiles[i] == 0 || sample.objects[i] == 0
                || world::ResolveMapGraphicNumber_46CF00(sample.tiles[i]) > 999) continue;
            auto& underlay = sample.floorUnderlay[i];
            for (int distance = 1; distance <= radius && underlay == 0; ++distance) {
                for (int dx = -distance; dx <= distance && underlay == 0; ++dx) {
                    const int dy = distance - std::abs(dx);
                    const int above = TerrainIndex(x + dx, y - dy);
                    const int below = TerrainIndex(x + dx, y + dy);
                    if (above >= 0 && source.test(above)) underlay = sample.tiles[above];
                    else if (dy != 0 && below >= 0 && source.test(below)) underlay = sample.tiles[below];
                }
            }
        }
    }
}

#include "TacticalStandScenery.inc"

// 只补战场画面，绝不写回探索缓存。替代场地不保留旧墙、出口和可交互物件。
void PrepareBattleGround(ViewState& view)
{
    auto& sample = view.terrain;
    const auto& ground = *view.ground;
    const auto usable = [](std::uint16_t tile) {
        const auto* info = TerrainGraphic(tile);
        return info && info->w > 0 && info->h > 0;
    };
    std::uint16_t base = static_cast<std::uint16_t>(ground.theme);
    if (!usable(base)) base = 0;
    int valid = 0, missing = 0, nearest = kBoardCells;
    for (int cell = 0; cell < kBoardCells; ++cell) {
        const int x = cell % kBoardWidth, y = cell / kBoardWidth;
        const int i = TerrainIndex(x, y);
        if (!sample.attributes[i]) continue;
        const auto tile = sample.floorUnderlay[i] ? sample.floorUnderlay[i] : sample.tiles[i];
        if (!usable(tile)) { ++missing; continue; }
        ++valid;
        const int distance = std::abs(x - kBoardWidth / 2) + std::abs(y - kBoardWidth / 2);
        if (distance < nearest && !view.visual.blocked.test(cell) && !sample.objects[i]
            && (!base || nearest < kBoardCells)) {
            nearest = distance;
            base = tile;
        }
    }
    if (!base) base = ground.mapType == 1 ? 7623 : 1003;
    if (!usable(base)) base = 0;
    const bool arena = ground.arena != 0;
    if (arena) sample = {};
    view.sceneryScene = ResolveSceneryScene(view);
    view.bossTerrain = arena && PrepareBossScenery(view);
    if (view.bossTerrain) {
        const auto* stage = FindIceWindScenery(view.sceneryScene);
        base = stage ? stage->base : view.sceneryScene == 1100401 ? 7665 :
            view.sceneryScene == 1550701 ? 5028 : FindCurseScenery(view.sceneryScene) ? 2363 : 3604;
    }
    // 战场外沿用暗化地面延展背景，绝不从模板推导世界地图或复制交互对象。
    if (base && (arena || ground.mapType == 1)) {
        constexpr int size = TerrainSample::size;
        for (int i = 0; i < size * size; ++i) {
            const int x = i % size + TerrainSample::first, y = i / size + TerrainSample::first;
            if (!BoardXY(x, y) && !sample.attributes[i]) {
                sample.tiles[i] = base;
                sample.attributes[i] = 1;
                sample.objects[i] = 0;
            }
        }
    }
    const std::uint16_t rock = usable(17955) ? 17955 : 0;
    for (int cell = 0; cell < kBoardCells; ++cell) {
        const int x = cell % kBoardWidth, y = cell / kBoardWidth;
        const int i = TerrainIndex(x, y);
        const bool wall = view.visual.blocked.test(cell);
        if (!sample.attributes[i]) {
            sample.attributes[i] = 1;
            sample.tiles[i] = base;
            sample.objects[i] = wall && (arena || ground.mapType == 1) ? rock : 0;
        } else if (!usable(sample.floorUnderlay[i] ? sample.floorUnderlay[i] : sample.tiles[i])) {
            sample.floorUnderlay[i] = base;
        }
    }
    const int report = ground.arena * 1000000 + valid * 1000 + missing;
    if (report != view.terrainReport) {
        const auto& state = view.visual;
        RecordActionLatency(arena ? "terrain-arena" : valid == 0 ? "terrain-fallback" :
            valid < kBoardCells ? "terrain-partial" : "terrain-full",
            state.lease, state.sequence, state.revision, -1, report);
        view.terrainReport = report;
    }
}

void DrawFloor(const ViewState& view, const Viewport& board, const Viewport& fullClient)
{
    static_cast<void>(render::DrawRectangle(static_cast<std::int16_t>(fullClient.left),
        static_cast<std::int16_t>(fullClient.top), static_cast<std::int16_t>(fullClient.Width()),
        static_cast<std::int16_t>(fullClient.Height()), 1, 0xff514d3fu));
    std::array floor {ShapeStyle(CanvasShapeType::Path, 0xff625d4bu),
        ShapeStyle(CanvasShapeType::Path, 0xff66614eu),
        ShapeStyle(CanvasShapeType::Path, 0xff514d3fu),
        ShapeStyle(CanvasShapeType::Path, 0xff555041u)};
    const float halfW = kHalfTileWidth * view.zoom;
    const float halfH = kHalfTileHeight * view.zoom;
    const auto center = board.Center();
    const auto worldPoint = [&](int x, int y) {
        return view.camera + (ViewPoint{static_cast<float>(x), static_cast<float>(y)} - center) * (1.0f / view.zoom);
    };
    const auto first = worldPoint(fullClient.left, fullClient.top);
    const auto last = worldPoint(fullClient.right, fullClient.bottom);
    const int top = static_cast<int>(std::floor(first.y / kHalfTileHeight)) - 3;
    const int left = static_cast<int>(std::floor(first.x / kHalfTileWidth)) - 3;
    const int bottom = static_cast<int>(std::ceil(last.y / kHalfTileHeight)) + 3;
    const int right = static_cast<int>(std::ceil(last.x / kHalfTileWidth)) + 3;
    // 本层按等角行、列采样，棋盘之外保留同一地图的连续地板。
    for (int row = bottom; row >= top; --row) {
        for (int column = right - ((right - row) & 1); column >= left; column -= 2) {
            const int gx = (column - row) / 2;
            const int gy = (column + row) / 2;
            const auto p = ScreenPoint(view, board, TilePoint(static_cast<float>(gx), static_cast<float>(gy)));
            const bool inside = BoardXY(gx, gy);
            if (fullClient.Intersects(p.x - halfW, p.y - halfH, 2.0f * halfW, 2.0f * halfH)) {
                AddDiamond(floor[(inside ? 0 : 2) + (gx & 1)], p, halfW, halfH);
            }
            const int index = TerrainIndex(gx, gy);
            if (index < 0 || view.terrain.attributes[index] == 0) {
                continue;
            }
            const auto tile = view.terrain.floorUnderlay[index] != 0
                ? view.terrain.floorUnderlay[index] : view.terrain.tiles[index];
            const auto* info = TerrainGraphic(tile);
            if (info == nullptr || info->w <= 0 || info->h <= 0) {
                continue;
            }
            const ViewPoint anchor {p.x + info->x * view.zoom, p.y + info->y * view.zoom};
            if (fullClient.Intersects(anchor.x, anchor.y, info->w * view.zoom, info->h * view.zoom)) {
                const auto style = GraphicStyle(inside ? 0xffffffffu : 0xffc4c4c4u);
                static_cast<void>(render::DrawZoomedGraphic(anchor.x, anchor.y, view.zoom,
                    4, static_cast<int>(info->seqNo), style, true));
            }
        }
    }
    // 时空之门原图由 4×4 幅连续背景组成。缺任一块时保留整张备用地板。
    if (view.bossTerrain && view.sceneryScene == 2000401) {
        std::array<int, 16> images{};
        for (int i = 0; i < 16; ++i) {
            const auto* info = TerrainGraphic(static_cast<std::uint16_t>(10318 + i));
            if (!info || info->w != 300 || info->h != 300) {
                QueueCanvas(fullClient, 3, floor);
                return;
            }
            images[i] = static_cast<int>(info->seqNo);
        }
        const auto p = ScreenPoint(view, board, TilePoint(8.0f, 8.0f));
        const auto style = GraphicStyle(0xffffffffu);
        for (int i = 0; i < 16; ++i) {
            const float x = p.x + (i % 4 - 2) * 300.0f * view.zoom;
            const float y = p.y + (i / 4 - 2) * 300.0f * view.zoom;
            if (fullClient.Intersects(x, y, 300.0f * view.zoom, 300.0f * view.zoom))
                static_cast<void>(render::DrawZoomedGraphic(x, y, view.zoom, 5, images[i], style, true));
        }
    }
    QueueCanvas(fullClient, 3, floor);
}

void PrepareTerrainObjects(TerrainSample& sample)
{
    constexpr int first = TerrainSample::first;
    constexpr int last = first + TerrainSample::size;
    for (int y = first; y < last; ++y) {
        for (int x = first; x < last; ++x) {
            const int index = TerrainIndex(x, y);
            const auto* graphic = TerrainGraphic(sample.objects[index]);
            if (!graphic || graphic->w <= 0 || graphic->h <= 0) continue;
            const auto anchor = TilePoint(static_cast<float>(x), static_cast<float>(y));
            sample.objectSprites.push_back({
                anchor + ViewPoint{static_cast<float>(graphic->x), static_cast<float>(graphic->y)},
                {static_cast<float>(graphic->w), static_cast<float>(graphic->h)},
                static_cast<int>(graphic->seqNo), anchor.y, BoardXY(x, y)
            });
        }
    }
}

// These checks govern which obstacle outlines a sprite can replace. The object
// layer renders separately, including decorative objects and scenery beyond the board.
std::bitset<kBoardCells> FindObstacleCoverage(const ViewState& view)
{
    std::bitset<kBoardCells> covered;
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
        const ViewPoint offset {static_cast<float>(info->x), static_cast<float>(info->y)};
        const auto native = offset - TilePoint(hx, hy);
        const float reach = static_cast<float>(info->sx + info->sy) * 0.5f;
        if (native.x < -reach * kHalfTileWidth - 8.0f || native.x + info->w > reach * kHalfTileWidth + 8.0f
            || native.y < -reach * kHalfTileHeight - 36.0f || native.y + info->h > reach * kHalfTileHeight + 4.0f
            || native.y + info->h < -reach * kHalfTileHeight * 0.5f) {
            continue;
        }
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
        covered |= footprint;
    }
    return covered;
}

void AddRing(std::vector<CanvasShape>& shapes, ViewPoint center, float rx, float ry, std::uint32_t color,
    bool dashed = false)
{
    const auto point = [&](int i) {
        const auto angle = 2.0f * std::numbers::pi_v<float> * i / 36.0f;
        return ViewPoint{center.x + rx * std::cos(angle), center.y + ry * std::sin(angle)};
    };
    if (dashed) {
        for (int i = 0; i < 36; i += 3) AddLine(shapes, point(i), point(i + 2), color, 2);
        return;
    }
    auto shape = ShapeStyle(CanvasShapeType::PathBorder, color);
    shape.thickness = 2;
    shape.closed = true;
    for (int i = 0; i < 36; ++i) shape.points.push_back(Canvas(point(i)));
    shapes.push_back(std::move(shape));
}

bool LostCastWarningTarget(const Cast& cast)
{
    if (cast.aim != Aim::Enemy && cast.aim != Aim::Ally) return false;
    const bool tracked = IsMissileLine(cast) || (cast.command == kDeathCommand && cast.area.shape == Shape::Single);
    return cast.target == -1 || (tracked && cast.cell == -1 && cast.direction == -1);
}

void AddCastWarning(const ViewState& view, const Viewport& board, const Snapshot& state, const Cast& cast,
    std::bitset<kBoardCells>& hostile, std::bitset<kBoardCells>& friendly, std::vector<CanvasShape>& lines)
{
    if (LostCastWarningTarget(cast)) return;
    const auto* caster = FindUnit(state, cast.unit);
    if (caster == nullptr || caster->hp <= 0) {
        return;
    }
    const bool revive = cast.command == 50 || cast.tech == kHomeHymnTech;
    const bool ally = cast.aim == Aim::Ally || cast.recipients == Recipients::Ally || cast.recipients == Recipients::Self;
    auto& cells = ally ? friendly : hostile;
    if (cast.warningCells.any()) {
        // 第四批只信已公开的整格落区。旧包及追踪形态仍由原蓄力表现处理。
        cells |= cast.warningCells;
        return;
    }
    if (cast.barrierSide) {
        for (const auto& unit : state.units) {
            if (unit.enemy == (*cast.barrierSide == 1) && !unit.escaped
                && unit.graphic > 0 && BoardCell(unit.cell)) {
                friendly |= Footprint(unit);
            }
        }
        return;
    }
    if (cast.command == kSelfDestructCommand) {
        const int center = caster->cell;
        const auto area = TacticalAreaCells(cast.area, center, center, 0);
        for (const auto& unit : state.units) {
            const auto footprint = Footprint(unit);
            if (unit.enemy != caster->enemy && EligibleRecipient(unit, false) && (area & footprint).any()) {
                cells |= footprint;
            }
        }
        const float radius = TacticalCircleRadius(cast.area, cast.radius) * std::numbers::sqrt2_v<float>;
        AddRing(lines, ScreenCell(view, board, center),
            radius * kHalfTileWidth * view.zoom, radius * kHalfTileHeight * view.zoom, 0xffffdf71u);
        return;
    }
    if (cast.aim == Aim::Automatic) {
        for (const auto& unit : state.units) {
            const bool recipient = cast.recipients == Recipients::Self ? unit.id == caster->id
                : cast.recipients == Recipients::All || (unit.enemy == caster->enemy) == ally;
            if (recipient && EligibleRecipient(unit, revive)) cells |= Footprint(unit);
        }
        return;
    }
    if (IsAttributeDance(cast.command)) {
        const auto* center = FindUnit(state, cast.target);
        if (!center || !EligibleRecipient(*center, false) || !BoardCell(center->cell)
            || (caster->enemy == center->enemy) != ally) return;
        const auto area = TacticalAreaCells(cast.area, caster->cell, center->cell, 0);
        cells |= area;
        for (const auto& unit : state.units) {
            const auto footprint = Footprint(unit);
            if ((unit.enemy == caster->enemy) == ally && EligibleRecipient(unit, false) && (area & footprint).any()) {
                cells |= footprint;
            }
        }
        const float radius = TacticalCircleRadius(cast.area) * std::numbers::sqrt2_v<float>;
        AddRing(lines, ScreenCell(view, board, center->cell),
            radius * kHalfTileWidth * view.zoom, radius * kHalfTileHeight * view.zoom,
            ally ? 0xffb5e5ffu : 0xffffdf71u);
        return;
    }
    const bool ground = cast.aim == Aim::Ground;
    if (!ground && revive) {
        const auto* recipient = FindUnit(state, cast.target);
        if (!recipient || recipient->enemy != caster->enemy || !EligibleRecipient(*recipient, true)) return;
    }
    const bool missile = IsMissileLine(cast);
    const int origin = BoardCell(cast.origin) ? cast.origin : caster->cell;
    const auto* recipient = ground ? nullptr : FindUnit(state, cast.target);
    if (missile && (!BoardCell(cast.cell) || origin != caster->cell || !recipient
        || recipient->enemy == caster->enemy || !EligibleRecipient(*recipient, false))) return;
    const int target = ground ? (BoardCell(cast.cell) ? cast.cell : cast.target) : recipient ? recipient->cell : -1;
    const auto* skill = [&]() -> const Skill* {
        const auto entry = std::ranges::find(caster->skills, cast.tech, &Skill::tech);
        return entry == caster->skills.end() ? nullptr : &*entry;
    }();
    if (!BoardCell(target)) {
        return;
    }
    const auto area = TacticalAreaCells(cast.area, origin, target,
        skill ? skill->range : caster->range, missile ? -1 : cast.direction, ground ? cast.radius : 0);
    if (missile) {
        if ((area & Footprint(*recipient)).none()) return;
        if (skill && !skill->unlimitedRange
            && FootprintDistance(origin, caster->size, target, recipient->size) > skill->range) return;
    }
    cells |= area;
    if (!ground && cast.area.shape == Shape::Single && recipient) {
        cells |= Footprint(*recipient);
    } else {
        for (const Unit& unit : state.units) {
            if (!EligibleRecipient(unit, revive)) continue;
            const bool relevant = cast.recipients == Recipients::Enemy ? unit.enemy != caster->enemy
                : cast.recipients == Recipients::Ally ? unit.enemy == caster->enemy
                : cast.recipients != Recipients::Self || unit.id == caster->id;
            const auto footprint = Footprint(unit);
            if (relevant && (area & footprint).any()) cells |= footprint;
        }
    }
    const auto start = ScreenPoint(view, board, UnitPoint(caster->cell, caster->size));
    const auto end = recipient && cast.area.shape == Shape::Single
        ? ScreenPoint(view, board, UnitPoint(target, recipient->size)) : ScreenCell(view, board, target);
    const auto warning = ally ? 0xffb5e5ffu : 0xffffad68u;
    if (cast.area.extended && cast.area.shape == Shape::Line)
        AddBeamEdges(lines, view, board, origin, target, cast.area.width, warning);
    const auto span = end - start;
    const float length = std::hypot(span.x, span.y);
    for (float step = 0.0f; step < length; step += 11.0f) {
        AddLine(lines, Between(start, end, step / length), Between(start, end, std::min(1.0f, (step + 6.0f) / length)),
            ally ? 0xc0b5e5ffu : 0xc0f89a75u);
    }
    const float halfW = kHalfTileWidth * view.zoom;
    const float halfH = kHalfTileHeight * view.zoom;
    const float radius = ground ? TacticalCircleRadius(cast.area, cast.radius) : -1.0f;
    if (radius >= 0.0f) {
        const float factor = std::max(0.40f, radius) * std::numbers::sqrt2_v<float>;
        AddRing(lines, end, factor * halfW, factor * halfH, warning, true);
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

void BoardText(const Viewport& board, ViewPoint point, std::wstring_view text, std::int8_t color,
    std::int8_t font = 12)
{
    const std::array clip {board.left, board.top, board.right, board.bottom};
    static_cast<void>(render::DrawText2_456670(static_cast<std::int16_t>(point.x),
        static_cast<std::int16_t>(point.y), 0, font, color, text, 0, &clip));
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
    const auto start = ScreenPoint(view, board, UnitPoint(target->cell, target->size));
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
    auto occupied = state.blocked | Footprint(origin, actor->size);
    for (const auto& unit : state.units) {
        if (unit.id != actor->id && unit.id != target->id && EligibleRecipient(unit, false)) occupied |= Footprint(unit);
    }
    int x = targetX;
    int y = targetY;
    int steps = 0;
    for (; steps < amount; ++steps) {
        const int nx = x + dx;
        const int ny = y + dy;
        if (!CanPlaceFootprint(nx, ny, target->size, occupied) || (dx != 0 && dy != 0
                && (!CanPlaceFootprint(nx, y, target->size, occupied)
                    || !CanPlaceFootprint(x, ny, target->size, occupied)))) {
            break;
        }
        x = nx;
        y = ny;
    }
    if (steps > 0) {
        AddArrow(lines, start, ScreenPoint(view, board, UnitPoint(y * kBoardWidth + x, target->size)),
            0xff8ae1d1u, true);
    } else {
        AddArrow(lines, start, start + TilePoint(static_cast<float>(dx), static_cast<float>(dy)) * (view.zoom * 0.48f),
            0xfff4ca79u, true);
    }
    const auto caption = steps == 0 ? L"击退受阻" : (steps < amount ? L"命中可推，后方受阻" : L"命中可推");
    BoardText(board, label, caption, 4);
}

void DrawBoardMarks(session::ClientSession& session, const ViewState& view, const Viewport& board,
    const Snapshot& shown, const Highlight& highlight, const std::bitset<kBoardCells>& covered, bool interactive)
{
    const float halfW = kHalfTileWidth * view.zoom;
    const float halfH = kHalfTileHeight * view.zoom;
    std::array fills {ShapeStyle(CanvasShapeType::Path, 0x48595b63u),
        ShapeStyle(CanvasShapeType::Path, 0x802396cfu),
        ShapeStyle(CanvasShapeType::Path, 0x706ea2ffu),
        ShapeStyle(CanvasShapeType::Path, 0x80ffbb62u),
        ShapeStyle(CanvasShapeType::Path, 0x38963f20u),
        ShapeStyle(CanvasShapeType::Path, 0x383c70aau),
        ShapeStyle(CanvasShapeType::Path, 0x86cf302fu),
        ShapeStyle(CanvasShapeType::Path, 0xbaffdb79u),
        ShapeStyle(CanvasShapeType::Path, 0x8a29242au)};
    const bool linkAim = interactive && !highlight.linkMembers.empty();
    if (linkAim) {
        fills[3].color = 0x9bdf4a3fu;
        fills[7].color = 0x78efbd46u;
    }
    const bool resonance = interactive && highlight.resonanceElement >= 1 && highlight.resonanceElement <= craft::kResonanceSchoolCount;
    const auto aimHue = resonance ? craft::kElementHue[highlight.resonanceElement]
        : highlight.friendly ? 0xffb5e5ffu : 0xffffdf71u;
    if (resonance) fills[3].color = (aimHue & 0x00ffffffu) | 0x75000000u;
    std::array<int, kBoardCells> footprintOwners;
    footprintOwners.fill(-1);
    for (const Unit& unit : shown.units) {
        if (unit.size <= 1 || !EligibleRecipient(unit, false)) continue;
        const auto footprint = Footprint(unit);
        for (int cell = 0; cell < kBoardCells; ++cell) {
            if (footprint.test(cell)) footprintOwners[cell] = unit.id;
        }
    }
    const auto* controls = session.Tactical().controls.get();
    const int gamepadCell = interactive && controls && controls->selection ? controls->gamepadAimCell : -1;
    auto targetCells = highlight.targetCells;
    if (!highlight.earlyWarning && targetCells.none() && BoardCell(highlight.hoverCell))
        targetCells.set(highlight.hoverCell);
    std::vector<CanvasShape> lines;
    std::bitset<kBoardCells> casts, friendlyCasts, danger;
    // 以蓄力时冻结的首领足迹为中心。红区不随点名者移动，也不按当前血量重新计算。
    for (const auto& cast : shown.casts) {
        if (!BossWarningTarget(shown, cast)) continue;
        if (cast.warningCells.any()) {
            danger |= cast.warningCells;
            continue;
        }
        const auto* caster = FindUnit(shown, cast.unit);
        for (int cell = 0; cell < kBoardCells; ++cell) {
            const int distance = FootprintDistance(cast.origin, caster->size, cell, 1);
            if (distance >= cast.bossWarning->inner && distance <= cast.bossWarning->outer) danger.set(cell);
        }
    }
    for (const auto& cast : view.visual.casts) {
        if (cast.bossWarning) continue;
        if (view.playback) {
            const auto& play = *view.playback;
            const auto& action = *play.after.action;
            const auto summoned = [&action](int unit) {
                return std::ranges::find(action.summoned, unit) != action.summoned.end();
            };
            if (summoned(cast.unit) || ((cast.aim == Aim::Enemy || cast.aim == Aim::Ally) && summoned(cast.target))) continue;
            if (action.command == kMonWindCommand || action.command == kUltimateAttackCommand
                || play.selfDestruct || action.dance) {
                const auto* caster = FindUnit(view.visual, cast.unit);
                const int recalledAt = caster ? RecallTime(play, *caster) : -1;
                const auto* outcome = play.selfDestruct || action.dance ? FindUnit(play.after, cast.unit) : nullptr;
                const bool stoppedByHit = (!play.selfDestruct && !action.dance)
                    || !outcome || !EligibleRecipient(*outcome, false);
                const int carriedAt = stoppedByHit ? FirstHitTime(play, cast.unit) : -1;
                if ((recalledAt >= 0 && play.elapsed >= recalledAt) || (carriedAt >= 0 && play.elapsed >= carriedAt)) {
                    continue;
                }
            }
            const int interruptedAt = InterruptionTime(play, cast.unit);
            const auto updated = std::ranges::find(play.after.casts, cast.unit, &Cast::unit);
            if (updated != play.after.casts.end() && LostCastWarningTarget(*updated)) continue;
            if ((interruptedAt >= 0 && play.elapsed >= interruptedAt)
                || (action.unit == cast.unit && (action.phase == Phase::Release || action.phase == Phase::Fizzle)
                    && play.elapsed >= play.travel)) {
                continue;
            }
        }
        const bool movingCenter = IsMissileLine(cast) || cast.command == kSelfDestructCommand
            || IsAttributeDance(cast.command) || cast.tech == kBladeStormTech || cast.tech == kMountainCleaverTech
            || cast.tech == kHomeHymnTech || cast.tech == kResonanceTech;
        AddCastWarning(view, board, movingCenter ? shown : view.visual, cast, casts, friendlyCasts, lines);
    }
    if (view.playback && view.playback->after.action->phase == Phase::Cast
        && view.playback->elapsed >= view.playback->travel) {
        const auto& next = view.playback->after;
        const auto added = std::ranges::find(next.casts, next.action->unit, &Cast::unit);
        if (added != next.casts.end() && !added->bossWarning) {
            AddCastWarning(view, board, next, *added, casts, friendlyCasts, lines);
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
        // Diamond 顶点从上方顺时针排列，四条边的外侧依次为 +X、+Y、-X、-Y。
        const std::array neighbors {x + 1 < kBoardWidth ? cell + 1 : -1, y + 1 < kBoardWidth ? cell + kBoardWidth : -1,
            x > 0 ? cell - 1 : -1, y > 0 ? cell - kBoardWidth : -1};
        const bool blocked = view.visual.blocked.test(cell);
        for (std::size_t edge = 0; edge < d.size(); ++edge) {
            const int adjacent = neighbors[edge];
            if (blocked && (!view.bossTerrain || interactive) && !covered.test(cell) && BoardCell(adjacent) && !view.visual.blocked.test(adjacent)) {
                const bool relevant = interactive && (highlight.hoverCell == cell
                    || highlight.movement.test(adjacent) || highlight.range.test(adjacent));
                AddLine(lines, d[edge], d[(edge + 1) % d.size()],
                    relevant ? 0xd0ebae71u : 0x755f5141u, relevant ? 2 : 1);
            }
            if ((!view.bossTerrain && edge < 2) || neighbors[edge] < 0) {
                AddLine(lines, d[edge], d[(edge + 1) % d.size()],
                    neighbors[edge] < 0 ? 0x90756844u : 0x33322d25u);
            }
            if (footprintOwners[cell] >= 0 && (adjacent < 0 || footprintOwners[adjacent] != footprintOwners[cell])) {
                AddLine(lines, d[edge], d[(edge + 1) % d.size()], 0xb8cebb9eu, 2);
            }
            if (linkAim) {
                for (const auto& cells : highlight.linkRanges) {
                    if (cells.test(cell) && (adjacent < 0 || !cells.test(adjacent)))
                        AddLine(lines, d[edge], d[(edge + 1) % d.size()], 0xffffdb5au, 2);
                }
                if (highlight.linkHover.test(cell) && (adjacent < 0 || !highlight.linkHover.test(adjacent)))
                    AddLine(lines, d[edge], d[(edge + 1) % d.size()], 0xffaceaffu, 2);
            }
            const bool range = interactive && highlight.range.test(cell)
                && (neighbors[edge] < 0 || !highlight.range.test(neighbors[edge]));
            if (range) {
                AddLine(lines, d[edge], d[(edge + 1) % d.size()], 0xffffdf71u, 2);
            }
            if (danger.test(cell) && (adjacent < 0 || !danger.test(adjacent))) {
                AddLine(lines, d[edge], d[(edge + 1) % d.size()], 0xffff6559u, 3);
            }
            const bool castEdge = casts.test(cell) && (neighbors[edge] < 0 || !casts.test(neighbors[edge]));
            if (castEdge) {
                AddLine(lines, d[edge], Between(d[edge], d[(edge + 1) % d.size()], 0.75f), 0xffffad68u);
            }
            const bool friendlyEdge = friendlyCasts.test(cell)
                && (neighbors[edge] < 0 || !friendlyCasts.test(neighbors[edge]));
            if (friendlyEdge) {
                AddLine(lines, d[edge], Between(d[edge], d[(edge + 1) % d.size()], 0.75f), 0xffb5e5ffu);
            }
            if (interactive && highlight.earlyWarning && highlight.area.test(cell)
                && (adjacent < 0 || !highlight.area.test(adjacent)))
                AddLine(lines, d[edge], d[(edge + 1) % d.size()], 0xfff5fcffu, 3);
            if (interactive && highlight.craftCore.test(cell) && (adjacent < 0 || !highlight.craftCore.test(adjacent))) {
                AddLine(lines, d[edge], d[(edge + 1) % d.size()], 0xfffff2b0u, 2);
            }
            const bool large = footprintOwners[cell] >= 0;
            const bool affectedEdge = interactive && !highlight.earlyWarning && highlight.affected.test(cell) && (large
                ? adjacent < 0 || footprintOwners[adjacent] != footprintOwners[cell]
                : !highlight.area.test(cell));
            if (affectedEdge) {
                AddLine(lines, d[edge], d[(edge + 1) % d.size()], highlight.friendly ? 0xffb5e5ffu : 0xffffb68au, 2);
            }
            if (interactive && targetCells.test(cell) && (adjacent < 0 || !targetCells.test(adjacent))) {
                const bool directionOnly = BoardCell(highlight.firstStrikeCell)
                    && cell != highlight.firstStrikeCell && cell != highlight.linkedCell;
                const auto color = directionOnly ? 0xffb5e5ffu : aimHue;
                AddLine(lines, d[edge], d[(edge + 1) % d.size()], color, 2);
            }
        }
        if (cell == gamepadCell) {
            const auto marker = Diamond(p, halfW * 0.82f, halfH * 0.82f);
            const auto hue = controls->gamepadAimValid ? 0xff65edddu : 0xfff0937bu;
            for (std::size_t i = 0; i < marker.size(); ++i) {
                AddLine(lines, marker[i], marker[(i + 1) % marker.size()], 0xff29252au, 4);
                AddLine(lines, marker[i], marker[(i + 1) % marker.size()], hue, 2);
            }
        }
        if (blocked && !view.bossTerrain && (!covered.test(cell) || (view.ground && view.ground->arena)))
            AddDiamond(fills[8], p, halfW, halfH);
        if (footprintOwners[cell] >= 0) AddDiamond(fills[0], p, halfW - 1.0f, halfH - 1.0f);
        if (linkAim && highlight.linkCommon.test(cell) && !highlight.area.test(cell))
            AddDiamond(fills[7], p, halfW - 1.0f, halfH - 1.0f);
        if (interactive && highlight.movement.test(cell)) {
            AddDiamond(fills[1], p, halfW - 1.0f, halfH - 1.0f);
        }
        if (danger.test(cell)) AddDiamond(fills[6], p, halfW - 1.0f, halfH - 1.0f);
        if (casts.test(cell)) {
            AddDiamond(fills[4], p, halfW - 1.0f, halfH - 1.0f);
        }
        if (friendlyCasts.test(cell)) {
            AddDiamond(fills[5], p, halfW - 1.0f, halfH - 1.0f);
        }
        if (interactive && !highlight.earlyWarning && highlight.area.test(cell)) {
            const int layer = highlight.craftCore.test(cell) ? 7 : highlight.friendly ? 2 : 3;
            AddDiamond(fills[layer], p, halfW - 1.0f, halfH - 1.0f);
        }
        if (interactive && highlight.centeredRow.test(cell)) {
            for (std::size_t edge = 0; edge < d.size(); ++edge) {
                AddLine(lines, d[edge], d[(edge + 1) % d.size()], 0xc0ffaa68u);
            }
        }
        if (interactive && (highlight.guaranteed.test(cell) || highlight.possible.test(cell))) {
            AddRing(lines, p, halfW * 0.73f, halfH * 0.64f,
                highlight.guaranteed.test(cell) ? 0xffffdb59u : 0xff61eaddu);
        }
        if (interactive && highlight.returnRisk.test(cell)) {
            AddRing(lines, p, halfW * 0.58f, halfH * 0.58f, 0xffff7ea8u);
        }
        if (interactive && highlight.linkedCell == cell) {
            AddDiamond(fills[3], p, halfW - 1.0f, halfH - 1.0f);
            AddRing(lines, p, halfW * 0.47f, halfH * 0.37f, 0xffffdf71u);
        }
        if (interactive && highlight.reviveTargets.test(cell)) {
            AddRing(lines, p, halfW * 0.47f, halfH * 0.37f, 0xffb5e5ffu);
        }
    }
    if (interactive) {
        const auto* actor = FindUnit(shown, shown.active);
        const auto offset = actor ? UnitCenterOffset(actor->size) : ViewPoint{};
        for (std::size_t i = 1; i < highlight.path.size(); ++i) {
            const auto from = ScreenPoint(view, board, CellPoint(highlight.path[i - 1]) + offset);
            const auto to = ScreenPoint(view, board, CellPoint(highlight.path[i]) + offset);
            AddLine(lines, from, to, 0xffa5e3ffu, 2);
            if (actor && (shown.strikePass || (shown.ground && shown.ground->passAllies)) && i + 1 < highlight.path.size() &&
                std::ranges::any_of(shown.units, [&](const Unit& ally) {
                    return ally.enemy == actor->enemy && ally.id != actor->id && ally.size == 1 &&
                        ally.cell == highlight.path[i] && EligibleRecipient(ally, false);
                })) {
                const auto tail = Between(from, to, 0.57f);
                const auto tip = Between(from, to, 0.82f);
                const float dx = (tip.y - tail.y) * 0.55f, dy = (tail.x - tip.x) * 0.55f;
                AddLine(lines, {tail.x + dx, tail.y + dy}, tip, 0xffffdf71u, 2);
                AddLine(lines, {tail.x - dx, tail.y - dy}, tip, 0xffffdf71u, 2);
            }
        }
        if (BoardCell(highlight.originCell) && controls && controls->selection
            && ((controls->selection->kind == Kind::Skill && highlight.mobileVolley && shown.sixSeatRules)
                || (controls->selection->kind == Kind::Attack && actor && actor->speciesMove >= 0
                    && highlight.targetUnit >= 0 && highlight.originCell != actor->cell))) {
            const auto origin = ScreenCell(view, board, highlight.originCell);
            AddRing(lines, origin, halfW * 0.92f, halfH * 0.92f, 0xffa5e3ffu);
        }
        AddBeamEdges(lines, view, board, highlight.originCell, highlight.areaCenter, highlight.beamWidth, 0xffffce59u);
        if (!highlight.earlyWarning && BoardCell(highlight.areaCenter) && highlight.circleRadius >= 0.0f) {
            const auto p = ScreenCell(view, board, highlight.areaCenter);
            const float radius = std::max(0.4f, highlight.circleRadius) * std::numbers::sqrt2_v<float>;
            AddRing(lines, p, radius * halfW, radius * halfH, linkAim ? 0xffff6152u : aimHue,
                highlight.ground);
        }
        if (linkAim) {
            for (const auto& unit : shown.units) {
                if (!EligibleRecipient(unit, false)) continue;
                const auto point = ScreenPoint(view, board, UnitPoint(unit.cell, unit.size));
                const auto label = point + ViewPoint{-10.0f, -52.0f * view.zoom};
                const auto member = std::ranges::find(highlight.linkMembers, unit.id);
                if (member != highlight.linkMembers.end()) {
                    BoardText(board, label, std::format(L"第{}位", member - highlight.linkMembers.begin() + 1), 4);
                } else if (unit.id == highlight.targetUnit) {
                    BoardText(board, label, L"● 主目标", 1);
                } else if ((highlight.guaranteed & Footprint(unit)).any()) {
                    BoardText(board, label, L"● 波及", 1);
                } else if ((highlight.possible & Footprint(unit)).any()) {
                    BoardText(board, label, L"○ 超限", 4);
                } else if (highlight.linkTargets.test(unit.id)) {
                    BoardText(board, label, L"可锁定", 4);
                }
            }
        }
        if (shown.statusV2 && controls && controls->selection && controls->selection->kind == Kind::Skill
            && (controls->selection->tech == kPurifyTech || IsPurifySpell(controls->selection->tech))) {
            for (const auto& unit : shown.units) {
                if (unit.enemy || !BoardCell(unit.cell) || !CanCleanse(unit)) continue;
                const auto point = ScreenPoint(view, board, UnitPoint(unit.cell, unit.size));
                BoardText(board, point + ViewPoint{-25.0f, -64.0f * view.zoom},
                    std::format(L"可净化 ×{}",unit.cleanseCount), highlight.craftSupport.test(unit.id) ? 4 : 0);
            }
        }
        if (highlight.craftSupport.any()) {
            for (const auto& unit : shown.units) {
                if (!highlight.craftSupport.test(unit.id) || !BoardCell(unit.cell)) continue;
                const auto point = ScreenPoint(view, board, UnitPoint(unit.cell, unit.size));
                AddRing(lines, point, halfW * 0.72f, halfH * 0.54f, 0xff78f4d3u);
            }
        }
        const Unit* target = FindUnit(shown, highlight.targetUnit);
        if (BoardCell(highlight.firstStrikeCell)) {
            const auto first = std::ranges::find_if(shown.units, [&](const Unit& unit) {
                return unit.cell == highlight.firstStrikeCell && EligibleRecipient(unit, false);
            });
            if (first != shown.units.end()) target = &*first;
        }
        if (target && !highlight.earlyWarning && !highlight.centeredOnUnit) {
            AddRing(lines, ScreenPoint(view, board, UnitPoint(target->cell, target->size)),
                halfW * 0.63f, halfH * 0.48f, aimHue);
        }
        DrawPushPreview(session, view, board, highlight, lines);
    }
    if (view.playback) {
        const auto& play = *view.playback;
        const auto& action = *play.after.action;
        if (action.aim == Aim::Ground && action.phase != Phase::Cast && BoardCell(play.targetCell)) {
            const float radius = TacticalCircleRadius(action.area, action.radius);
            int firstHit = std::numeric_limits<int>::max();
            for (const auto& hit : play.contacts) {
                if (hit.hit && hit.unit >= 0 && BoardCell(hit.cell)) firstHit = std::min(firstHit, hit.impact);
            }
            if (radius >= 0.0f && play.elapsed >= firstHit
                && play.elapsed - firstHit < PlaybackTicks(play, kFeedbackHoldMs)) {
                const float factor = std::max(0.40f, radius) * std::numbers::sqrt2_v<float>;
                const auto color = action.recipients == Recipients::Ally ? 0xffb5e5ffu : 0xffffb68au;
                AddRing(lines, ScreenCell(view, board, play.targetCell), factor * halfW, factor * halfH, color);
            }
        }
        const auto drawPush = [&](const Push& push) {
            if (play.elapsed < PushTime(play, push.unit)) return;
            const auto* target = FindUnit(view.visual, push.unit);
            const int size = target ? target->size : 1;
            const auto start = ScreenPoint(view, board, UnitPoint(push.from, size));
            const auto end = ScreenPoint(view, board, UnitPoint(push.to, size));
            AddArrow(lines, start, end, 0xff68e6ffu, false);
            BoardText(board, end + ViewPoint{8, -24}, L"击退", 4);
        };
        if (action.push) drawPush(*action.push);
        for (const auto& push : action.pushes) drawPush(push);
        if (action.kind == Kind::Interrupt && play.focusReady && BoardCell(play.endCell) &&
            play.elapsed >= play.travel && play.elapsed < play.impact + PlaybackTicks(play, kFeedbackHoldMs)) {
            BoardText(board, ScreenCell(view, board, play.endCell) + ViewPoint{-18, -76}, L"破咏击", 4);
        }
        const auto drawInterruption = [&](int unit) {
            const int interruptedAt = InterruptionTime(play, unit);
            if (interruptedAt < 0 || play.elapsed < interruptedAt) return;
            const auto cell = UnitCell(view.visual, unit);
            const auto cast = std::ranges::find(view.visual.casts, unit, &Cast::unit);
            if (BoardCell(cell)) {
                const auto label = cast != view.visual.casts.end() && cast->prepare == Preparation::Physical
                    ? L"准备打断" : L"咏唱打断";
                BoardText(board, ScreenCell(view, board, cell) + ViewPoint{8, -38}, label, 4);
            }
        };
        if (action.interrupted >= 0) {
            drawInterruption(action.interrupted);
        }
        for (const int unit : action.interruptedUnits) {
            if (unit != action.interrupted) drawInterruption(unit);
        }
    }
    QueueCanvas(board, 5, fills);
    QueueCanvas(board, 6, lines);
}

std::wstring StatusFeedback(const StatusNotice& note);

struct ActorPose {
    const Unit* unit = nullptr;
    ViewPoint point;
    int direction = 0;
    int pose = CharacterAnimation_Stand;
    int elapsed = 0;
    int impact = -1;
    int failedMagicElapsed = -1;
    int acidFeedbackElapsed = -1;
    std::wstring_view acidFeedback;
    int equipBreakElapsed = -1;
    int equipBreak = 0;
    int windGraphic = 0;
    int amount = 0;
    int hitCount = 0;
    bool contactSeen = false;
    bool contactHit = false;
    bool contactBlocked = false;
    bool damageFeedback = false;
    bool lifeCost = false;
    bool statusCritical = false;
    bool mp = false;
    int castGraphic = 0;
    int castElapsed = 0;
    std::optional<ViewPoint> flightPosition;
    float flightZoom = 1.0f;
    float scale = 1.0f;
    std::uint8_t opacity = 255;
    bool loop = true;
    bool windup = false;
    StonePoses::Frame* stone = nullptr;
};

bool SameStoneActor(const StonePoses::Frame& frame, const Unit& unit)
{
    return frame.graphic == unit.graphic && frame.owner == unit.owner && frame.master == unit.master
        && frame.name == unit.name && frame.petSlot == unit.petSlot && frame.petTag == unit.petTag;
}

void HoldStonePose(ActorPose& actor, const StonePoses::Frame& frame)
{
    actor.direction = frame.direction;
    actor.pose = frame.pose;
    actor.elapsed = frame.elapsed;
    actor.loop = frame.loop;
    actor.windup = frame.windup;
    actor.castGraphic = 0;
}

void UpdateStonePoses(ViewState& view, const Snapshot& shown, std::span<ActorPose> actors, std::uint64_t now)
{
    if (!view.stonePoses) view.stonePoses = std::make_shared<StonePoses>();
    auto& frames = view.stonePoses->frames;
    std::bitset<kBattleSlots> present;
    for (auto& actor : actors) {
        const int id = actor.unit->id;
        const auto* unit = FindUnit(shown, id);
        if (!unit || unit->hp <= 0 || unit->escaped || actor.flightPosition || actor.pose == CharacterAnimation_Down)
            continue;
        present.set(id);
        auto& frame = frames[id];
        const auto affected = [&](int kind) {
            return unit->unifiedStatus && std::ranges::any_of(unit->effects,
                [kind](const StatusEffect& effect) { return effect.kind == kind && effect.turns != 0; });
        };
        const bool stone = affected(14);
        if (!SameStoneActor(frame, *unit)) {
            frame = {};
            frame.graphic = unit->graphic;
            frame.owner = unit->owner;
            frame.master = unit->master;
            frame.name = unit->name;
            frame.petSlot = unit->petSlot;
            frame.petTag = unit->petTag;
            frame.direction = actor.direction;
            frame.pose = CharacterAnimation_Stand;
            frame.loop = true;
        }
        if (frame.active != stone) {
            frame.active = stone;
            frame.changedAt = now;
            frame.initial = frame.coverage;
            frame.resumeAt = stone ? 0 : now + 200;
        }
        if (stone || now < frame.resumeAt) {
            const float progress = std::min(1.0f, static_cast<float>(now - frame.changedAt) / (stone ? 250.0f : 200.0f));
            frame.coverage = frame.initial + ((stone ? 1.0f : 0.0f) - frame.initial) * progress;
            // 取上一个有效帧，避免把同一击产生的受伤动作固定下来。击退仍使用真实移动轨迹。
            HoldStonePose(actor, frame);
            actor.stone = &frame;
            if (actor.contactSeen && view.playback && view.playback->after.action
                && !UnitPush(*view.playback->after.action, id))
                actor.point = CellPoint(unit->cell) + UnitCenterOffset(unit->size);
            continue;
        }
        if (frame.resumeAt != 0) {
            frame.gray.reset();
            frame.coverage = 0.0f;
            if (actor.pose == CharacterAnimation_Stand && !actor.windup) {
                actor.elapsed = static_cast<int>((now - frame.resumeAt) % 1000000u);
            } else {
                frame.resumeAt = 0;
            }
        }
        // 昏睡只替换站立待机。受伤、击退、复活和倒地仍按原时间线播放。
        if (actor.pose == CharacterAnimation_Stand && !actor.windup && affected(13)) {
            actor.elapsed = 0;
            actor.loop = false;
            const auto phase = static_cast<float>(now % 2200u) * (2.0f * std::numbers::pi_v<float> / 2200.0f);
            actor.scale *= 0.994f + 0.006f * std::sin(phase);
        }
        if (actor.pose != CharacterAnimation_Damage && actor.opacity && actor.scale > 0.0f) {
            frame.direction = actor.direction;
            frame.pose = actor.pose;
            frame.elapsed = actor.elapsed;
            frame.loop = actor.loop;
            frame.windup = actor.windup;
        }
    }
    for (std::size_t id = 0; id < frames.size(); ++id) {
        if (!present.test(id)) frames[id] = {};
    }
}

void SampleCraftPose(ActorPose& actor, const craft::Playback& track, int time);

const Cast* CastFor(const Snapshot& state, int unitId)
{
    const auto cast = std::ranges::find(state.casts, unitId, &Cast::unit);
    return cast == state.casts.end() ? nullptr : &*cast;
}

void ApplyEscapePose(ActorPose& pose, const ViewPlayback& play, EscapeResult result, bool acting)
{
    if (play.elapsed < play.impact) {
        if (acting) {
            pose.direction = play.direction;
            pose.pose = CharacterAnimation_BeginRun;
            pose.elapsed = play.elapsed;
            pose.loop = false;
        }
        return;
    }
    if (result == EscapeResult::Escaped) {
        const float progress = std::clamp(static_cast<float>(play.elapsed - play.impact) / kEscapeRunTime, 0.0f, 1.0f);
        pose.point = pose.point + TilePoint(3.5f, 0.0f) * progress;
        pose.direction = play.direction;
        pose.pose = CharacterAnimation_Run;
        pose.elapsed = play.elapsed - play.impact;
        pose.opacity = static_cast<std::uint8_t>(255.0f * std::min(1.0f, (1.0f - progress) * 2.0f));
        return;
    }
    if (!acting) {
        const float fade = std::clamp(static_cast<float>(play.elapsed - play.escapeDownEnd) / kDefeatFade, 0.0f, 1.0f);
        pose.opacity = static_cast<std::uint8_t>(255.0f * (1.0f - fade));
        return;
    }
    if (result == EscapeResult::Failed && play.elapsed >= play.escapeDownEnd) {
        return;
    }
    pose.direction = play.direction;
    pose.pose = CharacterAnimation_Down;
    pose.elapsed = play.elapsed - play.impact;
    pose.loop = false;
    if (result == EscapeResult::Feigned) {
        const int blink = play.elapsed - play.escapeDownEnd;
        if (blink >= kEscapeBlinkTime || (blink >= 0 && (blink / kEscapeBlinkInterval) % 2 != 0)) {
            pose.opacity = 0;
        }
    }
}

float ScaleProgress(int elapsed, int duration)
{
    return std::clamp(static_cast<float>(elapsed) / duration, 0.0f, 1.0f);
}

float SealScale(const ViewSeal& seal, int elapsed)
{
    const auto next = std::ranges::upper_bound(seal.pulse, elapsed, {}, &ViewScalePoint::at);
    if (next == seal.pulse.begin()) {
        return 1.0f;
    }
    const auto& previous = *(next - 1);
    return next == seal.pulse.end() ? previous.scale
        : std::lerp(previous.scale, next->scale, ScaleProgress(elapsed - previous.at, next->at - previous.at));
}

void ApplyAssassinPose(ActorPose& pose, const ViewPlayback& play)
{
    const auto& strike = *play.after.action->assassin;
    const auto& assassin = *play.assassin;
    const int elapsed = play.elapsed;
    pose.pose = CharacterAnimation_Stand;
    pose.elapsed = elapsed - play.travel;
    pose.point = CellPoint(play.startCell);
    if (elapsed < assassin.appear) {
        pose.opacity = elapsed < play.travel + kAssassinWait && (pose.elapsed / kAssassinFlash) % 2 == 0
            ? 255 : 0;
    } else if (elapsed < assassin.rush) {
        pose.point = assassin.rear;
        pose.direction = assassin.direction;
        if (elapsed < assassin.appear + kAssassinWait) {
            pose.opacity = ((elapsed - assassin.appear) / kAssassinFlash) % 2 == 0 ? 255 : 0;
        }
    } else if (elapsed < play.impact) {
        pose.pose = CharacterAnimation_Run;
        pose.direction = assassin.direction;
        pose.elapsed = elapsed - assassin.rush;
        pose.point = AssassinRushPoint(assassin, pose.elapsed);
        pose.opacity = (pose.elapsed / kAssassinAfterimageStep) % 2 == 0 ? 255 : 160;
    } else {
        pose.point = CellPoint(strike.landing);
        pose.direction = assassin.direction;
        if (assassin.flashBack && elapsed < play.impact + kAssassinFlash) {
            pose.opacity = 0;
        }
    }
}

ActorPose PoseActor(const ViewState& view, const Unit& unit, std::uint64_t now, int arriveAt = -1)
{
    ActorPose pose;
    pose.unit = &unit;
    pose.point = CellPoint(unit.cell);
    pose.direction = view.directions[unit.id] >= 0 ? view.directions[unit.id] : StandingDirection(view.visual, unit);
    pose.elapsed = static_cast<int>(now % 1000000u);
    pose.castElapsed = static_cast<int>((now - view.castStarts[unit.id]) % 1000000u);
    const auto* cast = arriveAt >= 0 ? nullptr : CastFor(view.visual, unit.id);
    if (arriveAt >= 0) {
        const auto& play = *view.playback;
        pose.direction = StandingDirection(play.after, unit);
        pose.elapsed = play.elapsed - arriveAt;
        pose.scale = ScaleProgress(pose.elapsed, kPetScaleTime);
        pose.opacity = play.pet ? 204 : 255;
    } else if (view.playback && view.playback->focusReady) {
        const auto& play = *view.playback;
        const auto& action = *play.after.action;
        const bool leaving = play.pet && BoardCell(play.pet->oldCell) && action.pet->unit == unit.id;
        const auto* seal = play.seal && play.seal->unit == unit.id ? &*play.seal : nullptr;
        const bool captured = seal && action.item->captured;
        const auto* result = leaving || captured ? nullptr : FindUnit(play.after, unit.id);
        const int elapsed = play.elapsed;
        const bool statusRecovery = action.unit == unit.id && play.statusRecoveryAt >= 0 && elapsed >= play.statusRecoveryAt;
        if (!statusRecovery && action.escape && unit.hp > 0 &&
            (action.unit == unit.id || (unit.owner == action.unit && result && result->escaped))) {
            ApplyEscapePose(pose, play, *action.escape, action.unit == unit.id);
            pose.point = pose.point + UnitCenterOffset(unit.size);
            return pose;
        }
        int hit = -1;
        for (const auto& contact : play.contacts) {
            if (contact.unit != unit.id || elapsed < contact.impact) continue;
            if (!contact.equipBreakPrimary) {
                pose.contactSeen = true;
                pose.damageFeedback = action.kind == Kind::Attack || action.kind == Kind::Link
                    || action.kind == Kind::Interrupt || PhysicalVisual(action) >= 0;
                pose.contactHit = contact.hit;
                pose.contactBlocked = contact.barrierBlocked;
                if (contact.hit) ++pose.hitCount;
            }
            if (contact.equipBreakPrimary && contact.equipBreak > 0) {
                pose.equipBreakElapsed = elapsed - contact.impact;
                pose.equipBreak = contact.equipBreak;
            }
            if (action.command == kAcidCommand) {
                pose.acidFeedbackElapsed = elapsed - contact.impact;
                if (contact.acidWear > 0) pose.acidFeedback = L"装备受损";
                else if (contact.acidGuard) pose.acidFeedback = L"变身保护";
                else if (!contact.hit) pose.acidFeedback = L"未生效";
            } else if (contact.hit && contact.damagePose) {
                hit = std::max(hit, contact.impact);
            } else if (!contact.hit && !contact.barrierBlocked && (action.command == kDeathCommand
                || (action.command == kMonWindCommand && !contact.rebirthGuard))) {
                pose.failedMagicElapsed = elapsed - contact.impact;
            }
        }
        const int resultAt = ResultTime(play, unit.id);
        const bool assassinated = play.assassin && action.target == unit.id;
        const bool flies = std::ranges::find(action.bounceOut, unit.id, &BounceOut::unit) != action.bounceOut.end();
        const bool leavingWithRecall = RecallTime(play, unit) >= 0;
        const bool hiddenDeparture = ((action.command == kUltimateAttackCommand || action.command == kSacrificeCommand)
            && (flies || leavingWithRecall)) || (play.selfDestruct && leavingWithRecall);
        const bool ownExplosion = play.selfDestruct && play.selfDestruct->unit == unit.id && play.selfDestruct->departed;
        const bool danceNumber = !action.dance || (!leavingWithRecall && unit.id != play.sacrificeUnit
            && (action.dance->effect == 11 || action.dance->effect == 12 || action.dance->effect == 13)
            && FirstHitTime(play, unit.id) >= 0);
        const bool itemCpOnly = action.item && action.item->type == ItemKind::Recovery
            && action.item->mode == kCpItemMode && action.target == unit.id;
        if (!itemCpOnly && danceNumber && !IsAttributeDance(action.command) && !hiddenDeparture && !ownExplosion
            && (action.command != kStealCommand || FirstHitTime(play, unit.id) >= 0)
            && (!IsResourceAttack(action.command) || std::ranges::any_of(action.contacts, [&](const Contact& contact) {
                return contact.counter && contact.hit && contact.unit == unit.id;
            }))
            && (result != nullptr || assassinated || flies) && elapsed >= resultAt) {
            const bool itemMp = action.item && action.item->type == ItemKind::Recovery && action.item->mode == 1;
            const bool forcecut = action.command == 23 && (unit.id != action.unit ||
                std::ranges::any_of(action.contacts, [&](const Contact& contact) {
                    return contact.unit == unit.id && contact.reaction == Reaction::Reflect;
                }));
            pose.mp = result && (itemMp || forcecut)
                && std::ranges::find(action.contacts, unit.id, &Contact::unit) != action.contacts.end();
            pose.impact = elapsed - resultAt;
            pose.amount = pose.mp ? result->mp - unit.mp :
                DisplayHpChange(action, unit.id, unit.hp, result ? ActionHp(play, *result) : 0);
            if (!pose.mp && pose.amount < 0 && std::ranges::any_of(action.statusNotices, [&](const auto& notice) {
                return notice.unit == unit.id && notice.kind == 1;
            })) pose.amount = 0; // 毒跳仅显示紫字，不做直伤受击。
            if (!pose.mp && pose.amount < 0) {
                if (action.command != kMonWindCommand && !(play.craftTrack && play.craftTrack->tech))
                    hit = std::max(hit, resultAt);
                if (action.command == kDeathCommand || action.command == kMonWindCommand) pose.amount = 0;
            }
        }
        if (statusRecovery) {
            pose.mp = false;
            pose.impact = elapsed - play.statusRecoveryAt;
            pose.amount = action.statusRecovery->after - action.statusRecovery->before;
        }
        const int interruptedAt = InterruptionTime(play, unit.id);
        const bool castInterrupted = interruptedAt >= 0 && elapsed >= interruptedAt;
        if (castInterrupted || (action.unit == unit.id && (action.phase == Phase::Release || action.phase == Phase::Fizzle)
                && elapsed >= play.travel)) {
            cast = nullptr;
        }
        if (action.unit == unit.id) {
            const bool exiting = play.exitStart >= 0 && elapsed >= play.exitStart;
            if ((elapsed < play.travel || exiting) && play.path.size() > 1) {
                const int walking = exiting ? elapsed - play.exitStart : elapsed;
                const auto index = std::min(play.path.size() - 2, static_cast<std::size_t>(walking / kWalkStepTime));
                const int from = play.path[index], to = play.path[index + 1];
                const float progress = std::min(1.0f,
                    static_cast<float>(walking - static_cast<int>(index) * kWalkStepTime) / kWalkStepTime);
                pose.point = Between(CellPoint(from), CellPoint(to), progress);
                pose.direction = Direction(from, to, pose.direction);
                pose.elapsed = walking;
                pose.loop = true;
                if (!exiting && unit.speciesTravel && play.travel > 0 && !PresentationOptions().reducedMotion
                    && (action.kind == Kind::Move || action.kind == Kind::Attack)) {
                    const float t = std::clamp(static_cast<float>(walking) / play.travel, 0.0f, 1.0f);
                    const float lift = 4.0f * t * (1.0f - t);
                    switch (unit.speciesTravel) {
                    case 1: pose.point.y -= 12.0f * lift; break;
                    case 2: pose.point.y -= 6.0f * lift; break;
                    case 3: pose.opacity = static_cast<std::uint8_t>(255.0f - 100.0f * lift); break;
                    case 4: pose.point.y -= 24.0f * lift; break;
                    case 5:
                        pose.point.y += 5.0f * lift;
                        pose.scale *= 1.0f - 0.35f * lift;
                        pose.opacity = static_cast<std::uint8_t>(255.0f - 155.0f * lift);
                        break;
                    default: break;
                    }
                }
                if ((action.tech == 97101 || action.tech == 97104) && play.travel > 0) {
                    const float t = static_cast<float>(elapsed) / play.travel;
                    pose.point = Between(CellPoint(play.startCell), CellPoint(play.endCell), t);
                    const float height = PresentationOptions().reducedMotion ? 10.0f : action.tech == 97101 ? 54.0f : 34.0f;
                    pose.point.y -= height * 4.0f * t * (1.0f - t);
                    pose.direction = play.direction;
                    pose.pose = CharacterAnimation_BeginRun;
                    pose.loop = false;
                } else if (const auto* travel = TravelAnimation(unit.graphic, pose.direction)) {
                    pose.pose = travel->action;
                }
            } else if (play.assassin) {
                ApplyAssassinPose(pose, play);
                cast = nullptr;
            } else if (BoardCell(play.endCell)) {
                pose.point = CellPoint(play.endCell);
                pose.direction = play.direction;
                pose.pose = play.pose;
                pose.elapsed = elapsed - play.travel + play.poseOffset;
                pose.loop = play.pose == CharacterAnimation_Stand;
                pose.windup = action.phase == Phase::Cast;
                ViewPoint rushFrom, rushTo;
                int rushDirection = play.direction, rushStart = 0, rushImpact = 0, rushFinish = 0;
                if (FirstAttackRoute(play, rushFrom, rushTo, rushDirection, rushStart, rushImpact, rushFinish)
                    && elapsed >= rushStart && elapsed < rushFinish) {
                    pose.point = FirstAttackPoint(rushFrom, rushTo, elapsed, rushStart, rushImpact, rushFinish);
                    pose.direction = rushDirection;
                    if (elapsed < rushImpact) {
                        pose.pose = CharacterAnimation_Run;
                        pose.elapsed = elapsed - rushStart;
                        pose.loop = true;
                        pose.windup = false;
                    }
                }
                if (action.phase == Phase::Cast && cast == nullptr) {
                    cast = CastFor(play.after, unit.id);
                    pose.castElapsed = elapsed - play.travel;
                }
                if (play.seal && elapsed >= play.seal->reactionAt && play.seal->reactionLength > 0) {
                    const int reaction = elapsed - play.seal->reactionAt;
                    if (reaction < play.seal->reactionLength * play.seal->reactionCount) {
                        pose.pose = play.seal->reactionPose;
                        pose.elapsed = reaction % play.seal->reactionLength;
                        pose.loop = false;
                    }
                }
                if (action.item && play.pose == CharacterAnimation_Throw
                    && elapsed - play.travel >= Duration(Animation(unit.graphic, pose.direction, play.pose, false))) {
                    pose.pose = CharacterAnimation_Stand;
                    pose.loop = true;
                }
                if (!action.item && !play.contacts.empty() && play.pose != CharacterAnimation_Cast
                    && elapsed >= play.contacts.front().start) {
                    const ViewContact* active = nullptr;
                    for (const auto& contact : play.contacts) {
                        if (elapsed >= contact.start && contact.attackPose && !contact.counter
                            && (action.kind != Kind::Link || contact.source == unit.id)) {
                            active = &contact;
                        }
                    }
                    if (active) {
                        pose.direction = active->direction;
                        pose.pose = elapsed < active->end ? active->pose : CharacterAnimation_Stand;
                        pose.elapsed = static_cast<int>((elapsed - active->start) * active->speed);
                    }
                }
            }
        }
        if (const auto* track = CurrentCraft(view); track && track->tech && unit.id == track->actor) {
            SampleCraftPose(pose, *track, track->time);
            pose.point = pose.point - UnitCenterOffset(unit.size); // 统一在 PoseActor 末尾加回脚点修正。
            // 只在实际致死段落下后归位，不能按整招的最终 HP 提前截停动作。
            if (hit >= 0 && std::ranges::any_of(play.defeats, [&](const ViewDefeat& defeat) {
                return defeat.unit == unit.id && elapsed >= defeat.hitAt;
            })) pose.point = CellPoint(play.endCell);
        }
        if (const auto* swap = CurrentCraft(view); swap && swap->tech == kSacredSwapTech &&
            (unit.id == swap->actor || unit.id == swap->target)) {
            const bool knight = unit.id == swap->actor;
            const auto from = knight ? swap->origin : swap->aim;
            const auto to = knight ? swap->aim : swap->origin;
            const auto progress = ScaleProgress(swap->time - 240, 420);
            const float t = progress * progress * (3.0f - 2.0f * progress);
            pose.point = from + (to - from) * t - UnitCenterOffset(unit.size);
            pose.point.y -= (knight ? 18.0f : -12.0f) * (4.0f * t * (1.0f - t));
        }
        if (const auto& steal = play.steal; steal && unit.id == action.unit && elapsed >= steal->start) {
            if (elapsed < steal->finish) {
                const float out = ScaleProgress(elapsed - steal->start, steal->reach - steal->start);
                const float back = ScaleProgress(elapsed - steal->reach, steal->finish - steal->reach);
                pose.point = pose.point + steal->offset * (out * (1.0f - back));
                pose.pose = CharacterAnimation_Run;
                pose.elapsed = elapsed - steal->start;
                pose.loop = true;
                if ((pose.elapsed / kAnimationTick) % 2 == 0) pose.opacity = 144;
            } else if (steal->reactionAt >= 0 && elapsed >= steal->reactionAt
                && elapsed - steal->reactionAt < kReactionTime) {
                pose.pose = action.steal->result == 746 ? CharacterAnimation_Joy
                    : action.steal->physical ? CharacterAnimation_Angry : CharacterAnimation_Sad;
                pose.elapsed = elapsed - steal->reactionAt;
                pose.loop = false;
            }
        }
        if (const auto& rush = play.ultimateRush; rush && elapsed >= rush->start) {
            if (unit.id == action.unit && elapsed < rush->finish) {
                const float out = ScaleProgress(elapsed - rush->start, rush->reach - rush->start);
                const float back = ScaleProgress(elapsed - rush->reach, rush->finish - rush->reach);
                pose.point = pose.point + rush->offset * (out * (1.0f - back));
                pose.pose = CharacterAnimation_Run;
                pose.elapsed = (elapsed - rush->start) * 2;
                pose.loop = true;
                if (elapsed < rush->reach && (pose.elapsed / kAnimationTick) % 2 == 0) pose.opacity = 144;
            } else if (unit.id == action.target) {
                pose.direction = Direction(play.targetCell, play.endCell, pose.direction);
            }
        }
        if (action.dance && action.dance->effect == 6) {
            const int at = FirstHitTime(play, unit.id);
            if (at >= 0 && elapsed >= at && elapsed < at + kHitHold) {
                pose.pose = CharacterAnimation_Attack;
                pose.elapsed = elapsed - at;
                pose.loop = false;
            }
        }
        if (action.unit == unit.id && elapsed < play.danceStepUntil) {
            pose.pose = (elapsed / 90) % 2 == 0 ? CharacterAnimation_Damage : CharacterAnimation_Guard;
            pose.elapsed = elapsed % 90;
            pose.loop = false;
        }
        if (play.sacrificeUnit == unit.id && !play.sacrificeRoute.empty()) {
            const auto& legs = play.sacrificeRoute;
            if (elapsed >= legs.front().start) {
                const auto leg = std::ranges::find_if(legs, [&](const ViewSacrificeLeg& entry) { return elapsed < entry.arrive; });
                pose.point = leg == legs.end() ? legs.back().to
                    : Between(leg->from, leg->to, ScaleProgress(elapsed - leg->start, leg->arrive - leg->start));
                pose.direction = (play.direction + (elapsed - legs.front().start) / kAnimationTick) % 8;
                pose.pose = CharacterAnimation_Run;
                pose.elapsed = elapsed - legs.front().start;
                pose.loop = true;
            }
        }
        if (play.selfDestruct && play.selfDestruct->unit == unit.id) {
            const auto& explosion = *play.selfDestruct;
            if (elapsed >= play.impact && explosion.departed) {
                pose.opacity = 0;
            } else if (elapsed >= explosion.runAt && elapsed < play.impact) {
                const int run = elapsed - explosion.runAt;
                const float outward = ScaleProgress(run, explosion.spinAt - explosion.runAt);
                const float inward = ScaleProgress(elapsed - explosion.spinAt, play.impact - explosion.spinAt);
                pose.point = pose.point + explosion.offset * (outward * (1.0f - inward));
                pose.pose = CharacterAnimation_Run;
                pose.elapsed = run;
                pose.loop = true;
                if (elapsed >= explosion.spinAt) {
                    const int spin = elapsed - explosion.spinAt;
                    pose.direction = (play.direction + spin / kAnimationTick) % 8;
                    pose.pose = CharacterAnimation_Guard;
                    pose.elapsed = spin;
                    pose.scale = 1.0f + ScaleProgress(spin, play.impact - explosion.spinAt);
                }
            }
        }
        const auto* push = UnitPush(action, unit.id);
        const int pushAt = push ? PushTime(play, unit.id) : -1;
        if (pushAt >= 0 && elapsed >= pushAt) {
            const float t = std::clamp(static_cast<float>(elapsed - pushAt) / kPushTime, 0.0f, 1.0f);
            pose.point = Between(CellPoint(push->from), CellPoint(push->to), 1.0f - (1.0f - t) * (1.0f - t));
        }
        if (statusRecovery) {
            pose.pose = CharacterAnimation_Stand;
            pose.elapsed = elapsed - play.statusRecoveryAt;
            pose.loop = true;
            pose.windup = false;
        } else if (castInterrupted || (hit >= 0 && elapsed - hit < kHitHold)) {
            pose.pose = CharacterAnimation_Damage;
            pose.elapsed = elapsed - (castInterrupted ? interruptedAt : hit);
            pose.loop = false;
            pose.windup = false;
        }
        for (const auto& contact : play.contacts) {
            if (const auto& cover = contact.cover; cover && elapsed >= cover->start && elapsed < cover->end) {
                const float stay = 1.0f - ScaleProgress(elapsed - cover->retreat, cover->end - cover->retreat);
                if (contact.guard == unit.id) {
                    const float rush = ScaleProgress(elapsed - cover->start, cover->arrive - cover->start);
                    pose.point = Between(pose.point, cover->intercept, rush * stay);
                    if (elapsed < cover->arrive || (elapsed >= cover->retreat && (hit < 0 || elapsed - hit >= kHitHold))) {
                        const bool incoming = elapsed < cover->arrive;
                        const int toward = Direction(contact.cell, cover->intendedCell, pose.direction);
                        pose.direction = incoming ? toward : (toward + 4) % 8;
                        pose.pose = CharacterAnimation_Run;
                        pose.elapsed = elapsed - (incoming ? cover->start : cover->retreat);
                        pose.loop = true;
                        pose.windup = false;
                    } else {
                        const int source = contact.source == action.unit ? play.endCell : UnitCell(view.visual, contact.source);
                        pose.direction = Direction(cover->intendedCell, source, pose.direction);
                    }
                } else if (cover->intended == unit.id) {
                    const float aside = ScaleProgress(elapsed - cover->arrive, contact.impact - cover->arrive);
                    pose.point = pose.point + cover->aside * (aside * stay);
                }
            }
            if (action.kind == Kind::Link && !contact.counter && contact.attackPose
                && contact.source == unit.id && elapsed >= contact.start && elapsed < contact.end) {
                pose.pose = contact.pose;
                pose.direction = contact.direction;
                pose.elapsed = elapsed - contact.start;
                pose.loop = false;
            }
            if (contact.counter && contact.source == unit.id && elapsed >= contact.start && elapsed < contact.end) {
                if (BoardCell(contact.cell)) {
                    const int duration = std::max(1, contact.end - contact.start);
                    const float progress = static_cast<float>(elapsed - contact.start) / duration;
                    pose.point = Between(pose.point, CellPoint(contact.cell),
                        0.32f * (1.0f - std::abs(2.0f * progress - 1.0f)));
                }
                pose.pose = CharacterAnimation_Attack;
                pose.direction = contact.direction;
                pose.elapsed = elapsed - contact.start;
                pose.loop = false;
            }
        }
        if (const auto& strike = play.linkedStrike; strike && elapsed >= strike->start) {
            const int returnTime = elapsed - strike->impact;
            if (unit.id == strike->primary && returnTime < kLinkedReturnTime) {
                const float out = ScaleProgress(elapsed - strike->start, strike->impact - strike->start);
                const float back = ScaleProgress(returnTime, kLinkedReturnTime);
                pose.point = pose.point + strike->recoil * (out * (2.0f - out) * (1.0f - back));
            }
        }
        if (leaving && elapsed >= play.travel) {
            pose.scale = 1.0f - ScaleProgress(elapsed - play.travel, kPetScaleTime);
            pose.opacity = 204;
            cast = nullptr;
        }
        if (seal && elapsed >= seal->pulse.front().at - kSealCardScaleTime) {
            pose.scale = SealScale(*seal, elapsed);
            if (elapsed >= seal->pulse.front().at && elapsed < seal->pulse.back().at) {
                pose.opacity = 204;
                pose.pose = CharacterAnimation_Damage;
                pose.elapsed = std::numeric_limits<int>::max();
                pose.loop = false;
            }
            if (elapsed < seal->reactionAt || captured) {
                cast = nullptr;
            }
        }
        const int recalledAt = RecallTime(play, unit);
        if (recalledAt >= 0 && elapsed >= recalledAt) {
            const float remaining = 1.0f - ScaleProgress(elapsed - recalledAt, kPetScaleTime);
            pose.opacity = static_cast<std::uint8_t>(255.0f * remaining);
            if (action.dance) pose.scale *= remaining;
            cast = nullptr;
        }
        const auto defeated = std::ranges::find(play.defeats, unit.id, &ViewDefeat::unit);
        if (defeated != play.defeats.end() && elapsed >= defeated->hitAt) {
            pose.direction = defeated->direction;
            pose.pose = CharacterAnimation_Damage;
            pose.elapsed = elapsed - defeated->hitAt;
            pose.loop = false;
            pose.windup = false;
            cast = nullptr;
            if (elapsed >= defeated->downAt) {
                if (const auto& flight = defeated->bounce; flight && flight->started) {
                    const int time = elapsed - defeated->downAt;
                    pose.flightPosition = BounceFlightPosition(*flight, time);
                    pose.flightZoom = flight->zoom;
                    pose.windGraphic = flight->windGraphic;
                    pose.direction = (defeated->direction + time / kAnimationTick) % 8;
                    pose.opacity = time < flight->points.back().time ? 255 : 0;
                } else if (defeated->hasDown) {
                    pose.pose = CharacterAnimation_Down;
                    pose.elapsed = elapsed - defeated->downAt;
                } else {
                    // 没有倒地图档时保留受击动作末帧。
                    pose.elapsed = std::numeric_limits<int>::max();
                }
            }
            if (!defeated->bounce && defeated->remove && elapsed >= defeated->fadeAt) {
                const int fade = std::min(elapsed - defeated->fadeAt, kDefeatFade);
                pose.opacity = static_cast<std::uint8_t>(255 * (kDefeatFade - fade) / kDefeatFade);
            }
        }
    }
    const auto* state = &unit;
    int revivalCell = -1, revivalAt = -1;
    if (view.playback && view.playback->focusReady) {
        const auto& play = *view.playback;
        if (play.elapsed >= ResultTime(play, unit.id)) {
            state = FindUnit(play.after, unit.id);
        }
        const auto contact = std::ranges::find_if(play.contacts, [&](const ViewContact& entry) {
            return entry.unit == unit.id && BoardCell(entry.reviveCell) && play.elapsed >= entry.impact;
        });
        if (contact != play.contacts.end()) {
            revivalCell = contact->reviveCell;
            revivalAt = contact->impact;
        } else if (play.craftTrack && play.craftTrack->target == unit.id && BoardCell(play.craftTrack->revivalCell)
            && play.elapsed >= play.craftTrack->supportAt) {
            revivalCell = play.craftTrack->revivalCell;
            revivalAt = play.craftTrack->supportAt;
        }
    }
    if (state && BoardCell(revivalCell)) {
        if (revivalCell != unit.cell) pose.point = CellPoint(revivalCell);
        pose.direction = state->facing >= 0 ? state->facing : StandingDirection(view.playback->after, *state);
        pose.pose = CharacterAnimation_Stand;
        pose.elapsed = view.playback->elapsed - revivalAt;
        pose.loop = true;
        pose.windup = false;
        cast = nullptr;
    } else if (unit.hp <= 0) {
        pose.pose = Animation(unit.graphic, pose.direction, CharacterAnimation_Down, false)
            ? CharacterAnimation_Down : CharacterAnimation_Damage;
        pose.elapsed = std::numeric_limits<int>::max();
        pose.loop = false;
        pose.windup = false;
        cast = nullptr;
    }
    if (cast != nullptr) {
        if (pose.pose == CharacterAnimation_Stand) {
            pose.pose = UsesCastPose(*cast) ? CharacterAnimation_Cast : CharacterAnimation_BeginRun;
            pose.elapsed = pose.castElapsed;
            pose.windup = true;
        }
        if (UsesCastPose(*cast)) {
            pose.castGraphic = CasterGraphic(*cast);
        } else if (cast->prepare == Preparation::Physical && !cast->bossWarning
            && (cast->command == 17 || cast->command == 34 || cast->command == 2500 ||
                cast->tech == kBladeStormTech || cast->tech == kMountainCleaverTech || cast->tech == kArrowRainTech)) {
            pose.castGraphic = kPhysicalReadyGraphic;
        }
    }
    if (state && state->hp > 0 && pose.pose == CharacterAnimation_Stand
        && (unit.defending || (state->stance && IsReadyStance(state->stance->command)))) {
        pose.pose = CharacterAnimation_Guard;
        pose.elapsed = std::numeric_limits<int>::max();
        pose.loop = false;
    }
    pose.point = pose.point + UnitCenterOffset(unit.size);
    return pose;
}

ViewPoint PlaybackActorPoint(const ViewState& view, int id)
{
    const auto* unit = FindUnit(view.visual, id);
    if (!unit && view.playback) unit = FindUnit(view.playback->after, id);
    return unit ? PoseActor(view, *unit, view.tick).point : CellPoint(kBattleCenterCell);
}

std::wstring ActionUnitName(const Snapshot& before, int id)
{
    const auto* unit = FindUnit(before, id);
    if (id < 0) return L"替代目标";
    if (!unit || unit->name.empty()) return std::format(L"战位 {}", id + 1);
    auto name = unit->name.substr(0, 20);
    if (!name.empty() && name.back() >= 0xD800 && name.back() <= 0xDBFF) name.pop_back();
    return name;
}

void RecordPlaybackSummary(session::ClientSession& session, const ViewState& view)
{
    if (!view.playback) return;
    const auto& action = *view.playback->after.action;
    if (action.retargetFrom >= 0) {
        const auto* original = FindUnit(view.visual, action.retargetFrom);
        // 槽位可能已被复用，不能把换入的存活单位写成倒地者。
        const auto from = original && original->hp == 0 ? ActionUnitName(view.visual, action.retargetFrom)
            : std::format(L"原目标（战位 {}）", action.retargetFrom + 1);
        const auto result = action.phase == Phase::Fizzle ? L"范围内无合适对象"
            : L"转向 " + ActionUnitName(view.visual, action.target);
        world::AppendChatMessage_44B050(session, from + L"倒地，" + result, 4, 3);
    }
    for (const auto& note : action.statusNotices) {
        if (note.kind == 11) continue;
        auto label = StatusFeedback(note);
        if (label.empty()) continue;
        const auto* prior = FindUnit(view.visual, note.unit);
        const auto* next = FindUnit(view.playback->after, note.unit);
        if (note.kind == 2 && prior && next) {
            const auto current = OrderedStatuses(*next);
            for (const auto* old : OrderedStatuses(*prior)) {
                if (std::ranges::none_of(current,[&](const StatusEffect* e) {
                    return e->kind == old->kind && (e->value < 0) == (old->value < 0);
                })) label += L" " + std::wstring(StatusName(*old));
            }
        }
        world::AppendChatMessage_44B050(session, ActionUnitName(view.visual,note.unit) + L" · " + label,4,3);
    }
    if (action.knifePct) {
        world::AppendChatMessage_44B050(session, std::format(L"小刀 · 整次投掷倍率 {}%", action.knifePct), 4, 3);
    }
    if (action.rollPct) {
        world::AppendChatMessage_44B050(session, std::format(L"回力标 · 整次投掷倍率 {}%", action.rollPct), 4, 3);
    }
    if (action.rollPct || action.knifePct || (view.playback->after.sixSeatRules && action.command == 18
        && IsMobileVolleyTech(action.tech) && action.phase == Phase::Instant
        && action.unit < kBattleSlots / 2)) {
        for (const auto& contact : action.contacts) {
            if (contact.counter) continue;
            const int chosen = contact.intended >= 0 ? contact.intended : contact.unit;
            const auto target = ActionUnitName(view.visual, chosen);
            const auto result = contact.hit ? L"命中" : L"未命中";
            world::AppendChatMessage_44B050(session, target + L" · " + result, 4, 3);
        }
    }
    for (const auto& unit : view.visual.units) {
        const auto pose = PoseActor(view, unit, view.tick);
        if (pose.impact < 0 || pose.amount == 0) continue;
        // 本地聊天日志对单条GBK有0x124字节上限，逐受体记录并有界处理长名。
        auto name = unit.name.substr(0, 20);
        if (!name.empty() && name.back() >= 0xD800 && name.back() <= 0xDBFF) name.pop_back();
        if (name.size() < unit.name.size()) name += L"…";
        auto summary = L"战斗结果：" + name + (pose.mp ? L" MP " : L" HP ");
        if (pose.amount > 0) summary += L"+";
        summary += std::to_wstring(pose.amount);
        if (pose.hitCount > 1 && pose.amount < 0) summary += L"（" + std::to_wstring(pose.hitCount) + L"击合计）";
        world::AppendChatMessage_44B050(session, summary, 4, 3);
    }
}

ViewPoint EffectWorldPoint(const ViewState& view, const ViewEffect& effect, int elapsed)
{
    auto point = effect.fixedAnchor.value_or(CellPoint(effect.cell));
    if (!effect.fixedAnchor && effect.unit >= 0) {
        const auto* unit = FindUnit(view.visual, effect.unit);
        if (!unit && view.playback) unit = FindUnit(view.playback->after, effect.unit);
        if (unit) point = point + UnitCenterOffset(unit->size);
    }
    if (effect.flightTime > 0 && elapsed < effect.flightTime) {
        float time = static_cast<float>(elapsed) / effect.flightTime;
        if (effect.graphic > 0x10000 && !effect.loop) time *= time;
        point = point + effect.flightOffset * (1.0f - time);
        point.y -= 4.0f * effect.flightArc * time * (1.0f - time);
    } else if (!effect.fixedAnchor && effect.unit >= 0) {
        point = PlaybackActorPoint(view, effect.unit);
    }
    if (const auto* track = sora::FindTrack(effect.soraTrack); track && !track->grounded) point.y -= 24.0f;
    return point + effect.offset;
}

void DrawImpactText(const Viewport& board, ViewPoint at, const ActorPose& actor,
    std::vector<ControlBounds>& occupied, bool retainResult, std::int8_t feedbackColor = 4)
{
    std::wstring label;
    std::int8_t color = feedbackColor;
    if (!actor.acidFeedback.empty() && actor.acidFeedbackElapsed >= 0 && (actor.acidFeedbackElapsed < kMagicHitHold || retainResult))
        label = actor.acidFeedback;
    else if (actor.failedMagicElapsed >= 0 && (actor.failedMagicElapsed < kMagicHitHold || retainResult)) label = L"未生效";
    else if (actor.equipBreakElapsed >= 0 && (actor.equipBreakElapsed < kMagicHitHold || retainResult))
        label = actor.equipBreak == 3 ? L"装备被破坏" : actor.equipBreak == 2 ? L"耐久耗尽" : L"装备受损";
    else if (actor.impact >= 0 && (actor.impact <= 900 || retainResult)) {
        if (actor.amount != 0) {
            label = actor.amount > 0 ? L"+" + std::to_wstring(actor.amount) : std::to_wstring(actor.amount);
            if (actor.lifeCost) label.insert(0, L"代价 ");
            else if (actor.mp) label.insert(0, L"MP ");
            else if (actor.amount > 0) label.insert(0, L"回复 ");
            if (actor.hitCount > 1 && actor.amount < 0) label.insert(0, std::to_wstring(actor.hitCount) + L"击合计 ");
            if (actor.statusCritical && actor.amount < 0) label.insert(0,L"暴击 ");
            color = actor.amount > 0 || actor.statusCritical ? 4 : 1;
        } else if (actor.contactSeen && (actor.damageFeedback || actor.contactBlocked))
            label = actor.contactBlocked ? L"无效" : actor.contactHit ? L"0" : L"未命中";
    }
    if (label.empty()) return;
    const int font = render::ResolvePresentationFont(actor.statusCritical || !actor.acidFeedback.empty() ? 20 :
        platform::gWindowHeight >= 900 ? 34 : board.Height() < 420 ? 24 : 28);
    const auto& metrics = render::GetFontMetrics(font);
    const int width = render::TextMeasure(label, font);
    const int height = std::max(metrics.sHeight, metrics.doubleHeight);
    const int leftLimit = board.left + std::min(84, board.Width() / 5);
    const int x = std::clamp(static_cast<int>(at.x) - width / 2, leftLimit, std::max(leftLimit, board.right - width - 8));
    const int rise = actor.impact > 0 ? std::min(22, actor.impact / 36) : 0;
    int y = std::clamp(static_cast<int>(at.y) - 68 - rise, board.top + 8, std::max(board.top + 8, board.bottom - height - 8));
    ControlBounds bounds {x, y, x + width, y + height};
    // 仅向上避让少量行，保持与原受体的空间关系，不把数字搬到别的单位上。
    for (int lane = 0; lane < 3 && std::ranges::any_of(occupied, [&](const ControlBounds& used) { return used.Overlaps(bounds); }); ++lane) {
        if (y - height - 4 < board.top + 8) break;
        y -= height + 4;
        bounds = {x, y, x + width, y + height};
    }
    occupied.push_back(bounds);
    const std::array clip {board.left, board.top, board.right, board.bottom};
    // 轻量暗底保证复杂地板上的对比；实际字号使用已注册字形，不缩放世界文字。
    render::DrawRectangle(static_cast<std::int16_t>(x - 3), static_cast<std::int16_t>(y - 2),
        static_cast<std::int16_t>(width + 6), static_cast<std::int16_t>(height + 4), 15, 0xB0252525u);
    static_cast<void>(render::DrawText2_456670(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        0, static_cast<std::int8_t>(font), color, label, 0, &clip));
}

#include "TacticalStatusVisuals.inc"

// 每个出战者独立走时，跟随战位的角色身份一起清空。倒计时变化不打断轮播。
void DrawStatusSummary(const Viewport& board, ViewPoint at, const Unit& unit,
    std::uint64_t now, int statusOffset, StatusRoll& roll, bool paused)
{
    const auto statuses = OrderedStatuses(unit);
    const int count = static_cast<int>(statuses.size());
    if (!count) { roll = {}; return; }
    const int visible = std::min(2, count);
    const int firstKind = statuses.front()->kind;
    const int pinned = count > 2 && (firstKind == 0 || firstKind == 2 || firstKind == 13
        || firstKind == 14 || firstKind == 28) ? 1 : 0;
    const int cycle = count - pinned;
    std::uint64_t keys = 0;
    int added = -1;
    for (int i = 0; i < count; ++i) {
        const auto& e = *statuses[i];
        const auto bit = std::uint64_t{1} << (e.kind + (e.value < 0 ? 32 : 0));
        keys |= bit;
        if (i >= pinned && !(roll.keys & bit) && added < 0) added = i - pinned;
    }
    if (count <= 2 || !roll.keys) roll.elapsed = 0;
    else if (added >= 0) roll.elapsed = static_cast<std::uint64_t>(added) * 1780;
    else if (!paused && !roll.paused && now >= roll.at) roll.elapsed += now - roll.at;
    roll.keys = keys;
    roll.at = now;
    roll.paused = paused;
    const int icon = platform::gWindowHeight >= 1000 ? 24 : 18;
    const int font = render::ResolvePresentationFont(12);
    const auto& metrics = render::GetFontMetrics(font);
    const int counterHeight = std::max({1, static_cast<int>(metrics.fontHeight), metrics.sHeight, metrics.doubleHeight});
    const int pitch = icon + 3;
    const int width = visible * pitch;
    const int height = icon - 6 + counterHeight + 1;
    const int left = std::clamp(static_cast<int>(at.x) - width / 2, board.left + 4,
        std::max(board.left + 4, board.right - width - (count > 2 ? 28 : 4)));
    const int top = std::clamp(static_cast<int>(at.y) + statusOffset, board.top + 4,
        std::max(board.top + 4, board.bottom - height - 4));
    const int offset = static_cast<int>((roll.elapsed / 1780) % cycle);
    const int phase = static_cast<int>(roll.elapsed % 1780);
    const int slide = PresentationOptions().reducedMotion || phase <= 1600 ? 0 : (phase - 1600) * pitch / 180;
    for (int i = 0; i < visible + (slide > 0); ++i) {
        const bool fixed = i < pinned;
        const auto& effect = *statuses[fixed ? 0 : pinned + (offset + i - pinned) % cycle];
        const int x = left + i * pitch + 1 - (fixed ? 0 : slide);
        const int edge = left + (fixed ? 0 : pinned * pitch);
        const int end = left + width;
        const render::PngRectangle clip{edge, board.top, end, board.bottom};
        if (!DrawStatusIcon(effect, x, top, icon, 11, &clip)) {
            const auto glyph = StatusName(effect).substr(0, 1);
            const int l = std::max(edge, x), r = std::min(end, x + icon);
            if (r > l) render::DrawRectangle(static_cast<std::int16_t>(l), static_cast<std::int16_t>(top),
                static_cast<std::int16_t>(r - l), static_cast<std::int16_t>(icon), 11, 0xDE26354Cu);
            static_cast<void>(render::DrawText2_456670(static_cast<std::int16_t>(x + 1),
                static_cast<std::int16_t>(top), 0, static_cast<std::int8_t>(font), 4, glyph, 0, &clip));
        }
        const std::wstring counter = effect.kind == 9 ? L"1" : effect.turns < 0 ? L"∞"
            : effect.turns > 99 ? L"99+" : std::to_wstring(effect.turns);
        const int counterX = x + icon - render::TextMeasure(counter, font);
        const int counterY = top + icon - 6;
        const int l = std::max(edge, counterX - 1), r = std::min(end, x + icon + 1);
        if (r <= l) continue;
        render::DrawRectangle(static_cast<std::int16_t>(l), static_cast<std::int16_t>(counterY - 1),
            static_cast<std::int16_t>(r - l), static_cast<std::int16_t>(counterHeight + 2), 12, 0xEB222630u);
        static_cast<void>(render::DrawText2_456670(static_cast<std::int16_t>(counterX),
            static_cast<std::int16_t>(counterY), 0, static_cast<std::int8_t>(font), 0, counter, 0, &clip));
    }
    if (count > 2) BoardText(board, {static_cast<float>(left + width), static_cast<float>(top + 1)},
        L"+" + std::to_wstring(count - 2), 4);
    if (unit.hp > 0 && unit.poisonTick >= unit.hp)
        BoardText(board, {static_cast<float>(left - 16), static_cast<float>(top)}, L"毒", 1);
}

struct BattleNameTag {
    ViewPoint foot;
    const Unit* unit;
    const Unit* visible;
    bool marked;
    bool pauseRoll;
};

void DrawBattleNames(StonePoses& display, const Viewport& board, std::vector<BattleNameTag>& labels, std::uint64_t now)
{
    // 远景下相邻格的纵向间距小于字高。沿脚点从上到下排，只有相撞的标签才换行。
    std::ranges::sort(labels, [](const BattleNameTag& a, const BattleNameTag& b) {
        return a.foot.y != b.foot.y ? a.foot.y < b.foot.y : a.unit->id < b.unit->id;
    });
    std::vector<ControlBounds> occupied;
    occupied.reserve(labels.size());
    for (const auto& entry : labels) {
        const auto& unit = *entry.unit;
        const auto name = MeasureBattleName(unit);
        const int markWidth = entry.marked ? render::TextMeasure(L"点名", 12) + 6 : 0;
        const int half = unit.pushImmune ? std::max(name.halfWidth, render::TextMeasure(L"免推", 12) / 2) : name.halfWidth;
        const int x = static_cast<int>(entry.foot.x), y = static_cast<int>(entry.foot.y);
        const ControlBounds base{x - half - markWidth - 2, y + name.top, x + half + 2, y + name.bottom};
        if (base.right <= board.left || base.left >= board.right || base.bottom <= board.top || base.top >= board.bottom)
            continue;
        const auto place = [&](bool down) {
            auto bounds = base;
            // 每次跳过整块已占用的区域，直到找到能容纳名字和附加标识的位置。
            for (;;) {
                const auto hit = std::ranges::find_if(occupied, [&](const auto& used) { return used.Overlaps(bounds); });
                if (hit == occupied.end()) return bounds;
                const int shift = down ? hit->bottom - bounds.top : hit->top - bounds.bottom;
                bounds.top += shift;
                bounds.bottom += shift;
            }
        };
        auto bounds = place(true);
        if (bounds.bottom > board.bottom && bounds.top != base.top) bounds = place(false);
        occupied.push_back(bounds);
        const ViewPoint at{entry.foot.x, entry.foot.y + (bounds.top - base.top)};
        const ViewPoint nameAt{at.x - name.halfWidth, at.y + name.top};
        if (entry.marked) BoardText(board, {nameAt.x - markWidth, nameAt.y}, L"点名", 4);
        BoardText(board, nameAt, unit.name,
            static_cast<std::int8_t>(unit.nameColor >= 0 ? unit.nameColor : (unit.enemy ? 7 : 0)),
            kBattleUnitNameFont);
        if (entry.visible->unifiedStatus) DrawStatusSummary(board, at, *entry.visible, now, name.bottom + 2,
            display.frames[unit.id].statusRoll, entry.pauseRoll);
        else if (!entry.visible->arcaneEffects.empty()) {
            constexpr std::wstring_view names[] {L"冻结", L"封技", L"气绝", L"STR", L"DEF", L"ADF",
                L"AGL", L"SPD", L"MOV", L"全伤盾", L"魔法屏障", L"封魔"};
            std::wstring label;
            for (const auto& effect : entry.visible->arcaneEffects) {
                if (!label.empty()) label += L"　";
                label += names[effect.kind];
                if (effect.kind == 9) label += L"1次";
                else if (effect.kind == 3 || effect.kind == 4 || effect.kind == 5 || effect.kind == 7) {
                    label += L" " + std::to_wstring(effect.value) + L"%";
                } else if (effect.kind == 6 || effect.kind == 8) {
                    label += L" ";
                    if (effect.value > 0) label += L"+";
                    label += std::to_wstring(effect.value);
                }
                if (effect.turns > 0) label += L" " + std::to_wstring(effect.turns) + L"回";
            }
            BoardText(board, {at.x - 32, at.y + std::max(34, name.bottom + 2)}, label, 4);
        }
        if (unit.pushImmune) {
            BoardText(board, {at.x - render::TextMeasure(L"免推", 12) * 0.5f, at.y + name.nextLine}, L"免推", 4);
        }
    }
}

void SampleCraftPose(ActorPose& actor, const craft::Playback& track, int time)
{
    const auto key = craft::SampleMotion(track, time);
    actor.point = key.point;
    // 在动作段内固定朝向，穿越目标时不在两个相反方向之间抖动。
    const auto start = craft::SampleMotion(track, key.begin).point;
    const auto end = craft::SampleMotion(track, key.end).point;
    auto delta = key.pose == craft::Pose::Rush || key.pose == craft::Pose::Strike ? end - start : track.aim - start;
    if (std::hypot(delta.x, delta.y) < 6.0f) delta = track.aim - start;
    if (std::hypot(delta.x, delta.y) < 6.0f) delta = track.aim - track.origin;
    if (std::hypot(delta.x, delta.y) >= 1.0f) {
        const auto grid = GridPoint(delta);
        actor.direction = DirectionFromGrid(static_cast<int>(std::lround(grid.x * 200.0f)),
            static_cast<int>(std::lround(grid.y * 200.0f)));
    }
    actor.loop = false;
    actor.windup = false;
    actor.elapsed = time - key.begin;
    switch (key.pose) {
    case craft::Pose::Ready: actor.pose = CharacterAnimation_BeginRun; break;
    case craft::Pose::Rush: actor.pose = CharacterAnimation_Run; actor.loop = true; break;
    case craft::Pose::Strike: actor.pose = CharacterAnimation_Attack; break;
    case craft::Pose::Shoot: actor.pose = CharacterAnimation_Throw; break;
    case craft::Pose::Cast: actor.pose = CharacterAnimation_Cast; break;
    case craft::Pose::Guard: actor.pose = CharacterAnimation_Guard; break;
    default: actor.pose = CharacterAnimation_Stand; actor.loop = true; break;
    }
    const auto* anime = Animation(actor.unit->graphic, actor.direction, actor.pose, false);
    if (!anime && (key.pose == craft::Pose::Cast || key.pose == craft::Pose::Guard)) {
        actor.pose = CharacterAnimation_BeginRun;
        return;
    }
    if (!anime && key.pose == craft::Pose::Shoot) {
        actor.pose = CharacterAnimation_Attack;
        anime = Animation(actor.unit->graphic, actor.direction, actor.pose, false);
    }
    if (!anime || (key.pose != craft::Pose::Strike && key.pose != craft::Pose::Shoot)) return;
    // 将不同角色的实际挥击帧/射出帧对齐编排点，不假设每套图档的帧数一致。
    const int duration = Duration(anime);
    const int mark = AnimationMark(anime, key.pose == craft::Pose::Shoot);
    int accent = track.recipe->impact;
    if (key.pose == craft::Pose::Shoot) {
        for (const auto& cue : track.recipe->cues)
            if (cue.shape == craft::Shape::Volley || cue.shape == craft::Shape::Knife
                || cue.shape == craft::Shape::Orb || cue.shape == craft::Shape::Relief) { accent = cue.begin; break; }
    } else if (track.tech == kPiercingFistTech) {
        for (const auto& cue : track.recipe->cues)
            if (cue.shape == craft::Shape::FistWave) { accent = cue.begin; break; }
    } else if (track.recipe->secondImpact > key.begin && track.recipe->secondImpact < key.end) {
        accent = track.recipe->secondImpact;
    } else if (accent <= key.begin || accent >= key.end) {
        accent = (key.begin + key.end) / 2;
    }
    if (mark > 0 && mark < duration && accent > key.begin && accent < key.end) {
        actor.elapsed = time < accent ? (time - key.begin) * mark / (accent - key.begin)
            : mark + (time - accent) * (duration - mark) / (key.end - accent);
    } else {
        actor.elapsed = (time - key.begin) * duration / (key.end - key.begin);
    }
}

void DrawCraftTrack(const ViewState& view, const Viewport& board, const ActorPose& actor,
    const craft::Playback& track)
{
    const auto screen = [&](ViewPoint point) { return ScreenPoint(view, board, point); };
    const bool reduced = PresentationOptions().reducedMotion;
    craft::EffectFrame frame{*track.recipe, track.time, board.left, board.top, board.right, board.bottom,
        view.zoom, reduced, track.hit, track.interrupted, screen(track.origin), screen(actor.point),
        screen(track.aim), {}};
    for (const auto target : track.targets) frame.targets.push_back(screen(target));
    frame.second = screen(track.second);
    frame.missed = track.missed;
    frame.primaryHit = track.primaryHit;
    frame.secondHit = track.secondHit;
    frame.groundVolley = track.tech == kArrowRainTech;
    frame.variant.element = track.variant.element;
    frame.variant.form = track.variant.form;
    frame.variant.affinity = track.variant.affinity;
    frame.variant.boundary.reserve(track.variant.boundary.size());
    for (const auto& edge : track.variant.boundary)
        frame.variant.boundary.push_back({screen(edge[0]), screen(edge[1])});
    for (const auto ally : track.allies) frame.allies.push_back(screen(ally));
    // 条件效果随真实受体走，包括抢位后回到原格的普通护卫；不按当前血量自行重判。
    for (int unit : track.triggerUnits) frame.triggers.push_back(screen(PlaybackActorPoint(view, unit)));
    craft::DrawEffects(frame);
    if (!view.rehearsal && !track.tech) return;
    const bool ghosts = !reduced && actor.pose != CharacterAnimation_Damage && actor.pose != CharacterAnimation_Down;
    if (ghosts) for (const auto& cue : track.recipe->cues) {
        if (cue.shape != craft::Shape::Trail || track.time < cue.begin || track.time >= cue.end
            || !craft::Triggered(track, cue.trigger)) continue;
        const int samples = std::min(4, cue.count);
        for (int i = 1; i <= samples; ++i) {
            const int at = track.time - i * 32;
            if (at < cue.begin) break;
            auto ghost = actor;
            SampleCraftPose(ghost, track, at);
            const auto alpha = static_cast<std::uint32_t>(128 * (samples + 1 - i) / (samples + 1));
            DrawPose(board, screen(ghost.point), view.zoom, 9, actor.unit->graphic, ghost.direction,
                ghost.pose, ghost.elapsed, ghost.loop, false, (alpha << 24u) | (cue.color & 0x00ffffffu));
        }
        break;
    }
    const auto center = board.Center();
    const auto& recipe = *track.recipe;
    if (track.time >= recipe.titleBegin && track.time < recipe.titleEnd) {
        const int font = render::ResolvePresentationFont(board.Height() < 420 ? 16 : 24);
        const auto& metrics = render::GetFontMetrics(font);
        const int width = render::TextMeasure(recipe.label, font);
        const float y = static_cast<float>(board.top + std::clamp(board.Height() / 8, 40, 72));
        const float bottom = y + std::max(metrics.sHeight, metrics.doubleHeight) + 4.0f;
        const float middle = (y - 4.0f + bottom) * 0.5f;
        const float left = center.x - width * 0.5f - 18.0f, right = center.x + width * 0.5f + 18.0f;
        std::vector<CanvasShape> ribbon;
        auto panel = ShapeStyle(CanvasShapeType::Path, 0xE5242030u);
        AddTriangle(panel, {left, y - 4}, {right, y - 4}, {left, bottom});
        AddTriangle(panel, {right, y - 4}, {right, bottom}, {left, bottom});
        AddTriangle(panel, {left, y - 4}, {left, bottom}, {left - 15, middle});
        AddTriangle(panel, {right, y - 4}, {right + 15, middle}, {right, bottom});
        ribbon.push_back(std::move(panel));
        AddLine(ribbon, {left, y - 4}, {right, y - 4}, 0xffdfbd81u);
        AddLine(ribbon, {left, bottom}, {right, bottom}, 0xffbf9358u);
        auto gems = ShapeStyle(CanvasShapeType::Path, 0xffffd797u);
        AddDiamond(gems, {left - 4, middle}, 4, 4);
        AddDiamond(gems, {right + 4, middle}, 4, 4);
        ribbon.push_back(std::move(gems));
        QueueCanvas(board, 15, ribbon);
        const std::array clip {board.left, board.top, board.right, board.bottom};
        static_cast<void>(render::DrawText2_456670(static_cast<std::int16_t>(center.x - width * 0.5f),
            static_cast<std::int16_t>(y), 0, static_cast<std::int8_t>(font), 4, recipe.label, 0, &clip));
    }
    if (!view.rehearsal) return;
    constexpr std::wstring_view hint = L"战技演练　Esc 退出";
    BoardText(board, {center.x - render::TextMeasure(hint, 12) * 0.5f, static_cast<float>(board.bottom - 24)}, hint, 4);
}

void DrawGamepadTargetMarker(session::ClientSession& session, const Viewport& board, ViewPoint head, std::uint64_t now)
{
    // 箭头保持屏幕像素大小，尖端跟随当前动画帧的顶部。
    const float bob = PresentationOptions().reducedMotion ? 0.0f
        : 2.0f * std::sin(static_cast<float>(now % 1000) * (2.0f * std::numbers::pi_v<float> / 1000.0f));
    const ViewPoint tip{
        std::round(std::clamp(head.x, board.left + 17.0f, board.right - 17.0f)),
        std::round(std::clamp(head.y - 6.0f + bob, board.top + 27.0f, board.bottom - 2.0f))};
    const auto point = [tip](float x, float y) { return tip + ViewPoint{x, y}; };
    const auto chevron = [&](std::uint32_t color, float halfWidth, float top, float bottom) {
        auto shape = ShapeStyle(CanvasShapeType::Path, color);
        const auto notch = point(0, top + 5);
        const auto end = point(0, bottom);
        AddTriangle(shape, point(-halfWidth, top), notch, end);
        AddTriangle(shape, point(halfWidth, top), end, notch);
        return shape;
    };
    auto outline = chevron(0xff302034u, 17, -20, 1);
    auto rim = chevron(0xfffff2a6u, 13, -17, -2);
    auto gold = chevron(0xffed942au, 9, -14, -4);
    const auto center = point(0, -18);
    AddDiamond(outline, center, 8, 9);
    AddDiamond(rim, center, 6, 7);
    auto bezel = ShapeStyle(CanvasShapeType::Path, 0xff163c4eu);
    AddDiamond(bezel, center, 5, 5);
    auto gem = ShapeStyle(CanvasShapeType::Path, 0xff46f5e1u);
    AddDiamond(gem, center, 3, 4);
    auto glint = ShapeStyle(CanvasShapeType::Path, 0xffffffffu);
    AddTriangle(glint, point(-3, -18), point(0, -22), point(1, -18));
    const std::array marker{std::move(outline), std::move(rim), std::move(gold),
        std::move(bezel), std::move(gem), std::move(glint)};
    // 单位重叠时让箭头盖住场景文字，遇到 AT 栏等控件则退回场景层。
    const int x = static_cast<int>(tip.x), y = static_cast<int>(tip.y);
    const bool behindHud = ControlsObscure(session, x - 17, y - 27, x + 17, y + 2);
    QueueCanvas(board, behindHud ? 16 : 211, marker);
}

void DrawActors(session::ClientSession& session, ViewState& view, const Viewport& board,
    const Viewport& fullClient, const Snapshot& shown, std::uint64_t now)
{
    const auto* controls = session.Tactical().controls.get();
    const int gamepadTarget = controls && controls->gamepadEnemy >= 0 ? controls->gamepadEnemy
        : controls && controls->gamepadAimUnit >= 0 && controls->gamepadAimValid
        && !controls->gamepadPointerMode && controls->gamepadAimUnit == controls->highlight.targetUnit
        && IsTargeting(session) ? controls->gamepadAimUnit : -1;
    const auto* atAward = PlayingAtAward(view, now);
    const auto* petFrame = view.playback && view.playback->focusReady && view.playback->pet && view.playback->elapsed >= view.playback->pet->changeAt
        ? &*view.playback->after.action->pet : nullptr;
    const std::span<const int> summoned = view.playback && view.playback->focusReady
        ? std::span<const int>(view.playback->after.action->summoned) : std::span<const int>{};
    std::vector<ControlBounds> impactBounds;
    std::vector<ActorPose> actors;
    actors.reserve(view.visual.units.size() + summoned.size() + (petFrame && petFrame->added ? 1 : 0));
    for (const auto& unit : view.visual.units) {
        if (std::ranges::find(summoned, unit.id) == summoned.end()
            && (!petFrame || !petFrame->removed || petFrame->unit != unit.id)
            && !unit.escaped && (!unit.enemy || unit.hp > 0 || unit.revivable)) {
            actors.push_back(PoseActor(view, unit, now));
        }
    }
    if (petFrame && petFrame->added) {
        if (const auto* pet = FindUnit(view.playback->after, petFrame->unit); pet && BoardCell(pet->cell)) {
            actors.push_back(PoseActor(view, *pet, now, view.playback->pet->changeAt));
        }
    }
    if (!summoned.empty() && view.playback->elapsed >= view.playback->impact) {
        for (const int id : summoned) {
            if (const auto* unit = FindUnit(view.playback->after, id)) {
                actors.push_back(PoseActor(view, *unit, now, view.playback->impact));
            }
        }
    }
    if (const auto* track = CurrentCraft(view)) {
        for (auto& actor : actors) {
            if (actor.unit->id != track->actor) continue;
            if (view.rehearsal) SampleCraftPose(actor, *track, track->time);
            DrawCraftTrack(view, board, actor, *track);
            break;
        }
    }
    UpdateStonePoses(view, shown, actors, now);
    const auto displayedUnit = [&](const Unit& unit) -> const Unit* {
        if (view.playback && view.playback->focusReady && view.playback->elapsed >= ResultTime(*view.playback, unit.id)) {
            return FindUnit(view.playback->after, unit.id);
        }
        return &unit;
    };
    std::array<bool, kBattleSlots> protectedTargets {};
    for (const auto& actor : actors) {
        const auto* guard = displayedUnit(*actor.unit);
        if (guard && guard->hp > 0 && !guard->escaped && guard->stance && guard->stance->command == 40) {
            const auto* original = FindUnit(shown, guard->stance->target);
            const auto* ally = original ? displayedUnit(*original) : nullptr;
            if (ally && FootprintDistance(guard->cell, guard->size, ally->cell, ally->size) <= guard->stance->guardReach)
                protectedTargets[guard->stance->target] = true;
        }
    }
    struct DepthEntry {
        float depth;
        const TerrainObjectSprite* object;
        const ActorPose* actor;
        const ViewEffect* effect = nullptr;
    };
    struct OcclusionTarget {
        ViewPoint minimum;
        ViewPoint maximum;
        ViewPoint feet;
        float depth;
        bool covered = false;
    };
    std::vector<DepthEntry> depth;
    std::vector<CanvasShape> rings;
    std::vector<OcclusionTarget> keyActors;
    std::vector<BattleNameTag> labels;
    labels.reserve(actors.size());
    const auto* playback = view.playback ? &*view.playback : nullptr;
    depth.reserve(view.terrain.objectSprites.size() + actors.size());
    for (const auto& object : view.terrain.objectSprites) {
        const auto at = ScreenPoint(view, board, object.topLeft);
        if (fullClient.Intersects(at.x, at.y, object.size.x * view.zoom, object.size.y * view.zoom))
            depth.push_back({object.depth, &object, nullptr});
    }
    const bool hasVisibleObjects = !depth.empty();
    for (const auto& actor : actors) {
        depth.push_back({actor.point.y, nullptr, &actor});
        const int id = actor.unit->id;
        const bool linkedToAction = playback && (id == playback->after.action->unit
            || (playback->after.action->item && playback->after.action->item->type == ItemKind::Recovery
                && std::ranges::find(playback->after.action->contacts, id, &Contact::unit) != playback->after.action->contacts.end())
            || (playback->craftTrack && std::ranges::find(playback->after.action->craftAllies, id)
                != playback->after.action->craftAllies.end())
            || std::ranges::any_of(playback->contacts, [&](const ViewContact& contact) {
                return contact.unit == id && playback->elapsed >= contact.launch - kCameraLeadTime
                    && playback->elapsed <= contact.impact + PlaybackTicks(*playback, kFeedbackHoldMs);
            }));
        const auto at = ScreenPoint(view, board, actor.point);
        const bool selected = id == gamepadTarget;
        const bool checkOcclusion = hasVisibleObjects
            && (view.bossTerrain || id == shown.active || actor.unit->owner == shown.owner || linkedToAction || selected);
        if ((checkOcclusion || selected) && actor.opacity > 0 && actor.scale > 0.0f && !actor.flightPosition) {
            const auto sprite = ResolvePoseSprite(actor.unit->graphic, actor.direction, actor.pose, actor.elapsed,
                actor.loop, actor.windup);
            if (sprite) {
                const auto minimum = actor.point + sprite->offset * actor.scale;
                const auto maximum = minimum + ViewPoint{sprite->width, sprite->height} * actor.scale;
                if (checkOcclusion) keyActors.push_back({minimum, maximum, actor.point, actor.point.y});
                if (selected) {
                    const auto topLeft = ScreenPoint(view, board, minimum);
                    const float scale = actor.scale * view.zoom;
                    if (board.Intersects(topLeft.x, topLeft.y, sprite->width * scale, sprite->height * scale)) {
                        DrawGamepadTargetMarker(session, board, {at.x, topLeft.y}, now);
                    }
                }
            }
        }
        const auto* visible = FindUnit(shown, actor.unit->id);
        if (visible != nullptr && visible->hp > 0 && actor.opacity > 0 && actor.scale > 0.0f) {
            const auto color = actor.unit->id == shown.active ? 0xfff5d078u
                : (actor.unit->enemy ? 0xc0ee9c86u : 0xc092caffu);
            AddRing(rings, at, 12.0f * view.zoom * actor.scale, 6.0f * view.zoom * actor.scale, color);
            if (visible->dualForm > 0 && visible->dualForm <= 2 && visible->formTurns > 0) {
                // 单色足印只读取当前姿态，切换、倒地和自动失效不会生成返璞动画。
                const bool shedding = playback && playback->craftTrack && playback->craftTrack->actor == visible->id
                    && playback->craftTrack->tech == kReturnOriginTech && playback->craftTrack->time >= 230;
                if (!shedding) {
                    const float r = 19.0f * view.zoom * actor.scale;
                    const auto hue = craft::kFormHue[visible->dualForm];
                    AddRing(rings, at, r, r * 0.5f, hue, visible->dualForm == 1);
                    if (visible->dualForm == 1) {
                        for (const float side : {-1.0f, 1.0f})
                            AddLine(rings, at + ViewPoint{side * r * 0.52f, r * 0.38f},
                                at + ViewPoint{0, r * 0.73f}, hue, 2);
                    } else AddRing(rings, at, r * 1.15f, r * 0.58f, hue);
                }
            }
            if (visible->insightTurns > 0 && visible->affinityMask > 0) {
                std::wstring mark;
                if (visible->affinityMask == 15) mark = L"中性";
                else for (int bit = 0; bit < 4; ++bit)
                    if (visible->affinityMask & (1 << bit)) mark += MagicSchoolName(bit);
                const float left = at.x - render::TextMeasure(mark, 12) * 0.5f;
                BoardText(board, {left, at.y - 58.0f * view.zoom * actor.scale - 13}, mark, 4);
            }
            const bool marked = std::ranges::any_of(shown.casts, [&](const Cast& cast) {
                return cast.target == id && BossWarningTarget(shown, cast) == visible;
            });
            if (marked) AddRing(rings, at, 22.0f * view.zoom, 11.0f * view.zoom, 0xffff6656u, true);
            const bool pauseRoll = controls && (id == controls->gamepadEnemy || id == controls->inspectedAlly
                || (BoardCell(controls->inspectCell) && Footprint(*visible).test(controls->inspectCell))
                || (controls->statusUnit == id && controls->statusDetail.right > controls->statusDetail.left));
            if (pauseRoll && visible->tauntSource >= 0) {
                if (const auto* provocateur = FindUnit(shown, visible->tauntSource); provocateur && provocateur->hp > 0)
                    AddArrow(rings,at,ScreenPoint(view,board,CellPoint(provocateur->cell)+UnitCenterOffset(provocateur->size)),
                        0xdafa7659u,true);
            }
            labels.push_back({at, actor.unit, visible, marked, pauseRoll});
        }
    }
    DrawBattleNames(*view.stonePoses, board, labels, now);
    QueueCanvas(board, 7, rings);
    float earthquakeOffset = 0.0f;
    if (!PresentationOptions().reducedMotion && view.playback && (view.playback->selfDestruct
        || (UsesEarthquakeVisual(*view.playback->after.action) && !view.playback->contacts.empty()))) {
        const auto& play = *view.playback;
        const int elapsed = play.elapsed - (play.selfDestruct ? play.impact : play.contacts.front().impact);
        if (elapsed >= 0 && elapsed < kEarthquakeShakeTime) {
            const float remaining = 1.0f - static_cast<float>(elapsed) / kEarthquakeShakeTime;
            earthquakeOffset = 4.0f * remaining * std::sin(static_cast<float>(elapsed) * 0.075f);
        }
    }
    const auto drawSoraEffect = [&](const ViewEffect& effect, std::uint8_t layer) {
        if (!view.playback || !view.playback->focusReady) return;
        const auto* track = sora::FindTrack(effect.soraTrack);
        if (!track) return;
        const int elapsed = view.playback->elapsed - effect.start;
        if (elapsed < 0 || elapsed >= effect.duration) return;
        const auto point = EffectWorldPoint(view, effect, elapsed);
        const bool screenAnchor = track->anchor == sora::Anchor::Screen;
        const auto pixel = screenAnchor ? board.Center() : ScreenPoint(view, board, point);
        const float zoom = screenAnchor ? 1.0f : view.zoom;
        sora::NativeInput nativeInput;
        const sora::NativeInput* native = nullptr;
        if (track->native && view.playback->soraInput) {
            nativeInput = SoraInputForEffect(view,effect,elapsed);
            native = &nativeInput;
        }
        if (!sora::DrawTrack(effect.soraTrack, elapsed + effect.soraSampleOffset, effect.soraSampleDuration, pixel.x, pixel.y,
            zoom * effect.soraScale, effect.soraDirection, {board.left, board.top, board.right, board.bottom}, layer,
            track->beam ? std::hypot(effect.flightOffset.x,effect.flightOffset.y)/effect.soraScale : 0,
            view.playback->soraPlayback.get(),native)
            && effect.soraFallback)
            DrawPose(board, pixel, view.zoom, layer, effect.graphic, 0, CharacterAnimation_Stand,
                elapsed, false, false, 0xffffffffu, effect.middle);
    };
    if (view.playback && view.playback->focusReady) {
        for (const auto& effect : view.playback->effects) {
            const auto* track = sora::FindTrack(effect.soraTrack);
            if (!track) continue;
            const int elapsed = view.playback->elapsed - effect.start;
            if (elapsed < 0 || elapsed >= effect.duration) continue;
            if (track->layer == sora::Layer::Ground) drawSoraEffect(effect, 7);
            else if (track->layer == sora::Layer::Screen) drawSoraEffect(effect, 14);
            else {
                const auto p = EffectWorldPoint(view, effect, elapsed);
                depth.push_back({p.y + (track->grounded ? 0.0f : 24.0f)
                    + (track->layer == sora::Layer::Behind ? -0.25f : 0.25f),
                    nullptr, nullptr, &effect});
            }
        }
    }
    // 层内序号倒序提交，因此这里从近到远排队。
    std::ranges::stable_sort(depth, std::greater<>{}, &DepthEntry::depth);
    for (const auto& entry : depth) {
        if (entry.effect) { drawSoraEffect(*entry.effect, 10); continue; }
        if (entry.object != nullptr) {
            const auto& object = *entry.object;
            const auto minimum = object.topLeft;
            const auto maximum = minimum + object.size;
            bool hidesActor = false;
            for (auto& actor : keyActors) {
                if (entry.depth >= actor.depth && minimum.x < actor.maximum.x && maximum.x > actor.minimum.x
                    && minimum.y < actor.maximum.y && maximum.y > actor.minimum.y) {
                    actor.covered = true;
                    hidesActor = true;
                }
            }
            // Match the ground tint outside the playable board, keeping the original depth order.
            const auto rgb = object.insideBoard ? 0x00ffffffu : 0x00c4c4c4u;
            const auto style = GraphicStyle((hidesActor ? 0x85000000u : 0xff000000u) | rgb);
            const auto at = ScreenPoint(view, board, minimum);
            static_cast<void>(render::DrawZoomedGraphic(at.x, at.y, view.zoom, 10, object.image, style));
            continue;
        }
        const auto& actor = *entry.actor;
        const auto at = ScreenPoint(view, board, actor.point);
        if (view.playback && view.playback->assassin && view.playback->after.action->unit == actor.unit->id) {
            const auto& play = *view.playback;
            const auto& assassin = *play.assassin;
            const int elapsed = play.elapsed - assassin.rush;
            const int last = std::min(elapsed - 1, kAssassinRush - 1) / kAssassinAfterimageStep * kAssassinAfterimageStep;
            for (int sample = last; sample >= 0 && sample < elapsed && elapsed - sample < kAssassinAfterimageLife;
                sample -= kAssassinAfterimageStep) {
                const auto point = AssassinRushPoint(assassin, sample) + UnitCenterOffset(actor.unit->size);
                DrawPose(board, ScreenPoint(view, board, point), view.zoom, 9,
                    actor.unit->graphic, assassin.direction, CharacterAnimation_Run, sample, true, false, 0x80ffffffu);
            }
        }
        if (view.playback && view.playback->after.action
            && view.playback->after.action->unit == actor.unit->id) {
            const auto& play = *view.playback;
            ViewPoint rushFrom, rushTo;
            int rushDirection = play.direction, rushStart = 0, rushImpact = 0, rushFinish = 0;
            if (FirstAttackRoute(play, rushFrom, rushTo, rushDirection, rushStart, rushImpact, rushFinish)
                && play.elapsed > rushStart && play.elapsed < rushImpact + kFirstAttackAfterimageLife) {
                const int elapsed = play.elapsed - rushStart;
                const int last = std::min(elapsed - 1, rushImpact - rushStart - 1)
                    / kFirstAttackAfterimageStep * kFirstAttackAfterimageStep;
                for (int sample = last; sample >= 0 && sample < elapsed
                    && elapsed - sample < kFirstAttackAfterimageLife; sample -= kFirstAttackAfterimageStep) {
                    const auto point = FirstAttackPoint(rushFrom, rushTo, rushStart + sample, rushStart, rushImpact, rushFinish);
                    const auto alpha = static_cast<std::uint32_t>(128.0f
                        * (1.0f - static_cast<float>(elapsed - sample) / kFirstAttackAfterimageLife));
                    DrawPose(board, ScreenPoint(view, board, point + UnitCenterOffset(actor.unit->size)), view.zoom, 9,
                        actor.unit->graphic, rushDirection, CharacterAnimation_Run, sample, true, false,
                        (alpha << 24u) | 0x00ffffffu);
                }
            }
        }
        if (actor.opacity > 0 && actor.scale > 0.0f) {
            const Viewport window {0, 0, platform::gWindowWidth, platform::gWindowHeight};
            const auto draw = [&](int graphic, int pose, int elapsed, bool loop, bool windup, unsigned opacity) {
                if (!opacity) return;
                const auto tint = 0x00ffffffu | (static_cast<std::uint32_t>(opacity) << 24u);
                DrawPose(actor.flightPosition ? window : board,
                    actor.flightPosition.value_or(at + ViewPoint{0.0f, earthquakeOffset}),
                    actor.flightPosition ? actor.flightZoom : view.zoom * actor.scale, actor.flightPosition ? 14 : 10,
                    graphic, actor.direction, pose, elapsed, loop, windup, tint, false, actor.stone);
            };
            const auto* play = view.playback ? &*view.playback : nullptr;
            const ViewAppearance* appearance = nullptr;
            if (play) {
                const auto found = std::ranges::find(play->appearances, actor.unit->id, &ViewAppearance::unit);
                if (found != play->appearances.end() && play->elapsed >= found->start) appearance = &*found;
            }
            if (appearance && !actor.stone) {
                const int elapsed = play->elapsed - appearance->start;
                const int pose = appearance->down ? CharacterAnimation_Down : CharacterAnimation_Stand;
                const int time = appearance->down ? kAppearanceFade : elapsed;
                const unsigned incoming = appearance->graphic == actor.unit->graphic ? actor.opacity
                    : actor.opacity * std::min(255, (elapsed / kAnimationTick) * 7) / 255;
                draw(actor.unit->graphic, pose, time, !appearance->down, false, actor.opacity - incoming);
                draw(appearance->graphic, pose, time, !appearance->down, false, incoming);
            } else {
                draw(actor.unit->graphic, actor.pose, actor.elapsed, actor.loop, actor.windup, actor.opacity);
            }
            if (actor.windGraphic && actor.flightPosition) {
                DrawPose(window, *actor.flightPosition, actor.flightZoom, 14, actor.windGraphic,
                    0, CharacterAnimation_Stand, actor.elapsed, true, false, 0xffffffffu, true);
            }
        }
        if (playback && playback->focusReady) {
            const int leaf = playback->leafBreakAt[actor.unit->id];
            if (leaf > 0) craft::DrawLeafBreak(at, playback->elapsed - (leaf - 1), board.left, board.top,
                board.right, board.bottom, view.zoom, PresentationOptions().reducedMotion);
            for (const auto& contact : playback->contacts) {
                if (!contact.oathGuard || contact.guard != actor.unit->id) continue;
                const int elapsed = playback->elapsed - contact.impact;
                if (elapsed < 0 || elapsed >= 320) continue;
                craft::DrawOathFlash(at, elapsed, board.left, board.top, board.right, board.bottom,
                    view.zoom, PresentationOptions().reducedMotion);
                break;
            }
        }
        const auto* state = displayedUnit(*actor.unit);
        if (state && state->hp > 0 && !state->escaped && actor.opacity > 0 && actor.scale > 0.0f) {
            if (protectedTargets[state->id] || state->oathGuard >= 0) {
                DrawPose(board, at + ViewPoint{-18.0f * view.zoom, -16.0f * view.zoom}, 0.28f * view.zoom,
                    11, 110105, 0, CharacterAnimation_Stand, 80, false);
                if (state->lanceCharges > 0) BoardText(board, at + ViewPoint{-16.0f * view.zoom, -18.0f * view.zoom},
                    std::to_wstring(state->lanceCharges), 4);
            }
            DrawAilmentAura(board, at, *state, view.zoom * actor.scale, now, actor, controls &&
                (controls->highlight.targetUnit == state->id || gamepadTarget == state->id));
            int ailmentMarker = 0;
            for (std::size_t bit = 0; bit < kAilmentGraphics.size() && !state->unifiedStatus; ++bit) {
                const auto mask = 1u << bit;
                bool active = (state->ailments & mask) != 0;
                int frameTime = static_cast<int>(now % 1000000u);
                if (view.playback) {
                    const auto& play = *view.playback;
                    const int command = play.after.action->command;
                    const bool physicalAilment = command == 25 || command == 74;
                    const auto contact = std::ranges::find_if(play.contacts, [&](const ViewContact& entry) {
                        return entry.unit == state->id && entry.ailment == static_cast<int>(bit)
                            && (physicalAilment || play.elapsed >= entry.impact);
                    });
                    if (contact != play.contacts.end()) {
                        if (physicalAilment) {
                            const auto* affected = play.elapsed >= contact->impact
                                ? FindUnit(play.after, state->id) : actor.unit;
                            active = affected && (affected->ailments & mask) != 0;
                        }
                        if (play.elapsed >= contact->impact) frameTime = play.elapsed - contact->impact;
                    }
                }
                if (!active) continue;
                DrawPose(board, at + ViewPoint{-12.0f * ailmentMarker++ * view.zoom, 0.0f}, view.zoom,
                    11, kAilmentGraphics[bit], YobiDirection_UpLeft, CharacterAnimation_Stand, frameTime, true);
            }
            if (state->reversal > 0) {
                DrawPose(board, at + ViewPoint{0.0f, view.zoom}, view.zoom, 11, kReversalStateGraphic,
                    YobiDirection_UpLeft, CharacterAnimation_Stand, static_cast<int>(now % 1000000u),
                    true, false, 0x80ffffffu);
                BoardText(board, at + ViewPoint{-20.0f, -52.0f},
                    L"反转 " + std::to_wstring(state->reversal), 4);
            }
            if (state->taunt > 0) {
                const float y = state->reversal > 0 ? -68.0f : -52.0f;
                BoardText(board, at + ViewPoint{-20.0f, y}, L"挑衅 " + std::to_wstring(state->taunt), 4);
            }
            int marker = 0;
            if (IsAttributeDance(state->attributeDance)) {
                DrawPose(board, at + ViewPoint{0.0f, -28.0f * view.zoom}, 0.45f * view.zoom,
                    11, 103018 + state->attributeDance - 67, YobiDirection_UpLeft, CharacterAnimation_Stand,
                    static_cast<int>(now % 1000000u), true);
            }
            if (state->stance) {
                DrawPose(board, at + ViewPoint{18.0f * view.zoom, -16.0f * view.zoom}, 0.28f * view.zoom,
                    11, state->stance->command == 43 ? 110098 : state->stance->command == 42 ? 110153 : 110105,
                    0, CharacterAnimation_Stand, 80, false);
                ++marker;
            }
            for (std::size_t bit = 0; bit < kProtectionGraphics.size(); ++bit) {
                if ((state->protection & (1u << bit)) == 0) continue;
                const float y = -16.0f - 12.0f * marker++;
                DrawPose(board, at + ViewPoint{18.0f * view.zoom, y * view.zoom}, 0.28f * view.zoom,
                    11, kProtectionGraphics[bit], 0, CharacterAnimation_Stand, 80, false);
            }
        }
        if (actor.castGraphic > 0) {
            const auto statusGraphic = actor.castGraphic == kPhysicalReadyGraphic ? kPhysicalReadyGraphic : kCastingStatusGraphic;
            const auto* animation = Animation(statusGraphic, 0, CharacterAnimation_Stand, false);
            const auto sprite = animation
                ? ResolvePoseSprite(animation, statusGraphic, 0, actor.castElapsed, true, false, 0xffffffffu)
                : std::nullopt;
            if (sprite) {
                DrawPoseSprite(board, at, kCastingStatusScale * view.zoom, 11, *sprite);
            } else {
                DrawPose(board, at, view.zoom * (actor.unit->enemy ? 1.0f : 1.25f), 11,
                    actor.castGraphic, 0, CharacterAnimation_Stand, actor.castElapsed, true);
            }
        }
        const auto* numberPlay = view.playback ? &*view.playback : nullptr;
        const auto seen = numberPlay && actor.unit->id >= 0 && actor.unit->id < kBattleSlots
            ? numberPlay->resultSeenAt[actor.unit->id] : 0;
        const bool retainResult = seen != 0 && now - seen < (numberPlay->accelerated ? 350u : 500u);
        std::vector<int> criticalLosses;
        bool explained = false;
        if (numberPlay && numberPlay->after.action) for (const auto& note : numberPlay->after.action->statusNotices) {
            if (note.unit != actor.unit->id) continue;
            if (note.kind == 11 && note.amount > 0) criticalLosses.push_back(note.amount);
            if ((note.kind >= 4 && note.kind <= 10) || note.kind == 12) explained = true;
        }
        std::size_t criticalIndex = 0;
        bool staged = false;
        if (numberPlay && numberPlay->craftTrack && numberPlay->craftTrack->tech
            && !(numberPlay->statusRecoveryAt >= 0 && actor.unit->id == numberPlay->after.action->unit)) {
            const auto& job = *numberPlay->craftTrack;
            const auto& result = *numberPlay->after.action;
            if (actor.unit->id == job.actor && (result.craftHpCost > 0 || result.craftDrain > 0)) {
                staged = true;
                auto number = actor;
                number.lifeCost = result.craftHpCost > 0;
                number.impact = numberPlay->elapsed - (number.lifeCost ? job.costAt : job.supportAt);
                number.amount = number.lifeCost ? -result.craftHpCost : result.craftDrain;
                number.mp = number.contactSeen = number.damageFeedback = false;
                number.hitCount = 1;
                DrawImpactText(board, at, number, impactBounds, retainResult);
            }
            for (const auto& stamp : numberPlay->craftTrack->impacts) {
                const auto& contact = numberPlay->contacts[stamp.contact];
                if (contact.unit != actor.unit->id) continue;
                staged = true;
                if (contact.impact > numberPlay->elapsed) continue;
                auto number = actor;
                number.impact = numberPlay->elapsed - contact.impact;
                number.amount = stamp.change;
                if (number.amount < 0 && criticalIndex < criticalLosses.size()
                    && (number.amount == -criticalLosses[criticalIndex] || stamp.hpAfter == 0)) {
                    number.statusCritical = true;
                    number.amount = -criticalLosses[criticalIndex++];
                }
                number.mp = false;
                number.contactSeen = number.damageFeedback = true;
                number.contactHit = contact.hit;
                number.contactBlocked = contact.barrierBlocked || (!contact.damagePose && !stamp.change);
                number.hitCount = 1;
                DrawImpactText(board, at, number, impactBounds, retainResult);
            }
        }
        if (!staged && !criticalLosses.empty() && actor.amount < 0 && !actor.mp && !actor.lifeCost && numberPlay) {
            // 分段暴击只显示服务端实际损血，普通段留在原结果中，溢出伤害不另算一段。
            auto plain = actor;
            std::int64_t remaining = static_cast<std::int64_t>(actor.amount);
            if (numberPlay->after.action) remaining += numberPlay->after.action->overkill[actor.unit->id];
            for (const int loss : criticalLosses) {
                auto strike = actor;
                strike.statusCritical = true;
                strike.hitCount = 1;
                strike.amount = -loss;
                remaining += loss;
                DrawImpactText(board, at, strike, impactBounds, retainResult);
            }
            if (remaining < 0) {
                plain.amount = static_cast<int>(remaining);
                plain.hitCount = std::max(1,actor.hitCount-static_cast<int>(criticalLosses.size()));
                DrawImpactText(board, at, plain, impactBounds, retainResult);
            }
        } else if (!staged && (!explained || actor.amount != 0))
            DrawImpactText(board, at, actor, impactBounds, retainResult);
        if (numberPlay) DrawStatusFeedback(board, at, actor, *numberPlay, impactBounds, retainResult, view.zoom);
        if (atAward && atAward->unit == actor.unit->id) {
            auto label = std::wstring(AtBonusLabel(atAward->kind));
            if (atAward->kind != AtBonusKind::Critical) {
                label += L" +" + std::to_wstring(atAward->after - atAward->before);
            }
            const float elapsed = static_cast<float>(now - view.atAwardStartedMs);
            const auto color = atAward->kind == AtBonusKind::Cp ? kCpRecoveryColor : std::int8_t{4};
            BoardText(board, at + ViewPoint{-static_cast<float>(label.size()) * 4.0f, -56.0f - elapsed / 24.0f},
                label, color);
        }
        if (view.playback) {
            const auto& play = *view.playback;
            const auto& action = *play.after.action;
            if (const auto* recovery = CpRecoveryFor(action, actor.unit->id)) {
                // 对自己用药时，同单位的道具回复和行动后装备回复可能合并。
                const int start = recovery->unit == action.unit ? play.turnCpRecoveryAt : ResultTime(play, recovery->unit);
                const int elapsed = play.elapsed - start;
                if (start >= 0 && elapsed >= 0 && elapsed < kMagicHitHold) {
                    const auto label = L"CP +" + std::to_wstring(recovery->after - recovery->before);
                    BoardText(board, at + ViewPoint{-static_cast<float>(label.size()) * 4.0f,
                        -56.0f - static_cast<float>(elapsed) / 24.0f}, label, kCpRecoveryColor);
                }
            }
        }
        if (view.playback && view.playback->steal) {
            const auto& play = *view.playback;
            const auto& action = *play.after.action;
            const int reaction = play.steal->reactionAt;
            if (action.unit == actor.unit->id && action.steal && reaction >= 0
                && play.elapsed >= reaction && play.elapsed - reaction < kReactionTime) {
                std::wstring_view label;
                switch (action.steal->result) {
                case 746: label = L"窃盗成功"; break;
                case 747:
                case 748: label = L"窃盗未成功"; break;
                case 749: label = L"无可窃取的物品"; break;
                case 750: label = L"背包已满"; break;
                case 0x2ad: label = L"物品已有归属"; break;
                }
                BoardText(board, at + ViewPoint{-static_cast<float>(label.size()) * 4.0f, -68.0f}, label, 4);
            }
        }
    }
    std::vector<CanvasShape> obscuredFeet;
    for (const auto& actor : keyActors) {
        if (actor.covered) {
            AddRing(obscuredFeet, ScreenPoint(view, board, actor.feet), 11.0f * view.zoom, 5.0f * view.zoom, 0xb0f7df9du);
        }
    }
    QueueCanvas(board, 11, obscuredFeet);
    if (!view.playback) {
        return;
    }
    const auto& play = *view.playback;
    if (!play.focusReady) return;
    for (const auto& effect : play.effects) {
        if (effect.soraTrack >= 0) continue; // 已按人物深度绘制，不能再提交一次。
        const int elapsed = play.elapsed - effect.start;
        if (elapsed < 0 || elapsed >= effect.duration) continue;
        auto point = EffectWorldPoint(view, effect, elapsed);
        const float grow = effect.growTime > 0 ? ScaleProgress(elapsed, effect.growTime) : 1.0f;
        const float shrink = effect.shrinkTime > 0 ? ScaleProgress(effect.duration - elapsed, effect.shrinkTime) : 1.0f;
        if (grow == 0.0f) {
            continue;
        }
        if (effect.floating) {
            const float ticks = static_cast<float>(std::min(elapsed / kAnimationTick, kReactionRiseTicks));
            point.y += -8.0f * ticks + 0.4f * ticks * (ticks + 1.0f);
        }
        const auto tint = 0x00ffffffu | (static_cast<std::uint32_t>(effect.opacity) << 24u);
        const bool missile = effect.graphic == 114177 || effect.graphic == 114196;
        const int direction = missile ? (elapsed / kAnimationTick) % 8 : effect.direction;
        DrawPose(board, ScreenPoint(view, board, point), view.zoom * std::min(grow, shrink), 12,
            effect.graphic, direction, effect.pose, elapsed, effect.loop, false, tint, effect.middle);
    }
}

Snapshot RenderSnapshot(const ViewState& view)
{
    auto snapshot = view.visual;
    if (!view.playback || !view.playback->focusReady) {
        return snapshot;
    }
    const auto& play = *view.playback;
    snapshot.action = play.after.action;
    if (snapshot.elementField && snapshot.elementField->until <= play.after.now) {
        snapshot.elementField.reset();
    }
    if (play.elapsed >= play.impact) {
        snapshot.elementField = play.after.elementField;
        snapshot.barriers = play.after.barriers;
    }
    for (auto& barrier : snapshot.barriers) {
        if (barrier && barrier->until <= play.after.now) barrier.reset();
    }
    const auto* pet = play.pet ? &*snapshot.action->pet : nullptr;
    const auto& summoned = snapshot.action->summoned;
    if (!snapshot.action->recalledPets.empty()) {
        std::erase_if(snapshot.units, [&](const Unit& unit) {
            const int recalledAt = RecallTime(play, unit);
            if (recalledAt < 0 || play.elapsed < recalledAt) return false;
            std::erase_if(snapshot.casts, [&](const Cast& cast) { return cast.unit == unit.id; });
            return true;
        });
    }
    if (!summoned.empty()) {
        const auto replaced = [&summoned](int id) {
            return std::ranges::find(summoned, id) != summoned.end();
        };
        std::erase_if(snapshot.units, [&](const Unit& unit) { return replaced(unit.id); });
        std::erase_if(snapshot.casts, [&](const Cast& cast) { return replaced(cast.unit); });
    }
    for (auto& unit : snapshot.units) {
        if (play.seal && snapshot.action->item->captured && unit.id == play.seal->unit) {
            if (unit.size > 1 && play.elapsed >= play.seal->reactionAt) unit.hp = 0;
            continue;
        }
        if (pet && unit.id == pet->unit) continue;
        if (unit.size > 1 && unit.id == snapshot.action->unit) {
            if (play.elapsed < play.travel && play.path.size() > 1) {
                const auto step = static_cast<std::size_t>((play.elapsed + kWalkStepTime / 2) / kWalkStepTime);
                unit.cell = play.path[std::min(step, play.path.size() - 1)];
            } else if (BoardCell(play.endCell) && (!play.assassin || play.elapsed >= play.impact)) {
                unit.cell = play.endCell;
            }
            if (snapshot.action->escape && *snapshot.action->escape != EscapeResult::Failed && play.elapsed >= play.impact) {
                unit.escaped = true;
            }
        }
        if (snapshot.action->dance && play.elapsed >= play.impact + kPushTime) {
            const auto moved = std::ranges::find(snapshot.action->dance->moves, unit.id, &DanceMove::unit);
            if (moved != snapshot.action->dance->moves.end()) unit.cell = moved->to;
        }
        if (unit.size > 1 || snapshot.action->tech == kMountainPalmTech) {
            const auto* pushed = UnitPush(*snapshot.action, unit.id);
            if (pushed && play.elapsed >= PushTime(play, unit.id) + kPushTime / 2) unit.cell = pushed->to;
        } else {
            const auto pushed = std::ranges::find(snapshot.action->pushes, unit.id, &Push::unit);
            if (pushed != snapshot.action->pushes.end() && play.elapsed >= PushTime(play, unit.id) + kPushTime) {
                unit.cell = pushed->to;
            }
        }
        const auto* after = FindUnit(play.after, unit.id);
        if (play.craftTrack && play.craftTrack->tech) {
            const auto& job = *play.craftTrack;
            if (unit.id == job.actor) {
                if (job.costAt >= 0 && play.elapsed >= job.costAt) unit.hp = std::max(1, unit.hp - snapshot.action->craftHpCost);
                if (snapshot.action->craftDrain > 0 && play.elapsed >= job.supportAt)
                    unit.hp += std::min(snapshot.action->craftDrain, std::max(0, unit.maxHp - unit.hp));
            }
            for (const auto& stamp : play.craftTrack->impacts) {
                const auto& contact = play.contacts[stamp.contact];
                if (contact.unit == unit.id && play.elapsed >= contact.impact) unit.hp = stamp.hpAfter;
            }
        }
        if (after != nullptr && !after->escaped && play.elapsed >= ResultTime(play, unit.id)) {
            unit.level = after->level;
            unit.race = after->race;
            unit.statusResistances = after->statusResistances;
            unit.instantDeathResistanceKnown = after->instantDeathResistanceKnown;
            unit.attributeDownResistanceKnown = after->attributeDownResistanceKnown;
            unit.combatAttributes = after->combatAttributes;
            unit.intel = after->intel;
            unit.arcaneEffects = after->arcaneEffects;
            unit.effects = after->effects;
            unit.statusExtras = after->statusExtras;
            unit.darkness = after->darkness;
            unit.cleanseCount = after->cleanseCount;
            unit.poisonTick = after->poisonTick;
            unit.darkValue = after->darkValue;
            unit.skipTurns = after->skipTurns;
            unit.statusWards = after->statusWards;
            unit.mechanicWard = after->mechanicWard;
            unit.statusBoss = after->statusBoss;
            unit.unifiedStatus = after->unifiedStatus;
            unit.oathGuard = after->oathGuard;
            unit.lanceCharges = after->lanceCharges;
            unit.dualForm = after->dualForm;
            unit.formTurns = after->formTurns;
            unit.insightTurns = after->insightTurns;
            unit.affinityMask = after->affinityMask;
            unit.elementRates = after->elementRates;
            unit.showRates = after->showRates;
            unit.attackSchool = after->attackSchool;
            unit.enchantTurns = after->enchantTurns;
            unit.hp = play.statusRecoveryAt >= 0 && play.elapsed >= play.statusRecoveryAt && unit.id == snapshot.action->unit
                ? snapshot.action->statusRecovery->after : ActionHp(play, *after);
            unit.mp = after->mp;
            const auto* recovery = CpRecoveryFor(*snapshot.action, unit.id);
            unit.cp = recovery ? recovery->before : after->cp;
            unit.ailments = after->ailments;
            unit.attributeDance = after->attributeDance;
            unit.reversal = after->reversal;
            unit.taunt = after->taunt;
            unit.tauntSource = after->tauntSource;
            unit.revivable = after->revivable;
            if (play.craftTrack && play.craftTrack->target == unit.id && BoardCell(play.craftTrack->revivalCell)
                && unit.hp > 0) {
                unit.cell = play.craftTrack->revivalCell;
                unit.timing = after->timing;
                std::erase_if(snapshot.casts, [&](const Cast& cast) { return cast.unit == unit.id; });
            } else if ((snapshot.action->command == 50 || (snapshot.action->dance && snapshot.action->dance->effect == 11))
                && unit.hp > 0) {
                const auto revival = std::ranges::find_if(play.contacts, [&](const ViewContact& contact) {
                    return contact.unit == unit.id && BoardCell(contact.reviveCell) && play.elapsed >= contact.impact;
                });
                if (revival != play.contacts.end()) {
                    unit.cell = revival->reviveCell;
                    unit.timing = after->timing;
                    std::erase_if(snapshot.casts, [&](const Cast& cast) { return cast.unit == unit.id; });
                }
            }
        } else if (!after && play.assassin && snapshot.action->target == unit.id && play.elapsed >= play.impact) {
            unit.hp = 0;
        } else if (!after && unit.size > 1 && play.elapsed >= ResultTime(play, unit.id)
            && (std::ranges::find(snapshot.action->bounceOut, unit.id, &BounceOut::unit) != snapshot.action->bounceOut.end()
                || (play.selfDestruct && play.selfDestruct->unit == unit.id && play.selfDestruct->departed))) {
            unit.hp = 0;
        }
    }
    if (pet && play.elapsed >= play.travel) {
        std::erase_if(snapshot.casts, [pet](const Cast& cast) { return cast.unit == pet->unit; });
        if (play.elapsed >= play.pet->changeAt) {
            if (pet->removed) {
                std::erase_if(snapshot.units, [pet](const Unit& unit) { return unit.id == pet->unit; });
            }
            if (pet->added) {
                if (const auto* added = FindUnit(play.after, pet->unit); added && BoardCell(added->cell)) {
                    snapshot.units.push_back(*added);
                }
            }
        }
    }
    if (play.elapsed >= play.impact) {
        for (const int id : summoned) {
            if (const auto* unit = FindUnit(play.after, id)) snapshot.units.push_back(*unit);
        }
    }
    // 地面、点名和 HUD 共用演出中的可见蓄力。失锁不沿用上一帧的目标，换宠也不能接替。
    std::erase_if(snapshot.casts, [&](const Cast& cast) {
        if (!cast.bossWarning) return false;
        const auto* updated = CastFor(play.after, cast.unit);
        if (snapshot.action->unit == cast.unit &&
            (snapshot.action->phase == Phase::Release || snapshot.action->phase == Phase::Fizzle))
            return play.elapsed >= play.travel;
        if (const auto* pushed = UnitPush(*snapshot.action, cast.unit);
            pushed && pushed->to != cast.origin && play.elapsed >= PushTime(play, cast.unit) + kPushTime / 2) return true;
        return !updated || !updated->bossWarning || updated->releaseOrder != cast.releaseOrder ||
            updated->target != cast.target || !BossWarningTarget(snapshot, cast);
    });
    if (snapshot.action->phase == Phase::Cast && play.elapsed >= play.travel) {
        const auto* added = CastFor(play.after, snapshot.action->unit);
        if (added && BossWarningTarget(play.after, *added) && !CastFor(snapshot, added->unit))
            snapshot.casts.push_back(*added);
    }
    for (const auto& cast : snapshot.casts) {
        if (!cast.bossWarning && cast.tech != kBladeStormTech && cast.tech != kMountainCleaverTech
            && cast.tech != kResonanceTech) continue;
        if (cast.bossWarning) snapshot.now = play.after.now;
        // 普通体型的走格由姿态插值；提示也按同一段路程换格，不能在收到终点时提前报安全。
        const auto marked = std::ranges::find(snapshot.units, cast.target, &Unit::id);
        if (marked == snapshot.units.end() || marked->size != 1) continue;
        const auto* pushed = UnitPush(*snapshot.action, marked->id);
        if (pushed && play.elapsed >= PushTime(play, marked->id) + kPushTime / 2) {
            marked->cell = pushed->to;
        } else if (cast.target == snapshot.action->unit && play.path.size() >= 2 && !play.assassin) {
            const int walked = std::max(0, play.elapsed - std::max(0, play.exitStart));
            const auto step = static_cast<std::size_t>((walked + kWalkStepTime / 2) / kWalkStepTime);
            marked->cell = play.path[std::min(step, play.path.size() - 1)];
        }
    }
    return snapshot;
}

void DrawElementField(ViewState& view, const Viewport& board, const Snapshot& shown, std::uint64_t now)
{
    const auto at = view.playback ? view.playback->after.now : shown.now;
    const auto field = shown.elementField && shown.elementField->until > at
        ? shown.elementField : std::nullopt;
    std::optional<std::uint64_t> castRevision;
    if (field && view.playback && view.playback->elapsed >= view.playback->impact) {
        const auto& play = *view.playback;
        const auto& action = *play.after.action;
        if (action.command == 58 && (action.phase == Phase::Instant || action.phase == Phase::Release)) {
            castRevision = play.after.revision;
        }
    }
    if (view.displayedField != field || (castRevision && view.fieldCastRevision != castRevision)) {
        view.displayedField = field;
        view.fieldCastRevision = castRevision;
        view.fieldStartedMs = now;
    }
    if (field) {
        constexpr int graphics[] {110092, 110089, 110090, 110091, 110155};
        constexpr std::wstring_view names[] {L"大地祈祷", L"海洋祈祷", L"火焰祈祷", L"云群祈祷", L"魔法封印"};
        const auto center = ScreenCell(view, board, kBattleCenterCell);
        std::wstring label;
        for (int bit = 0; bit < 5; ++bit) {
            if ((field->mode & (1 << bit)) == 0) continue;
            DrawPose(board, center, view.zoom, 7, graphics[bit], YobiDirection_UpLeft,
                CharacterAnimation_Stand, static_cast<int>((now - view.fieldStartedMs) % 1000000u), true);
            if (!label.empty()) label += L"、";
            label += names[bit];
        }
        label += L"　剩余 " + std::to_wstring(field->until - at) + L" AT";
        BoardText(board, {182.0f, 27.0f}, label, 4);
    }
    if (view.playback && shown.action && shown.action->kind == Kind::Link) {
        const auto& play = *view.playback;
        for (const auto& contact : play.contacts) {
            if (!contact.attackPose || contact.counter || play.elapsed < contact.start || play.elapsed >= contact.end) continue;
            const auto& members = shown.action->linkMembers;
            const auto member = std::ranges::find(members, contact.source);
            if (member != members.end()) BoardText(board, {182.0f, 47.0f},
                std::format(L"连携  {} / {}   {}", member - members.begin() + 1, members.size(),
                    ActionUnitName(view.visual, contact.source)), 4);
            break;
        }
    }
    if (view.playback && shown.action && shown.action->retargetFrom >= 0
        && view.playback->elapsed >= view.playback->travel) {
        const auto notice = shown.action->phase == Phase::Fizzle ? L"目标倒地，范围内无合适对象"
            : L"原目标倒地，转向 " + ActionUnitName(view.visual, shown.action->target);
        BoardText(board, {182.0f, 47.0f}, notice, 4);
    }
    if (view.playback && view.playback->elapsed >= view.playback->impact
        && shown.action && shown.action->sealedMagic) {
        BoardText(board, {182.0f, 47.0f}, L"魔法封印：施法取消", 1);
    }
}

void DrawBarriers(const ViewState& view, const Viewport& board, const Snapshot& shown)
{
    const auto at = view.playback ? view.playback->after.now : shown.now;
    for (std::size_t side = 0; side < shown.barriers.size(); ++side) {
        const auto& barrier = shown.barriers[side];
        if (!barrier || barrier->until <= at) continue;
        const auto label = (side == 0 ? L"我方屏障 " : L"敌方屏障 ") + std::to_wstring(barrier->until - at) + L" AT";
        const float y = side == 0 ? 71.0f : 91.0f;
        BoardText(board, {182.0f, y}, label, side == 0 ? 4 : 7);
    }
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
        auto first = std::move(battle.frames.front());
        battle.frames.pop_front();
        if (first.action && first.action->cpRecoveries.empty()
            && (HasSacrificeEffects(*first.action) || HasSelfDestructEffects(*first.action)
                || first.action->dance || IsAttributeDance(first.action->command))) {
            auto baseline = first;
            baseline.action.reset();
            ApplyVisual(*view, std::move(baseline), now);
            view->playback = StartPlayback(view->visual, std::move(first));
        } else {
            ApplyVisual(*view, std::move(first), now);
        }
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
    // 在菜单就绪前完成目录解析，首个施法指令直接读取已准备的数据。
    sora::Preload();
    static_cast<void>(craft::Find(1)); // 同时缓存四份小型配置，避免首次出手读盘。
    battle.view = std::move(view);
}

} // namespace

bool craft::CanPreview(session::ClientSession& session, int id)
{
    const auto& battle = session.Tactical();
    if (session::GetClientHost().CurrentSession() != &session || CommandSession(session) != &session
        || !InputClockRunning(battle) || !battle.latest->craftShowcase || battle.view->rehearsal || !Find(id)) return false;
    const auto& state = battle.view->visual;
    const auto* actor = FindUnit(state, state.active);
    if (!state.craftShowcase || !actor || (state.active != state.owner && !actor->mercenary) || !BoardCell(actor->cell)
        || !EligibleRecipient(*actor, false)) return false;
    return std::ranges::any_of(state.units, [](const Unit& unit) {
        return unit.enemy && BoardCell(unit.cell) && EligibleRecipient(unit, false);
    });
}

bool craft::Preview(session::ClientSession& session, int id)
{
    if (!CanPreview(session, id)) return false;
    auto& view = *session.Tactical().view;
    const auto& state = view.visual;
    const auto& actor = *FindUnit(state, state.active);
    std::vector<const Unit*> enemies;
    for (const auto& unit : state.units)
        if (unit.enemy && BoardCell(unit.cell) && EligibleRecipient(unit, false)) enemies.push_back(&unit);
    const auto rank = [&](const Unit* unit) {
        return std::pair{FootprintDistance(actor.cell, actor.size, unit->cell, unit->size), unit->id};
    };
    std::ranges::sort(enemies, {}, rank);
    const auto& target = *enemies.front();
    auto& track = *(view.rehearsal = std::make_shared<Playback>());
    track.recipe = Find(id);
    track.lease = state.lease;
    track.wave = state.wave;
    track.revision = state.revision;
    track.sequence = state.sequence;
    track.actor = actor.id;
    track.target = target.id;
    track.origin = UnitPoint(actor.cell, actor.size);
    track.aim = UnitPoint(target.cell, target.size);
    track.targets.push_back(track.aim);
    if (std::ranges::any_of(track.recipe->cues, [](const Cue& cue) { return cue.anchor == Anchor::Group; })) {
        for (const auto* unit : enemies)
            if (unit->id != target.id) track.targets.push_back(UnitPoint(unit->cell, unit->size));
    }
    // 样板展示完整视觉分支；不构造 Action/Contact、不清除实际吟唱或绘制结算数字。
    track.hit = true;
    track.interrupted = id == 1;
    return true;
}

namespace {

void AdvanceRehearsal(session::ClientSession& session, ViewState& view, const Viewport& board,
    bool ready, float delta)
{
    if (!view.rehearsal) return;
    auto& track = *view.rehearsal;
    const auto& battle = session.Tactical();
    const auto control = ResolveControl(session);
    const bool escape = ready && CameraKeyboardAllowed(session)
        && (platform::ReadSessionKeyState(session, 0x1b) & 4u) != 0;
    if (escape) session.UiFrame().keyStates[0x1b] &= static_cast<std::uint8_t>(~4u);
    if (!ready || escape || !control.synchronized || control.commandSession != &session
        || battle.submitted || !InputClockRunning(battle) || !battle.latest->craftShowcase || view.visual.lease != track.lease
        || view.visual.wave != track.wave || view.visual.revision != track.revision
        || view.visual.sequence != track.sequence || view.visual.active != track.actor
        || !platform::IsClientWindowForeground()) {
        view.rehearsal.reset();
        return;
    }
    const int previous = track.time;
    if (previous >= 0) track.clock += delta * PresentationOptions().speed;
    track.time = static_cast<int>(track.clock);
    if (previous < track.recipe->impact && track.time > track.recipe->impact)
        track.time = track.recipe->impact;
    for (const auto& sound : track.recipe->sounds) {
        if (previous >= sound.at || sound.at > track.time || !craft::Triggered(track, sound.trigger)) continue;
        auto at = track.aim;
        if (sound.anchor == craft::Anchor::Origin) at = track.origin;
        else if (sound.anchor == craft::Anchor::Actor) at = craft::SampleMotion(track, sound.at).point;
        else if (sound.anchor == craft::Anchor::Group) {
            at = {};
            for (const auto point : track.targets) at = at + point;
            at = at * (1.0f / static_cast<float>(track.targets.size()));
        }
        const auto pan = ScreenPoint(view, board, at).x;
        static_cast<void>(audio::PlaySe_52C450(session, sound.id, static_cast<int>(pan)));
    }
    if (track.time >= track.recipe->duration) view.rehearsal.reset();
}

} // namespace

namespace {

ControlBounds ActorSpriteScreenBounds(const ViewState& view, const Viewport& board, const ActorPose& actor)
{
    if (actor.opacity == 0 || actor.scale <= 0.0f) return {};
    const auto sprite = ResolvePoseSprite(actor.unit->graphic, actor.direction, actor.pose, actor.elapsed,
        actor.loop, actor.windup);
    if (!sprite) return {};
    const auto at = actor.flightPosition.value_or(ScreenPoint(view, board, actor.point));
    const float scale = actor.flightPosition ? actor.flightZoom : view.zoom * actor.scale;
    const auto origin = at + sprite->offset * scale;
    return {static_cast<int>(std::floor(origin.x)), static_cast<int>(std::floor(origin.y)),
        static_cast<int>(std::ceil(origin.x + sprite->width * scale)),
        static_cast<int>(std::ceil(origin.y + sprite->height * scale))};
}

} // namespace

const Unit* BattleUnitAtPoint(session::ClientSession& session, const Snapshot& state, int x, int y,
    const std::bitset<kBattleSlots>& candidates, int fallbackCell)
{
    const auto& view = session.Tactical().view;
    const auto board = BattleViewport(session);
    if (!view || !board.Contains(x, y)) return nullptr;
    const Unit* hit = nullptr;
    float depth = std::numeric_limits<float>::lowest();
    bool solid = false;
    const auto visiblePixel = [&](const Unit& candidate) {
        const auto pose = PoseActor(*view, candidate, view->tick);
        const auto sprite = ResolvePoseSprite(candidate.graphic, pose.direction, pose.pose, pose.elapsed,
            pose.loop, pose.windup);
        if (!sprite) return false;
        const auto scale = pose.flightPosition ? pose.flightZoom : view->zoom * pose.scale;
        if (scale <= 0.0f) return false;
        const auto origin = pose.flightPosition.value_or(ScreenPoint(*view, board, pose.point)) + sprite->offset * scale;
        const auto w = static_cast<int>(sprite->width), h = static_cast<int>(sprite->height);
        auto sx = std::clamp(static_cast<int>((x - origin.x) / scale), 0, w - 1);
        auto sy = std::clamp(static_cast<int>((y - origin.y) / scale), 0, h - 1);
        if (sprite->descriptor.mixFlags & render::GraphicMixFlag_FlipX) sx = w - 1 - sx;
        if (sprite->descriptor.mixFlags & render::GraphicMixFlag_FlipY) sy = h - 1 - sy;
        return !render::IsGraphicImageTransparent(sprite->image, sx, sy);
    };
    for (const auto& unit : state.units) {
        if (unit.id < 0 || unit.id >= kBattleSlots || !candidates.test(unit.id)
            || unit.escaped || !BoardCell(unit.cell)) continue;
        const auto actor = PoseActor(*view, unit, view->tick);
        // 与 DrawActors 使用同一帧、翻转偏移、实际倍率和脚点深度；名字不扩大图档命中区。
        if (!ActorSpriteScreenBounds(*view, board, actor).Contains(x, y)) continue;
        // 单个图档整个范围都可命中。只有重叠时才查询透明像素，避免前景空白抢走后方怪物。
        if (hit && !solid) solid = visiblePixel(*hit);
        const bool currentSolid = hit && visiblePixel(unit);
        if (!hit || (currentSolid && !solid) || (currentSolid == solid && actor.point.y > depth)) {
            hit = &unit;
            depth = actor.point.y;
            solid = currentSolid;
        }
    }
    if (hit || !BoardCell(fallbackCell)) return hit;
    // 保留旧的脚下格子入口，但真实图档命中始终优先。
    for (const auto& unit : state.units) {
        if (unit.id >= 0 && unit.id < kBattleSlots && candidates.test(unit.id)
            && !unit.escaped && BoardCell(unit.cell) && Footprint(unit).test(fallbackCell)) return &unit;
    }
    return nullptr;
}

ControlBounds BattleUnitSpriteBounds(session::ClientSession& session, const Unit& unit)
{
    const auto& view = session.Tactical().view;
    if (!view || !BoardCell(unit.cell) || unit.escaped) return {};
    return ActorSpriteScreenBounds(*view, BattleViewport(session), PoseActor(*view, unit, view->tick));
}

ControlBounds BattleUnitScreenBounds(session::ClientSession& session, const Unit& unit)
{
    const auto& view = session.Tactical().view;
    if (!view || !BoardCell(unit.cell) || unit.escaped) return {};
    const auto board = BattleViewport(session);
    auto actor = PoseActor(*view, unit, view->tick);
    if (view->stonePoses && unit.hp > 0) {
        const auto& frame = view->stonePoses->frames[unit.id];
        if ((frame.active || frame.coverage > 0.0f) && SameStoneActor(frame, unit)) HoldStonePose(actor, frame);
    }
    const auto foot = ScreenPoint(*view, board, actor.point);
    const float halfWidth = std::max(23.0f, kHalfTileWidth * unit.size * view->zoom);
    const float halfHeight = std::max(17.0f, kHalfTileHeight * unit.size * view->zoom);
    float l = foot.x - halfWidth, r = foot.x + halfWidth, t = foot.y - halfHeight, b = foot.y + halfHeight;
    const auto sprite = ActorSpriteScreenBounds(*view, board, actor);
    if (sprite.left < sprite.right && sprite.top < sprite.bottom) {
        l = std::min(l, static_cast<float>(sprite.left)); r = std::max(r, static_cast<float>(sprite.right));
        t = std::min(t, static_cast<float>(sprite.top)); b = std::max(b, static_cast<float>(sprite.bottom));
    }
    if (unit.hp > 0) {
        const auto name = MeasureBattleName(unit);
        l = std::min(l, foot.x - name.halfWidth);
        r = std::max(r, foot.x + name.halfWidth);
        b = std::max(b, foot.y + name.bottom);
    }
    return {static_cast<int>(l) - 6, static_cast<int>(t) - 6, static_cast<int>(r) + 6, static_cast<int>(b) + 12};
}

CommandMenuLayout CurrentCommandMenuLayout(session::ClientSession& session) noexcept
{
    const auto& view = session.Tactical().view;
    const auto* actor = CommandUnit(session);
    // 使用平滑过渡中的实际倍率，避免滚轮刚转动时按钮先于画面跳到目标尺寸。
    const bool extendedMercenary = actor && actor->mercenary && session.Tactical().latest
        && session.Tactical().latest->mercenaryActors;
    auto layout = ReadCommandMenuLayout(platform::gWindowWidth, platform::gWindowHeight,
        view && view->zoom > 0.0f ? view->zoom / view->commandReferenceZoom : 1.0f,
        actor && actor->mercenary, extendedMercenary);
    if (actor && session.Tactical().latest && session.Tactical().latest->linkEnabled) {
        ++layout.rowCount;
        layout.height += layout.rowHeight;
    }
    return layout;
}

bool CommandScreenAnchor(session::ClientSession& session, int& x, int& y)
{
    const auto& battle = session.Tactical();
    const auto* actor = CommandUnit(session);
    if (!battle.view || !actor || battle.view->playback || !BoardCell(actor->cell)) return false;
    const auto* shown = FindUnit(battle.view->visual, actor->id);
    if (!shown) return false;
    auto& view = *battle.view;
    const bool alreadyOpen = battle.controls && battle.controls->commands;
    const float movement = std::hypot(view.cameraGoal.x - view.camera.x, view.cameraGoal.y - view.camera.y) * view.zoom;
    if (!view.manual && !(alreadyOpen && view.wheelAnchor) && (movement > (alreadyOpen ? 24.0f : 8.0f)
        || std::abs(view.zoomGoal - view.zoom) > (alreadyOpen ? 0.12f : 0.035f))) return false;
    const auto board = BattleViewport(session);
    const auto actorPoint = UnitPoint(shown->cell, shown->size);
    auto point = ScreenPoint(view, board, actorPoint);
    if (!alreadyOpen && (view.manual || view.lockedZoom) && view.zoom > 0.0f) {
        // 重新展开时只在行动者离开可见战场时拉回，保留玩家设置的倍率。
        const int footX = static_cast<int>(std::lround(point.x));
        const int footY = static_cast<int>(std::lround(point.y));
        if (!board.Contains(footX, footY) || battle.controls->timeline.Contains(footX, footY)) {
            FrameOpening(session, view, board);
            view.camera = view.cameraGoal;
            view.wheelAnchor.reset();
            point = ScreenPoint(view, board, actorPoint);
        }
    }
    x = static_cast<int>(std::lround(point.x));
    y = static_cast<int>(std::lround(point.y));
    return true;
}

void DrawTacticalPortrait(session::ClientSession& session, const Unit& unit, int left, int top, int width, int height,
    bool faceCamera, std::uint8_t layer)
{
    const auto& battle = session.Tactical();
    if (width <= 2 || height <= 2 || unit.graphic <= 0 || !battle.view) return;

    const auto direction = faceCamera ? YobiDirection_Down : StandingDirection(battle.view->visual, unit);
    // 头像只读取场景已装载的帧，不推进原动画或刷新动画槽的 LRU。
    const auto sprite = ResolvePoseSprite(unit.graphic, direction, CharacterAnimation_Stand, 0,
        false, false, 0xffffffffu, false);
    if (!sprite) return;
    const float scale = std::min((width - 2.0f) / sprite->width, (height - 2.0f) / sprite->height);
    const float x = left + (width - sprite->width * scale) * 0.5f;
    const float y = top + (height - sprite->height * scale) * 0.5f;
    static_cast<void>(render::DrawZoomedGraphic(x, y, scale, layer, sprite->image, sprite->descriptor));
}

bool DrawTacticalBattle(session::ClientSession& session)
{
    auto& battle = session.Tactical();
    if (!battle.Active()) {
        return false;
    }
    const auto now = platform::ReadTickCount64();
    if (battle.view && battle.latest && battle.latest->lease != battle.view->visual.lease) {
        audio::StopFileSounds(session);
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
    ui::WindowRuntime_SyncTacticalHud(session);
    const auto board = BattleViewport(session);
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
        audio::StopFileSounds(session);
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
    if (interactive && platform::IsClientWindowForeground() && platform::IsPointerInGameClient()
        && platform::IsSessionInputTarget(session) && session.UiFrame().mouse.state) {
        mouseX = session.UiFrame().mouse.state->mouseX.Peek();
        mouseY = session.UiFrame().mouse.state->mouseY.Peek();
    }
    const bool canAutomate = session.GetBattleAutomation() == session::BattleAutomation::Running
        && view.stage == ViewState::Stage::Playing && !battle.ending;
    const bool synchronized = (interactive || canAutomate) && !view.playback && !PlayingAtAward(view, now) && battle.latest
        && battle.latest->lease == view.visual.lease && battle.latest->wave == view.visual.wave
        && battle.latest->sequence == view.visual.sequence && battle.latest->revision == view.visual.revision
        && battle.latest->active == view.visual.active
        && battle.frames.empty();
    AdvanceRehearsal(session, view, board, interactive && synchronized, delta);
    const bool ready = synchronized && !view.rehearsal;
    if (!ready) {
        UpdateControls(session, false, -1);
    }
    UpdateCamera(session, view, board, mouseX, mouseY, interactive, interactive && ready, delta);
    if (ready) {
        const int hover = !ControlsCover(session, mouseX, mouseY) ? HoverCell(view, board, mouseX, mouseY) : -1;
        UpdateControls(session, true, hover);
    }
    if (view.stage == ViewState::Stage::Playing) {
        input::ProcessKeyInput_4596D0(session);
        input::BrowseChatHistory_44A1B0(session);
        cg::yobi::UpdateTacticalWindowOpenings(session);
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
        PrepareFloorUnderlay(view.terrain);
        PrepareBattleGround(view);
        PrepareTerrainObjects(view.terrain);
        view.nextTerrainRead = now + 1500u;
    }
    const Viewport fullClient {0, 0, platform::gWindowWidth, platform::gWindowHeight};
    DrawFloor(view, board, fullClient);
    if (view.playback && view.playback->elapsed >= view.playback->travel
        && view.playback->elapsed < view.playback->acidWaterUntil) {
        static_cast<void>(cg::yobi::detail::DrawBattleTiledEffect_41E890(session,
            cg::yobi::detail::BattleTiledEffect_Water, 6));
    }
    const auto covered = FindObstacleCoverage(view);
    const auto adjusted = view.playback ? std::optional(RenderSnapshot(view)) : std::nullopt;
    const auto& shown = adjusted ? *adjusted : view.visual;
    const auto& boardHighlight = CurrentHighlight(session);
    DrawBoardMarks(session, view, board, shown, boardHighlight, covered,
        CommandFrameReady(session) || (ready && boardHighlight.speciesThreat));
    DrawElementField(view, board, shown, now);
    DrawBarriers(view, board, shown);
    DrawActors(session, view, board, fullClient, shown, now);
    const auto& schedule = view.playback ? view.playback->after : shown;
    DrawControls(session, shown, schedule);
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
        ui::WindowRuntime_SyncTacticalHud(session);
    } else if (session::GetClientHost().CurrentSession() == &session) {
        DrawWipe(1.0f - WipeProgress(*view, now), false);
    }
}

void DrawWorldRecoveryVisual(session::ClientSession& session)
{
    using Recovery = ProtocolState::Recovery;
    auto& visual = session.TacticalProtocol().recoveryVisuals;
    const auto now = platform::ReadTickCount64();
    constexpr int duration = 760;
    if (visual.playing && now - visual.startedAt >= duration) visual.playing.reset();
    if (now >= visual.hpUntil) visual.hpUntil = 0;
    if (now >= visual.mpUntil) visual.mpUntil = 0;
    if (!visual.playing && visual.hpUntil == 0 && visual.mpUntil == 0) return;

    const auto& scene = session.WorldScene();
    if (scene.sceneState != 3 || scene.worldEntryRepliesPendingMask != 0 || scene.battle.entryPending != 0
        || session.Tactical().view || session::GetClientHost().CurrentSession() != &session) return;
    auto* const player = scene.player ? scene.player->action : nullptr;
    if (player == nullptr || GetYobiActionField20(player) <= 0
        || (GetYobiActionFlagsLowByte(player) & YobiActionFlag_Hidden) != 0) return;

    if (!visual.playing) {
        visual.playing = visual.hpUntil != 0 ? Recovery::Hp : Recovery::Mp;
        if (visual.playing == Recovery::Hp) visual.hpUntil = 0;
        else visual.mpUntil = 0;
        visual.startedAt = now;
    }
    const bool healing = visual.playing == Recovery::Hp;
    const int elapsed = static_cast<int>(now - visual.startedAt);
    const float progress = static_cast<float>(elapsed) / duration;
    const auto alpha = static_cast<std::uint32_t>(255.0f * std::min(1.0f, 3.0f * (1.0f - progress))) << 24;
    const auto color = alpha | (healing ? 0x00a4ff70u : 0x0068d9ffu);
    const Viewport board {0, 0, platform::gWindowWidth, platform::gWindowHeight};
    const ViewPoint at {static_cast<float>(GetYobiActionField30(player)),
        static_cast<float>(GetYobiActionField34(player))};

    const int graphic = 110085;
    const int frames = Duration(Animation(graphic, 0, CharacterAnimation_Stand));
    if (frames > 0) {
        DrawPose(board, at, 1.0f, 11, graphic, 0, CharacterAnimation_Stand,
            static_cast<int>(progress * frames), false, false, color, true);
    }

    std::vector<CanvasShape> shapes;
    if (healing) {
        for (int i = 0; i < 6; ++i) {
            const float angle = i * std::numbers::pi_v<float> / 3.0f + progress * 1.5f;
            const ViewPoint spark {at.x + std::cos(angle) * (16.0f + progress * 7.0f),
                at.y - 12.0f - progress * 36.0f + std::sin(angle) * 9.0f};
            AddLine(shapes, spark + ViewPoint{-2.0f, 0.0f}, spark + ViewPoint{2.0f, 0.0f}, color, 2);
            AddLine(shapes, spark + ViewPoint{0.0f, -2.0f}, spark + ViewPoint{0.0f, 2.0f}, color, 2);
        }
    } else {
        const ViewPoint center {at.x, at.y - 5.0f - progress * 24.0f};
        AddRing(shapes, center, 15.0f + progress * 12.0f, 6.0f + progress * 3.0f, color);
        AddRing(shapes, center + ViewPoint{0.0f, -7.0f}, 11.0f + progress * 11.0f, 4.0f, alpha | 0x00c2f2ffu);
    }
    QueueCanvas(board, 12, shapes);
}

bool ResetTacticalCamera(session::ClientSession& session)
{
    auto& battle = session.Tactical();
    if (!battle.Active() || battle.ending || !battle.view || battle.view->stage != ViewState::Stage::Playing) {
        return false;
    }
    battle.view->cameraResetPending = true;
    return true;
}

void SubmitGamepadCameraInput(session::ClientSession& session, ViewPoint pan, int zoomDirection) noexcept
{
    auto& battle = session.Tactical();
    if (!battle.Active() || battle.ending || !battle.view || battle.view->stage != ViewState::Stage::Playing) return;
    battle.view->gamepadPan = pan;
    battle.view->gamepadZoomDirection = zoomDirection;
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
