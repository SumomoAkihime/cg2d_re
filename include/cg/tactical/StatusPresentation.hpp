#pragma once

#include "cg/tactical/TacticalBattle.hpp"
#include "cg/render/PngImage.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cg::tactical {

inline constexpr int kStatusIconSize = 32;

std::wstring_view StatusName(const StatusEffect& effect);
std::wstring StatusDescription(const StatusEffect& effect);
std::wstring StatusOrigin(const StatusEffect& effect, const Snapshot& snapshot);
std::vector<const StatusEffect*> OrderedStatuses(const Unit& unit);
bool DrawStatusIcon(const StatusEffect& effect, int x, int y, int size, std::uint8_t layer,
    const render::PngRectangle* clip = nullptr);

} // namespace cg::tactical
