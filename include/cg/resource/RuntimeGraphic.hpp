#pragma once

#include "cg/resource/BinInput.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace cg::resource {

// 索引图沿用原绘制器的自底向上行序。真彩图为自顶向下的直通 Alpha RGBA。
enum class GraphicBufferFormat : std::uint32_t {
    Legacy = 0,
    Indexed8 = 1,
    Rgba8 = 2,
};

bool LoadRuntimeGraphics();
void CloseRuntimeGraphics() noexcept;
void PrefetchRuntimeGraphic(std::uint32_t imageNo,
    PrefetchPriority priority = PrefetchPriority::Animation) noexcept;
std::span<const std::int32_t> RuntimePaletteQueue() noexcept;
GraphicBufferFormat BufferedGraphicFormat() noexcept;

// 仅在当前运行包内有效。索引保持存储方向，图集按 pixel 共享，绘制时还原镜像。
struct RuntimeSprite {
    std::uint32_t pixel{};
    int width{}, height{};
    bool flipX{}, embedded{};
};
bool DescribeRuntimeSprite(std::uint32_t imageNo, RuntimeSprite& sprite) noexcept;
bool CopySpriteIndices(std::uint32_t pixel, std::span<std::uint8_t> output, bool cachedOnly) noexcept;

// 仅渲染线程预上传使用。像素和补齐的 BGR 色表借用调用方工作区，不发布共享图号。
struct CachedRuntimeGraphic {
    std::uint32_t width{}, height{};
    GraphicBufferFormat format{};
    const std::uint8_t* pixels{};
    const std::uint8_t* palette{};
};
enum class CachedGraphicResult { Ready, Pending, Skip };
CachedGraphicResult TryReadCachedGraphic(std::uint32_t imageNo, std::span<std::uint8_t> scratch,
    std::size_t maxPixels, CachedRuntimeGraphic& result) noexcept;

// 帧和挂点保存原全局图号，仅绘制时使用所属动画的私有图片。
bool HasRuntimeBindings(std::uint32_t animeNo) noexcept;
bool ValidateRuntimeBindings(std::uint32_t animeNo, std::uint16_t slot, std::size_t& matched) noexcept;
std::uint32_t RuntimeBoundGraphic(std::uint32_t animeNo, std::uint32_t graphicIndex) noexcept;
std::uint32_t RuntimeOriginalGraphic(std::uint32_t graphicIndex) noexcept;
bool RuntimeBindingPaletteMatches(std::uint32_t animeNo, std::int16_t pal) noexcept;

// 挂载时预读并校验私有色表，运行时索引接在公共队列之后。
using RuntimePaletteSource = std::array<std::uint8_t, 768>;
std::span<const RuntimePaletteSource> RuntimeBoundPalettes() noexcept;
std::int16_t RuntimeBoundPaletteIndex(std::uint32_t animeNo, std::int16_t pal) noexcept;

// 借用区只保证到下一次读图为止。独立取色只读 BGR，不占用或替换当前图。
bool ReadRuntimeGraphic(std::int32_t imageNo, std::uint8_t** destination,
    std::uint32_t* width, std::uint32_t* height, std::uint32_t* paletteLength);
bool ReadRuntimeGraphicPalette(std::int32_t imageNo, std::span<std::uint8_t, 768> output);

} // namespace cg::resource
