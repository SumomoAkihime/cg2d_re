#pragma once

#include <cstdint>
#include <span>

namespace cg::render {

// 前台会话在主线程按实际绘制顺序提示。只保存图号及色表索引。
void QueueMapTextureUploads(std::span<const std::uint32_t> visible,
    std::span<const std::uint32_t> nearby) noexcept;
void QueuePlayerTextureUpload(std::uint32_t imageNo, std::int16_t paletteIndex) noexcept;
void ClearSceneTextureUploads() noexcept;

// 资源换代和预取只关心当前包的像素是否已驻留，布局由渲染器管理。
bool HasAtlasSprite(std::uint32_t imageNo) noexcept;
void ClearIndexedSprites() noexcept;
void RefreshHdOverlay() noexcept;

struct SceneTextureUploadStats {
    std::uint32_t queued{}, ready{};
    std::uint64_t readyBytes{}, uploads{}, uploadBytes{}, hits{}, discarded{};
    std::uint64_t deferredFrames{}, failures{}, maxBatchUs{}, maxUploadUs{};
};
SceneTextureUploadStats GetSceneTextureUploadStats() noexcept;

} // namespace cg::render
