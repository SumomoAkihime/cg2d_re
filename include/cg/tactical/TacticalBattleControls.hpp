#pragma once

#include "cg/tactical/TacticalBattle.hpp"
#include "cg/tactical/TacticalControl.hpp"

#include <array>

namespace cg::tactical {

inline constexpr int kPartyHeight = 100;
inline constexpr int kPartyColumns = 5;

struct Highlight {
    std::bitset<kBoardCells> movement, range, area, reviveTargets;
    std::array<std::bitset<kBoardCells>, 4> linkRanges;
    std::bitset<kBoardCells> linkHover, linkCommon;
    std::bitset<kBattleSlots> linkTargets;
    std::vector<int> linkMembers, linkVictims;
    std::wstring linkHint;
    std::bitset<kBoardCells> centeredRow, returnRisk, targetCells, affected;
    std::bitset<kBoardCells> craftCore; // 箭雨的高威力内圈，不扩大受击范围。
    std::bitset<kBattleSlots> craftSupport; // 选择出手位置时的支援候选，不是结算结果。
    std::bitset<kBoardCells> guaranteed, possible; // 确定选中与随机候选，均不预判闪避。
    int shotsMin = 0, shotsMax = 0;
    int minimumVolleyTargets = -1; // 多弹技能覆盖的不同敌人数，独立于弹数和具体副目标。
    bool earlyWarning = false;
    int resonanceElement = 0; // 当前操作角色收到的预测系别，1 地、2 水、3 火、4 风、5 时、6 空、7 幻。
    std::vector<int> path;
    int hoverCell = -1;
    int areaCenter = -1;
    int targetUnit = -1;
    int originCell = -1;
    int firstStrikeCell = -1;
    int linkedCell = -1;
    bool friendly = false;
    bool ground = false;
    bool centeredOnUnit = false;
    float circleRadius = -1.0f;
    int beamWidth = 0;
    bool speciesThreat = false; // 仅在未选招的悬停检查中使用，不改变发令候选。
    bool mobileVolley = false; // 仅服务端提供弹数预览时显示出手格。
};

struct ActionChoice {
    Kind kind = Kind::Attack;
    int tech = 0;
    std::uint64_t key = 0;
    int bagPage = -1;
    int petOut = -1;
    int stepTarget = -1; // 可选击后移动阶段保留第一步锁定的战斗位。

    bool operator==(const ActionChoice&) const = default;
};

struct SkillMenuEntry {
    ActionChoice choice;
    int group = -1;

};

struct ControlBounds {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    bool Contains(int x, int y) const
    {
        return x >= left && x < right && y >= top && y < bottom;
    }

