#pragma once

#include "LegacyTextureDrawing.hpp"
#include "cg/resource/RuntimeGraphic.hpp"

#include <SDL3/SDL_render.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace cg::render {

class SdlPresenter;
struct GraphicCacheItem32;
struct HdRegion;
SDL_Texture* CreateIndexView(SDL_Renderer* renderer, SDL_Texture* base, int width, int height) noexcept;

// 随呈现器创建和销毁。每页的多个色表视图共用同一块不可变的索引纹理。
class IndexedSpriteAtlas final {
public:
    void Attach(SDL_Renderer* renderer, SdlPresenter& presenter) noexcept;
    void Detach() noexcept;
    void Clear() noexcept;
    bool Owns(SDL_Renderer* renderer) const noexcept { return renderer_ == renderer; }
    bool Contains(std::uint32_t pixel) const noexcept;
    void FinishPreparation(std::uint32_t pixel, bool used) noexcept;
    enum class Result { Ready, Pending, Unavailable, Failed };
    Result Upload(const resource::RuntimeSprite& sprite, bool cachedOnly) noexcept;

    static constexpr int kSide = 512;
    static constexpr int kPadding = 2;
    static constexpr std::size_t kPageCount = 16;
    static constexpr std::uint64_t kPaletteBytes = 256 * sizeof(SDL_Color);
    static constexpr std::uint64_t kPageBytes = kSide * kSide + kPaletteBytes;

private:
    friend class IndexedSpriteBatch;
    struct PaletteView {
        SDL_Texture* texture{};
        std::uint64_t lastUse{};
        std::array<std::uint32_t, 256> colors{};
    };
    struct Page {
        std::array<PaletteView, 4> views{};
        int nextX{}, nextY{}, rowHeight{};
        std::uint32_t lastFrame{}, entries{}, prepared{};
        bool singleView{};
    };
    struct Location {
        std::size_t page;
        int x, y;
        bool prepared;
    };
    SDL_Renderer* renderer_{};
    SdlPresenter* presenter_{};
    std::array<Page, kPageCount> pages_{};
    std::unordered_map<std::uint32_t, Location> entries_;

    bool CreateView(Page& page, PaletteView& view) noexcept;
    PaletteView& FindView(Page& page, const std::array<std::uint32_t, 256>& colors) noexcept;
    void DropPage(std::size_t index) noexcept;
    Result FindSpace(int width, int height, bool cachedOnly, Location& location) noexcept;
    bool Submit(std::size_t page, const std::array<std::uint32_t, 256>& colors,
        SDL_BlendMode blend, std::span<const SDL_Vertex> vertices) noexcept;
};

// 只跨越相邻的兼容命令。提交失败时按保存的队列记录逐个回放兼容绘制。
class IndexedSpriteBatch final {
public:
    using DrawFallback = void (*)(GraphicCacheItem32*);
    explicit IndexedSpriteBatch(DrawFallback fallback) noexcept : fallback_(fallback) {}
    void Draw(GraphicCacheItem32& graphic);
    bool Flush();

private:
    static constexpr std::size_t kMaxSprites = 128;
    DrawFallback fallback_;
    std::size_t count_{}, page_{};
    SDL_BlendMode blend_{};
    std::array<std::uint32_t, 256> colors_;
    std::array<GraphicCacheItem32*, kMaxSprites> commands_;
    std::array<SDL_Vertex, 6 * kMaxSprites> vertices_;

    bool Queue(GraphicCacheItem32& graphic, const resource::RuntimeSprite& sprite);
    void AddQuad(GraphicCacheItem32& graphic, TextureRectangle source,
        const TextureRectangle& destination, const resource::RuntimeSprite& sprite,
        const IndexedSpriteAtlas::Location& location, const HdRegion* hd) noexcept;
};

// 以下查询和操作均在渲染线程上进行。
bool GetAtlasSprite(std::uint32_t imageNo, resource::RuntimeSprite& sprite) noexcept;
IndexedSpriteAtlas::Result PrepareAtlasSprite(SDL_Renderer* renderer, const resource::RuntimeSprite& sprite) noexcept;
void DiscardAtlasSprite(std::uint32_t pixel) noexcept;

} // namespace cg::render
