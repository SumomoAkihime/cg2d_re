#include "cg/tactical/TacticalBattle.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/tactical/TacticalBattleView.hpp"

#include <algorithm>

namespace cg::tactical {
namespace {

struct FootprintBounds {
    int left, top, right, bottom;
};

FootprintBounds Bounds(int x, int y, int size)
{
    const int before = (size - 1) / 2;
    const int after = size / 2;
    return {x - before, y - before, x + after, y + after};
}

} // namespace

std::bitset<kBoardCells> Footprint(int cell, int size)
{
    std::bitset<kBoardCells> cells;
    if (cell < 0 || cell >= kBoardCells || size < 1 || size > kBoardWidth) return cells;
    const auto [left, top, right, bottom] = Bounds(cell % kBoardWidth, cell / kBoardWidth, size);
    if (left < 0 || top < 0 || right >= kBoardWidth || bottom >= kBoardWidth) return cells;
    for (int y = top; y <= bottom; ++y) {
        for (int x = left; x <= right; ++x) cells.set(y * kBoardWidth + x);
    }
    return cells;
}

int FootprintDistance(int first, int firstSize, int second, int secondSize)
{
    if (first < 0 || first >= kBoardCells || second < 0 || second >= kBoardCells) return kBoardCells;
    const auto a = Bounds(first % kBoardWidth, first / kBoardWidth, firstSize);
    const auto b = Bounds(second % kBoardWidth, second / kBoardWidth, secondSize);
    return std::max({0, a.left - b.right, b.left - a.right, a.top - b.bottom, b.top - a.bottom});
}

bool CanPlaceFootprint(int x, int y, int size, const std::bitset<kBoardCells>& occupied)
{
    if (x < 0 || y < 0 || x >= kBoardWidth || y >= kBoardWidth) return false;
    const auto cells = Footprint(y * kBoardWidth + x, size);
    return cells.any() && (cells & occupied).none();
}

BattleSession::BattleSession() = default;
BattleSession::~BattleSession() = default;

void ResetBattlePresentation(BattleSession& battle) noexcept
{
    battle.controls.reset();
    battle.view.reset();
    battle.playerSkillScroll = 0;
    battle.petSkillScroll = 0;
}

} // namespace cg::tactical
