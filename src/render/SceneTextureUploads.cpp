#include "cg/render/SceneTextureUploads.hpp"

#include "GraphicDxCacheState.hpp"
#include "IndexedSpriteAtlas.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/render/GraphicDxCache.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicRead.hpp"
#include "cg/resource/RuntimeGraphic.hpp"

#include <algorithm>
#include <array>
#include <chrono>

namespace cg::render {
namespace {

using Clock = std::chrono::steady_clock;
constexpr auto kBatchTime = std::chrono::microseconds(500);
constexpr std::uint32_t kLifetimeFrames = 30;
constexpr std::uint64_t kReadyBytes = 512 * 1024;
constexpr std::uint64_t kReserveUs = 1000;

struct Request {
    std::int32_t imageNo = -1;
    std::int16_t paletteIndex{};
    std::uint32_t frame{};
};

struct Prepared {
    TextureSurface* surface{};
    std::int32_t imageNo = -1;
    std::uint32_t frame{};
    std::uint32_t bytes{};
    bool player{};
    std::uint32_t pixel{}; // 有效槽中 surface 为空时，索引已经驻留图集。
};

// 主角占第一个候选，地图最多 24 张可见图和 8 张邻近图。所有权只在渲染线程流转。
std::array<Request, 33> requests;
std::array<Prepared, 8> prepared;
SceneTextureUploadStats stats;
std::uint64_t recentCostUs{};
std::uint32_t recentCostFrame{};

void Release(Prepared& slot, const bool used = false) noexcept
{
    if (slot.imageNo < 0) return;
    if (used) ++stats.hits;
    else ++stats.discarded;
    --stats.ready;
    stats.readyBytes -= slot.bytes;
    if (slot.surface) ReleaseTextureSurface(slot.surface);
    else if (!used) DiscardAtlasSprite(slot.pixel);
    slot = {};
}

void Remove(Request& request) noexcept
{
    if (request.imageNo < 0) return;
    request = {};
    --stats.queued;
}

bool IsPrepared(const std::int32_t imageNo) noexcept
{
    return std::any_of(prepared.begin(), prepared.end(),
        [imageNo](const Prepared& slot) { return slot.imageNo == imageNo; });
}

void Enqueue(Request& request, const std::uint32_t imageNo, const std::int16_t paletteIndex) noexcept
{
    if (imageNo >= static_cast<std::uint32_t>(resource::gMaxGraphicCount)
        || HasGraphicTexture(imageNo) || HasAtlasSprite(imageNo) || IsPrepared(imageNo)) return;
    request = {static_cast<std::int32_t>(imageNo), paletteIndex, platform::gFrameCount};
    ++stats.queued;
}

std::uint64_t ElapsedUs(const Clock::time_point start) noexcept
{
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
}

} // namespace

SceneTextureUploadStats GetSceneTextureUploadStats() noexcept
{
    return stats;
}

void DiscardPreparedTextures() noexcept
{
    for (auto& slot : prepared) Release(slot);
}

void ClearSceneTextureUploads() noexcept
{
    requests.fill({});
    stats.queued = 0;
    DiscardPreparedTextures();
}

void QueueMapTextureUploads(const std::span<const std::uint32_t> visible,
    const std::span<const std::uint32_t> nearby) noexcept
{
    for (auto& slot : prepared) {
        if (slot.imageNo < 0 || slot.player) continue;
        const auto id = static_cast<std::uint32_t>(slot.imageNo);
        if (std::find(visible.begin(), visible.end(), id) == visible.end()
            && std::find(nearby.begin(), nearby.end(), id) == nearby.end()) {
            Release(slot);
        }
    }
    for (std::size_t i = 1; i < requests.size(); ++i) Remove(requests[i]);
    std::size_t next = 1;
    for (const auto group : {visible, nearby}) {
        for (const auto id : group) {
            if (next == requests.size()) return;
            Enqueue(requests[next++], id, 0);
        }
    }
}

void QueuePlayerTextureUpload(const std::uint32_t imageNo, const std::int16_t paletteIndex) noexcept
{
    // 推进到下一帧时，刚选中的图可能尚在本轮绘制队列中，保留已完成的上传。
    Remove(requests.front());
    Enqueue(requests.front(), imageNo, paletteIndex);
}

void TryUseSceneTexture(const std::int32_t imageNo, TextureSurface& destination,
    SDL_Renderer* const renderer, const bool premultiplyAlpha) noexcept
{
    if (!stats.ready) return;
    for (auto& slot : prepared) {
        if (slot.imageNo != imageNo || !slot.surface) continue;
        const bool fresh = platform::gFrameCount - slot.frame < kLifetimeFrames;
        Release(slot, fresh && TransferSceneTexture(destination, *slot.surface, renderer, premultiplyAlpha));
        return;
    }
}

void ClaimPreparedIndices(const std::uint32_t pixel) noexcept
{
    for (auto& slot : prepared) {
        if (slot.imageNo >= 0 && !slot.surface && slot.pixel == pixel) {
            Release(slot, true);
            return;
        }
    }
}

void PrepareSceneTextureUploads(SDL_Renderer* const renderer, const double remainingMs) noexcept
{
    if (!renderer || (!stats.queued && !stats.ready)) return;
    const auto start = Clock::now();
    const auto frame = platform::gFrameCount;
    if (frame - recentCostFrame >= kLifetimeFrames) recentCostUs = 0;
    for (auto& slot : prepared) {
        if (slot.imageNo >= 0 && frame - slot.frame >= kLifetimeFrames) Release(slot);
    }
    // 正式绘制可能已领取了队尾图号。即使本帧没有上传额度，也应撤掉所有失效候选。
    for (auto& request : requests) {
        if (request.imageNo >= 0 && (frame - request.frame >= kLifetimeFrames
            || HasGraphicTexture(request.imageNo) || HasAtlasSprite(request.imageNo))) Remove(request);
    }
    if (!stats.queued) return;
    const auto texture = GetGraphicTextureStats();
    auto count = texture.frameUploads;
    auto bytes = texture.frameUploadBytes;
    auto resident = texture.cpuBytes;
    static std::array<std::uint8_t, kSceneFrameUploadBytes + 768> scratch;
    for (auto& request : requests) {
        if (request.imageNo < 0) continue;
        if (IsPrepared(request.imageNo) || HasAtlasSprite(request.imageNo)) {
            Remove(request);
            continue;
        }
        if (count >= kSceneFrameUploads || bytes >= kSceneFrameUploadBytes
            || resident >= texture.budgetBytes || stats.ready == prepared.size()) break;
        // 驱动调用一旦开始无法中断。遇到长调用后，短期内按实测高水位留足余量。
        const auto requestStart = Clock::now();
        const auto elapsed = requestStart - start;
        const auto remainingUs = remainingMs * 1000.0 - std::chrono::duration<double, std::micro>(elapsed).count();
        const auto requiredUs = kReserveUs + std::max(kReserveUs, recentCostUs);
        if (elapsed >= kBatchTime || remainingUs < static_cast<double>(requiredUs)) break;
        const bool player = &request == &requests.front();
        // 给主角保留一个位置和一张最大候选的容量。
        if (!player && (stats.ready >= prepared.size() - 1
            || stats.readyBytes >= kReadyBytes - kSceneFrameUploadBytes)) break;
        const auto limit = player ? kReadyBytes : kReadyBytes - kSceneFrameUploadBytes;
        resource::RuntimeSprite sprite;
        TextureSurface* surface = nullptr;
        std::uint32_t size{};
        bool uploaded{};
        auto uploadStart = Clock::now();
        if (GetAtlasSprite(request.imageNo, sprite)) {
            // 只上传原索引及护边。颜色按实际绘制上下文选择，不提前读取独立色表。
            size = (sprite.width + IndexedSpriteAtlas::kPadding) * (sprite.height + IndexedSpriteAtlas::kPadding);
            if (size > kSceneFrameUploadBytes) {
                Remove(request);
                continue;
            }
            if (bytes + size > kSceneFrameUploadBytes || stats.readyBytes + size > limit) continue;
            const auto result = PrepareAtlasSprite(renderer, sprite);
            if (result == IndexedSpriteAtlas::Result::Pending) continue;
            if (result == IndexedSpriteAtlas::Result::Unavailable) {
                Remove(request);
                continue;
            }
            uploaded = result == IndexedSpriteAtlas::Result::Ready;
        } else {
            const auto* colors = resource::FindReadyPaletteColors(request.paletteIndex);
            if (request.paletteIndex && !colors) continue;
            resource::CachedRuntimeGraphic graphic;
            const auto result = resource::TryReadCachedGraphic(request.imageNo, scratch,
                kSceneFrameUploadBytes / sizeof(std::uint32_t), graphic);
            if (result == resource::CachedGraphicResult::Skip) {
                Remove(request);
                continue;
            }
            if (result == resource::CachedGraphicResult::Pending) continue;
            size = graphic.width * graphic.height * 4u;
            // 正式路径还会创建一张用于像素核对的 CPU 面，必须留出这一份空间。
            if (bytes + size > kSceneFrameUploadBytes || resident + 2u * size > texture.budgetBytes
                || stats.readyBytes + size > limit || GetGraphicTextureStats().gpuBytes + size > texture.budgetBytes) continue;
            surface = CreateSceneTexture(graphic, colors);
            uploadStart = Clock::now();
            uploaded = surface && GetTextureGpuTexture(surface, renderer) != nullptr;
        }
        stats.maxUploadUs = std::max(stats.maxUploadUs, ElapsedUs(uploadStart));
        const auto costUs = ElapsedUs(requestStart);
        if (costUs >= recentCostUs) {
            recentCostUs = costUs;
            recentCostFrame = frame;
        }
        if (!uploaded) {
            ReleaseTextureSurface(surface);
            ++stats.failures;
            Remove(request);
            break;
        }
        const auto slot = std::find_if(prepared.begin(), prepared.end(),
            [](const Prepared& entry) { return entry.imageNo < 0; });
        *slot = {surface, request.imageNo, frame, size, player, sprite.pixel};
        ++stats.ready;
        stats.readyBytes += size;
        ++stats.uploads;
        stats.uploadBytes += size;
        ++count;
        bytes += size;
        if (surface) resident += size;
        Remove(request);
    }
    if (stats.queued) ++stats.deferredFrames;
    stats.maxBatchUs = std::max(stats.maxBatchUs, ElapsedUs(start));
}

} // namespace cg::render
