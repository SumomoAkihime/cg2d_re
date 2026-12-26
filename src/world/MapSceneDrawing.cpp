#include "../scene/login/LoginMessageDependencies.hpp"
#include "../platform/MainLoopDependencies.hpp"

#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/RuntimeGraphic.hpp"
#include "cg/render/GraphicDxCache.hpp"
#include "cg/render/SceneTextureUploads.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/SurfaceState.hpp"
#include "cg/world/SceneState.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/tactical/TacticalBattleView.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "cg/platform/LegacyCryptInt.hpp"
#include "BattleState.hpp"
#include "MapPrefetch.hpp"
#include "WorldMapState.hpp"

#include <algorithm>
#include <bit>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>

namespace cg::tactical {

void ReadTacticalTerrain(session::ClientSession& session, const Ground& ground, TerrainSample& sample)
{
    sample = {};
    const auto& map = session.WorldScene().map;
    // 世界地图的 mapId 对应战场类别，floor 才是楼层。随机迷宫按当前会话的实例键隔离。
    if (map.resourceMode == 1 || ground.mapType != static_cast<int>(map.mapId)
        || ground.mapId != map.floor) {
        return;
    }
    const auto path = world::FormatMapDataPath_468520(ground.mapType, map.cachePathKey, ground.mapId);
    const std::unique_ptr<std::FILE, decltype(&std::fclose)> file(_wfopen(path.c_str(), L"rb"), &std::fclose);
    if (!file) {
        return;
    }
    // 地图缓存为 MAP、版本及四个小端字段，之后依序为地板、对象、属性平面。
    std::array<std::int32_t, 5> header {};
    if (std::fread(header.data(), sizeof(header[0]), header.size(), file.get()) != header.size()
        || header[0] != 0x0150414D) {
        return;
    }
    // 原 GmNM 的宽、高字段保持顺序，与普通 ReadMapCacheRectangle 一致。
    const auto width = header[3];
    const auto height = header[4];
    if (width <= 0 || height <= 0 || ground.originX < 0 || ground.originX >= width
        || ground.originY < 0 || ground.originY >= height
        || width > 65535 || height > 65535
        || static_cast<std::uint32_t>(width) != map.width || static_cast<std::uint32_t>(height) != map.height) {
        return;
    }
    constexpr int first = TerrainSample::first;
    constexpr int size = TerrainSample::size;
    const int left = std::max(0, ground.originX + first);
    const int top = std::max(0, ground.originY + first);
    const int right = std::min(width, ground.originX + first + size);
    const int bottom = std::min(height, ground.originY + first + size);
    const std::array planes {sample.tiles.data(), sample.objects.data(), sample.attributes.data()};
    const auto cells = static_cast<std::int64_t>(width) * height;
    if (::_fseeki64(file.get(), 0, SEEK_END) != 0 || ::_ftelli64(file.get()) < 20 + 6 * cells) return;
    for (std::size_t plane = 0; plane < planes.size(); ++plane) {
        for (int row = top; row < bottom; ++row) {
            const auto position = static_cast<std::int64_t>(plane) * cells
                + static_cast<std::int64_t>(row) * width + left;
            if (::_fseeki64(file.get(), 20 + 2 * position, SEEK_SET) != 0) {
                sample = {};
                return;
            }
            const int offset = (row - ground.originY - first) * size + left - ground.originX - first;
            const auto count = static_cast<std::size_t>(right - left);
            if (std::fread(planes[plane] + offset, sizeof(std::uint16_t), count, file.get()) != count) {
                sample = {};
                return;
            }
        }
    }
}

} // namespace cg::tactical

