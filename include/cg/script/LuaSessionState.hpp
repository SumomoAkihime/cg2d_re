#pragma once

#include <array>
#include <memory>
#include <vector>

struct lua_State;

namespace cg::script {

struct LuaPacketEventState;
struct LuaSessionBridgeState;
struct LuaEventRegistration;
namespace copilot_detail { struct CopilotState; }

// Copilot实际规划状态在原实现构造/析构，会话只持稳定的不透明owner。
struct CopilotRuntimeState {
    CopilotRuntimeState();
    ~CopilotRuntimeState();
    CopilotRuntimeState(const CopilotRuntimeState&) = delete;
    CopilotRuntimeState& operator=(const CopilotRuntimeState&) = delete;
    CopilotRuntimeState(CopilotRuntimeState&&) = delete;
    CopilotRuntimeState& operator=(CopilotRuntimeState&&) = delete;
    std::unique_ptr<copilot_detail::CopilotState> data;
};

namespace autobattle_detail {

enum B_ACTION {
    B_ACTION_SKILL,
    B_ACTION_ITEM,
    B_ACTION_ATTACK,
    B_ACTION_DEF,
    B_ACTION_ESCAPE,
    B_ACTION_MOVE,
    B_ACTION_PET,
    B_ACTION_NONE,
    B_ACTION_EQUIP,
    B_ACTION_REBIRTH,
    B_ACTION_PET_SKILL,
};

struct Action {
    B_ACTION type;
    int skillId;
    int target;
    int techId;
    int itemId;
};

struct AutoBattleContext {
    Action actionSet[2];
    Action action[2];
    Action actionNew[2];
};

enum AutoBattleCheckbox {
    CHK_TYPE_SIMPLE,
    CHK_TYPE_LUA,
    CHK_REC_ITEM,
    CHK_REC_SKILL,
    CHK_STOP_LV1,
    CHK_STOP_BOSS,
    CHK_STOP_BAG_FULL,
    CHK_STOP_LOST_PARTY,
    CHK_STOP_DEATH,
    CHK_TARGET_AUTO,
    CHK_TARGET_LAST,
    CHK_SKILL_LV_AUTO,
    CHK_SKILL_LV_LAST,
    CHK_MAX,
};

// 自动战斗面板的选项、启停与鼠标拖动状态，由所属会话的窗口回调读写。
struct AutoBattlePanelState {
    std::array<char, CHK_MAX> checkboxValues {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1};
    bool clicked = false;
    short lastX = 0;
    short lastY = 0;
    int simpleMode = 1;
    bool enabled = false;
};

} // namespace autobattle_detail

struct LuaMouseWheelEvent {
    int x;
    int y;
    int delta;
};

// 每账号会话共用一套 Lua VM；UI、自动战斗及其回调在关闭前统一释放。
struct LuaSessionState {
    CopilotRuntimeState copilot {};
    lua_State* state = nullptr;
    bool shuttingDown = false;
    std::int32_t reloadScene = -1; // 上一次执行过 reload 的场景，避免同一场景每帧重复重建。
    std::vector<LuaMouseWheelEvent> pendingMouseWheels; // 保存消息发生时的游戏坐标，主循环逐条派发。
    std::shared_ptr<LuaPacketEventState> packetEvents;
    std::shared_ptr<LuaSessionBridgeState> sessionBridge;
    std::shared_ptr<LuaEventRegistration> autoBattleEvent;
    autobattle_detail::AutoBattleContext autoBattleContext {}; // 两条旧动作及本轮新动作。
    int autoBattleActionCount = 0; // 本轮已发送的动作数。
    bool autoBattleRequireAction = false; // 收齐两条后等待采纳。
    bool autoBattleActionSetup = false; // 上轮动作可用于自动发送。
    autobattle_detail::AutoBattlePanelState autoBattlePanel {};
};

} // namespace cg::script
