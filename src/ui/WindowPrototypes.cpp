#include "cg/session/ClientSession.hpp"
#include "WindowPrototypeDependencies.hpp"
#include "cg/text/Encoding.hpp"
#include <string>
#include "cg/input/Input.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/ui/WindowRuntime.hpp"
#include "cg/ui/WindowResolutionLayout.hpp"
#include "../world/BattleState.hpp"
#include "WindowExtension.hpp"
#include <algorithm>
#include <filesystem>
#include <array>
#include <cstdlib>

namespace cg::tactical {
std::int32_t DrawFieldTactics(ui::WindowInstance&, std::int32_t);
std::int32_t UpdateFieldTactics(ui::WindowInstance&, std::int32_t);
std::int32_t ReleaseFieldTactics(ui::WindowInstance&, std::int32_t);
}

namespace cg::ui {

namespace {
std::uint64_t PopupPositionKey(const std::int32_t id, const std::uint32_t variant)
{
    const int normalizedId = id == WindowId_Dialog ? WindowId_DialogCreate : id;
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(normalizedId)) << 32) | variant;
}

void ClampPopupCoordinates(const std::int32_t width, const std::int32_t height,
    std::int32_t& x, std::int32_t& y)
{
    const int canvasWidth = platform::gWindowWidth, canvasHeight = platform::gWindowHeight;
    if (canvasWidth <= 0 || canvasHeight <= 0) return;
    // Preserve the whole popup when it fits; otherwise keep its title and close button reachable.
    const int maximumX = width <= canvasWidth ? canvasWidth - width : std::min(0, canvasWidth - width + 27);
    x = std::clamp(x, std::min(0, canvasWidth - width), maximumX);
    y = std::clamp(y, 0, std::max(0, canvasHeight - std::min(height, 35)));
    if (height <= canvasHeight) y = std::min(y, canvasHeight - height);
}
}

bool WindowRuntime_HasPopupPosition(session::ClientSession& session, const std::int32_t id,
    const std::uint32_t variant)
{
    return session.UiFrame().native.popupPositions.contains(PopupPositionKey(id, variant));
}

bool WindowRuntime_ResolvePopupPosition(session::ClientSession& session, const std::int32_t id,
    const std::uint32_t variant, const std::int32_t width, const std::int32_t height,
    std::int32_t& x, std::int32_t& y)
{
    const auto& positions = session.UiFrame().native.popupPositions;
    const auto found = positions.find(PopupPositionKey(id, variant));
    if (found != positions.end()) { x = found->second[0]; y = found->second[1]; }
    ClampPopupCoordinates(width, height, x, y);
    return found != positions.end();
}

void WindowRuntime_ClampPopupPosition(WindowInstance& window)
{
    ClampPopupCoordinates(window.width, window.height, window.x, window.y);
}

void WindowRuntime_RememberPopupPosition(WindowInstance& window)
{
    if (!window.popupPositionBound || !window.ownerSession) return;
    WindowRuntime_ClampPopupPosition(window);
    window.ownerSession->UiFrame().native.popupPositions[PopupPositionKey(window.id, window.popupPositionVariant)] =
        {window.x, window.y, window.width, window.height};
}

bool WindowRuntime_UsePopupPosition(WindowInstance& window, const std::uint32_t variant)
{
    if (window.popupPositionBound && window.popupPositionVariant == variant) {
        WindowRuntime_ClampPopupPosition(window);
        return WindowRuntime_HasPopupPosition(*window.ownerSession, window.id, variant);
    }
    WindowRuntime_RememberPopupPosition(window);
    window.popupPositionVariant = variant;
    window.popupPositionBound = true;
    return WindowRuntime_ResolvePopupPosition(*window.ownerSession, window.id, variant,
        window.width, window.height, window.x, window.y);
}

// R02：原640×480窗口矩形；在任何原型坐标被适配前一次性取样。
struct WindowLayoutBounds {
    std::int32_t x;
    std::int32_t y;
    std::int32_t width;
    std::int32_t height;
};

static const auto& GetOriginalWindowBounds()
{
    static const auto bounds = [] {
        std::array<WindowLayoutBounds, detail::kWindowCount> original {};
        for (std::size_t index = 0; index < original.size(); ++index) {
            const auto& prototype = *detail::gWindowPrototypes57C130[index];
            original[index] = {prototype.defaultX, prototype.defaultY, prototype.width, prototype.height};
            if (index == WindowId_Chat) {
                // 聊天原型宽640是占位值；共享宽度尚未初始化，按原默认12单位取267。
                original[index].width = 12 * 12 + 123;
            }
        }
        return original;
    }();
    return bounds;
}