namespace cg::world::detail {

// 图档缓存为进程共享。后台标签的窗口重载不能撤销前台候选。
static bool gMapPrefetchPending = true;
static bool gEntryHintsSubmitted = false;

void InvalidateMapPrefetch() noexcept
{
    gMapPrefetchPending = true;
    gEntryHintsSubmitted = false;
    render::ClearSceneTextureUploads();
    resource::ClearRuntimeMapPrefetch();
}

static const CutRecord9FB954* FindCutRecord(const WorldMapRuntimeState& map, std::uint16_t raw) noexcept
{
    const auto index = static_cast<std::size_t>(raw - 1000);
    return index < std::size(map.data.cut.records) ? &map.data.cut.records[index] : nullptr;
}

static bool TileInView(std::int32_t x, std::int32_t y, bool cut, bool border = false) noexcept
{
    const auto dx = border ? 64 : 0;
    const auto dy = border ? 48 : 0;
    return x >= (cut ? -64 : -32) - dx && x < platform::gWindowWidth + 32 + dx
        && y >= (cut ? -48 : -24) - dy && y < platform::gWindowHeight + 24 + dy;
}

static void AddMapHint(MapWindowHints& hints, std::uint32_t image, bool visible) noexcept
{
    const auto visibleEnd = hints.visible.begin() + hints.visibleCount;
    if (std::find(hints.visible.begin(), visibleEnd, image) != visibleEnd) return;
    const auto nearbyEnd = hints.nearby.begin() + hints.nearbyCount;
    const auto found = std::find(hints.nearby.begin(), nearbyEnd, image);
    if (visible && hints.visibleCount < hints.visible.size()) {
        hints.visible[hints.visibleCount++] = image;
        if (found != nearbyEnd) {
            std::move(found + 1, nearbyEnd, found);
            --hints.nearbyCount;
        }
    } else if (!visible && found == nearbyEnd && hints.nearbyCount < hints.nearby.size()) {
        hints.nearby[hints.nearbyCount++] = image;
    }
}

// 地砖交给 DrawGraphic/DrawGraphic3，静态物件交给地图绘制缓存。两路只查一次 MapNo。
static void CollectCellHint(MapWindowHints& hints, const WorldMapRuntimeState& map,
    std::uint16_t raw, bool cutMode, bool object, std::int32_t x, std::int32_t y) noexcept
{
    if (raw <= 999 || (!object && !TileInView(x, y, cutMode, true))) return;
    const auto* cut = cutMode ? FindCutRecord(map, raw) : nullptr;
    if (cutMode && (!cut || (object && cut->value04 != 0))) return;
    const auto mapNo = cut ? cut->value00 : ResolveMapGraphicNumber_46CF00(raw);
    if (mapNo <= 999 && !(object && mapNo == 1)) return;
    std::int32_t image;
    resource::GetGraphicMapNoIndex(mapNo, &image);
    if (image <= 0 || render::HasGraphicTexture(image)) return;
    const auto* info = resource::gGraphicInfo.Find(image);
    if (!info) return;
    if (!object) {
        AddMapHint(hints, image, TileInView(x, y, cutMode));
        return;
    }
    if (image <= 999 || (info->mapNo <= 999 && info->mapNo != 1)) return;
    const auto left = static_cast<std::int16_t>(x + (cut ? -cut->value0E : info->x));
    const auto top = static_cast<std::int16_t>(y + (cut ? -cut->value10 : info->y));
    const auto width = cut ? cut->value0A : info->w;
    const auto height = cut ? cut->value0C : info->h;
    if (width <= 0 || height <= 0) return;
    const auto intersects = [&](int dx, int dy) {
        return left < platform::gWindowWidth + dx && left + width > -dx
            && top < platform::gWindowHeight + dy && top + height > -dy;
    };
    if (intersects(64, 48)) AddMapHint(hints, image, intersects(0, 0));
}

struct HintWindow {
    int xStart, yStart, width, height;
    int projectionX, projectionY;
    std::span<const std::uint16_t> tiles, objects;
};

static MapWindowHints CollectHints(const WorldMapRuntimeState& map, const HintWindow& window,
    bool cutMode, bool tilesOnly) noexcept
{
    MapWindowHints hints;
    if (!resource::gGraphicMapNoIndex || window.width <= 0 || window.height <= 0) return hints;
    const auto cells = static_cast<std::size_t>(window.width) * window.height;
    if (cells > window.tiles.size() || (!tilesOnly && cells > window.objects.size())) return hints;
    // QueueMapLayers 的首格是 (xStart, yEnd - 1)，每列向右上移动，每行向右下移动。
    for (int row = 0; row < window.height; ++row) {
        const int worldY = window.yStart + row;
        for (int column = 0; column < window.width; ++column) {
            const auto index = row * window.width + column;
            const int worldX = window.xStart + column;
            const auto x = (worldX + worldY) * 32 + window.projectionX;
            const auto y = (worldY - worldX) * 24 + window.projectionY;
            CollectCellHint(hints, map, window.tiles[index], cutMode, false, x, y);
            if (!tilesOnly) CollectCellHint(hints, map, window.objects[index], cutMode, true, x, y);
            if (hints.visibleCount == hints.visible.size() && hints.nearbyCount == hints.nearby.size()) {
                return hints;
            }
        }
    }
    return hints;
}

MapWindowHints CollectMapWindowHints(const WorldMapRuntimeState& map, bool cutMode, bool tilesOnly) noexcept
{
    return CollectHints(map, {map.xStart, map.yEnd - map.spanY, map.spanX, map.spanY,
        std::bit_cast<std::int32_t>(map.projectionSourceC), std::bit_cast<std::int32_t>(map.projectionSourceD),
        map.data.tiles, map.data.objects}, cutMode, tilesOnly);
}

static void SubmitMapHints(const MapWindowHints& hints) noexcept
{
    resource::ClearRuntimeMapPrefetch();
    render::QueueMapTextureUploads(std::span(hints.visible).first(hints.visibleCount),
        std::span(hints.nearby).first(hints.nearbyCount));
    for (std::size_t i = 0; i < hints.visibleCount; ++i) {
        resource::PrefetchRuntimeGraphic(hints.visible[i], resource::PrefetchPriority::MapVisible);
    }
    for (std::size_t i = 0; i < hints.nearbyCount; ++i) {
        resource::PrefetchRuntimeGraphic(hints.nearby[i], resource::PrefetchPriority::MapNearby);
    }
}

void PrefetchMapWindow(const WorldMapRuntimeState& map, bool cutMode, bool tilesOnly) noexcept
{
    // 地图状态 20 在同一帧进入状态 3，过场之后即使静止也要补齐物件和 CUT。
    gMapPrefetchPending = tilesOnly;
    if (resource::RuntimePackMounted()) SubmitMapHints(CollectMapWindowHints(map, cutMode, tilesOnly));
}

void PrefetchMapEntryRectangle(session::ClientSession& session, const std::int32_t mapId, const std::int32_t floor,
    const std::int32_t xStart, const std::int32_t yStart, const std::int32_t xEnd, const std::int32_t yEnd,
    const std::span<const std::uint16_t> tiles, const std::span<const std::uint16_t> objects) noexcept
{
    const auto& scene = session.WorldScene();
    const auto& map = scene.map;
    const auto state = scene.sceneState;
    const bool entering = state == 0 || (state >= 100 && state <= 104) || (state >= 200 && state <= 205);
    if (scene.sceneType != 9 || !entering || gEntryHintsSubmitted || !gMapPrefetchPending
        || session::GetClientHost().CurrentSession() != &session || !resource::RuntimePackMounted()
        || std::bit_cast<std::int32_t>(map.mapId) != mapId || map.floor != floor) return;
    if (xStart < INT16_MIN || yStart < INT16_MIN || xEnd > INT16_MAX || yEnd > INT16_MAX
        || xEnd <= xStart || yEnd <= yStart) return;
    const auto cells = static_cast<std::size_t>(xEnd - xStart) * (yEnd - yStart);
    if (cells > kMapBufferCells || tiles.size() != cells || objects.size() != cells) return;

    // 复用已收到的图层，在正式地图窗口建好前只取一次提示，投影不回写场景。
    float x, y;
    ProjectWorldToScreen_46CE30(session, 0.0F, 0.0F, &x, &y);
    const auto hints = CollectHints(map, {xStart, yStart, xEnd - xStart, yEnd - yStart,
        static_cast<int>(x + 0.5), static_cast<int>(y + 0.5), tiles, objects}, map.resourceMode == 1, false);
    if (hints.visibleCount == 0) return;
    SubmitMapHints(hints);
    gEntryHintsSubmitted = true;
}

// 原 46D179：tile 与静态 obj 的描述符写序不同，不统一重建描述符。
static void DrawCutTile(session::ClientSession& session,
    const std::uint16_t tile, const std::int32_t screenX, const std::int32_t screenY,
    render::GraphicDescriptor16& descriptor)
{
    const auto* record = FindCutRecord(session.WorldScene().map, tile);
    if (!record || !TileInView(screenX, screenY, true)) return;
    const auto& cut = *record;
    const std::uint32_t color = 0xFFFFFFFFu;
    descriptor.color = color;
    descriptor.clipMode = 1;
    descriptor.mixFlags = cg::render::GraphicMixFlag_None;
    const std::int16_t cutX = cut.value06;
    const auto drawX = static_cast<std::int16_t>(screenX - cut.value0E);
    const auto clipX = static_cast<std::int16_t>(cutX - 320);
    const std::uint16_t palette = 0;
    descriptor.paletteIndex = palette;
    descriptor.sourceX = clipX;
    const auto clipY = static_cast<std::int16_t>(cut.value08 - 240);
    descriptor.sourceY = clipY;
    const std::int16_t width = cut.value0A;
    descriptor.sourceWidth = width;
    const std::int16_t height = cut.value0C;
    descriptor.sourceHeight = height;
    const std::int32_t imageNo = cut.value00;
    const auto drawY = static_cast<std::int16_t>(screenY - cut.value10);
    static_cast<void>(render::DrawGraphic3_520970(
        drawX, drawY, 5, imageNo, 0, 1, 0, &descriptor));
}

// 原 46D207：原始 obj 索引 .cut；注册标志与发布地址的两次索引分别计算。
static void DrawCutObject(
    session::ClientSession& session,
    const std::uint16_t object, const std::int32_t column, const std::int32_t row,
    const std::int32_t screenX, const std::int32_t screenY,
    render::GraphicDescriptor16& descriptor, const bool updateMapActions)
{
    const auto* record = FindCutRecord(session.WorldScene().map, object);
    if (!record) return;
    const auto& cut = *record;
    const std::int16_t animationFlag = cut.value04;
    if (animationFlag == 1) {
        const std::int32_t startX = session.WorldScene().map.xStart;
        const std::int32_t startY = session.WorldScene().map.yStart;
        const std::int32_t mapX = startX + column;
        const std::int32_t index = 399 * mapX + startY + row;
        if (!updateMapActions) {
            if (cg::yobi::MapYobiRegistryFlagAt(session, index) != 0) {
                cg::yobi::UpdateRegisteredMapGraphicAction_46DD90(
                    cg::yobi::MapYobiRegistryActionAt(session, index), false);
            }
            return;
        }
        if (cg::yobi::MapYobiRegistryFlagAt(session, index) != 0) {
            cg::yobi::YobiAction* const action = cg::yobi::MapYobiRegistryActionAt(session, index);
            cg::yobi::UpdateRegisteredMapGraphicAction_46DD90(action);
            return;
        }
        const std::int32_t mapY = startY + row;
        cg::yobi::MapYobiRegistryFlagAt(session, index) = 1;
        const std::int32_t imageNo = cut.value00;
        cg::yobi::YobiAction* const action = cg::yobi::CreateRegisteredMapGraphicAction_46DE50(session, imageNo, mapX, mapY);
        const std::int32_t publishX = session.WorldScene().map.xStart + column;
        const std::int32_t publishY = session.WorldScene().map.yStart;
        const std::int32_t offsetX = cut.value0E;
        cg::yobi::MapYobiRegistryActionAt(session, 399 * publishX + row + publishY) = action;
        cg::yobi::SetYobiMapOffsetX(action, offsetX);
        const std::int32_t offsetIndexX = session.WorldScene().map.xStart + column;
        const std::int32_t offsetY = cut.value10;
        const std::int32_t offsetIndexY = session.WorldScene().map.yStart;
        cg::yobi::YobiAction* const offsetAction =
            cg::yobi::MapYobiRegistryActionAt(session, 399 * offsetIndexX + row + offsetIndexY);
        cg::yobi::SetYobiMapOffsetY(offsetAction, offsetY);
        return;
    }
    if (animationFlag != 0) {
        return;
    }
    std::int32_t imageNo;
    static_cast<void>(resource::GetGraphicMapNoIndex(cut.value00, &imageNo));
    const std::int16_t cutX = cut.value06;
    const std::int16_t width = cut.value0A;
    const std::int16_t cutY = cut.value08;
    const auto clipX = static_cast<std::int16_t>(cutX - 320);
    descriptor.sourceWidth = width;
    const auto drawY = static_cast<std::int16_t>(screenY - cut.value10);
    descriptor.sourceX = clipX;
    const std::int16_t height = cut.value0C;
    const auto clipY = static_cast<std::int16_t>(cutY - 240);
    descriptor.sourceHeight = height;
    descriptor.sourceY = clipY;
    const auto drawX = static_cast<std::int16_t>(screenX - cut.value0E);
    const std::int32_t mapY = session.WorldScene().map.yStart + row;
    const std::uint32_t color = 0xFFFFFFFFu;
    descriptor.color = color;
    const double scaledY = mapY * 64.0;
    const std::int32_t mapX = session.WorldScene().map.xStart + column;
    descriptor.clipMode = 1;
    descriptor.mixFlags = cg::render::GraphicMixFlag_None;
    const auto worldY = static_cast<float>(scaledY);
    const std::uint16_t palette = 0;
    descriptor.paletteIndex = palette;
    const auto worldX = static_cast<float>(mapX * 64.0);
    CacheMapGraphicByResourceType_46BE50(
        imageNo, std::bit_cast<std::uint32_t>(worldX), std::bit_cast<std::uint32_t>(worldY),
        drawX, drawY, &descriptor);
}

// 原普通模式逐格先 tile 后 obj；音效标记是否消费由原参数决定。
static void DrawNormalMapCell(session::ClientSession& session,
    const std::int32_t index, const std::int32_t diagonal, const std::int32_t row,
    const std::int32_t screenX, const std::int32_t screenY, const std::int32_t markers)
{
    const std::int32_t tile = ResolveMapGraphicNumber_46CF00(session.WorldScene().map.data.tiles[index]);
    if (tile > 999) {
        if (TileInView(screenX, screenY, false)) {
            const std::uint8_t layer =
                (tile >= 5000 && tile <= 5009) || (tile >= 7664 && tile <= 7679) ? 1 : 5;
            static_cast<void>(cg::render::DrawGraphic(screenX, screenY, layer, tile, 0, nullptr));
        }
    } else if (markers != 0) {
        if (tile >= 250 && tile <= 299) {
            static_cast<void>(audio::AccumulateSpatialSoundRequest_52C9E0(session, tile, screenX, screenY));
        } else if (tile >= 200 && tile <= 249) {
            static_cast<void>(audio::SelectBgmTarget_52C9C0(session, tile));
            session.Audio().bgmRequest = 1;
        }
    }

    const std::int32_t object = ResolveMapGraphicNumber_46CF00(session.WorldScene().map.data.objects[index]);
    if (object > 999) {
        std::int32_t imageNo;
        static_cast<void>(resource::GetGraphicMapNoIndex(object, &imageNo));
        std::int16_t offsetX;
        std::int16_t offsetY;
        static_cast<void>(resource::GetGraphicXY(
            std::bit_cast<std::uint32_t>(imageNo), &offsetX, &offsetY));
        std::int16_t width;
        std::int16_t height;
        static_cast<void>(resource::GetGraphicWH(
            std::bit_cast<std::uint32_t>(imageNo), &width, &height));
        // 原全 W32 局部相加后只消费低 S16；不读取/补造未初始化的高半字。
        const auto clipX = static_cast<std::int16_t>(screenX + offsetX);
        const auto clipY = static_cast<std::int16_t>(screenY + offsetY);
        if (clipX < platform::gWindowWidth && width + clipX - 1 >= 0
            && clipY < platform::gWindowHeight && height + clipY - 1 >= 0) {
            const std::int32_t mapY = session.WorldScene().map.yStart + row;
            const double scaledY = mapY * 64.0;
            const std::int32_t mapX = session.WorldScene().map.xStart + diagonal + row;
            const auto worldY = static_cast<float>(scaledY);
            const auto worldX = static_cast<float>(mapX * 64.0);
            CacheMapGraphicByResourceType_46BE50(
                imageNo, std::bit_cast<std::uint32_t>(worldX), std::bit_cast<std::uint32_t>(worldY),
                static_cast<std::int16_t>(screenX), static_cast<std::int16_t>(screenY), nullptr);
        }
    } else if (markers != 0) {
        std::int32_t imageNo;
        static_cast<void>(resource::GetGraphicMapNoIndex(object, &imageNo));
        if (object == 1) {
            const std::int32_t mapY = session.WorldScene().map.yStart + row;
            const double scaledY = mapY * 64.0;
            const std::int32_t mapX = session.WorldScene().map.xStart + diagonal + row;
            const auto worldY = static_cast<float>(scaledY);
            const auto worldX = static_cast<float>(mapX * 64.0);
            static_cast<void>(CachePrimaryMapGraphic_46BD60(
                imageNo, std::bit_cast<std::uint32_t>(worldX), std::bit_cast<std::uint32_t>(worldY),
                static_cast<std::int16_t>(screenX), static_cast<std::int16_t>(screenY), 0, nullptr));
        } else if (object >= 250 && object <= 299) {
            const std::int32_t span = session.WorldScene().map.spanX;
            const std::int32_t rawObject = session.WorldScene().map.data.objects[span * row + diagonal + row];
            static_cast<void>(audio::AccumulateSpatialSoundRequest_52C9E0(session, rawObject, screenX, screenY));
        } else if (object >= 200 && object <= 249) {
            static_cast<void>(audio::SelectBgmTarget_52C9C0(session, object));
            session.Audio().bgmRequest = 1;
        }
    }
}

// NSM01：正常地图与切回背景共用逐格入队；后者不重复登记或更新地图动作。
static void QueueMapLayers(session::ClientSession& session,
    const bool cutMode, const std::int32_t markers,
    render::GraphicDescriptor16& descriptor, const bool updateMapActions)
{
    const auto& map = session.WorldScene().map;
    if ((gMapPrefetchPending || map.framesSinceWindowReload == 0)
        && cg::session::GetClientHost().CurrentSession() == &session) {
        PrefetchMapWindow(map, cutMode, false);
    }
    const std::int32_t xStart = session.WorldScene().map.xStart;
    const std::int32_t yEnd = session.WorldScene().map.yEnd;
    const auto projectionX = std::bit_cast<std::int32_t>(session.WorldScene().map.projectionSourceC);
    std::int32_t baseX = ((xStart + yEnd) * 64 - 64) / 2 + projectionX;
    const std::int32_t rawY = 48 * (yEnd - xStart - 1);
    const auto projectionY = std::bit_cast<std::int32_t>(session.WorldScene().map.projectionSourceD);
    std::int32_t drawY = rawY / 2 + projectionY;
    std::int32_t firstRow = session.WorldScene().map.spanY - 1;
    std::int32_t firstColumn = 0;
    while (firstRow >= 0) {
        std::int32_t drawX = baseX;
        const std::int32_t diagonal = firstColumn - firstRow;
        std::int32_t row = firstRow;
        while (row >= 0) {
            const std::int32_t column = diagonal + row;
            if (column < 0) {
                break;
            }
            const std::int32_t index = session.WorldScene().map.spanX * row + column;
            if (cutMode) {
                DrawCutTile(session, session.WorldScene().map.data.tiles[index], drawX, drawY, descriptor);
                DrawCutObject(session, session.WorldScene().map.data.objects[index], column, row, drawX, drawY, descriptor, updateMapActions);
            } else {
                DrawNormalMapCell(session, index, diagonal, row, drawX, drawY, markers);
            }
            --row;
            drawX -= 64;
        }
        if (firstColumn < session.WorldScene().map.spanX - 1) {
            ++firstColumn;
            baseX += 32;
        } else {
            --firstRow;
            baseX -= 32;
        }
        drawY -= 24;
    }

    SortAndMergeMapDrawCache_46C2F0();
    QueueMergedMapDrawCache_46C1C0();
}

// 原函数：0x00469020。
void DrawMapSceneWithMarkers_469020(session::ClientSession& session)
{
    DrawMapScene_46CF60(session, 1);
}

// 原战斗快照；与 renderer 重建不同，queueMode 固定恢复为 1，不更新时间戳。
// 原函数：0x0043CB10。
void CaptureBattleBackgroundSnapshot_43CB10(session::ClientSession& session)
{
    const bool submitPixels = cg::session::GetClientHost().CurrentSession() == &session;
    render::ResetPendingGraphicQueue();
    cg::render::gTextQueue.count = 0;
    render::ResetGraphicCache_456D30();
    ResetMapDrawCacheCounts_46BD40();
    DrawMapScene_46CF60(session, 0);
    const std::int32_t imageNo = session.WorldScene().battle.backgroundImage;
    static_cast<void>(cg::render::DrawBattleBackground(200, imageNo));
    render::SortTextures_520790();
    if (submitPixels) {
        render::ClearSurface_4512C0(session.WorldScene().backgroundColor);
    }
    render::gRenderQueueMode103CF10 = 0;
    render::DrawAllQueued_520DD0(session);
    if (submitPixels) {
        render::CopyBackToTemp();
    }
    render::gRenderQueueMode103CF10 = 1;
    render::ResetPendingGraphicQueue();
    cg::render::gTextQueue.count = 0;
    render::ResetGraphicCache_456D30();
    session.WorldScene().battle.backgroundSnapshot = session.WorldScene().battle.backgroundImage;
}

} // namespace cg::world::detail

