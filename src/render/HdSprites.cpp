#include "HdSprites.hpp"
#include "IndexedSpriteAtlas.hpp"

#include "cg/resource/HdOverlay.hpp"

#include <algorithm>
#include <cstring>
#include <span>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace cg::render {
namespace {

HdSprites* active{};

void Check(bool valid, const char* reason)
{
    if (!valid) throw std::runtime_error(reason);
}

struct Plane {
    int width{}, height{};
    int x{}, y{}, line{};

    HdRegion Append(const int w, const int h, const bool indexed)
    {
        if (x + w + 2 > width) {
            x = 0;
            y += line;
            line = 0;
        }
        Check(w + 2 <= width && y + h + 2 <= height, "invalid atlas layout");
        const HdRegion region{x + 1, y + 1, w, h, width, height, indexed};
        x += w + 2;
        line = std::max(line, h + 2);
        return region;
    }
};

struct Payload {
    std::span<const std::uint8_t> bytes;

    std::uint32_t Next()
    {
        std::uint32_t field;
        Check(bytes.size() >= sizeof(field), "truncated overlay table");
        std::memcpy(&field, bytes.data(), sizeof(field));
        bytes = bytes.subspan(sizeof(field));
        return field;
    }

    Plane ReadPlane()
    {
        const auto width = Next();
        const auto height = Next();
        Check(width <= 4096 && height <= 4096 && (!width == !height), "invalid atlas size");
        return {static_cast<int>(width), static_cast<int>(height)};
    }
};

} // namespace

std::unique_ptr<HdSprites> HdSprites::Load(SDL_Renderer* renderer)
{
    auto raw = resource::ReadHdPayload();
    if (raw.empty()) return {};
    Payload input{raw};
    const auto count = input.Next();
    const auto pixels = input.Next();
    const auto animations = input.Next();
    Check(count && count <= 4096 && pixels && pixels <= count && animations <= 4096, "invalid overlay counts");
    auto indices = input.ReadPlane();
    auto rgba = input.ReadPlane();
    const auto indexBytes = static_cast<std::size_t>(indices.width) * indices.height;
    const auto rgbaBytes = static_cast<std::size_t>(rgba.width) * rgba.height * 4;
    Check(indexBytes + rgbaBytes <= 16 * 1024 * 1024, "overlay exceeds GPU budget");
    Check(input.bytes.size() == indexBytes + rgbaBytes + animations * 4 + count * 8 + pixels * 16,
        "invalid overlay payload length");

    std::vector<std::uint32_t> rows(animations);
    for (auto& row : rows) row = input.Next();
    Check(std::is_sorted(rows.begin(), rows.end())
        && std::adjacent_find(rows.begin(), rows.end()) == rows.end(), "duplicate animation rows");
    std::unordered_set<std::uint32_t> selected;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> linked;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto image = input.Next();
        Check(selected.insert(image).second, "duplicate overlay image");
        linked[input.Next()].push_back(image);
    }
    auto result = std::make_unique<HdSprites>();
    for (std::uint32_t i = 0; i < pixels; ++i) {
        const auto pixel = input.Next();
        const auto format = input.Next();
        const auto w = input.Next();
        const auto h = input.Next();
        const auto it = linked.find(pixel);
        Check(it != linked.end() && (format == 1 || format == 2) && w && h && w <= 4094 && h <= 4094,
            "invalid overlay pixel");
        auto& plane = format == 1 ? indices : rgba;
        auto region = plane.Append(static_cast<int>(w), static_cast<int>(h), format == 1);
        for (const auto image : it->second) {
            Check(resource::MatchHdImage(image, pixel, format, w, h, region.flipX), "overlay image mismatch");
            result->regions_.emplace(image, region);
        }
        linked.erase(it);
    }
    Check(linked.empty() && indices.y + indices.line == indices.height && rgba.y + rgba.line == rgba.height,
        "incomplete overlay atlas");
    Check(resource::animation::CheckHdAnimations(rows, selected), "incomplete animation coverage");

    if (indexBytes) {
        auto& base = result->views_.front().texture;
        base.reset(CreateIndexView(renderer, nullptr, indices.width, indices.height));
        Check(base && SDL_UpdateTexture(base.get(), nullptr, input.bytes.data(), indices.width),
            "cannot upload INDEX8 overlay");
        result->stats_.paletteViews = 1;
        for (std::size_t i = 1; i < result->views_.size(); ++i) {
            auto& extra = result->views_[i].texture;
            extra.reset(CreateIndexView(renderer, base.get(), indices.width, indices.height));
            if (!extra) break;
            ++result->stats_.paletteViews;
        }
    }
    if (rgbaBytes) {
        result->rgba_.reset(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
            rgba.width, rgba.height));
        auto* texture = result->rgba_.get();
        Check(texture && SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)
            && SDL_UpdateTexture(texture, nullptr, input.bytes.data() + indexBytes, rgba.width * 4),
            "cannot upload RGBA overlay");
    }
    result->stats_.scale = 2;
    result->stats_.images = count;
    result->stats_.gpuBytes = indexBytes + rgbaBytes + result->stats_.paletteViews * sizeof(SpritePalette);
    return result;
}

void HdSprites::Activate(std::uint64_t targetBytes) noexcept
{
    stats_.targetBytes = targetBytes;
    active = this;
}

HdSprites::~HdSprites()
{
    if (active == this) active = nullptr;
}

HdSpriteStats GetHdSpriteStats() noexcept
{
    return active ? active->stats_ : HdSpriteStats{};
}

const HdRegion* FindHdRegion(const std::uint32_t imageNo) noexcept
{
    if (!active) return nullptr;
    const auto it = active->regions_.find(imageNo);
    return it == active->regions_.end() ? nullptr : &it->second;
}

bool SetSpritePalette(SDL_Texture* texture, const SpritePalette& colors) noexcept
{
    std::array<SDL_Color, 256> rgba;
    for (std::size_t i = 0; i < rgba.size(); ++i) {
        const auto rgb = colors[i] & 0x00ffffffu;
        rgba[i] = {static_cast<Uint8>(rgb >> 16), static_cast<Uint8>(rgb >> 8),
            static_cast<Uint8>(rgb), static_cast<Uint8>(rgb ? 255 : 0)};
    }
    return SDL_SetPaletteColors(SDL_GetTexturePalette(texture), rgba.data(), 0, 256);
}

SDL_Texture* HdIndexedTexture(const SpritePalette& colors) noexcept
{
    if (!active || !active->stats_.paletteViews) return nullptr;
    auto* oldest = &active->views_.front();
    for (auto& view : active->views_) {
        if (!view.texture) break;
        if (view.lastUse && view.colors == colors) {
            view.lastUse = ++active->sequence_;
            return view.texture.get();
        }
        if (view.lastUse < oldest->lastUse) oldest = &view;
    }
    if (!SetSpritePalette(oldest->texture.get(), colors)) return nullptr;
    oldest->colors = colors;
    oldest->lastUse = ++active->sequence_;
    ++active->stats_.paletteUploads;
    return oldest->texture.get();
}

SDL_Texture* HdTrueColorTexture() noexcept
{
    return active ? active->rgba_.get() : nullptr;
}

} // namespace cg::render