static bool IsWindowNearOriginalCenter(
    const std::int32_t x, const std::int32_t y,
    const std::int32_t width, const std::int32_t height)
{
    const std::int32_t doubledOffsetX = 2 * x + width - 640;
    const std::int32_t doubledOffsetY = 2 * y + height - 480;
    return doubledOffsetX >= -100 && doubledOffsetX <= 100
        && doubledOffsetY >= -100 && doubledOffsetY <= 100;
}

std::int32_t AdaptWindowAxisPosition(
    const std::int32_t position, const std::int32_t size,
    const std::int32_t baseSize, const std::int32_t targetSize)
{
    if (targetSize == 0 || targetSize == baseSize) {
        return position;
    }
    if (std::abs(position) > std::abs(baseSize - position - size)) {
        return position + targetSize - baseSize;
    }
    return position;
}

void AdaptWindowPosition(
    std::int32_t& x, std::int32_t& y, const std::int32_t width, const std::int32_t height)
{
    if (IsWindowNearOriginalCenter(x, y, width, height)) {
        x = (platform::gWindowWidth - width) / 2;
        y = (platform::gWindowHeight - height) / 2;
    } else {
        x = AdaptWindowAxisPosition(x, width, 640, platform::gWindowWidth);
        y = AdaptWindowAxisPosition(y, height, 480, platform::gWindowHeight);
    }
}

void AdaptWindowPosition(
    std::int16_t& x, std::int16_t& y, const std::int32_t width, const std::int32_t height)
{
    std::int32_t positionX = x;
    std::int32_t positionY = y;
    AdaptWindowPosition(positionX, positionY, width, height);
    x = static_cast<std::int16_t>(positionX);
    y = static_cast<std::int16_t>(positionY);
}

bool CenterPopupWindowPosition(const std::int32_t id,
    const std::int32_t width, const std::int32_t height,
    std::int32_t& x, std::int32_t& y)
{
    const auto& original = GetOriginalWindowBounds()[id];
    if (!IsWindowNearOriginalCenter(original.x, original.y, original.width, original.height)) {
        return false;
    }
    const std::int32_t adaptedX = (platform::gWindowWidth - width) / 2;
    const std::int32_t adaptedY = (platform::gWindowHeight - height) / 2;
    // 以适配后的位置比较当前位置；任一轴超出容差时保留整个窗口的位置。
    const std::int64_t offsetX = static_cast<std::int64_t>(x) - adaptedX;
    const std::int64_t offsetY = static_cast<std::int64_t>(y) - adaptedY;
    if (offsetX < -10 || offsetX > 10 || offsetY < -10 || offsetY > 10) {
        return false;
    }
    x = adaptedX;
    y = adaptedY;
    return true;
}

static bool WasNearCanvasCenter(const std::int32_t x, const std::int32_t y,
    const std::int32_t width, const std::int32_t height,
    const std::int32_t canvasWidth, const std::int32_t canvasHeight)
{
    const std::int64_t dx = 2LL * x + width - canvasWidth;
    const std::int64_t dy = 2LL * y + height - canvasHeight;
    return dx >= -100 && dx <= 100 && dy >= -100 && dy <= 100;
}

static std::int32_t ReflowAxis(const std::int32_t position, const std::int32_t size,
    const std::int32_t oldExtent, const std::int32_t newExtent)
{
    const std::int32_t rightGap = oldExtent - position - size;
    std::int32_t result = std::abs(position) > std::abs(rightGap)
        ? position + newExtent - oldExtent : position;

    // 窗口大于画布时保留可操作的边缘。
    const std::int32_t visible = std::min(size, 48);
    const std::int32_t minimum = std::min(0, visible - size);
    const std::int32_t maximum = std::max(0, newExtent - visible);
    return std::clamp(result, minimum, maximum);
}

static void ReflowPosition(std::int32_t& x, std::int32_t& y,
    const std::int32_t width, const std::int32_t height,
    const std::int32_t oldWidth, const std::int32_t oldHeight,
    const std::int32_t newWidth, const std::int32_t newHeight)
{
    if (oldWidth <= 0 || oldHeight <= 0 || newWidth <= 0 || newHeight <= 0) return;
    if (WasNearCanvasCenter(x, y, width, height, oldWidth, oldHeight)) {
        x = (newWidth - width) / 2;
        y = (newHeight - height) / 2;
    } else {
        x = ReflowAxis(x, width, oldWidth, newWidth);
        y = ReflowAxis(y, height, oldHeight, newHeight);
    }
    // 普通窗口完全收回画布，超大窗口保留可拖动的标题。
    if (width <= newWidth) x = std::clamp(x, 0, newWidth - width);
    if (height <= newHeight) y = std::clamp(y, 0, newHeight - height);
    else y = std::clamp(y, 0, std::max(0, newHeight - 24));
}

