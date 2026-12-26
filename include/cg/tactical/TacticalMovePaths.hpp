#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <vector>

namespace battle_movement {

// 两端同步。状态的高半区表示已经借过，不能合并到同一格尚未借过的路径。
template<int Width>
struct Paths {
    static constexpr int cells = Width * Width;
    std::array<int, cells> distance{}, last{};
    std::array<int, 2 * cells> previous{};

    Paths() { distance.fill(-1); last.fill(-1); previous.fill(-1); }

    std::vector<int> path(int to) const {
        std::vector<int> result;
        for (int state = last[to]; state >= 0; state = previous[state])
            result.push_back(state % cells);
        std::reverse(result.begin(), result.end());
        return result;
    }

    void search(int start, int limit, const std::bitset<cells>& free, const std::bitset<cells>& friendly) {
        if (start < 0 || start >= cells || !free.test(start)) return;
        std::array<int, 2 * cells> queue{}, cost{};
        cost.fill(-1);
        cost[start] = 0;
        queue[0] = start;
        int tail = 1;
        for (int head = 0; head < tail; ++head) {
            const int state = queue[head], at = state % cells, steps = cost[state];
            const bool used = state >= cells;
            if (free.test(at) && (distance[at] < 0 || (steps == distance[at] && !used))) {
                distance[at] = steps;
                last[at] = state;
            }
            if (steps >= limit) continue;
            const int x = at % Width, y = at / Width;
            for (int ny = (std::max)(0, y - 1); ny <= (std::min)(Width - 1, y + 1); ++ny) {
                for (int nx = (std::max)(0, x - 1); nx <= (std::min)(Width - 1, x + 1); ++nx) {
                    const int next = ny * Width + nx;
                    if (next == at || (!free.test(next) && (used || !friendly.test(next)))) continue;
                    if (nx != x && ny != y && (!free.test(y * Width + nx) || !free.test(ny * Width + x))) continue;
                    const int index = next + (used || !free.test(next) ? cells : 0);
                    if (cost[index] >= 0) continue;
                    cost[index] = steps + 1;
                    previous[index] = state;
                    queue[tail++] = index;
                }
            }
        }
    }
};

} // namespace battle_movement
