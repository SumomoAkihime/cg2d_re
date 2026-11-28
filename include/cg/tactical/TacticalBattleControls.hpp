#pragma once

#include "cg/tactical/TacticalBattle.hpp"

namespace cg::tactical {

inline constexpr int kTimelineWidth = 92;
inline constexpr int kPartyHeight = 100;

struct Highlight {
    std::bitset<kBoardCells> movement, range, area;
    std::vector<int> path;
    int hoverCell = -1;
    int targetUnit = -1;
    int originCell = -1;
    bool friendly = false;
    bool ground = false;
    float circleRadius = -1.0f;
};

struct ActionChoice {
    Kind kind = Kind::Attack;
    int tech = 0;
};

struct ControlsState {
    Highlight highlight;
    std::optional<ActionChoice> selection;
    std::optional<ActionChoice> hoveredAction;
    std::uint64_t lease = 0;
    std::uint64_t sequence = 0;
    int active = -1;
    int skillGroup = -1;
    int skillScroll = 0;
    int skillHover = -1;
    std::vector<int> skillRows;
    int timelineScroll = 0;
    int timerSecond = 10;
    bool pointerCaptured = false;
    bool ready = false;
    bool commands = false;
    bool skills = false;
};

void UpdateControls(session::ClientSession& session, bool ready, int hoverCell);
void DrawControls(session::ClientSession& session, const Snapshot& visual);
void ResetControls(session::ClientSession& session);
bool ControlsCover(session::ClientSession& session, int x, int y);
const Highlight& CurrentHighlight(session::ClientSession& session);
bool IsTargeting(session::ClientSession& session);
std::bitset<kBoardCells> TacticalAreaCells(const Area& area, int origin, int target, int reach,
    int lockedDirection = -1, int legacyRadius = 0);
float TacticalCircleRadius(const Area& area, int legacyRadius = -1);

// 原版指令窗口和技能窗口通过这些入口读取并提交当前回合。
const Unit* CommandUnit(session::ClientSession& session);
bool ActionAvailable(session::ClientSession& session, ActionChoice choice);
void ChooseAction(session::ClientSession& session, ActionChoice choice);
void ToggleSkills(session::ClientSession& session);
void BackFromSkills(session::ClientSession& session);
std::wstring SkillCostText(session::ClientSession& session, const Skill& skill);

} // namespace cg::tactical
