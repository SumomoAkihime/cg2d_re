#pragma once

#include <array>
#include <bitset>
#include <cstdlib>
#include <vector>

// 与客户端 TacticalSpeciesGeometry.hpp 共用。格号为占地锚点，坐标均为棋盘坐标。
namespace battle_species {

template<int Width>
bool covers(int shape, int origin, int aim, int cell) {
    if (shape < 1 || shape > 5 || origin < 0 || aim < 0 || cell < 0 ||
        origin >= Width * Width || aim >= Width * Width || cell >= Width * Width) return false;
    const int ax = aim % Width, ay = aim / Width;
    const int ox = origin % Width, oy = origin / Width;
    const int x = cell % Width, y = cell / Width;
    const int dx = (ax > ox) - (ax < ox), dy = (ay > oy) - (ay < oy);
    if (!dx && !dy) return false;
    switch (shape) {
    case 1: return (x == ax + dy && y == ay - dx) || (x == ax - dy && y == ay + dx);
    case 2: return x == ax + dx && y == ay + dy;
    case 3: return std::abs(x - ax) + std::abs(y - ay) == 1;
    case 4: return cell != origin && std::abs(x - ox) <= 1 && std::abs(y - oy) <= 1;
    case 5: {
        const int forward = (x - ox) * dx + (y - oy) * dy;
        return forward > 0 && std::abs(x - ox) <= 2 && std::abs(y - oy) <= 2 &&
            std::abs((x - ox) * dy - (y - oy) * dx) <= forward;
    }
    default: return false;
    }
}

inline bool traversable(int travel, bool wall, bool low, bool occupied) {
    if (travel == 3 || travel == 5) return true;
    if (wall && !low) return false;
    if (travel == 1 || travel == 4) return true;
    return !occupied && (!wall || (travel == 2 && low));
}

// 跳跃和钻地还需记住连续经过的不可落脚格数，不能用首次到格代替所有路径。
template<int Width>
struct Paths {
    static constexpr int count = Width * Width;
    std::array<int, count> distance{};
    std::array<int, count * 3> parent{};
    void search(int origin, int limit, int travel, const std::bitset<count>& available,
        const std::bitset<count>& transit) {
        distance.fill(-1);
        parent.fill(-1);
        if (origin < 0 || origin >= count || limit < 0 || !available[origin] || !transit[origin]) return;
        const int cap = travel == 4 ? 1 : travel == 5 ? 2 : 0;
        std::array<int, count * 3> queue{};
        int end = 1, steps = 0, layer = 1;
        queue[0] = parent[origin] = origin;
        distance[origin] = 0;
        for (int head = 0; head < end; ++head) {
            if (head == layer) { ++steps; layer = end; }
            if (steps >= limit) break;
            const int state = queue[head], cell = state % count;
            const int x = cell % Width, y = cell / Width;
            for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                const int nx = x + dx, ny = y + dy;
                if ((!dx && !dy) || nx < 0 || nx >= Width || ny < 0 || ny >= Width) continue;
                const int next = ny * Width + nx;
                if (!transit[next] || (dx && dy && (!transit[y * Width + nx] || !transit[ny * Width + x]))) continue;
                const int streak = cap && !available[next] ? state / count + 1 : 0;
                if (streak > cap) continue;
                const int key = next + streak * count;
                if (parent[key] != -1) continue;
                queue[end++] = key;
                parent[key] = state;
                if (available[next]) distance[next] = steps + 1;
            }
        }
    }
    std::vector<int> path(int cell) const {
        if (cell < 0 || cell >= count || distance[cell] < 0 || parent[cell] < 0) return {};
        std::vector<int> result(static_cast<std::size_t>(distance[cell]) + 1);
        for (int i = distance[cell]; i >= 0; --i) {
            result[i] = cell % count;
            cell = parent[cell];
        }
        return result;
    }
};

} // namespace battle_species
