#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace cg::session { class ClientSession; }
namespace cg::world {
struct WorldMapRuntimeState;

namespace detail {

struct MapWindowHints {
    std::array<std::uint32_t, 24> visible{};
    std::array<std::uint32_t, 8> nearby{};
    std::size_t visibleCount{};
    std::size_t nearbyCount{};
};

MapWindowHints CollectMapWindowHints(const WorldMapRuntimeState& map, bool cutMode, bool tilesOnly) noexcept;
void PrefetchMapWindow(const WorldMapRuntimeState& map, bool cutMode, bool tilesOnly) noexcept;
void PrefetchMapEntryRectangle(session::ClientSession& session, std::int32_t mapId, std::int32_t floor,
    std::int32_t xStart, std::int32_t yStart, std::int32_t xEnd, std::int32_t yEnd,
    std::span<const std::uint16_t> tiles, std::span<const std::uint16_t> objects) noexcept;
void InvalidateMapPrefetch() noexcept;

} // namespace detail
} // namespace cg::world