    bool Overlaps(const ControlBounds& rect) const
    {
        return left < right && top < bottom
            && left < rect.right && right > rect.left && top < rect.bottom && bottom > rect.top;
    }
};

struct PartyCardTarget {
    ControlBounds bounds;
    int unit = -1;
};

inline constexpr int kVisibleTimelineNodes = 5;

struct TimelineNodeTarget {
    ControlBounds bounds;
    int unit = -1;
    int ordinal = -1;
    AtBonusKind bonus = AtBonusKind::None;
};

enum class BattleHudAction { Automation, Tactics, Commands, Camera, Chat };

struct BattleHudButton {
    BattleHudAction action;
    ControlBounds bounds;
    std::wstring_view label;
    bool enabled;
    bool hovered;
    bool focused;
    bool pressed;
};

struct MercenaryAutoState;
struct ControlsState {
    std::shared_ptr<MercenaryAutoState> mercenaryAuto;
    Highlight highlight;
    std::optional<ActionChoice> selection;
    std::optional<ActionChoice> hoveredAction;
    std::optional<Kind> optionMenu;
    std::optional<Kind> retryMenu;
    std::uint64_t lease = 0;
    std::uint64_t wave = 0;
    std::uint64_t sequence = 0;
    std::uint64_t modeEpoch = 0;
    std::uint64_t controllerId = 0;
    // 选择、悬停与菜单只在这一来源身份及上方回合键有效。
    std::optional<ControlIdentity> commandIdentity;
    int active = -1;
    bool centralized = false;
    SkillMenu skillMenu = SkillMenu::Crafts;
    int magicSchool = kAllMagicSchools;
    int commandFocus = 0;
    bool optionReturnToCrafts = false;
    int skillGroup = -1;
    int skillScroll = 0;
    int skillHover = -1;
    int skillFocus = 0;
    int skillDetailScroll = 0;
    int skillParentScroll = 0;
    int skillParentFocus = 0;
    int menuPointerX = -1, menuPointerY = -1;
    bool menuKeyboardFocus = false;
    struct PendingPet {
        ActionChoice choice;
        std::uint64_t revision;
        int cell;
    };
    std::optional<PendingPet> petPreview;
    int gamepadAimCell = -1;
    int gamepadAimUnit = -1;
    int gamepadOptionSlot = -1;
    int gamepadPartyId = -1;
    int gamepadPointerX = -1, gamepadPointerY = -1;
    bool gamepadPointerMode = false;
    bool gamepadAimValid = false;
    bool gamepadAimStarted = false;
    bool gamepadQuickAim = false;
    std::vector<SkillMenuEntry> skillRows;
    int timelineScroll = 0;
    int timelinePinnedRow = -1;
    ControlBounds timeline;
    ControlBounds timelineHeading;
    ControlBounds timelineDetail;
    std::array<TimelineNodeTarget, kVisibleTimelineNodes> timelineNodes;
    std::array<PartyCardTarget, 2 * kPartyColumns> partyCards;
    ControlBounds statusDetail; // 仅可滚动的详情占用输入，普通悬浮卡不拦截战场。
    ControlBounds statusPlacement; // Keep the target card stable beside the same actor.
    ControlBounds statusSubject;
    int statusUnit = -1;
    int inspectedAlly = -1; // 非本机成员只显示服务器下发的战斗信息。
    int statusScroll = 0;
    int inspectCell = -1;
    ControlBounds returnToController;
    ControlBounds swapConsent;
    std::array<ControlBounds, 2> linkConsent;
    std::vector<int> linkMembers;
    int linkTarget = -1, linkCell = -1;
    std::uint64_t linkRevision = 0;
    ControlBounds linkPanel, linkConfirm, linkBack;
    ControlBounds skipPetTrait;
    int gamepadTimelineRow = -1; // 0 是当前行动，后续按 AT 顺序排列。
    int gamepadEnemy = -1;
    std::wstring gamepadNotice;
    std::uint64_t gamepadNoticeUntil = 0;
    int timerSecond = 10;
    std::optional<BattleHudAction> hudHovered, hudPressed, hudFocus, hudActivated;
    std::wstring_view hudPressedLabel;
    std::uint64_t hudPressUntil = 0;
    bool pointerCaptured = false;
    bool ready = false;
    bool commands = false;
    bool commandsCollapsed = false; // 仅当前行动，和子菜单、选目标暂时隐藏指令窗分开。
    bool commandsOnLeft = false; // 指令窗位于行动者左侧时，边框指针朝右。
    int commandPointerY = 0; // 贴近上下边界时，指针沿侧边跟随行动者。
    bool skills = false;

