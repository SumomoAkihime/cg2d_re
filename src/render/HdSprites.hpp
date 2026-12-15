#pragma once

#include <SDL3/SDL_render.h>

#include <array>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace cg::render {

struct HdRegion {
    int x{}, y{}, width{}, height{}; // 物理像素，已排除护边。
    int atlasWidth{}, atlasHeight{};
    bool indexed{}, flipX{};
};

using SpritePalette = std::array<std::uint32_t, 256>;
bool SetSpritePalette(SDL_Texture* texture, const SpritePalette& colors) noexcept;
const HdRegion* FindHdRegion(std::uint32_t imageNo) noexcept;
SDL_Texture* HdIndexedTexture(const SpritePalette& colors) noexcept;
SDL_Texture* HdTrueColorTexture() noexcept;

struct HdSpriteStats {
    std::uint32_t scale{1}, images{}, paletteViews{};
    std::uint64_t gpuBytes{}, targetBytes{}, paletteUploads{};
};
HdSpriteStats GetHdSpriteStats() noexcept;

// 仅当前前台呈现器拥有，换包或重建设备时先撤销发布，再释放纹理。
class HdSprites final {
public:
    static std::unique_ptr<HdSprites> Load(SDL_Renderer* renderer);
    void Activate(std::uint64_t targetBytes) noexcept;
    ~HdSprites();

private:
    friend const HdRegion* FindHdRegion(std::uint32_t) noexcept;
    friend SDL_Texture* HdIndexedTexture(const SpritePalette&) noexcept;
    friend SDL_Texture* HdTrueColorTexture() noexcept;
    friend HdSpriteStats GetHdSpriteStats() noexcept;
    using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
    struct View {
        Texture texture{nullptr, SDL_DestroyTexture};
        SpritePalette colors{};
        std::uint64_t lastUse{};
    };
    std::array<View, 4> views_;
    Texture rgba_{nullptr, SDL_DestroyTexture};
    std::unordered_map<std::uint32_t, HdRegion> regions_;
    HdSpriteStats stats_;
    std::uint64_t sequence_{};
};

} // namespace cg::render
