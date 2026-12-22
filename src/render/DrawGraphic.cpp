#include "cg/resource/GraphicInfo.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/render/GraphicPendingQueue.hpp"

#include <bit>
#include <cstdint>

namespace cg::render {

// 两入口共用完整描述符复制及空参默认值，同对象赋值有效。
static void CopyGraphicDescriptor(
    GraphicDescriptor16& output, const GraphicDescriptor16* const descriptor)
{
    if (descriptor != nullptr) {
        output = *descriptor;
    } else {
        output = {0, 0, 0, 0, 0xFFFFFFFFu, 0, GraphicMixFlag_None, 0};
    }
}

static std::int16_t SubtractSigned16Wrapping(
    const std::int16_t value,
    const std::int16_t offset)
{
    const std::uint16_t result = static_cast<std::uint16_t>(
        std::bit_cast<std::uint16_t>(value)
        - std::bit_cast<std::uint16_t>(offset));
    return std::bit_cast<std::int16_t>(result);
}

// 原函数：0x00520970。
std::int32_t DrawGraphic3_520970(
    const std::int32_t x,
    const std::int32_t y,
    const std::uint8_t layer,
    const std::int32_t imageNo,
    const std::int32_t value4,
    const std::int32_t isGraphicNo,
    const std::uint8_t batchType,
    const GraphicDescriptor16* const descriptor)
{
    const std::int16_t initialCount =
        std::bit_cast<std::int16_t>(cg::render::gGraphicQueue.count);
    if (initialCount >= MAX_QUEUE_SIZE) {
        return -2;
    }

    GraphicCacheItem32* const item =
        cg::render::gGraphicQueue.pending.records.data() + initialCount;
    // 原复用 isGraphicNo 参数槽；底层未写出时保留入参位模式。
    std::int32_t graphicIndex = isGraphicNo;
    std::int16_t offsetX = 0;
    std::int16_t offsetY = 0;
    if (imageNo < -1) {
        graphicIndex = imageNo;
    } else {
        if (imageNo <= 999) {
            return -2;
        }
        if (static_cast<std::uint8_t>(isGraphicNo) != 0) {
            resource::GetGraphicMapNoIndex(imageNo, &graphicIndex);
        } else {
            graphicIndex = imageNo;
        }
        resource::GetGraphicXY(
            std::bit_cast<std::uint32_t>(graphicIndex), &offsetX, &offsetY);
    }

    GraphicCache3* const cache3 =
        cg::render::gGraphicQueue.pending.cache3.data() + initialCount;
    cache3->layer = layer;
    const std::int16_t cacheIndex =
        std::bit_cast<std::int16_t>(cg::render::gGraphicQueue.count);
    const std::int32_t itemY = y;
    cache3->cacheIndex = cacheIndex;
    item->x = x;
    const std::int32_t itemValue4 = value4;
    item->y = itemY;
    item->imageNo = graphicIndex;
    const bool hasDescriptor = descriptor != nullptr;
    item->value4 = itemValue4;
    item->reference.action = nullptr;
    CopyGraphicDescriptor(item->descriptor, hasDescriptor ? descriptor : nullptr);

    std::int16_t sourceX;
    sourceX = item->descriptor.sourceX;
    sourceX = SubtractSigned16Wrapping(sourceX, offsetX);
    item->descriptor.sourceX = sourceX;
    std::int16_t sourceY;
    sourceY = item->descriptor.sourceY;
    sourceY = SubtractSigned16Wrapping(sourceY, offsetY);
    item->descriptor.sourceY = sourceY;

    const std::uint8_t clip = item->descriptor.clipMode;
    item->batchType = batchType;
    if (clip == 1) {
        item->batchType = 1;
    }
    if (graphicIndex >= 0xC18 && graphicIndex <= 0xC21) {
        cg::render::gGraphicQueue.specialGraphicPending = 1;
    }

    const std::uint16_t resultBits = cg::render::gGraphicQueue.count;
    const std::int32_t result = static_cast<std::int32_t>(
        std::bit_cast<std::int16_t>(resultBits));
    cg::render::gGraphicQueue.count = static_cast<std::uint16_t>(resultBits + 1U);
    return result;
}

// 原函数：0x0045F090。
std::int32_t QueueOriginalPaletteGraphic_45F090(
    const std::int32_t x,
    const std::int32_t y,
    const std::uint8_t layer,
    const std::int32_t imageNo,
    const std::int32_t value4,
    const std::int32_t color)
{
    GraphicDescriptor16 descriptor{};
    const std::int32_t itemColor = color;
    const GraphicDescriptor16* const descriptorAddress = &descriptor;
    const std::uint8_t itemLayer = layer;

    const std::int32_t itemValue4 = value4;
    descriptor.color = itemColor;
    const std::int32_t itemImageNo = imageNo;
    const std::int32_t itemY = y;
    const std::int32_t itemX = x;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    return DrawGraphic3_520970(
        itemX, itemY, itemLayer, itemImageNo, itemValue4, 1, 0, descriptorAddress);
}

// 原函数：0x00521C80。
std::int32_t QueueGraphicWithResourceOffset_521C80(
    const std::int32_t x, const std::int32_t y, const std::uint8_t layer,
    const std::int32_t imageNo, const std::int32_t value4,
    const GraphicDescriptor16* const descriptor)
{
    const std::int16_t initialCount =
        std::bit_cast<std::int16_t>(cg::render::gGraphicQueue.count);
    if (initialCount >= MAX_QUEUE_SIZE) {
        return -2;
    }

    GraphicCacheItem32* const item =
        cg::render::gGraphicQueue.pending.records.data() + initialCount;
    std::int32_t graphicIndex = imageNo;
    std::int16_t offsetX = 0;
    std::int16_t offsetY = 0;
    if (imageNo > 999) {
        resource::GetGraphicMapNoIndex(imageNo, &graphicIndex);
        resource::GetGraphicXY(
            std::bit_cast<std::uint32_t>(graphicIndex), &offsetX, &offsetY);
    }

    GraphicCache3* const cache3 =
        cg::render::gGraphicQueue.pending.cache3.data() + initialCount;
    cache3->layer = layer;
    cache3->cacheIndex = std::bit_cast<std::int16_t>(cg::render::gGraphicQueue.count);
    item->x = x + offsetX;
    const std::int32_t adjustedY = y + offsetY;
    const std::int32_t itemValue4 = value4;
    item->y = adjustedY;
    const bool hasDescriptor = descriptor != nullptr;
    item->imageNo = graphicIndex;
    item->value4 = itemValue4;
    item->reference.action = nullptr;
    CopyGraphicDescriptor(item->descriptor, hasDescriptor ? descriptor : nullptr);

    const std::uint8_t clip = item->descriptor.clipMode;
    item->batchType = 0;
    if (clip == 1) {
        item->batchType = 1;
    }
    if ((graphicIndex >= 0xC18 && graphicIndex <= 0xC21)
        || (imageNo >= 0x1DF0 && imageNo <= 0x1DFF)) {
        cg::render::gGraphicQueue.specialGraphicPending = 1;
    }
    const std::uint16_t resultBits = cg::render::gGraphicQueue.count;
    const auto result = static_cast<std::int32_t>(std::bit_cast<std::int16_t>(resultBits));
    cg::render::gGraphicQueue.count = static_cast<std::uint16_t>(resultBits + 1u);
    return result;
}

// 原函数：0x00521DD0。
std::int32_t DrawGraphic2_521DD0(
    const std::int32_t x, const std::int32_t y, const std::uint8_t layer,
    const std::int32_t graphicIndex, const std::int32_t value4,
    const std::uint8_t batchType, const GraphicDescriptor16* const descriptor)
{
    const std::int16_t initialCount =
        std::bit_cast<std::int16_t>(cg::render::gGraphicQueue.count);
    if (initialCount >= MAX_QUEUE_SIZE) {
        return -2;
    }

    GraphicCacheItem32* const item =
        cg::render::gGraphicQueue.pending.records.data() + initialCount;
    if (graphicIndex >= -1 && graphicIndex <= 999) {
        return -2;
    }
    std::int16_t offsetX = 0;
    std::int16_t offsetY = 0;
    if (graphicIndex > 999) {
        resource::GetGraphicXY(
            std::bit_cast<std::uint32_t>(graphicIndex), &offsetX, &offsetY);
    }

    GraphicCache3* const cache3 =
        cg::render::gGraphicQueue.pending.cache3.data() + initialCount;
    cache3->layer = layer;
    cache3->cacheIndex = std::bit_cast<std::int16_t>(cg::render::gGraphicQueue.count);
    const std::int32_t itemY = y;
    item->x = x + offsetX;
    const GraphicDescriptor16* const descriptorAddress = descriptor;
    const std::int32_t adjustedY = itemY + offsetY;
    const std::int32_t itemValue4 = value4;
    const bool hasDescriptor = descriptorAddress != nullptr;
    item->y = adjustedY;
    item->imageNo = graphicIndex;
    item->value4 = itemValue4;
    item->reference.action = nullptr;
    CopyGraphicDescriptor(item->descriptor, hasDescriptor ? descriptorAddress : nullptr);

    item->batchType = batchType;
    if (item->descriptor.clipMode == 1) {
        item->batchType = 1;
    }
    if ((graphicIndex >= 0xC18 && graphicIndex <= 0xC21)
        || (graphicIndex >= 0x1DF0 && graphicIndex <= 0x1DFF)) {
        cg::render::gGraphicQueue.specialGraphicPending = 1;
    }
    const std::uint16_t resultBits = cg::render::gGraphicQueue.count;
    const auto result = static_cast<std::int32_t>(std::bit_cast<std::int16_t>(resultBits));
    cg::render::gGraphicQueue.count = static_cast<std::uint16_t>(resultBits + 1u);
    return result;
}

// 原函数：0x00521B10。
std::int32_t DrawGraphic(
    const std::int32_t x,
    const std::int32_t y,
    const std::uint8_t layer,
    const std::int32_t imageNo,
    const std::int32_t value4,
    const GraphicDescriptor16* const descriptor)
{
    const std::int16_t initialCount =
        std::bit_cast<std::int16_t>(cg::render::gGraphicQueue.count);
    if (initialCount >= MAX_QUEUE_SIZE) {
        return -2;
    }

    GraphicCacheItem32* const item =
        cg::render::gGraphicQueue.pending.records.data() + initialCount;
    std::int32_t finalImageNo = imageNo;
    std::int16_t offsetX = 0;
    std::int16_t offsetY = 0;
    if (imageNo >= -1 && imageNo <= 999) {
        return -2;
    }
    if (imageNo > 999) {
        resource::GetGraphicMapNoIndex(imageNo, &finalImageNo);
        resource::GetGraphicXY(
            std::bit_cast<std::uint32_t>(finalImageNo), &offsetX, &offsetY);
    }

    GraphicCache3* const cache3 =
        cg::render::gGraphicQueue.pending.cache3.data() + initialCount;
    cache3->layer = layer;
    cache3->cacheIndex =
        std::bit_cast<std::int16_t>(cg::render::gGraphicQueue.count);

    item->x = x + offsetX;
    const std::int32_t adjustedY = y + offsetY;
    const std::int32_t itemValue4 = value4;
    item->y = adjustedY;
    const bool hasDescriptor = descriptor != nullptr;
    item->imageNo = finalImageNo;
    item->value4 = itemValue4;
    item->reference.action = nullptr;
    CopyGraphicDescriptor(item->descriptor, hasDescriptor ? descriptor : nullptr);

    const std::uint8_t clip = item->descriptor.clipMode;
    item->batchType = 0;
    if (clip == 1) {
        item->batchType = 1;
    }
    if ((finalImageNo >= 0xC18 && finalImageNo <= 0xC21)
        || (imageNo >= 0x1DF0 && imageNo <= 0x1DFF)) {
        cg::render::gGraphicQueue.specialGraphicPending = 1;
    }

    const std::uint16_t resultBits = cg::render::gGraphicQueue.count;
    const std::int32_t result = static_cast<std::int32_t>(
        std::bit_cast<std::int16_t>(resultBits));
    cg::render::gGraphicQueue.count = static_cast<std::uint16_t>(resultBits + 1U);
    return result;
}

std::int32_t DrawZoomedGraphic(
    const float x, const float y, const float zoom, const std::uint8_t layer,
    const std::int32_t graphicIndex, const GraphicDescriptor16& descriptor, const bool floorTile)
{
    if (graphicIndex <= 0 || graphicIndex >= resource::gMaxGraphicCount) {
        return -2;
    }
    const std::int32_t pendingIndex = DrawGraphic(
        static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), layer, -2, 0, &descriptor);
    if (pendingIndex >= 0) {
        auto& item = gGraphicQueue.pending.records[pendingIndex];
        item.imageNo = graphicIndex;
        // value4 沿用入队时的 0，战棋图块的命中检测由战棋视图处理。
        if (floorTile) {
            // 不能逐砖取整原点，否则在非整数倍率下相邻的菱形边会漏出底色。
            item.reference.tile = {zoom, static_cast<std::int16_t>((x - item.x) * 256.0f),
                static_cast<std::int16_t>((y - item.y) * 256.0f)};
            item.batchType = GraphicBatch_BattleTile;
        } else {
            item.reference.zoom = zoom;
            item.batchType = GraphicBatch_ZoomedGraphic;
        }
    }
    return pendingIndex;
}