    bool ShowCommandToggle() const noexcept
    {
        return ready && (commands || commandsCollapsed) && !skills && !optionMenu && !selection;
    }
};

void UpdateControls(session::ClientSession& session, bool ready, int hoverCell);
void DrawControls(session::ClientSession& session, const Snapshot& visual, const Snapshot& schedule);
void ResetControls(session::ClientSession& session);
bool HandleGamepadTacticalMenuKey(session::ClientSession& session, int key);
bool HandleGamepadBattleNavigation(session::ClientSession& session, int dx, int dy,
    int cycle, bool confirm, bool pointerMoved);
bool GamepadBattleShouldersNavigate(session::ClientSession& session);

enum class GamepadBattleShortcut { Timeline, Enemy, Character, Pet, ToggleCommands, ReturnToController, MercenaryTactics };
void UseGamepadBattleShortcut(session::ClientSession& session, GamepadBattleShortcut shortcut);
void UseGamepadSkillSlot(session::ClientSession& session, int slot);
bool NavigateGamepadInspection(session::ClientSession& session, int dx, int dy, int cycle, bool dismiss);
void EndGamepadInspection(session::ClientSession& session) noexcept;
int TacticalPartyTop() noexcept;
int TacticalPartyBottom() noexcept;
int TacticalBoardBottom(session::ClientSession& session) noexcept;
ControlBounds BattleHudBounds(BattleHudAction action) noexcept;
std::array<BattleHudButton, 5> BattleHudButtons(session::ClientSession& session);
bool ToggleBattleHudFocus(session::ClientSession& session);
bool NavigateBattleHud(session::ClientSession& session, int vertical, bool confirm, bool cancel);
ControlBounds MercenaryTacticsBounds() noexcept;
bool MercenaryTacticsOpen(const ControlsState& controls);
bool NavigateMercenaryTactics(session::ClientSession& session, int dx, int dy, int cycle,
    bool apply, bool cancel, bool stop, bool pause);
void RecordTacticalAction(BattleSession& battle, const Snapshot& next);
void MarkTacticalManualInput(session::ClientSession& session);
bool HandleRejectedTacticalAutomation(session::ClientSession& source, std::string_view reason, bool correlated);
ControlBounds ResetCameraBounds() noexcept;
bool ControlsObscure(session::ClientSession& session, int left, int top, int right, int bottom);
bool ControlsCover(session::ClientSession& session, int x, int y);
bool ControlsBlockWheel(session::ClientSession& session, int x, int y);
ControlBounds BattleUnitScreenBounds(session::ClientSession& session, const Unit& unit);
ControlBounds BattleUnitSpriteBounds(session::ClientSession& session, const Unit& unit);
const Unit* BattleUnitAtPoint(session::ClientSession& session, const Snapshot& state, int x, int y,
    const std::bitset<kBattleSlots>& candidates, int fallbackCell);
const Highlight& CurrentHighlight(session::ClientSession& session);
bool IsTargeting(session::ClientSession& session);
std::bitset<kBoardCells> TacticalAreaCells(const Area& area, int origin, int target, int reach,
    int lockedDirection = -1, int legacyRadius = 0);
float TacticalCircleRadius(const Area& area, int legacyRadius = -1);
std::array<int, 2> PiercingFistTargets(const Snapshot& state, const Unit& actor, int target, int reach,
    std::bitset<kBoardCells>* path = nullptr);
bool ReliefBladeHasTarget(const Snapshot& state, const Unit& center);
bool ValidNewCraftChoice(const Snapshot& state, const Unit& actor, const Skill& skill, int target, std::uint64_t key);
const Cast* EarlyWarningCast(const Snapshot& state, const Unit& actor, const Unit& enemy);
bool HasOtherCraftAlly(const Snapshot& state, const Unit& actor, const Skill& skill);

// 原版指令窗口和技能窗口通过这些入口读取并提交当前回合。
session::ClientSession* CommandSession(session::ClientSession& session);
const Unit* CommandUnit(session::ClientSession& session);
bool ActionAvailable(session::ClientSession& session, ActionChoice choice);
bool CommandFrameReady(session::ClientSession& session);
bool InputClockRunning(const BattleSession& battle);
// 查询和提交共享目标判定。结果只描述客户端当前预览，不预言服务端结算。
struct ActionPreview {
    enum class Target { None, Mode, Cell, Unit };
    Target type = Target::None;
    std::vector<int> targets;
    std::optional<Highlight> detail;
};
ActionPreview PreviewControlAction(session::ClientSession& session, ActionChoice choice, std::optional<int> focus);
int CommandRemainingMs(const BattleSession& battle);
bool SubmitControlAction(session::ClientSession& session, ActionChoice choice, int target);

enum class MenuAction { Commands, Skills, Crafts, Magic, Back, Attack, Move, Skill, Items, Pets };
enum class MenuActionResult { Applied, NotReady, Unavailable, AutomaticTarget };
// 沿当前原窗口状态打开菜单或进入手选目标，不提交行动。
MenuActionResult ApplyMenuAction(session::ClientSession& session, MenuAction action, int tech = 0);
void ChooseAction(session::ClientSession& session, ActionChoice choice);
void ConfirmPetOption(session::ClientSession& session);
bool PetOptionConfirmsPreview(const ControlsState& controls, const PetOption& pet) noexcept;
void ToggleSkills(session::ClientSession& session, SkillMenu menu = SkillMenu::Crafts);
void BackFromSkills(session::ClientSession& session);
bool OptionMenuAvailable(session::ClientSession& session, Kind kind);
void ToggleOptionMenu(session::ClientSession& session, Kind kind);
const ItemOption* ItemForSlot(session::ClientSession& session, int slot);
void CyclePetReceiver(session::ClientSession& session, int direction);
const PetOption* PetForSlot(session::ClientSession& session, int slot);
void HoverOption(session::ClientSession& session, ActionChoice choice);
std::wstring SkillCostText(session::ClientSession& session, const Skill& skill, bool showUnknown = false);
std::wstring ActionUnavailableReason(session::ClientSession& session, ActionChoice choice);
// 与棋盘选择共用ReadSelection及服务端Forecast覆盖，不另猜技能范围。
std::wstring ActionScopeText(session::ClientSession& session, ActionChoice choice);

} // namespace cg::tactical
