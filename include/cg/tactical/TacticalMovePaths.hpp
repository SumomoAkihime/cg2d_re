#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <vector>

namespace battle_movement {

// 等步数落点按到起点和目标连线的偏差排序，最后沿用格号顺序。
template<int Width>
int offsetFromLine(int start, int target, int cell) {
    const int cross = (target % Width - start % Width) * (cell / Width - start / Width)
                    - (target / Width - start / Width) * (cell % Width - start % Width);
    return cross < 0 ? -cross : cross;
}

// 仅沿 BFS 的上一层回溯。在合法前驱中选择最接近该步理想位置的格子，不能跨过障碍。
template<int Width, class Costs, class Predecessor>
std::vector<int> trace(int start, int state, const Costs& cost, Predecessor predecessor) {
    if (state < 0 || cost[state] < 0) return {};
    constexpr int count = Width * Width;
    const int goal = state % count, length = cost[state];
    std::vector<int> result(length + 1);
    for (int step = length; step > 0; --step) {
        const int at = state % count;
        result[step] = at;
        const int x = at % Width, y = at / Width;
        const int idealX = (step - 1) * (goal % Width) + (length - step + 1) * (start % Width);
        const int idealY = (step - 1) * (goal / Width) + (length - step + 1) * (start / Width);
        int best = -1, error = 0;
        for (int ny = (std::max)(0, y - 1); ny <= (std::min)(Width - 1, y + 1); ++ny) {
            for (int nx = (std::max)(0, x - 1); nx <= (std::min)(Width - 1, x + 1); ++nx) {
                const int from = ny * Width + nx;
                if (from == at) continue;
                const int prev = predecessor(from, state);
                if (prev < 0 || cost[prev] != step - 1) continue;
                const int dx = nx * length - idealX, dy = ny * length - idealY;
                const int score = dx * dx + dy * dy;
                if (best < 0 || score < error) {
                    best = prev;
                    error = score;
                }
            }
        }
        if (best < 0) return {};
        state = best;
    }
    if (state != start) return {};
    result[0] = start;
    return result;
}

// 两端同步。状态的高半区表示已经借过，不能合并到同一格尚未借过的路径。
template<int Width>
struct Paths {
    static constexpr int cells = Width * Width;
    std::array<int, cells> distance{}, last{};
    std::array<int, 2 * cells> cost{};
    std::bitset<cells> available;
    int origin = -1;

    Paths() { distance.fill(-1); last.fill(-1); cost.fill(-1); }

    bool clearCorner(int from, int to) const {
        return from % Width == to % Width || from / Width == to / Width ||
            (available.test(from / Width * Width + to % Width) && available.test(to / Width * Width + from % Width));
    }

    std::vector<int> path(int to) const {
        if (to < 0 || to >= cells) return {};
        return trace<Width>(origin, last[to], cost, [&](int from, int state) {
            const int at = state % cells;
            if (!clearCorner(from, at)) return -1;
            // 只有当前格是借位格时，上一格才必须回到未借位层。
            return from + (state >= cells && available.test(at) ? cells : 0);
        });
    }

    void search(int start, int limit, const std::bitset<cells>& free, const std::bitset<cells>& friendly) {
        if (start < 0 || start >= cells || !free.test(start)) return;
        origin = start;
        available = free;
        std::array<int, 2 * cells> queue{};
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
                    if (!clearCorner(at, next)) continue;
                    const int index = next + (used || !free.test(next) ? cells : 0);
                    if (cost[index] >= 0) continue;
                    cost[index] = steps + 1;
                    queue[tail++] = index;
                }
            }
        }
    }
};

} // namespace battle_movement