void RelayoutAfterResolutionChange(session::ClientSession& session,
    const int oldWidth, const int oldHeight)
{
    const std::int32_t newWidth = platform::gWindowWidth;
    const std::int32_t newHeight = platform::gWindowHeight;
    if (oldWidth <= 0 || oldHeight <= 0 || newWidth <= 0 || newHeight <= 0
        || (oldWidth == newWidth && oldHeight == newHeight)) return;

    auto& native = session.UiFrame().native;
    auto& states = native.states;

    // 保留切换前的角色布局，后续保存归入新尺寸目录。
    if (!native.savedSettingsPath.empty()) {
        detail::WindowRuntime_SaveSettings(session);
        const std::filesystem::path previous(native.savedSettingsPath);
        native.savedSettingsPath = (previous.parent_path().parent_path() /
            (std::to_wstring(newWidth) + L"x" + std::to_wstring(newHeight)) / previous.filename()).wstring();
    }

    for (auto& [key, position] : native.popupPositions) {
        ReflowPosition(position[0], position[1], position[2], position[3],
            oldWidth, oldHeight, newWidth, newHeight);
    }

    const auto& original = GetOriginalWindowBounds();
    for (std::size_t id = 0; id < detail::kWindowCount; ++id) {
        auto& state = states[id];
        WindowInstance* const window = state.window;
        auto& prototype = *detail::gWindowPrototypes57C130[id];
        prototype.defaultX = original[id].x;
        prototype.defaultY = original[id].y;
        AdaptWindowPosition(prototype.defaultX, prototype.defaultY, original[id].width, original[id].height);
        const std::int32_t width = window ? window->width : prototype.width;
        const std::int32_t height = window ? window->height : prototype.height;
        ReflowPosition(state.x, state.y, width, height, oldWidth, oldHeight, newWidth, newHeight);
        if (window) {
            ReflowPosition(window->x, window->y, window->width, window->height,
                oldWidth, oldHeight, newWidth, newHeight);
        }
        if (id < detail::kSavedWindowCount) {
            auto& saved = native.savedData.records[id];
            ReflowPosition(saved.x, saved.y, prototype.width, prototype.height,
                oldWidth, oldHeight, newWidth, newHeight);
        }
        // 快捷栏底图在原生布局中延伸过右边界，按钮位置以适配后的右锚点为准。
        if (id == WindowId_ShortcutBar) {
            state.x = prototype.defaultX;
            if (window) window->x = prototype.defaultX;
            native.savedData.records[id].x = prototype.defaultX;
        }
    }

    for (const auto& extension : session.UiFrame().extension.windows) {
        if (!extension) continue;
        auto& window = extension->window;
        // 个别脚本把暂时隐藏的按钮放在画布左侧或上方。
        if (window.x + window.width <= 0 || window.y + window.height <= 0) continue;
        ReflowPosition(window.x, window.y, window.width, window.height,
            oldWidth, oldHeight, newWidth, newHeight);
        extension->state.x = window.x;
        extension->state.y = window.y;
        if (extension->dragMoving) {
            extension->dragMoveLastX = session.UiFrame().mouse.state
                ? session.UiFrame().mouse.state->mouseX.Peek() : extension->dragMoveLastX;
            extension->dragMoveLastY = session.UiFrame().mouse.state
                ? session.UiFrame().mouse.state->mouseY.Peek() : extension->dragMoveLastY;
        }
    }

    auto& pointerDrag = session.UiFrame().pointerDrag;
    if (pointerDrag.windowId >= 0 && session.UiFrame().mouse.state) {
        pointerDrag.lastX = session.UiFrame().mouse.state->mouseX.Peek();
        pointerDrag.lastY = session.UiFrame().mouse.state->mouseY.Peek();
    }

    cg::world::CenterBattleLayoutToWindow(session);
}

