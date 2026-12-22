#pragma once

#include "cg/ui/NativeWindowRuntimeState.hpp"
#include "cg/platform/LegacyMouse.hpp"
#include "cg/platform/KeyState.hpp"
#include "cg/platform/ImeRuntimeState.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cg::input { class InputContext; }
namespace cg::session { class ClientSession; }

namespace cg::ui {

struct WindowExtension;

// 控件跨回调身份；实例代次和创建序号防止同 ID 新对象冒充旧对象。
struct WindowElementRef {
    int winId = -1;
    std::uint32_t generation = 0;
    std::uint32_t elementId = 0;
    std::uint64_t creationSerial = 0;
    session::ClientSession* ownerSession = nullptr;
};

// 控件拖动捕获只保存身份，窗口/控件的实际寿命仍由 UI 实例管理。
struct ElementPointerDragState {
    int windowId = -1;
    std::uint32_t generation = 0;
    std::uint32_t elementId = 0;
    std::uint64_t creationSerial = 0;
    int lastX = 0;
    int lastY = 0;
    bool moved = false;
    bool startedThisFrame = false;
};

// 扩展窗口的活动注册、排序和焦点只在所属会话内有效。
struct ExtensionWindowState {
    std::uint64_t orderSequence = 0;
    std::int32_t focusedWindow = -1;
    std::int32_t dragOwner = -1;
    std::vector<std::shared_ptr<WindowExtension>> windows;
    std::unordered_map<int, std::uint64_t> windowOrder;
    std::vector<std::pair<int, std::uint32_t>> pendingWindowOpens;
};

struct TacticalHudState {
    bool active = false;
    bool chatExpanded = false;
    int battlePetRow = -1; // 仅在点击己方出战宠物后显示战斗中的原生明细。
    int mapPetRow = -1;
    bool mapPetAttributes = false;
    bool mapPlayerPageOpen = false; // 进战前已打开的角色资料页不随战斗 HUD 回收。
    bool hideMapProfile = false; // 从地图带入的状态页，点选队伍卡后再显示。
    bool mapChatFocused = false;
    int mapChatPanelVisible = 0;
    int mapChatLogSuppressed = 0;
    WindowElementRef mapInput {};
    int mapFocusWindow = -1;
    std::uint32_t mapFocusGeneration = 0;
    WindowElementRef inputBeforeChat {};
    int chatWindow = -1;
    std::uint32_t chatGeneration = 0;
    int chatOriginalY = 0;
    std::array<std::int32_t, 4> hintBounds {};
    int hintMouseX = -1;
    int hintMouseY = -1;
};

// 原生/扩展窗口、输入选择、Lua 场景通知及输入编码诊断的会话帧状态。
struct UiFrameRuntimeState {
    platform::MouseRuntimeState mouse {};
    int mouseWheelDelta = 0; // 扩展UI/Lua共用的本会话滚轮增量，与原鼠标尾字段独立。
    std::uint8_t keyStates[platform::LegacyKeyStateCount] {}; // 原73EFF8完整U8键态数组。
    platform::ImeRuntimeState ime {};
    NativeWindowRuntimeState native {};
    input::InputRuntimeState inputState {};
    std::uint32_t windowHasFocus = 0; // 原0xCA0AB4，元素派发成功后占用，独立于焦点窗口ID。
    std::int32_t nativeWindowCount = 0; // 原0xCC4844，原生帧发布的窗口数量。
    std::wstring hoverText; // 原0xD68AE8，同会话各提示来源共用的正文。
    std::wstring itemHoverText; // 道具来源发布最终hoverText快照；普通提示同帧覆盖后不继承颜色解析。
    std::int32_t inputAndHoverSuppressed = 0; // 原D460C8，输入说明与悬停共用门禁。
    std::uint32_t hoverColorIndex = 0; // 原D6978C，同会话悬停配色的逐帧相位。
    std::int32_t hoveredGraphicPendingIndex = 0; // 原D6976C，原队列图形命中索引，跨帧消费。
    std::int32_t hoveredTextPendingIndex = 0; // 原D68BEC，原队列文字命中索引。
    std::uint32_t hoverFramePaletteIndex = 0; // 原D69768，悬停框颜色，完整W32/低W8共用。
    ExtensionWindowState extension {};
    TacticalHudState tacticalHud {};
    ElementPointerDragState pointerDrag {};
    bool pointerDragReserved = false; // 含松开/取消的当前帧，防止事件穿透。
    WindowElementRef focusedInput {};
    std::int32_t lastScene = -1;
    std::int32_t lastSceneState = -1;
    input::InputContext* reportedContext = nullptr;
    std::wstring reportedText;
    bool reportedFailure = false;
};

} // namespace cg::ui