std::int32_t DrawBattleBackground(
    const std::uint8_t layer, const std::int32_t imageNo, const GraphicDescriptor16* const descriptor)
{
    const std::int32_t pendingIndex = DrawGraphic(320, 240, layer, imageNo, 0, descriptor);
    if (pendingIndex >= 0) {
        const bool hasGrid = (imageNo >= 22130 && imageNo <= 22149)
            || (imageNo >= 22970 && imageNo <= 22979 && imageNo != 22977);
        // 全屏法术光幕独立于地图，继续覆盖整个视口。
        const bool screenEffect = imageNo == 22977 || (imageNo >= 239992 && imageNo <= 239999) || imageNo == 246700;
        cg::render::gGraphicQueue.pending.records[pendingIndex].batchType =
            hasGrid ? GraphicBatch_BattleGrid : (screenEffect ? GraphicBatch_BattleScreenEffect : GraphicBatch_BattleBackground);
    }
    return pendingIndex;
}

std::int32_t StretchGraphicToScreen(
    const std::int32_t pendingIndex, const bool trimTransparentBorder)
{
    if (pendingIndex < 0) {
        return pendingIndex;
    }
    cg::render::gGraphicQueue.pending.records[pendingIndex].batchType = trimTransparentBorder
        ? GraphicBatch_FullscreenBackgroundTrimmed : GraphicBatch_FullscreenBackground;
    return pendingIndex;
}

// R08：参考 RendererDrawRect；颜色是0xAARRGGBB，四边仍按S16写入原矩形槽。
std::int32_t DrawRectangle(
    const std::int16_t x, const std::int16_t y,
    const std::int16_t width, const std::int16_t height,
    const std::uint8_t layer, const std::uint32_t color)
{
    const std::int32_t index = DrawGraphic(0, 0, layer, -2, 0, nullptr);
    if (index < 0) {
        return index;
    }
    auto& record = cg::render::gGraphicQueue.pending.records[index];
    const auto right = static_cast<std::uint16_t>(x + width);
    const auto bottom = static_cast<std::uint16_t>(y + height);
    record.x = std::bit_cast<std::int32_t>(
        static_cast<std::uint32_t>(static_cast<std::uint16_t>(x))
        | (static_cast<std::uint32_t>(right) << 16));
    record.y = std::bit_cast<std::int32_t>(
        static_cast<std::uint32_t>(static_cast<std::uint16_t>(y))
        | (static_cast<std::uint32_t>(bottom) << 16));
    record.descriptor.color = color;
    record.descriptor.mixFlags = GraphicMixFlag_None;
    record.batchType = GraphicBatch_Rectangle;
    return index;
}

} // namespace cg::render