namespace cg::world {

static bool ReloadVisibleMapRectangle(session::ClientSession& session, const bool cutMode,
    const bool layoutOnly = false)
{
    auto& map = session.WorldScene().map;
    auto& data = map.data;
    if (detail::ReadMapCacheRectangle_468C40(session,
            std::bit_cast<std::int32_t>(map.mapId), map.floor, map.xStart, map.yStart, map.xEnd, map.yEnd,
            data.tiles.data(), data.objects.data(), data.hits.data(), kMapViewportCells, layoutOnly) < 0) {
        return false;
    }
    if (cutMode) {
        detail::BuildMapWalkability_46D9C0(session, map.xStart, map.yStart, map.xEnd, map.yEnd,
            data.tiles.data(), data.objects.data(), data.hits.data(), data.walkability.data());
    } else {
        detail::BuildGraphicMapWalkability_4693F0(map.xStart, map.yStart, map.xEnd, map.yEnd,
            data.tiles.data(), data.objects.data(), data.hits.data(), data.walkability.data());
    }
    return true;
}

// 仅标记进程共享像素失效；不保存会话画面或隐式活动会话。
static bool gSessionBackgroundInvalid = false;

void InvalidateSessionBackground() noexcept
{
    gSessionBackgroundInvalid = true;
    detail::InvalidateMapPrefetch();
}

void InvalidateSessionViewport(session::ClientSession& session, const int oldWidth, const int oldHeight) noexcept
{
    auto& scene = session.WorldScene();
    auto& map = scene.map;
    // 同时平移当前和帧末快照，保留实际相机运动的差值。
    const auto deltaX = static_cast<std::uint32_t>(platform::gWindowWidth / 2 - oldWidth / 2);
    const auto deltaY = static_cast<std::uint32_t>(platform::gWindowHeight / 2 - oldHeight / 2);
    map.projectionSourceA += deltaX;
    map.projectionSourceC += deltaX;
    map.projectionSnapshotA += deltaX;
    map.projectionSnapshotC += deltaX;
    map.projectionSourceB += deltaY;
    map.projectionSourceD += deltaY;
    map.projectionSnapshotB += deltaY;
    map.projectionSnapshotD += deltaY;
    map.autoMapWindowDirty = 1;
    map.surfaceCacheEnabled = 0;
    scene.mapActorDrawKeyCount = 0;
    scene.forceRender = 1;
}

bool PrepareResizedMap(session::ClientSession& session)
{
    const auto& map = session.WorldScene().map;
    detail::UpdatePlayerMapWindow_468200(session, true);
    return ReloadVisibleMapRectangle(session, map.resourceMode == 1, true);
}

bool PrepareSessionBackground(session::ClientSession& session)
{
    if (cg::session::GetClientHost().CurrentSession() != &session) {
        return false;
    }
    if (!gSessionBackgroundInvalid) {
        return true;
    }
    if (FAILED(render::ClearSurface_4512C0(session.WorldScene().backgroundColor))) {
        return false;
    }

    const auto& scene = session.WorldScene();
    if (scene.sceneType == 10 && static_cast<std::uint32_t>(scene.sceneState) >= 2u
        && static_cast<std::uint32_t>(scene.sceneState) <= 6u) {
        // 缩放改变了可见矩形及行跨度，先以新跨度读取瓦片再生成战斗快照。
        if (scene.movement.mapWindowReloadPending && !ReloadVisibleMapRectangle(session, scene.map.resourceMode == 1)) {
            return false;
        }
        render::ResetPendingGraphicQueue();
        render::gTextQueue.count = 0;
        render::ResetGraphicCache_456D30();
        ResetMapDrawCacheCounts_46BD40();
        render::GraphicDescriptor16 descriptor {};
        detail::QueueMapLayers(session, scene.map.resourceMode == 1, 0, descriptor, false);
        static_cast<void>(render::DrawBattleBackground(200, scene.battle.backgroundImage));
        render::SortTextures_520790(false);
        const std::uint32_t previousQueueMode = render::gRenderQueueMode103CF10;
        render::gRenderQueueMode103CF10 = 0;
        render::DrawAllQueued_520DD0(session);
        const int copyResult = render::CopyBackToTemp();
        render::gRenderQueueMode103CF10 = previousQueueMode;
        render::ResetPendingGraphicQueue();
        render::gTextQueue.count = 0;
        render::ResetGraphicCache_456D30();
        ResetMapDrawCacheCounts_46BD40();
        if (copyResult != 0) {
            return false;
        }
    }
    gSessionBackgroundInvalid = false;
    return true;
}

// 原函数：0x0046CF60。
void __cdecl DrawMapScene_46CF60(session::ClientSession& session, const std::int32_t markers)
{
    render::GraphicDescriptor16 descriptor {};
    const std::uint32_t mode = session.WorldScene().map.resourceMode;
    const std::uint32_t previousCount = session.WorldScene().map.framesSinceWindowReload;
    session.Audio().bgmRequest = 0;
    const bool cutMode = mode == 1;
    session.WorldScene().map.framesSinceWindowReload = previousCount + 1u;
    if ((session.WorldScene().map.crypt->playerX != session.WorldScene().map.crypt->lastDrawPlayerX)
        || (session.WorldScene().map.crypt->playerY != session.WorldScene().map.crypt->lastDrawPlayerY)
        || session.WorldScene().movement.mapWindowReloadPending != 0) {
        if (!ReloadVisibleMapRectangle(session, cutMode)) {
            return;
        }
        if (session.WorldScene().map.waitingForRectangleData != 0) {
            const auto direction = std::bit_cast<std::int16_t>(session.WorldScene().map.requestedRectangleDirection);
            if (detail::FindMissingMapRectanglesAhead_469870(session, direction) == 0) {
                session.WorldScene().map.waitingForRectangleData = 0;
                session.WorldScene().map.autoMapWindowDirty = 1;
            }
        } else {
            session.WorldScene().map.autoMapWindowDirty = 1;
        }
        session.WorldScene().map.framesSinceWindowReload = 0;
        session.WorldScene().movement.mapWindowReloadPending = 0;
    }

    static_cast<void>(detail::InitializeMapProjectionOrigin_468F70(session));
    detail::QueueMapLayers(session, cutMode, markers, descriptor, true);
    const std::int32_t playerX = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    std::optional<platform::LegacyCryptInt> temporary;
    temporary.emplace(static_cast<std::int32_t>(playerX));
    if (cutMode) {
        const std::uint8_t readCount = temporary->readCount;
        const std::uint32_t encoded = temporary->encoded;
        const std::uint32_t mask = temporary->mask;
        session.WorldScene().map.crypt->lastDrawPlayerX.readCount = readCount;
        session.WorldScene().map.crypt->lastDrawPlayerX.encoded = encoded;
        session.WorldScene().map.crypt->lastDrawPlayerX.mask = mask;
    } else {
        const std::uint32_t mask = temporary->mask;
        const std::uint32_t encoded = temporary->encoded;
        const std::uint8_t readCount = temporary->readCount;
        session.WorldScene().map.crypt->lastDrawPlayerX.mask = mask;
        session.WorldScene().map.crypt->lastDrawPlayerX.encoded = encoded;
        session.WorldScene().map.crypt->lastDrawPlayerX.readCount = readCount;
    }
    temporary.reset();
    const std::int32_t playerY = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    temporary.emplace(static_cast<std::int32_t>(playerY));
    if (cutMode) {
        const std::uint8_t readCount = temporary->readCount;
        const std::uint32_t encoded = temporary->encoded;
        const std::uint32_t mask = temporary->mask;
        session.WorldScene().map.crypt->lastDrawPlayerY.readCount = readCount;
        session.WorldScene().map.crypt->lastDrawPlayerY.encoded = encoded;
        session.WorldScene().map.crypt->lastDrawPlayerY.mask = mask;
    } else {
        const std::uint32_t mask = temporary->mask;
        const std::uint32_t encoded = temporary->encoded;
        const std::uint8_t readCount = temporary->readCount;
        session.WorldScene().map.crypt->lastDrawPlayerY.mask = mask;
        session.WorldScene().map.crypt->lastDrawPlayerY.encoded = encoded;
        session.WorldScene().map.crypt->lastDrawPlayerY.readCount = readCount;
    }
    temporary.reset();
    audio::SubmitSpatialSoundSources_52CD60(session);
}

} // namespace cg::world
