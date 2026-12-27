#pragma once

#include "cg/tactical/TacticalBattle.hpp"

#include <algorithm>
#include <format>
#include <tuple>

namespace cg::tactical::link {

using Cells = std::bitset<kBoardCells>;

inline int Cost(int index) { return 20 + 10 * index; }
inline int Scale(int index) { return 100 + 10 * index; }

inline Cells Range(const Unit& unit)
{
    Cells result;
    if (!EligibleRecipient(unit, false) || unit.cell < 0 || unit.range <= 0) return result;
    for (int cell = 0; cell < kBoardCells; ++cell) {
        if (FootprintDistance(unit.cell, unit.size, cell, 1) <= unit.range) result.set(cell);
    }
    return result;
}

struct Evaluation {
    Cells common;
    std::bitset<kBattleSlots> targets;
    std::wstring error;
    bool Valid() const { return error.empty(); }
};

inline std::wstring MemberIssue(const Unit& actor, const Unit& unit, int index, int size)
{
    if (unit.enemy || !EligibleRecipient(unit, false)) return L"该成员已离场或倒地";
    if (IsBattleCharacter(unit) != IsBattleCharacter(actor)) return L"人物和宠物需分别连携";
    if (unit.linkState == 3) return unit.name + L"尚未授权连携";
    if (unit.linkState == 2) return unit.name + L"须等到下次自身行动";
    if (unit.linkLearned < 2) return unit.name + L"未学习连携，可在战棋编队中训练";
    if (unit.linkLearned < size) return std::format(L"{}只学会了 {} 人连携", unit.name, unit.linkLearned);
    if (LinkRankLimit(unit.linkRank) < size) {
        const auto rank = size == 4 ? L"大师" : size == 3 ? L"王宫" : L"见习";
        return std::format(L"{}{}未达到{}", unit.name, IsBattleCharacter(unit) ? L"" : L"的主人", rank);
    }
    if (unit.linkState != 0 || !unit.maxCp || unit.range <= 0) return unit.name + L"当前无法参与连携";
    if (unit.cp < Cost(index)) return std::format(L"{}还差 {} CP", unit.name, Cost(index) - unit.cp);
    return {};
}

// 所有出手者必须能打到同一格，不能只对多格目标的战位号求交集。
inline Evaluation Check(const Snapshot& state, const std::vector<int>& members)
{
    Evaluation result;
    const auto* actor = FindUnit(state, state.active);
    if (!state.linkEnabled || !actor || members.empty() || members.size() > 4
        || members.front() != actor->id || !state.traitChoices.empty()) {
        result.error = L"当前不能发起连携";
        return result;
    }
    std::bitset<kBattleSlots> seen;
    result.common.set();
    const int size = std::max(2, static_cast<int>(members.size()));
    for (int i = 0; i < static_cast<int>(members.size()); ++i) {
        const auto* unit = FindUnit(state, members[i]);
        if (!unit || seen.test(unit->id)) {
            result.error = L"成员缺失或重复";
            return result;
        }
        seen.set(unit->id);
        result.common &= Range(*unit);
        if (result.error.empty()) result.error = MemberIssue(*actor, *unit, i, size);
    }
    for (const auto& unit : state.units) {
        if (unit.enemy && EligibleRecipient(unit, false) && (result.common & Footprint(unit)).any())
            result.targets.set(unit.id);
    }
    if (result.targets.none() && result.error.empty()) result.error = L"没有能一起打到的敌人";
    return result;
}

inline std::wstring StartIssue(const Snapshot& state)
{
    const auto solo = Check(state, {state.active});
    if (!solo.Valid()) return solo.error;
    const auto* actor = FindUnit(state, state.active);
    std::wstring reason;
    for (const auto& unit : state.units) {
        if (unit.id == actor->id || unit.enemy || !EligibleRecipient(unit, false)
            || IsBattleCharacter(*actor) != IsBattleCharacter(unit)) continue;
        const auto pair = Check(state, {actor->id, unit.id});
        if (pair.Valid()) return {};
        if (reason.empty() || pair.targets.any()) reason = pair.error;
    }
    if (!reason.empty()) return reason;
    return IsBattleCharacter(*actor) ? L"场上没有可邀请的人物" : L"场上没有可邀请的宠物";
}

inline int AimCell(const Unit& actor, const Unit& target, const Cells& common, int preferred)
{
    const auto cells = Footprint(target) & common;
    if (preferred >= 0 && preferred < kBoardCells && cells.test(preferred)) return preferred;
    auto best = std::pair{kBoardCells, -1};
    for (int cell = 0; cell < kBoardCells; ++cell) {
        if (cells.test(cell))
            best = std::min(best, std::pair{FootprintDistance(actor.cell, actor.size, cell, 1), cell});
    }
    return best.second;
}

} // namespace cg::tactical::link
