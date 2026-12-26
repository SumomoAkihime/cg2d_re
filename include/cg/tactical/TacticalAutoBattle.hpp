#pragma once

#include "cg/tactical/TacticalBattleControls.hpp"

#include <functional>

namespace cg::tactical {

// 只在当前显示页分派。权限仍由 ResolveControl 与 CommandSession 决定。
bool AutoBattlePointer(session::ClientSession& session, bool blocked);
bool AutoBattleOverlaps(session::ClientSession& session, const ControlBounds& rect);
void UpdateAutoBattle(session::ClientSession& session, bool typing);
void DrawAutoBattle(session::ClientSession& session);
void AutoBattleManual(session::ClientSession& session, bool external = false);
bool TakeOverAutoBattleWithGamepad(session::ClientSession& session);
void AutoBattleSwitched() noexcept;
void AutoBattleEnded(session::ClientSession& session, bool normal) noexcept;
void AutoBattleRejected(session::ClientSession& session) noexcept;

// 同一个技能的候选共享一次寻路。回调中的高亮仅在当前调用期间有效。
void VisitActionTargets(session::ClientSession& session, ActionChoice choice,
    const std::function<void(int, const Highlight&)>& visit);

} // namespace cg::tactical