void InitializeWindowLayout(session::ClientSession& session)
{
    const auto& original = GetOriginalWindowBounds();
    for (std::size_t index = 0; index < detail::kWindowCount; ++index) {
        auto& prototype = *detail::gWindowPrototypes57C130[index];
        prototype.defaultX = original[index].x;
        prototype.defaultY = original[index].y;
        AdaptWindowPosition(prototype.defaultX, prototype.defaultY, original[index].width, original[index].height);
        detail::WindowRuntime_States(session)[index].x = prototype.defaultX;
        detail::WindowRuntime_States(session)[index].y = prototype.defaultY;
    }
}

void InitializeSessionWindowLayout(session::ClientSession& session)
{
    auto& states = detail::WindowRuntime_States(session);
    for (std::size_t index = 0; index < detail::kWindowCount; ++index) {
        const auto& prototype = *detail::gWindowPrototypes57C130[index];
        states[index].x = prototype.defaultX;
        states[index].y = prototype.defaultY;
    }
}

namespace detail {

WindowPrototype& WindowRuntime_DialogPrototype(session::ClientSession& session)
{
    auto& native = session.UiFrame().native;
    if (!native.dialogPrototypeInitialized) {
        native.dialogPrototype = gWindowPrototypeDialog;
        native.dialogPrototypeInitialized = true;
    }
    return native.dialogPrototype;
}

const WindowPrototype& WindowRuntime_Prototype(session::ClientSession& session, const std::size_t id)
{
    const WindowPrototype* const prototype = gWindowPrototypes57C130[id];
    if (prototype == &gWindowPrototypeDialog) {
        return WindowRuntime_DialogPrototype(session);
    }
    return *prototype;
}

// 控件载荷、窗口状态、组件表与原型。

WindowGraphicData gWindowGraphic570160 {0x3BA1B, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00570160。

WindowGraphicData gWindowGraphic570190 {0x3B539, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00570190。

WindowTextPrototype gWindowText5701F0 {{0, 12, 0, 0}, L"测试人员"}; // 原全局：0x005701F0。 // 原常量参考：0x00585EA4。

WindowGraphicData gWindowGraphic565608 {0x3BAEC, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00565608。

WindowGraphicData gWindowGraphic565620 {0x3BAED, 0, 0, 0, 0, 0x80FFFFFFu}; // 原全局：0x00565620。

WindowGraphicData gWindowGraphic565638 {0x3B539, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00565638。

WindowGraphicData gWindowGraphic565650 {0x3B56E, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00565650。

WindowGraphicData gWindowGraphic5656B0 {0x3BAF5, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005656B0。

WindowGraphicData gWindowGraphic5656C8 {0x3B584, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005656C8。

WindowGraphicData gWindowGraphic5656E0 {0x3BAF2, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005656E0。

WindowGraphicData gWindowGraphic565878 {0x3B556, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00565878。

WindowGraphicData gWindowGraphic565890 {0x3B559, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00565890。

WindowGraphicData gWindowGraphic5658C0 {0x3BAF7, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005658C0。

WindowTextPrototype gWindowText565950 { // 原全局：0x00565950。
    {0, 12, 0, 0}, L"名称", // 原常量参考：0x00586230。
};

WindowTextPrototype gWindowText565988 { // 原全局：0x00565988。
    {0, 12, 0, 0}, L"1/5", // 原常量参考：0x0058600C。
};

WindowTextPrototype gWindowText562C70 { // 原全局：0x00562C70。
    {0x7F, 12, 0, 0}, L"？？？？", // 原常量参考：0x00586054。
};

WindowTextPrototype gWindowText562C78 { // 原全局：0x00562C78。
    {0x7F, 12, 0, 0}, L"？？？？", // 原常量参考：0x00586054。
};

WindowGraphicData gWindowGraphicD678E0 {}; // 原全局：0x00D678E0。

static_assert(sizeof(WindowGraphicData) == 0x24);

static_assert(offsetof(WindowGraphicData, height) == 0x10);

// 各窗口唯一原型对象；71槽索引仍由WindowPrototypes.cpp统一绑定。
// 原全局：0x0054EFB8。
// 原型：窗口0；原全局：0x0054EFB8。
static WindowPrototype gWindowPrototypeNone {0, 0, 0, 0, 0, 0, 0x00000000u, 0, nullptr, nullptr, nullptr, nullptr}; // 0: 54EFB8

static void ReleaseFieldTacticsWindow(WindowInstance& window)
{
    static_cast<void>(tactical::ReleaseFieldTactics(window, 0));
    WindowRuntime_ReleaseDefault(window);
}

static std::int32_t UpdateFieldTacticsWindow(WindowInstance& window, std::int32_t value)
{
    if (!window.ownerSession || window.ownerSession->WorldScene().sceneType != 9 ||
        window.ownerSession->Tactical().Active() || window.ownerSession->Tactical().view) {
        window.state |= 0x8000u;
        return 0;
    }
    return tactical::UpdateFieldTactics(window, value);
}

static WindowPrototype gWindowPrototypeFieldTactics {4, 4, 40, 65, 650, 560, 0x80000080u, 0,
    nullptr, &UpdateFieldTacticsWindow, &tactical::DrawFieldTactics, &ReleaseFieldTacticsWindow};

// 71个原生指针；原36/37同源，不因窗口编号不同复制对象。
std::array<WindowPrototype*, kWindowCount> gWindowPrototypes57C130 { // 原全局：0x0057C130。
    &gWindowPrototypeNone, // 0
    &gWindowPrototypeStatusBar,
    &gWindowPrototypeCompactStatusBar,
    &gWindowPrototypeCollapsedStatusBar,
    &gWindowPrototypeShortcutBar,
    &gWindowPrototypeCollapsedShortcutBar,
    &gWindowPrototypeBottomBar,
    &gWindowPrototypePlayerProfile,
    &gWindowPrototypePlayerAttributes,
    &gWindowPrototypePlayerTitles,
    &gWindowPrototypeSkill, // 10
    &gWindowPrototypeCraft,
    &gWindowPrototypeGather,
    &gWindowPrototypeSkillResult,
    &gWindowPrototypeInventory,
    &gWindowPrototypePetList,
    &gWindowPrototypePetDetail,
    &gWindowPrototypePetAttributes,
    &gWindowPrototypePetSkills,
    &gWindowPrototypeAlbumList,
    &gWindowPrototypeAlbumDetail, // 20
    &gWindowPrototypeContacts,
    &gWindowPrototypeMailCompose,
    &gWindowPrototypePetMailCompose,
    &gWindowPrototypeSettings,
    &gWindowPrototypeHotkeys,
    &gWindowPrototypeBattleCommand,
    &gWindowPrototypeBattleItems,
    &gWindowPrototypeBattlePets,
    &gWindowPrototypeSpectator,
    &gWindowPrototypeBattleResult, // 30
    &gWindowPrototypeDpResult,
    &gWindowPrototypeBattleStateNotice,
    &gWindowPrototypeMiniMap,
    &gWindowPrototypeEmote,
    &gWindowPrototypeChat,
    &gWindowPrototypeDialog,
    &gWindowPrototypeDialog, // 37
    &gWindowPrototypeItemStorage,
    &gWindowPrototypeTimerNotice,
    &gWindowPrototypeMailRead, // 40
    &gWindowPrototypeBank,
    &gWindowPrototypeQuantity,
    &gWindowPrototypeTrade,
    &gWindowPrototypeTradeTarget,
    &gWindowPrototypeTextTarget,
    &gWindowPrototypeAttributeTarget,
    &gWindowPrototypeConfirmation,
    &gWindowPrototypeGuildDetails,
    &gWindowPrototypeGroupSelect,
    &gWindowPrototypeMessageBoard, // 50
    &gWindowPrototypeTextList,
    &gWindowPrototypeShopChoice,
    &gWindowPrototypeShop,
    &gWindowPrototypePetSkillChoice,
    &gWindowPrototypeGuildRank,
    &gWindowPrototypeAppearance,
    &gWindowPrototypeCompactChat,
    &gWindowPrototypeOwnProfile,
    &gWindowPrototypeOwnProfileCategory,
    &gWindowPrototypeProfileCategory, // 60
    &gWindowPrototypeProfileSearch,
    &gWindowPrototypeProfileView,
    &gWindowPrototypeMiniMail,
    &gWindowPrototypeProfileReply,
    &gWindowPrototypeBlacklist,
    &gWindowPrototypeAdventureLog,
    &gWindowPrototypeOwnStall,
    &gWindowPrototypeStallBrowse,
    &gWindowPrototypeCrystalShop,
    &gWindowPrototypeCrystalExchangeShop, // 70
    &gWindowPrototypeBigMap, // 71
    &gWindowPrototypePetEquipment, // 72
    &gWindowPrototypeArcane, // 73
    &gWindowPrototypeFishingBait, // 74
    &gWindowPrototypeTacticalRoster, // 75
    &gWindowPrototypeFieldTactics, // 76
};

} // namespace detail

} // namespace cg::ui
