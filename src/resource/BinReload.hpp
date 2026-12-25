#pragma once

#include "cg/resource/ResourcePaths.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/AnimationRuntime.hpp"
#include "cg/render/GraphicDxCache.hpp"
#include "cg/render/Palette.hpp"

#include <array>
#include "cg/resource/BinInput.hpp"
#include <memory>
#include <vector>

namespace cg::session { class ClientHost; }

namespace cg::resource {

struct AnimationPaletteCache;

// RSL02：候选集只持有自己的文件和表。发布前不借用当前解码缓冲、动画槽或设备节点。
struct BinReload final {
    explicit BinReload(BinSelection target) : selection(target), paths(PathsForBins(target)) {}
    BinReload(const BinReload&) = delete;
    BinReload& operator=(const BinReload&) = delete;
    ~BinReload();

    enum class Result { Pending, Ready, Failed };
    Result Advance();
    bool PrepareBindings(session::ClientHost& host);
    bool RestoreBindings(session::ClientHost& host) noexcept;
    void Publish() noexcept;
    bool ReadPixels(const GraphicInfo& info, std::uint32_t& width, std::uint32_t& height,
        std::uint32_t& paletteLength);

    BinSelection selection;
    BinPaths paths;
    GraphicInfoTable graphics;
    BinInput* graphicFiles[BinLoaderMaxGroups] {};
    std::int32_t bases[BinLoaderMaxGroups] {};
    std::int32_t graphicCount = 0;
    std::int32_t* mapIndices = nullptr;
    std::int32_t mapCapacity = 0;
    std::array<BinInput*, BinLoaderMaxGroups> animeFiles {};
    std::array<BinInput*, BinLoaderMaxGroups> coordinates {};
    animation::AnimateRecord* records = nullptr;
    animation::AnimeCacheRecord* cache = nullptr;
    std::int32_t count = 0;
    std::int32_t capacity = 0;
    render::GraphicDxCache* dx = nullptr;
    std::vector<std::uint8_t> encoded, pixels, colors;
    render::PaletteEntry palette[256] {};
    enum class Stage { Graphics, Anime, Coordinates, References, Compact, Colors, Complete };
    Stage stage = Stage::Graphics;
    std::size_t cursor = 0;

    struct Binding {
        std::int32_t* field;
        std::int32_t value;
    };
    std::vector<Binding> bindings;
    struct PaletteBinding { std::int16_t* field; std::int16_t value; };
    std::vector<PaletteBinding> palettes;
    std::shared_ptr<AnimationPaletteCache> paletteCache;
    void PreparePaletteCache();
    std::int16_t ResolvePalette(std::int16_t index, std::uint32_t animeNo);
};

int LoadGraphicTables(const wchar_t* const* graphic, const wchar_t* const* info, BinReload* pending);
void RefreshBinPalettes(BinReload& pending) noexcept;
std::int32_t AverageMapColor(const std::uint8_t* row, std::int32_t width,
    std::int32_t height, const render::PaletteEntry* palette);

namespace animation {
int LoadAnimeTables(wchar_t* const* anime, wchar_t* const* info, BinReload* pending);
bool LoadCoordinates(wchar_t* const* data, wchar_t* const* info, BinReload* pending);
bool ScanGraphicReferences(BinReload* pending, std::size_t begin, std::size_t end);
}
} // namespace cg::resource
