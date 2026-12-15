#pragma once

#include "GraphicDxCacheState.hpp"
#include "LegacyTextureDrawing.hpp"
#include "cg/render/PngImage.hpp"

#include <span>

namespace cg::render {

// WIC 第一帧矩形解码；输出 BGRA 字节，即小端 0xAARRGGBB，成功返回字节数。
std::size_t ReadPngRectangle(
    std::span<const std::uint8_t> data, std::int32_t x, std::int32_t y,
    std::int32_t width, std::int32_t height, std::span<std::uint32_t> pixels);

// 队列只借用这一帧的批次；纹理引用独立于可淘汰的文件缓存条目。
struct PngImageBatch {
    TextureSurfaceBinding surface;
    TextureRectangle source;
    TextureRectangle destination;
    std::uint32_t color;
    PngImageStyle style {};
    PngRectangle clip {};
    bool styled = false;
    bool clipActive = false;
    std::int32_t graphicIndex = -1; // BMUI01：资源缩略图在消费时装载调色板，普通像素图为-1。
};

void DrawPngImageBatch(const PngImageBatch& batch);
void CleanupPngImageCache();
void ReleasePngImageResources() noexcept;

} // namespace cg::render
