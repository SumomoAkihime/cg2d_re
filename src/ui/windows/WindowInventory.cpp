#include "cg/session/ClientSession.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/tactical/TacticalProtocol.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/scene/character_select/CharacterSelectScene.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/tactical/ArcaneEquipment.hpp"
#include "cg/tactical/ArcaneVariants.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/ui/HitTest.hpp"
#include "../WindowComponentHost.hpp"
#include "../controls/UIControl.hpp"
#include "../ArcaneButtonSkin.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "../TacticalBattleWindows.hpp"
#include "../../world/ChatHistory.hpp"
#include "../../world/PlayerState.hpp"
#include "../../world/WorldMapState.hpp"
#include "../../world/WorldUpdateDependencies.hpp"

#include <algorithm>

namespace cg::ui {

// 固定元素ID；创建与业务查找使用同一枚举，0保留给自动分配。
enum class WindowInventoryElementId : ElementId {
    ButtonClose = 1,
    HandleMoney = 2,
    RefreshMoney = 3,
    RefreshExtraValue = 4,
    HandleItems = 5,
    Element6 = 6,
    Element7 = 7,
    Element8 = 8,
    TogglePreview = 9,
    CycleEquipment = 10,
    RotatePreview = 11,
    Element12 = 12,
    Element13 = 13,
    Element14 = 14,
    Element15 = 15,
    Element16 = 16,
    Element17 = 17,
    HandleEquipment = 18,
    TabEquipment = 19,
    TabPet = 20,
    TabPet_21 = 21,
    TabPet_22 = 22,
    HandleSideArea = 23,
    HandleSideArea_24 = 24,
    Arcane = 600,
    SortBag = 601,
    AmountBar = 602,
};

void WindowRuntime_SetInventoryPages(session::ClientSession& session,
    const std::int32_t bagPageCount, const std::int32_t bankPageCount,
    const std::int32_t bagCurrentPage)
{
    auto& business = session.UiFrame().native.business;
    business.bagPageCount = bagPageCount;
    business.bankPageCount = bankPageCount;
    business.bagCurrentPage = bagCurrentPage;
}

namespace detail {

static constexpr int ArcaneEntryWidth = 60;
static constexpr int ArcaneEntryHeight = 33;
static constexpr wchar_t InventoryBarImage[] = L"effects/arcane-ui/inventory-sort.png";
static constexpr int InventoryBarWidth = 250;
static constexpr int InventoryBarHeight = 19;
static constexpr int InventoryButtonWidth = 42;
static constexpr int InventoryButtonHeight = 20;
static constexpr int InventoryWalletX = 187;
static constexpr int InventorySortX = InventoryWalletX + InventoryButtonWidth + 1;
static constexpr int InventoryButtonY = 27;

static bool WindowInventory_ArcaneOpen(session::ClientSession& session)
{
    const auto* panel = WindowRuntime_States(session)[WindowId_Arcane].window;
    return panel && !(panel->state & 0x8000u) && !panel->scriptHidden && !session.TacticalProtocol().arcane.workshop;
}

static std::int32_t WindowInventory_Arcane(WindowInstance& window, ElementId, std::int32_t events)
{
    auto& session = *window.ownerSession;
    if ((events & MouseFlag_Hover) != 0) {
        session.UiFrame().hoverText = WindowInventory_ArcaneOpen(session)
            ? L"关闭星盘（Ctrl+O）。" : L"打开星盘（Ctrl+O），可从背包拖入魔晶。";
    }
    if ((events & MouseFlag_LDownEvent) != 0) { WindowArcane_Open(session); return 1; }
    return 0;
}

static bool WindowInventory_ShowsSort(WindowInstance& window)
{
    auto& session = *window.ownerSession;
    const auto* items = window.FindElementById(WindowInventoryElementId::HandleItems);
    return items && items->visible && items->mouseCallback == WindowInventory_HandleItems
        && session.UiFrame().native.inventory.selectionMode == 0 && session.WorldScene().map.crypt
        && tactical::TacticalRoleReady(session) && !session.Tactical().Active() && !session.Tactical().view;
}

static bool WindowInventory_CanSort(session::ClientSession& session)
{
    const auto& native = session.UiFrame().native;
    const auto& arcaneState = session.TacticalProtocol().arcane;
    if (WindowDrag_ReadKind(session) != 0 || arcaneState.busy || arcaneState.workshop
        || (world::ReadPlayerActionFlags(session) & 0x80u) != 0 || world::IsObservationSceneTransitionActive_440B50(session)
        || std::ranges::any_of(native.inventory.slotUseCounts, [](auto held) { return held != 0; })) return false;
    const auto& windows = WindowRuntime_States(session);
    for (const auto id : {WindowId_Trade, WindowId_TradeTarget, WindowId_Quantity, WindowId_Craft,
            WindowId_ItemStorage, WindowId_Bank, WindowId_Shop, WindowId_OwnStall, WindowId_StallBrowse}) {
        if (windows[id].window) return false;
    }
    const auto now = platform::ReadTickCount64();
    const auto& chat = session.WorldScene().chat;
    return now > native.interaction.actionTick + 500u && (!chat.disabled || now - chat.currentTick > 180000u)
        && now - chat.currentTick >= session.Connection().GameplaySettings().chatMinimumIntervalMs;
}

static std::int32_t WindowInventory_SortBag(WindowInstance& window, ElementId, std::int32_t events)
{
    if (!(events & (MouseFlag_Hover | MouseFlag_LDownEvent))) return 0;
    auto& session = *window.ownerSession;
    const bool available = WindowInventory_ShowsSort(window) && WindowInventory_CanSort(session);
    if (events & MouseFlag_Hover) {
        session.UiFrame().hoverText = available ? L"合并并整理全部随身物品，不影响装备和银行。"
                                               : L"当前无法整理，请稍后再试。";
    }
    if (!(events & MouseFlag_LDownEvent)) return 0;
    if (!available) return 1;
    // 沿用战棋服 privateCheat 的 TalkEvent。独立发送固定指令，不改聊天输入、历史和背包本地槽位。
    const auto& scene = session.WorldScene();
    const auto result = session.Connection().SendChatMessage(
        static_cast<std::int32_t>(scene.map.crypt->playerX), static_cast<std::int32_t>(scene.map.crypt->playerY),
        L"P|/sort", 5, scene.chatDisplay.range, platform::gChatTextSizeMode_73ECBC);
    if (result == network::SendResult::Queued) {
        session.UiFrame().native.interaction.actionTick = platform::ReadTickCount64();
        static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
    } else {
        world::AppendChatMessage_44B050(session, L"整理请求未发送，请稍后再试。", 4, 3);
    }
    return 1;
}

static WindowElement* WindowInventory_Entry(WindowInstance& window, WindowInventoryElementId id,
    int width, int height, WindowElementCallback callback)
{
    auto* element = window.FindElementById(id);
    if (!element) {
        element = &WindowRuntime_AddElement(window, static_cast<ElementId>(id));
        element->type = WindowElementType_MouseArea;
        element->data.mouse = static_cast<WindowMouseData*>(std::calloc(1, sizeof(WindowMouseData)));
        if (!element->data.mouse) throw std::bad_alloc{};
        element->width = width;
        element->height = height;
        element->seqNo = -1;
        element->mouseCallback = callback;
        WindowRuntime_UpdateElementOrder(window);
    }
    return element;
}

static void WindowInventory_UpdateButtons(WindowInstance& window)
{
    auto* element = WindowInventory_Entry(window, WindowInventoryElementId::Arcane,
        ArcaneEntryWidth, ArcaneEntryHeight, WindowInventory_Arcane);
    auto& session = *window.ownerSession;
    const auto& inventory = session.UiFrame().native.inventory;
    const auto* equipment = window.FindElementById(WindowInventoryElementId::HandleEquipment);
    // 人物页展开后，左列中心与身体格对齐，纵向与右侧水晶格对齐。
    element->visible = equipment && equipment->visible && inventory.normalSelector.value60 == 2
        && inventory.selectionMode == 0 && WindowRuntime_Settings(session).inventoryActorSelection == 0
        && arcane::CanOperate(session) ? 1 : 0;
    if (element->visible) {
        element->x = equipment->x + 36 - element->width / 2;
        element->y = equipment->y + 180 - element->height / 2;
    }

    auto* wallet = window.FindElementById(WindowInventoryElementId::HandleMoney);
    auto* money = window.FindElementById(WindowInventoryElementId::RefreshMoney);
    auto* crystal = window.FindElementById(WindowInventoryElementId::RefreshExtraValue);
    auto* bar = window.FindElementById(WindowInventoryElementId::AmountBar);
    auto* button = window.FindElementById(WindowInventoryElementId::SortBag);
    const bool compact = WindowInventory_ShowsSort(window) && wallet && wallet->visible
        && wallet->type == WindowElementType_Graphic && money && money->type == WindowElementType_Number
        && crystal && crystal->type == WindowElementType_Number;
    if (compact) {
        button = WindowInventory_Entry(window, WindowInventoryElementId::SortBag,
            InventoryButtonWidth, InventoryButtonHeight, WindowInventory_SortBag);
        if (!bar) {
            // 原底图 244290 已含钱包和 G。替换金额行，按同序号、较大 ID 排在两组数字之后、底图之前。
            bar = &WindowRuntime_AddElement(window, static_cast<ElementId>(WindowInventoryElementId::AmountBar));
            bar->type = WindowElementType_PngImage;
            bar->data.pngImage = new WindowPngImageData{};
            auto& image = bar->data.pngImage->image;
            image.path = InventoryBarImage;
            image.hasRect = true;
            image.rect = {0, InventoryBarWidth, 0, InventoryBarHeight}; // RECT16 为左、右、上、下。
            bar->x = 22;
            bar->y = 27;
            bar->width = InventoryBarWidth;
            bar->height = InventoryBarHeight;
            bar->seqNo = crystal->seqNo;
            bar->hitable = false;
            WindowRuntime_UpdateElementOrder(window);
        }
        button->x = InventorySortX;
        button->y = InventoryButtonY;
    }
    if (!button || button->mouseCallback != WindowInventory_SortBag) return;
    if (!compact && !button->visible && (!bar || !bar->visible)) return;
    button->visible = compact ? 1 : 0;
    if (!bar) return;
    bar->visible = button->visible;
    if (wallet) {
        wallet->x = compact ? InventoryWalletX : 221;
        wallet->y = compact ? InventoryButtonY : 28;
        wallet->width = compact ? InventoryButtonWidth : 49;
        wallet->height = compact ? InventoryButtonHeight : 17;
    }
    if (money && money->type == WindowElementType_Number) {
        money->x = compact ? 180 : 198;
        if (!compact) money->data.number->style = 3;
    }
    if (crystal && crystal->type == WindowElementType_Number) {
        crystal->x = compact ? 100 : 99;
        if (!compact) crystal->data.number->style = 3;
    }
}

// G07：九页的普通／选中／悬停图，与参考invExt.cpp共用资源编号。
static constexpr std::array<std::array<std::int32_t, 3>, 9> kInventoryPageImages {{
    {243173, 243174, 243175}, {243176, 243177, 243178}, {243179, 243180, 243181},
    {243182, 243183, 243184}, {243185, 243186, 243187}, {243188, 243189, 243190},
    {243191, 243192, 243193}, {243194, 243195, 243196}, {243197, 243198, 243199},
}};

// 同组页按钮立即刷新选中态；存储顺序及原窗口控件索引保持。
static void RefreshInventoryPageSelection(
    WindowInstance* const window, const WindowElementCallback callback,
    const std::int32_t selectedPage)
{
    WindowElementCursor cursor(*window);
    while (auto* current = cursor.next()) {
        WindowElement& element = *current;
        if (element.mouseCallback == callback) {
            auto* const graphic = element.data.graphic;
            const std::int32_t page = (graphic->imageNo - kInventoryPageImages[0][0]) / 3;
            graphic->imageNo = kInventoryPageImages[page][page == selectedPage ? 1 : 0];
        }
    }
}

// 背包、战斗背包、合成与银行右侧共用页号；银行内只切页，其余入口支持拖物跨页。
static std::int32_t WindowInventory_SwitchBagPage(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& session = *callbackWindow.ownerSession;
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        WindowElement& element = (*elementPtr);
        auto* const graphic = element.data.graphic;
        const std::int32_t page = (graphic->imageNo - kInventoryPageImages[0][0]) / 3;
        auto& currentPage = business.bagCurrentPage;
        if ((state & MouseFlag_Hover) != 0) {
            cg::text::FormatTo(uiFrame.hoverText,
                window->id == WindowId_Bank ? L"切换到第{}页" : L"切换背包{}", page + 1);
        }
        if (window->id == WindowId_BattleItems && (window->release == ReleaseTacticalWindow || WindowRuntime_UsesTacticalHud(session))) {
            auto* source = tactical::CommandSession(session);
            if (!source) return 0;
            const int battlePage = source->UiFrame().native.business.bagCurrentPage;
            graphic->imageNo = kInventoryPageImages[page][page == battlePage ? 1 : (state & MouseFlag_Hover) != 0 ? 2 : 0];
            if ((state & MouseFlag_LDownEvent) != 0 && page != battlePage && tactical::SelectTacticalBagPage(session, page)) {
                static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
            }
            return 0;
        }
        if (window->id != WindowId_Bank && WindowDrag_ReadKind(session)==2 && WindowDrag_ReadSourceIndex(session) >= 0 && page != currentPage) {
            if ((state & MouseFlag_Dragging) != 0) {
                cg::text::FormatTo(uiFrame.hoverText, L"移动到背包{}", page + 1);
                const std::int32_t left = window->x + element.x;
                const std::int32_t top = window->y + element.y;
                render::DrawGraphicHover(static_cast<std::uint16_t>(left), static_cast<std::uint16_t>(top),
                    static_cast<std::uint16_t>(left + element.width),
                    static_cast<std::uint16_t>(top + element.height),
                    0xDF, static_cast<std::uint8_t>(callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex), 0);
            }
            if ((state & MouseFlag_DragFinish) != 0) {
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
                static_cast<void>(callbackWindow.ownerSession->Connection().MoveItemToBagPage(WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession), page));
                WindowDrag_Reset(*callbackWindow.ownerSession);
            }
        }
        if ((state & MouseFlag_LDownEvent) != 0 && page != currentPage) {
            currentPage = page;
            RefreshInventoryPageSelection(window, &WindowInventory_SwitchBagPage, page);
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            static_cast<void>(callbackWindow.ownerSession->Connection().SelectBagPage(page));
            callbackWindow.ownerSession->TacticalProtocol().arcane.drag.reset();
            arcane::MarkInventoryDirty(session);
        }
        graphic->imageNo = kInventoryPageImages[page][page == currentPage ? 1 : (state & MouseFlag_Hover) != 0 ? 2 : 0];
    }
    return 0;
}

// 银行左侧页按钮；点击当前页也沿参考重新请求银行数据。
static std::int32_t WindowInventory_SwitchBankPage(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* const window = currentWindow;
    auto* const graphicElement = window->FindElementById(elementId);
    if (graphicElement) {
        auto* const graphic = graphicElement->data.graphic;
        const std::int32_t page = (graphic->imageNo - kInventoryPageImages[0][0]) / 3;
        auto& currentPage = business.bankCurrentPage;
        if ((state & MouseFlag_Hover) != 0) {
            cg::text::FormatTo(uiFrame.hoverText, L"切换到第{}页", page + 1);
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            currentPage = page;
            RefreshInventoryPageSelection(window, &WindowInventory_SwitchBankPage, page);
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            static_cast<void>(callbackWindow.ownerSession->Connection().SelectInventoryBankPage(page + 1));
        }
        graphic->imageNo = kInventoryPageImages[page][page == currentPage ? 1 : (state & MouseFlag_Hover) != 0 ? 2 : 0];
    }
    return 0;
}

const WindowElement* WindowInventory_GamepadPageElement(const WindowInstance& window, int step, int cursorX) noexcept
{
    const auto& business = window.ownerSession->UiFrame().native.business;
    const bool bankSide = window.id == WindowId_Bank && cursorX < window.x + window.width / 2;
    const auto callback = bankSide ? &WindowInventory_SwitchBankPage : &WindowInventory_SwitchBagPage;
    const int current = bankSide ? business.bankCurrentPage : business.bagCurrentPage;
    const int count = bankSide ? business.bankPageCount : business.bagPageCount;
    const int page = current + step;
    if (page < 0 || page >= count) return nullptr;
    for (const auto& [order, element] : window.sortedMap) {
        static_cast<void>(order);
        if (!element || element->mouseCallback != callback || !element->data.graphic) continue;
        const int number = (element->data.graphic->imageNo - kInventoryPageImages.front().front()) / 3;
        if (number == page) return element.get();
    }
    return nullptr;
}

std::int32_t WindowInventory_GetPageElementCount(session::ClientSession& session, const std::int32_t windowId)
{
    auto& business = session.UiFrame().native.business;
    if (windowId == WindowId_BattleItems && WindowRuntime_UsesTacticalHud(session)) {
        auto* source = tactical::CommandSession(session);
        if (!source) return 0;
        const auto& snapshot = *source->Tactical().latest;
        const int pages = snapshot.bagPages.value_or(source->UiFrame().native.business.bagPageCount);
        return pages > 1 ? (std::min)(pages, static_cast<int>(kInventoryPageImages.size())) : 0;
    }
    switch (windowId) {
    case WindowId_Inventory:
    case WindowId_BattleItems:
    case WindowId_Craft:
        return business.bagPageCount > 1 ? business.bagPageCount : 0;
    case WindowId_Bank: {
        const std::int32_t count = business.bankPageCount + business.bagPageCount;
        return count > 1 ? count : 0;
    }
    default:
        return 0;
    }
}

bool WindowInventory_CreatePageElements(WindowInstance* const window, const std::int32_t originalCount)
{
    auto& business = window->ownerSession->UiFrame().native.business;
    for (std::int32_t index = originalCount; index < window->elementCount; ++index) {
        const std::int32_t offset = index - originalCount;
        const bool bank = window->id == WindowId_Bank;
        const bool bankPage = bank && offset < business.bankPageCount;
        const std::int32_t page = bank && !bankPage ? offset - business.bankPageCount : offset;
        auto* const elementPtr = window ? window->FindElementById(NativeElementKey(index)) : nullptr;
        if (elementPtr) {
            WindowElement& element = (*elementPtr);
            element.type = WindowElementType_Graphic;
            element.seqNo = (bank ? 2 : 0) + offset;
            element.visible = 1;
            element.mouseCallback = bankPage ? &WindowInventory_SwitchBankPage : &WindowInventory_SwitchBagPage;
            auto* const graphic = static_cast<WindowGraphicData*>(std::calloc(1, sizeof(WindowGraphicData)));
            element.data.graphic = graphic;
            if (graphic == nullptr) {
                return false; // 沿WindowRuntime_Open原分配失败回收路径。
            }
            graphic->imageNo = kInventoryPageImages[page][0];
            graphic->color = 0xFFFFFFFFu;
            if (bank) {
                element.x = 26 + 29 * page + (bankPage ? 0 : 29 * 9);
                element.y = 307;
                element.width = 24;
                element.height = 19;
            } else if (window->id == WindowId_Craft) {
                element.x = 195 + 32 * (page % 3);
                element.y = 27 + 22 * (page / 3);
                element.width = 30;
                element.height = 26;
                graphic->offsetX = -5;
                graphic->offsetY = -3;
                graphic->width = 30;
                graphic->height = 24;
            } else {
                element.x = 24 + 50 * page;
                element.y = 248;
                element.width = 47;
                element.height = 30;
                graphic->offsetX = -12;
                graphic->offsetY = -6;
                graphic->width = 50;
                graphic->height = 30;
            }
        }
    }
    return true;
}

// 回调与内部函数前置声明。

// 原函数：0x00488800。
static void WindowItem_TransferQuantity(
    session::ClientSession& session,
    std::int32_t sourceMode, std::int32_t source,
    std::int32_t targetMode, std::int32_t target); // IMT01：两低U8模式/原-1及同mode两fresh组读取保持，发送原不消费；全互通待。

// 原函数：0x0048B930。
static void WindowItem_DrawDescriptionLines(
    session::ClientSession& session,
    std::int32_t x, std::int32_t y, const wchar_t* title, std::int8_t titleColor,
    const std::wstring_view* lines, std::int32_t unusedStride, std::int32_t lineCount,
    const wchar_t* footer, std::int8_t footerColor); // 原连续NUL分段改为宽行表，空行仍推进，不使用stride。

// 原函数：0x00488930。
static std::int32_t WindowInventory_TogglePreview(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state);

// 原函数：0x00488950。
static std::int32_t WindowInventory_CycleEquipment(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state);

// 原函数：0x00488970。
static std::int32_t WindowInventory_RotatePreview(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state);

// 原函数：0x00488EA0。
static std::int32_t WindowInventory_TabEquipment(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state);

// 原函数：0x00488EC0。
static std::int32_t WindowInventory_TabPet(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // SAP01：库存宠物页签，原低AL归一为S32，五对/无效图处理保持。

// 原函数：0x00488C50。
static std::int32_t WindowInventory_ButtonClose(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 库存关闭按钮。

// 原函数：0x00488CF0。
static void WindowInventory_DropMoney(session::ClientSession& session, std::int32_t amount); // MDR01：原动作BYTE/场景门槛短路，Y-X发送金额，void副作用/完整ABI待。

// 原函数：0x00488D30。
static std::int32_t WindowInventory_HandleMoney(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // MDR01：三次fresh窗口匹配/实时金额同步，held graphic及0/1返回保。

// 原函数：0x00488E60。
static std::int32_t WindowInventory_RefreshMoney(WindowInstance& callbackWindow, ElementId elementId, std::int32_t unusedState);

// 原函数：0x00488E80。
static std::int32_t WindowInventory_RefreshExtraValue(WindowInstance& callbackWindow, ElementId elementId, std::int32_t unusedState);

// 原函数：0x00489EE0。
static std::int32_t WindowInventory_TabPlayerAttributes(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state);

// 原函数：0x00488510。
static void WindowInventory_Release(WindowInstance&);

// 原函数：0x00488990。
static std::int32_t WindowInventory_Update(WindowInstance& callbackWindow, std::int32_t value);

// 原函数：0x00488B10。
static std::int32_t WindowInventory_Draw(WindowInstance& callbackWindow, std::int32_t value);

// 控件载荷、窗口状态、组件表与原型。

static WindowGraphicData gWindowGraphic562B98 {243000, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00562B98。

static WindowGraphicData gWindowGraphic562BB0 {244290, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00562BB0。

static WindowGraphicData gWindowGraphic562BC8 {244291, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00562BC8。

static WindowGraphicData gWindowGraphic562BE0 {244294, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00562BE0。

static WindowGraphicData gWindowGraphic562BF8 {98131, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00562BF8。

static WindowGraphicData gWindowGraphic562C10 {98140, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00562C10。

static WindowGraphicData gWindowGraphic562C28 {98143, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00562C28。

static WindowGraphicData gWindowGraphic562C40 {98146, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00562C40。

static WindowGraphicData gWindowGraphic562C58 {244297, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00562C58。

static std::int32_t gWindowAnimationImage562C80 = 100000; // 原全局：0x00562C80。

static WindowNumberData gWindowNumber562CB0 {nullptr, 10, 3, 1, 0}; // 原全局：0x00562CB0。

static WindowNumberData gWindowNumber562CB8 {nullptr, 10, 3, 1, 0}; // 原全局：0x00562CB8。

static WindowElementPrototype gWindowElements562CD8[24] { // 原全局：0x00562CD8。
    {WindowElementType_Graphic, 258, 8, 11, 11, 1, {.graphic = &gWindowGraphic562B98}, &WindowInventory_ButtonClose, -1, static_cast<ElementId>(WindowInventoryElementId::ButtonClose)},
    {WindowElementType_Graphic, 221, 28, 49, 17, 1, {.graphic = &gWindowGraphic562BC8}, &WindowInventory_HandleMoney, -1, static_cast<ElementId>(WindowInventoryElementId::HandleMoney)},
    {WindowElementType_Number, 198, 31, 0, 0, 1, {.number = &gWindowNumber562CB0}, &WindowInventory_RefreshMoney, -1, static_cast<ElementId>(WindowInventoryElementId::RefreshMoney)},
    {WindowElementType_Number, 99, 31, 0, 0, 1, {.number = &gWindowNumber562CB8}, &WindowInventory_RefreshExtraValue, -1, static_cast<ElementId>(WindowInventoryElementId::RefreshExtraValue)},
    {WindowElementType_Graphic, 8, 0, 278, 259, 1, {.graphic = &gWindowGraphic562BB0}, &WindowInventory_HandleItems, -1, static_cast<ElementId>(WindowInventoryElementId::HandleItems)},
    {WindowElementType_Animation, -81, 163, 0, 0, 1, {.animationImageNo = &gWindowAnimationImage562C80}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowInventoryElementId::Element6)},
    {WindowElementType_Text, -81, 28, 0, 0, 0, {.text = &gWindowText562C70}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowInventoryElementId::Element7)},
    {WindowElementType_Text, -81, 48, 0, 0, 0, {.text = &gWindowText562C78}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowInventoryElementId::Element8)},
    {WindowElementType_EventArea, -114, 188, 33, 17, 0, {.unusedValue = 0}, &WindowInventory_TogglePreview, -1, static_cast<ElementId>(WindowInventoryElementId::TogglePreview)},
    {WindowElementType_EventArea, -81, 188, 33, 17, 0, {.unusedValue = 0}, &WindowInventory_CycleEquipment, -1, static_cast<ElementId>(WindowInventoryElementId::CycleEquipment)},
    {WindowElementType_EventArea, -121, 73, 78, 113, 0, {.unusedValue = 0}, &WindowInventory_RotatePreview, -1, static_cast<ElementId>(WindowInventoryElementId::RotatePreview)},
    {WindowElementType_Graphic, -170, 73, 48, 48, 0, {.graphic = &gWindowGraphic562C58}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowInventoryElementId::Element12)},
    {WindowElementType_Graphic, -41, 73, 48, 48, 0, {.graphic = &gWindowGraphic562C58}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowInventoryElementId::Element13)},
    {WindowElementType_Graphic, -170, 123, 48, 48, 0, {.graphic = &gWindowGraphic562C58}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowInventoryElementId::Element14)},
    {WindowElementType_Graphic, -41, 123, 48, 48, 0, {.graphic = &gWindowGraphic562C58}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowInventoryElementId::Element15)},
    {WindowElementType_Graphic, -170, 23, 48, 48, 0, {.graphic = &gWindowGraphic562C58}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowInventoryElementId::Element16)},
    {WindowElementType_Graphic, -41, 23, 48, 48, 0, {.graphic = &gWindowGraphic562C58}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowInventoryElementId::Element17)},
    {WindowElementType_Graphic, -16, 17, 293, 222, 0, {.graphic = &gWindowGraphic562C40}, &WindowInventory_HandleEquipment, -1, static_cast<ElementId>(WindowInventoryElementId::HandleEquipment)},
    {WindowElementType_Graphic, 2, 17, 19, 46, 1, {.graphic = &gWindowGraphic562BE0}, &WindowInventory_TabEquipment, -1, static_cast<ElementId>(WindowInventoryElementId::TabEquipment)},
    {WindowElementType_Graphic, 2, 62, 19, 46, 1, {.graphic = &gWindowGraphic562BF8}, &WindowInventory_TabPet, -1, static_cast<ElementId>(WindowInventoryElementId::TabPet)},
    {WindowElementType_Graphic, 2, 107, 19, 46, 1, {.graphic = &gWindowGraphic562C10}, &WindowInventory_TabPet, -1, static_cast<ElementId>(WindowInventoryElementId::TabPet_21)},
    {WindowElementType_Graphic, 2, 152, 19, 46, 1, {.graphic = &gWindowGraphic562C28}, &WindowInventory_TabPet, -1, static_cast<ElementId>(WindowInventoryElementId::TabPet_22)},
    {WindowElementType_EventArea, -197, 17, 293, 222, 1, {.unusedValue = 0}, &WindowElement_HandleSideArea, -1, static_cast<ElementId>(WindowInventoryElementId::HandleSideArea)},
    {WindowElementType_EventArea, 282, 7, 18, 78, 1, {.unusedValue = 0}, &WindowElement_HandleSideArea, -1, static_cast<ElementId>(WindowInventoryElementId::HandleSideArea_24)},
};

// 原型：窗口14；原全局：0x0054E4E0。
WindowPrototype gWindowPrototypeInventory {0, 4, 340, 120, 278, 259, 0x80010101u, 24, gWindowElements562CD8, &WindowInventory_Update, &WindowInventory_Draw, &WindowInventory_Release}; // 14: 54E4E0

// 窗口函数实现。

// IMT01：原70条，target=-1先声/原门槛与低U8模式、同mode两fresh组读取；正确正文保，全互通待。
// 原函数：0x00488800。
static void WindowItem_TransferQuantity(
    session::ClientSession& session,
    const std::int32_t sourceMode, const std::int32_t source,
    const std::int32_t targetMode, const std::int32_t target)
{
    auto& inventory = session.UiFrame().native.inventory;
    if (target == -1) {
        static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
    }
    if (source < 0 || target < -1) {
        return;
    }
    const std::uint8_t from = static_cast<std::uint8_t>(sourceMode);
    const std::uint8_t to = static_cast<std::uint8_t>(targetMode);
    if (from != 0) {
        if (from == to) {
            const std::int32_t targetGroup = WindowItemSelector_ReadSelectedPet(&inventory.normalSelector) + 1;
            const std::int32_t sourceGroup = WindowItemSelector_ReadSelectedPet(&inventory.normalSelector) + 1;
            static_cast<void>(session.Connection().MoveItemBetweenOwnersRequest(sourceGroup, source, targetGroup, target, -1));
        } else {
            const std::int32_t sourceGroup = WindowItemSelector_ReadSelectedPet(&inventory.normalSelector) + 1;
            static_cast<void>(session.Connection().MoveItemBetweenOwnersRequest(sourceGroup, source, 0, target, -1));
        }
    } else if (to != 0) {
        const std::int32_t targetGroup = WindowItemSelector_ReadSelectedPet(&inventory.normalSelector) + 1;
        static_cast<void>(session.Connection().MoveItemBetweenOwnersRequest(0, source, targetGroup, target, -1));
    }
}

// 原函数：0x0048B930。
static void WindowItem_DrawDescriptionLines(
    session::ClientSession& session,
    const std::int32_t x, const std::int32_t y,
    const wchar_t* const title, const std::int8_t titleColor,
    const std::wstring_view* lines, const std::int32_t, const std::int32_t lineCount,
    const wchar_t* const footer, const std::int8_t footerColor)
{
    auto& interaction = session.UiFrame().native.interaction;
    render::GraphicDescriptor16 descriptor {};
    const std::uint32_t color = 0xFFFFFFFFu;
    descriptor.color = color;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    render::ClearTextQueueTail_456D50(5);
    static_cast<void>(render::DrawText_456780(
        0, 0, 5, 1, 0, L"", 0, 0));
    if (title != nullptr) {
        static_cast<void>(render::DrawText_456780(
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + 10)),
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 10)),
            5, 12, titleColor, title, 0, 0));
    }
    interaction.tooltipColor = 0;
    std::int32_t lineY = 0;
    for (std::int32_t line = 0; line < lineCount; ++line) {
        if (!lines->empty()) {
            const std::int32_t shortY =
                std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y));
            const std::int32_t shortX =
                std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x));
            WindowItem_SplitTooltipLines(
                session,
                shortX + 10, shortY + lineY + 22, 5, 12, 0, *lines, 0, 0);
        }
        lineY += 13;
        ++lines;
    }
    if (footer != nullptr) {
        static_cast<void>(render::DrawText_456780(
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + 10)),
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 127)),
            5, 12, footerColor, footer, 0, 0));
    }
    static_cast<void>(render::DrawGraphic3_520970(
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x)),
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y)),
        230, 244317, 0, 1, 0, &descriptor));
}

// ISP01：借同一列表/原动态count，state低BYTE消费；循环尾先重取count再推进槽。
// 原函数：0x0048A6C0。
std::int32_t WindowInventory_DrawBlockedEquipment(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    render::GraphicDescriptor16 descriptor {};
    render::GraphicDescriptor16 dimmed {};
    const std::uint32_t color = 0xFFFFFFFFu;
    const std::uint32_t dimmedColor = 0x80FFFFFFu;
    descriptor.color = color;
    dimmed.color = dimmedColor;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    dimmed.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    world::PlayerItemRecord* items;
    std::int32_t count;
    if (!WindowItemSelector_GetItemList_4C72C0(*callbackWindow.ownerSession, &inventory.normalSelector, &items, &count)) {
        return 0;
    }
    if ((*reinterpret_cast<const unsigned char*>(&state) & MouseFlag_LDownEvent) != 0) {
        currentWindow->state |= 0x2000u;
    }
    const auto* const occupancy = reinterpret_cast<const unsigned char*>(inventory.slotUseCounts.data());
    std::int32_t currentCount = count;
    std::int32_t slot = 0;
    while (slot < currentCount) {
        const world::PlayerItemRecord* const item = items + slot;
        if (item->used != 0) {
            const std::int32_t x = WindowItemSelector_ReadScreenX(&callbackWindow, &inventory.normalSelector, index, slot, 0);
            const std::int32_t y = WindowItemSelector_ReadScreenY(&callbackWindow, &inventory.normalSelector, index, slot, 0);
            static_cast<void>(cg::render::DrawGraphic(x, y, 223, 23040, 0, nullptr));
            if (occupancy[slot] != 0) {
                cg::render::DrawGraphicHover(
                    static_cast<std::uint16_t>(x - 24), static_cast<std::uint16_t>(y - 24),
                    static_cast<std::uint16_t>(x + 24), static_cast<std::uint16_t>(y + 24),
                    223, 249, 0);
                static_cast<void>(cg::render::DrawItemIcon(*item, x, y, 223, &dimmed));
            } else {
                static_cast<void>(cg::render::DrawItemIcon(*item, x, y, 223, &descriptor));
            }
        }
        currentCount = count;
        ++slot;
    }
    return 0;
}

// ISP01：对话29选物先占用/发布两个回调与mode2，启动返回丢弃，再透传焦点绑定S32结果。
// 原函数：0x004888C0。
std::int32_t WindowInventory_OpenSpecialSelection(session::ClientSession& session, const char* const text)
{
    auto& inventory = session.UiFrame().native.inventory;
    const std::int32_t selected = std::atoi(text);
    auto* const occupancy = reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data());
    const unsigned char previous = occupancy[selected];
    inventory.currentItem = selected;
    occupancy[selected] = static_cast<unsigned char>(previous + 1);
    if (auto* const handleItemsElement = WindowRuntime_States(session)[WindowId_Inventory].window ? WindowRuntime_States(session)[WindowId_Inventory].window->FindElementById(WindowInventoryElementId::HandleItems) : nullptr; handleItemsElement) handleItemsElement->mouseCallback = WindowInventory_HandleItemSelection;
    if (auto* const handleEquipmentElement = WindowRuntime_States(session)[WindowId_Inventory].window ? WindowRuntime_States(session)[WindowId_Inventory].window->FindElementById(WindowInventoryElementId::HandleEquipment) : nullptr; handleEquipmentElement) handleEquipmentElement->mouseCallback = WindowInventory_DrawBlockedEquipment;
    inventory.selectionMode = 2;
    static_cast<void>(WindowDrag_Start(session, 1, 0, nullptr));
    return WindowDrag_SetFocus(session, 14, static_cast<ElementId>(WindowInventoryElementId::ButtonClose));
}

// 原函数：0x00488930。
static std::int32_t WindowInventory_TogglePreview(WindowInstance& callbackWindow, const ElementId, const std::int32_t state)
{
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    return WindowItemSelector_TogglePreview(*callbackWindow.ownerSession, &inventory.normalSelector, state) ? 1 : 0;
}

// 原函数：0x00488950。
static std::int32_t WindowInventory_CycleEquipment(WindowInstance& callbackWindow, const ElementId, const std::int32_t state)
{
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    return WindowItemSelector_CycleEquipment(*callbackWindow.ownerSession, &inventory.normalSelector, state) ? 1 : 0;
}

// 原函数：0x00488970。
static std::int32_t WindowInventory_RotatePreview(WindowInstance& callbackWindow, const ElementId, const std::int32_t state)
{
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    static_cast<void>(WindowItemSelector_RotatePreview(*callbackWindow.ownerSession, &inventory.normalSelector, state));
    return 0;
}

// 原函数：0x00488EA0。
static std::int32_t WindowInventory_TabEquipment(WindowInstance& callbackWindow, const ElementId, const std::int32_t state)
{
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    return WindowItemSelector_HandleTab(&callbackWindow, &inventory.normalSelector, 0, state) ? 1 : 0;
}

// SAP01：原81条；五对used/索引/flags与S8模式保持，成功低AL归一、无效图/声效按原，运行待。
// 原函数：0x00488EC0。
static std::int32_t WindowInventory_TabPet(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    const std::int32_t ordinal = index - 19;
    std::int32_t remaining = ordinal;
    bool found = false;
    for (std::int32_t position = 0; position < 5; ++position) {
        const auto& pair = callbackWindow.ownerSession->WorldScene().petPairs[position];
        if (pair.used == 0) {
            continue;
        }
        const std::int32_t pet = std::bit_cast<std::int16_t>(pair.index);
        const std::uint16_t flags = (*callbackWindow.ownerSession->WorldScene().petRecords)[pet].flags6AA;
        if (flags == 1 || flags == 2) {
            --remaining;
            if (remaining < 0) {
                found = true;
                break;
            }
        }
    }
    if (found) {
        if (ordinal >= 0) {
            return WindowItemSelector_HandleTab(&callbackWindow, &inventory.normalSelector, ordinal + 1, state) ? 1 : 0;
        }
    } else if (std::bit_cast<std::int8_t>(WindowRuntime_Settings(*callbackWindow.ownerSession).inventoryActorSelection) == ordinal + 1) {
        --WindowRuntime_Settings(*callbackWindow.ownerSession).inventoryActorSelection;
    }
    std::int32_t consumed = 0;
    if ((state & MouseFlag_LDownEvent) != 0) {
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        consumed = 1;
    }
    if (auto* const indexedElement = currentWindow->FindElementById(elementId); indexedElement) indexedElement->data.graphic->imageNo = 244306;
    return consumed;
}

// 原函数：0x00488510。
static void WindowInventory_Release(WindowInstance& releasedWindow)
{
    auto& inventory = releasedWindow.ownerSession->UiFrame().native.inventory;
    auto& npcDialog = releasedWindow.ownerSession->WorldScene().npcDialog;
    WindowInstance* const quantityWindow = WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_Quantity].window;
    if (quantityWindow != nullptr && WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_Quantity].value20 == 14) {
        quantityWindow->state |= 0x8000u;
    }
    const std::uint8_t mode = inventory.selectionMode;
    if (mode == 1 || mode == 2) {
        WindowInstance* const window = WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_Inventory].window;
        inventory.selectionMode = 0;
        if (auto* const handleItemsElement = window ? window->FindElementById(WindowInventoryElementId::HandleItems) : nullptr; handleItemsElement) handleItemsElement->mouseCallback = WindowInventory_HandleItems;
        if (auto* const handleEquipmentElement = WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_Inventory].window ? WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_Inventory].window->FindElementById(WindowInventoryElementId::HandleEquipment) : nullptr; handleEquipmentElement) handleEquipmentElement->mouseCallback = WindowInventory_HandleEquipment;
        const std::int32_t selected = inventory.currentItem;
        inventory.currentItem = -1;
        --reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data())[selected];
        static_cast<void>(WindowDrag_ResetMouse(*releasedWindow.ownerSession));
    }
    if (npcDialog.type == 29) {
        npcDialog.type = -1;
    }
    inventory.normalSelector.initialized3E8 = 0;
}

// 原函数：0x00488990。
static std::int32_t WindowInventory_Update(WindowInstance& callbackWindow, const std::int32_t value)
{
    auto& npcDialog = callbackWindow.ownerSession->WorldScene().npcDialog;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    std::int32_t selected;
    if (value == -1) {
        WindowArcane_ArrangeWithInventory(*callbackWindow.ownerSession);
        if (auto* const element = currentWindow->FindElementById(WindowInventoryElementId::RefreshMoney); element) {
            element->data.number->text = &inventory.moneyText;
        }
        if (auto* const element = currentWindow->FindElementById(WindowInventoryElementId::RefreshExtraValue); element) {
            element->data.number->text = &inventory.valueText;
        }
        WindowItemSelector_BindElements(&callbackWindow, &inventory.normalSelector, 0);
        WindowInstance* const window = currentWindow;
        inventory.normalSelector.initialized3E8 = 0;
        WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value14 = 0;
        inventory.selectionMode = 0;
        if (auto* const handleItemsElement = window->FindElementById(WindowInventoryElementId::HandleItems); handleItemsElement) handleItemsElement->mouseCallback = WindowInventory_HandleItems;
        selected = -1;
        if (auto* const handleEquipmentElement = currentWindow->FindElementById(WindowInventoryElementId::HandleEquipment); handleEquipmentElement) handleEquipmentElement->mouseCallback = WindowInventory_HandleEquipment;
        inventory.currentItem = -1;
    } else {
        selected = inventory.currentItem;
    }
    if (inventory.selectionMode == 1) {
        if (callbackWindow.ownerSession->WorldScene().playerItems[selected].imageNo == 26569) {
            goto updateSelector;
        }
        WindowInstance* const window = currentWindow;
        inventory.selectionMode = 0;
        if (auto* const handleItemsElement = window->FindElementById(WindowInventoryElementId::HandleItems); handleItemsElement) handleItemsElement->mouseCallback = WindowInventory_HandleItems;
        if (auto* const handleEquipmentElement = currentWindow->FindElementById(WindowInventoryElementId::HandleEquipment); handleEquipmentElement) handleEquipmentElement->mouseCallback = WindowInventory_HandleEquipment;
        const std::int32_t oldSelection = inventory.currentItem;
        inventory.currentItem = -1;
        --reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data())[oldSelection];
        if (npcDialog.type == 29) {
            npcDialog.type = -1;
        }
        static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
    }
    if (inventory.selectionMode == 2 && npcDialog.type != 29) {
        if (auto* const handleItemsElement = currentWindow->FindElementById(WindowInventoryElementId::HandleItems); handleItemsElement) handleItemsElement->mouseCallback = WindowInventory_HandleItems;
        if (auto* const handleEquipmentElement = currentWindow->FindElementById(WindowInventoryElementId::HandleEquipment); handleEquipmentElement) handleEquipmentElement->mouseCallback = WindowInventory_HandleEquipment;
        const std::int32_t oldSelection = inventory.currentItem;
        inventory.currentItem = -1;
        inventory.selectionMode = 0;
        --reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data())[oldSelection];
        static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
    }
updateSelector:
    WindowInstance* const quantityWindow = WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].window;
    WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value10 = 0xFFFFFFFFu;
    if (quantityWindow != nullptr
        && WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value20 == 14 && WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value24 == 1) {
        const std::int32_t amount = callbackWindow.ownerSession->WorldScene().player->valueFC;
        WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value10 = static_cast<std::uint32_t>(amount);
        WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value14 = static_cast<std::uint32_t>(amount);
    }
    WindowItemSelector_Update(*callbackWindow.ownerSession, &callbackWindow, &inventory.normalSelector);
    WindowInventory_UpdateButtons(callbackWindow);
    return 1;
}

static void WindowInventory_DrawBagItems(WindowInstance& callbackWindow, const ElementId elementId)
{
    const WindowInstance* const currentWindow = &callbackWindow;
    auto* const occupancy = reinterpret_cast<const unsigned char*>(
        callbackWindow.ownerSession->UiFrame().native.inventory.slotUseCounts.data());
    std::wstring buffer;
    render::GraphicDescriptor16 descriptor {};
    render::GraphicDescriptor16 dimmed {};
    const std::uint32_t color = 0xFFFFFFFFu;
    const std::uint32_t dimmedColor = 0x80FFFFFFu;
    descriptor.color = color;
    dimmed.color = dimmedColor;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    dimmed.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    render::ClearTextQueueTail_456D50(3);
    static_cast<void>(render::DrawText_456780(0, 0, 3, 1, 0, L"", 0, 0));
    for (std::int32_t position = 0; position < 20; ++position) {
        const auto& item = callbackWindow.ownerSession->WorldScene().playerItems[position + 8];
        if (item.used == 0) {
            continue;
        }
        const WindowInstance* const window = currentWindow;
        auto* const elementPtr = window->FindElementById(elementId);
        if (elementPtr) {
            const WindowElement& element = (*elementPtr);
            const std::int32_t x = element.x + 50 * (position % 5) + window->x + 39;
            const std::int32_t y = element.y + 50 * (position / 5) + window->y + 73;
            if (occupancy[position + 8] != 0) {
                cg::render::DrawGraphicHover(
                    static_cast<std::uint16_t>(x - 24), static_cast<std::uint16_t>(y - 24),
                    static_cast<std::uint16_t>(x + 24), static_cast<std::uint16_t>(y + 24),
                    223, 249, 0);
                static_cast<void>(cg::render::DrawItemIcon(item, x, y, 223, &dimmed));
            } else {
                static_cast<void>(cg::render::DrawItemIcon(item, x, y, 223, &descriptor));
            }
            if (item.itemType == 240) {
                const auto* crystal = arcane::InventoryCrystal(*callbackWindow.ownerSession, position + 8);
                if (crystal && (!crystal->durability || !crystal->enabled)) {
                    render::DrawText2_456670(static_cast<std::int16_t>(x - 21),static_cast<std::int16_t>(y - 21),
                        3,12,7,crystal->enabled ? L"破损" : L"暂停",0);
                } else if (arcane::FindQuestVariant(item.itemId)) {
                    render::DrawText2_456670(static_cast<std::int16_t>(x - 21),static_cast<std::int16_t>(y - 21),
                        3,12,4,L"异",0);
                }
            }
            const std::int32_t count = item.count;
            if (count > 0) {
                cg::text::FormatTo(buffer, L"{:3}", count);
                static_cast<void>(render::DrawText_456780(
                    std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x - 3)),
                    std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 7)),
                    3, 1, 1, buffer, 0, 0));
            }
        }
    }
}

static void WindowInventory_DrawEquipmentItems(WindowInstance& callbackWindow, const ElementId elementId)
{
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1;
    world::PlayerItemRecord* items;
    std::int32_t count;
    if (!WindowItemSelector_GetItemList_4C72C0(*callbackWindow.ownerSession, &inventory.normalSelector, &items, &count)) return;
    const auto* const occupancy = reinterpret_cast<const unsigned char*>(inventory.slotUseCounts.data());
    render::GraphicDescriptor16 descriptor {};
    render::GraphicDescriptor16 dimmed {};
    const std::uint32_t color = 0xFFFFFFFFu;
    const std::uint32_t dimmedColor = 0x80FFFFFFu;
    descriptor.color = color;
    dimmed.color = dimmedColor;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    dimmed.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    for (std::int32_t position = 0; position < count; ++position) {
        const auto& record = items[position];
        if (record.used == 0) {
            continue;
        }
        const std::int32_t x = WindowItemSelector_ReadScreenX(&callbackWindow, &inventory.normalSelector, index, position, 0);
        const std::int32_t y = WindowItemSelector_ReadScreenY(&callbackWindow, &inventory.normalSelector, index, position, 0);
        if ((*reinterpret_cast<const unsigned char*>(&record.flags) & 0x80u) == 0) {
            static_cast<void>(cg::render::DrawGraphic(
                x + 105, y + 93, 223, 22739, 0, &descriptor));
        }
        if (occupancy[position] != 0) {
            cg::render::DrawGraphicHover(
                static_cast<std::uint16_t>(x - 24), static_cast<std::uint16_t>(y - 24),
                static_cast<std::uint16_t>(x + 24), static_cast<std::uint16_t>(y + 24),
                223, 249, 0);
            static_cast<void>(cg::render::DrawGraphic(x, y, 223, record.imageNo, 0, &dimmed));
        } else {
            static_cast<void>(cg::render::DrawGraphic(x, y, 223, record.imageNo, 0, &descriptor));
        }
    }
}

static bool WindowInventory_IsMode1Blocked(const world::PlayerItemRecord& item)
{
    if (item.itemType == 47) return true;
    const std::uint16_t flags = item.flags;
    return (flags & 0x100u) != 0 || item.count > 0
        || ((flags & 0x200u) != 0 && (flags & 0x400u) == 0);
}

static void WindowInventory_DrawSelectionItems(WindowInstance& callbackWindow, const ElementId elementId)
{
    const WindowInstance* const currentWindow = &callbackWindow;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    const auto* const occupancy = reinterpret_cast<const unsigned char*>(inventory.slotUseCounts.data());
    std::wstring buffer;
    render::GraphicDescriptor16 descriptor {};
    render::GraphicDescriptor16 dimmed {};
    const std::uint32_t color = 0xFFFFFFFFu;
    const std::uint32_t dimmedColor = 0x80FFFFFFu;
    descriptor.color = color;
    dimmed.color = dimmedColor;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    dimmed.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    render::ClearTextQueueTail_456D50(3);
    static_cast<void>(render::DrawText_456780(0, 0, 3, 1, 0, L"", 0, 0));
    const std::int8_t mode = std::bit_cast<std::int8_t>(inventory.selectionMode);
    if (mode != 1 && mode != 2) {
        return;
    }
    for (std::int32_t position = 0; position < 20; ++position) {
        const auto& item = callbackWindow.ownerSession->WorldScene().playerItems[position + 8];
        if (item.used == 0) {
            continue;
        }
        const WindowInstance* const window = currentWindow;
        auto* const elementPtr = window->FindElementById(elementId);
        if (elementPtr) {
            const WindowElement& element = (*elementPtr);
            const std::int32_t x = element.x + 50 * (position % 5) + window->x + 39;
            const std::int32_t y = element.y + 50 * (position / 5) + window->y + 73;
            if (mode == 1 ? WindowInventory_IsMode1Blocked(item) : (*reinterpret_cast<const unsigned char*>(&item.flags) & 0x60u) != 0) {
                static_cast<void>(cg::render::DrawGraphic(x, y, 223, 23040, 0, nullptr));
            }
            if (occupancy[position + 8] != 0) {
                cg::render::DrawGraphicHover(
                    static_cast<std::uint16_t>(x - 24), static_cast<std::uint16_t>(y - 24),
                    static_cast<std::uint16_t>(x + 24), static_cast<std::uint16_t>(y + 24),
                    223, 249, 0);
                static_cast<void>(cg::render::DrawItemIcon(item, x, y, 223, &dimmed));
            } else {
                static_cast<void>(cg::render::DrawItemIcon(item, x, y, 223, &descriptor));
            }
            const std::int32_t count = item.count;
            if (count > 0) {
                cg::text::FormatTo(buffer, L"{:3}", count);
                static_cast<void>(render::DrawText_456780(
                    std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x - 3)),
                    std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 7)),
                    3, 1, 1, buffer, 0, 0));
            }
        }
    }
}

// 原函数：0x00488B10。
static std::int32_t WindowInventory_Draw(WindowInstance& callbackWindow, const std::int32_t)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    if (callbackWindow.windowMoveConsumesMouse) {
        // 拖窗只屏蔽交互；静态物品与金额仍沿原坐标、调色和排队顺序绘制一次。
        WindowInventory_RefreshMoney(callbackWindow, 0, MouseFlag_None);
        WindowInventory_RefreshExtraValue(callbackWindow, 0, MouseFlag_None);
        if (const auto* items = currentWindow->FindElementById(WindowInventoryElementId::HandleItems);
            items && items->visible == 1 && items->hitable && !items->removed && !items->detaching && !items->parentId) {
            if (items->mouseCallback == WindowInventory_HandleItems)
                WindowInventory_DrawBagItems(callbackWindow, items->elementId);
            else if (items->mouseCallback == WindowInventory_HandleItemSelection)
                WindowInventory_DrawSelectionItems(callbackWindow, items->elementId);
        }
        if (const auto* equipment = currentWindow->FindElementById(WindowInventoryElementId::HandleEquipment);
            equipment && equipment->visible == 1 && equipment->hitable
                && !equipment->removed && !equipment->detaching && !equipment->parentId) {
            if (equipment->mouseCallback == WindowInventory_HandleEquipment)
                WindowInventory_DrawEquipmentItems(callbackWindow, equipment->elementId);
            else if (equipment->mouseCallback == WindowInventory_DrawBlockedEquipment)
                WindowInventory_DrawBlockedEquipment(callbackWindow, equipment->elementId, MouseFlag_None);
        }
    }
    const auto* arcaneButton = currentWindow->FindElementById(WindowInventoryElementId::Arcane);
    if (arcaneButton && arcaneButton->visible) {
        auto& session = *currentWindow->ownerSession;
        const bool open = WindowInventory_ArcaneOpen(session);
        const bool pressed = arcaneButton->mouseState == WindowMouseState_Press && WindowDrag_ReadKind(session) == 0;
        const bool hover = arcaneButton->mouseState == WindowMouseState_Hover;
        const int x = currentWindow->x + arcaneButton->x, y = currentWindow->y + arcaneButton->y;
        const int width = arcaneButton->width, height = arcaneButton->height;
        detail::arcaneButtonSkin::Draw(x, y, width, height, detail::arcaneButtonSkin::Label::Astrolabe, hover, open, pressed);
    }
    static constexpr std::wstring_view selectionText586B14[] { // 原常量参考：0x00586B14。
        L"选好想盖印的物品，", L"单点滑鼠左键，", L"可盖下印记。", L"单点滑鼠右键即结束。",
    };
    static constexpr std::wstring_view selectionText586B5C[] { // 原常量参考：0x00586B5C。
        L"选好想掩埋的物品，", L"单点滑鼠左键可掩埋物品。", L"单点滑鼠右键即结束。", L"",
    };
    const std::uint8_t mode = inventory.selectionMode;
    if (mode == 0) {
        const std::int32_t selected = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value10);
        if (selected >= 0) {
            const std::int32_t page = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value14);
            static_cast<void>(WindowItem_DrawEquipmentTooltip(*callbackWindow.ownerSession, selected, page));
        }
    } else if (mode == 1 || mode == 2) {
        const std::wstring_view* const text = mode == 1 ? selectionText586B14 : selectionText586B5C;
        const bool top =
            (callbackWindow.ownerSession->UiFrame().mouse.state->mouseY < 240);
        const std::int32_t y = (callbackWindow.ownerSession->UiFrame().mouse.state->mouseY + static_cast<std::int32_t>(top ? 60 : -174));
        const bool left =
            (callbackWindow.ownerSession->UiFrame().mouse.state->mouseX < 320);
        const std::int32_t x = (callbackWindow.ownerSession->UiFrame().mouse.state->mouseX + static_cast<std::int32_t>(left ? 60 : -257));
        WindowItem_DrawDescriptionLines(
            *callbackWindow.ownerSession,
            x, y, L"", 0, text, 31, 4, nullptr, 0);
    }
    const std::int32_t mappedImage =
        character_select::ResolveCharacterImageForVersion(*callbackWindow.ownerSession, callbackWindow.ownerSession->WorldScene().player->imageNo);
    auto* const element6 = currentWindow->FindElementById(WindowInventoryElementId::Element6);
    if (element6) {
        cg::yobi::SetYobiActionField2A8(
            element6->data.animation->action, mappedImage);
    }
    auto* const element62 = currentWindow->FindElementById(WindowInventoryElementId::Element6);
    if (element62) {
        cg::yobi::SetYobiActionField2B8(
            element62->data.animation->action, cg::yobi::YobiDirection_Down);
    }
    const std::int32_t imageNo = callbackWindow.ownerSession->WorldScene().player->imageNo;
    if (imageNo >= 110350 && imageNo <= 110373) {
        auto* const element63 = currentWindow->FindElementById(WindowInventoryElementId::Element6);
        if (element63) {
            cg::yobi::AddYobiActionDrawFlags(
                element63->data.animation->action, 4);
        }
    }
    const auto* sort = currentWindow->FindElementById(WindowInventoryElementId::SortBag);
    auto* wallet = currentWindow->FindElementById(WindowInventoryElementId::HandleMoney);
    if (!sort || !sort->visible || sort->mouseCallback != WindowInventory_SortBag
        || !wallet || wallet->type != WindowElementType_Graphic) {
        WindowRuntime_DrawCurrent(callbackWindow);
        return 1;
    }

    const auto drawPart = [&](int sx, int sy, int x, int y, int width, int height) {
        const render::PngRectangle frame{sx, sy, sx + width, sy + height};
        return render::DrawPngImage(InventoryBarImage, &frame, currentWindow->x + x, currentWindow->y + y,
            width, height, 0xFFFFFFFFu, 223);
    };
    const auto drawButton = [&](const WindowElement& button, std::wstring_view caption, bool enabled,
                                bool hovered, bool pressed) {
        detail::arcaneButtonSkin::DrawTextButton(currentWindow->x + button.x, currentWindow->y + button.y,
            button.width, button.height, caption, hovered, false, pressed, enabled);
    };
    drawButton(*sort, L"整理", WindowInventory_CanSort(*currentWindow->ownerSession),
        sort->mouseState == WindowMouseState_Hover, sort->mouseState == WindowMouseState_Press);
    const auto* bar = currentWindow->FindElementById(WindowInventoryElementId::AmountBar);
    if (!bar || !bar->visible) {
        WindowRuntime_DrawCurrent(callbackWindow);
        return 1;
    }

    // 原生数字按右边界反排。长数值换用小字，超出图标旁的空间时让出图标位置，保留所有位数。
    const auto drawAmount = [&](WindowInventoryElementId id, std::wstring_view text, bool gold) {
        auto* number = currentWindow->FindElementById(id);
        if (!number) return;
        const auto first = text.find_first_not_of(L' ');
        if (first != std::wstring_view::npos) text.remove_prefix(first);
        number->data.number->style = text.size() > (gold ? 7u : 6u) ? 0 : 3;
        if (text.size() > 8) return;
        const int iconX = gold ? 108 : (text.size() == 8 ? 26 : 28);
        drawPart(gold ? 104 : 84, InventoryBarHeight, iconX, 28, gold ? 14 : 20, 17);
    };
    drawAmount(WindowInventoryElementId::RefreshExtraValue, inventory.valueText, false);
    drawAmount(WindowInventoryElementId::RefreshMoney, inventory.moneyText, true);

    // 沿用钱包回调决定的悬停、数量窗保持按下状态，仅在本次绘制中跳过原宽图。
    auto& walletImage = wallet->data.graphic->imageNo;
    const int original = walletImage;
    drawButton(*wallet, L"钱包", true, original == 244293, original == 244292);
    walletImage = 0;
    WindowRuntime_DrawCurrent(callbackWindow);
    walletImage = original;
    return 1;
}

// 原函数：0x00488C50。
static std::int32_t WindowInventory_ButtonClose(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    if (graphicElement) {
        auto* const graphic = graphicElement->data.graphic;
        graphic->imageNo = 243000;
        if ((state & MouseFlag_Hover) != 0) {
            graphic->imageNo = 243002;
            uiFrame.hoverText = L"关闭这个视窗。";
        }
        if ((state & MouseFlag_LDownEvent) == 0) {
            return 0;
        }
        inventory.normalSelector.initialized3E8 = 0;
        graphic->imageNo = 243001;
    }
    currentWindow->state |= 0x8000u;
    static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
    return 1;
}

// MDR01：原488CF0完整18条；动作BYTE bit7/场景门槛原短路，玩家Y后X→woz金额；void只承副作用，全callback ABI待。
// 原函数：0x00488CF0。
static void WindowInventory_DropMoney(session::ClientSession& session, const std::int32_t amount)
{
    if ((world::ReadPlayerActionFlagsByte(session) & 0x80u) == 0
        && world::IsObservationSceneTransitionActive_440B50(session) == 0) {
        const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
        const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
        static_cast<void>(session.Connection().DropGoldRequest(x, y, amount));
    }
}

// MDR01：原488D30完整91条；held graphic/三fresh窗口匹配，开框后重读金额、图号优先序及S32 0/1保持。
// 原函数：0x00488D30。
static std::int32_t WindowInventory_HandleMoney(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    if (graphicElement) {
        auto* const graphic = graphicElement->data.graphic;
        std::int32_t consumed = 0;
        if ((state & MouseFlag_Hover) != 0) {
            uiFrame.hoverText = L"想放钱在地面时使用此按键。";
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].window != nullptr && WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value20 == 14
                && WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value24 == static_cast<std::uint32_t>(index)) {
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
            } else {
                const std::int32_t amount = callbackWindow.ownerSession->WorldScene().player->valueFC;
                static_cast<void>(cg::yobi::CreateQuantityWindowOpeningAnimation_48AC60(
                    *callbackWindow.ownerSession, 14, index, 244310, amount, amount, 0, WindowInventory_DropMoney, 1, 0, 0));
            }
            consumed = 1;
        }
        if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].window != nullptr && WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value20 == 14
            && WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value24 == static_cast<std::uint32_t>(index)) {
            const std::int32_t amount = callbackWindow.ownerSession->WorldScene().player->valueFC;
            WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value10 = static_cast<std::uint32_t>(amount);
            WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value14 = static_cast<std::uint32_t>(amount);
        }
        graphic->imageNo = 244291;
        if ((state & MouseFlag_Hover) != 0) {
            graphic->imageNo = 244293;
        }
        if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].window != nullptr && WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value20 == 14
            && WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Quantity].value24 == static_cast<std::uint32_t>(index)) {
            graphic->imageNo = 244292;
        }
        return consumed;
    }
    return 0;
}

// 原函数：0x00488E60。
static std::int32_t WindowInventory_RefreshMoney(WindowInstance& callbackWindow, const ElementId, const std::int32_t)
{
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    cg::text::FormatTo(inventory.moneyText, L"{:10}", callbackWindow.ownerSession->WorldScene().player->valueFC);
    return 0;
}

// 原函数：0x00488E80。
static std::int32_t WindowInventory_RefreshExtraValue(WindowInstance& callbackWindow, const ElementId, const std::int32_t)
{
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    cg::text::FormatTo(inventory.valueText, L"{:10}", callbackWindow.ownerSession->WorldScene().player->value15BCC);
    return 0;
}

// 原函数：0x00488FB0。
std::int32_t WindowInventory_HandleItems(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    auto* const occupancy = reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data());
    std::int32_t consumed = 0;
    std::uint8_t events = static_cast<std::uint8_t>(state);
    if (state != 0) {
        inventory.normalSelector.value3FC = 0;
    }
    auto& session=*callbackWindow.ownerSession;
    if ((events & (MouseFlag_Dragging | MouseFlag_DragFinish)) && WindowDrag_ReadKind(session)==arcane::socketDragKind) {
        const bool finish=(events & MouseFlag_DragFinish)!=0;
        const int x=finish?WindowDrag_ReadX(session):uiFrame.mouse.state->mouseX;
        const int y=finish?WindowDrag_ReadY(session):uiFrame.mouse.state->mouseY;
        const int socket=WindowDrag_ReadSourceIndex(session);
        auto& arcaneState=session.TacticalProtocol().arcane;
        const int page=uiFrame.native.business.bagCurrentPage;
        if(const auto* element=callbackWindow.FindElementById(elementId);
           element && !callbackWindow.scriptHidden && !(callbackWindow.state&0x8000u) &&
           inventory.selectedItem<0 && arcane::sameSocketSource(arcaneState,socket,page)) {
            const int dx=x-callbackWindow.x-element->x-15,dy=y-callbackWindow.y-element->y-48;
            if(const int visible=arcane::bagDropSlot(dx,dy);visible>=8) {
                const bool empty=!occupancy[visible] && !session.WorldScene().playerItems[visible].used;
                uiFrame.hoverText=empty?L"松开卸下，自动放入背包空格":L"请拖到背包空格";
                if(finish && empty)(void)arcane::Unequip(session,socket);
            }
        }
        if(finish)WindowDrag_Reset(session);
        events=0;consumed=1;
    }
    if ((events & (MouseFlag_Dragging | MouseFlag_DragFinish)) != 0 && WindowDrag_ReadKind(*callbackWindow.ownerSession) != 2) {
        events &= static_cast<std::uint8_t>(~(MouseFlag_Dragging | MouseFlag_DragFinish));
        consumed = 1;
    }
    if ((events & MouseFlag_DragFinish) != 0) {
        const std::int32_t dropX = WindowDrag_ReadX(*callbackWindow.ownerSession);
        const std::int32_t dropY = WindowDrag_ReadY(*callbackWindow.ownerSession);
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        const WindowInstance* const window = currentWindow;
        for (std::int32_t position = 0; position < 20; ++position) {
            if (occupancy[position + 8] != 0) {
                continue;
            }
            auto* const elementPtr = window->FindElementById(elementId);
            if (elementPtr) {
                const WindowElement& element = (*elementPtr);
                const std::int32_t left = element.x + 50 * (position % 5) + window->x + 15;
                const std::int32_t top = element.y + 50 * (position / 5) + window->y + 48;
                if (dropX >= left + 48 || left > dropX || dropY >= top + 48 || top > dropY) {
                    continue;
                }
            }
            if (std::bit_cast<std::int8_t>(WindowRuntime_Settings(*callbackWindow.ownerSession).inventoryActorSelection) > 0 && source < 6) {
                WindowItem_TransferQuantity(*callbackWindow.ownerSession, 1, source, 0, position + 8);
            } else if (source != position + 8) {
                WindowItem_RequestTransfer(*callbackWindow.ownerSession, 14, index, source, position + 8);
            }
            break;
        }
        WindowDrag_Reset(*callbackWindow.ownerSession);
    }
    std::int32_t hovered = -1;
    if ((events & (MouseFlag_Hover | MouseFlag_Dragging)) != 0) {
        for (std::int32_t position = 0; position < 20; ++position) {
            if (occupancy[position + 8] != 0) {
                continue;
            }
            const WindowInstance* const window = currentWindow;
            auto* const elementPtr = window->FindElementById(elementId);
            if (elementPtr) {
                const WindowElement& element = (*elementPtr);
                const std::int32_t left = element.x + 50 * (position % 5) + window->x + 15;
                const std::int32_t top = element.y + 50 * (position / 5) + window->y + 48;
                if (cg::ui::HitTestMouseRect_5049A0(*callbackWindow.ownerSession, left, top, left + 48, top + 48, -1) != 0) {
                    hovered = position;
                    break;
                }
            }
        }
    }
    if (WindowDrag_ReadKind(*callbackWindow.ownerSession) != 0 && (events & MouseFlag_Dragging) != 0 && WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession) >= 100
        && (callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].flags & 0x60u) != 0) {
        hovered = -1;
    }
    if ((events & MouseFlag_LDownEvent) != 0) {
        currentWindow->state |= 0x2000u;
    }
    if (inventory.backpackHover != hovered) {
        WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value14 = 0;
    }
    inventory.backpackHover = hovered;
    if (inventory.selectedItem < 0 && hovered >= 0
        && (platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession) & platform::LegacyMouseEdge_LDblClick) != 0) {
        if (WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 14 || WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 0) {
            const auto& item = callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8];
            if (item.used && item.itemType==240 && arcane::CanOperate(session)) {
                // 不走普通物品的使用回调。先结束第一次单击产生的指针持有。
                WindowDrag_ResetMouse(session);
                session.TacticalProtocol().arcane.drag.reset();
                (void)arcane::QuickEquip(session,hovered+8);
            } else if (item.used != 0 && (item.canUseInField & 1u) != 0) {
                if (item.imageNo == 26569) {
                    WindowInstance* const window = currentWindow;
                    inventory.selectionMode = 1;
                    if (auto* const handleItemsElement = window->FindElementById(WindowInventoryElementId::HandleItems); handleItemsElement) handleItemsElement->mouseCallback = WindowInventory_HandleItemSelection;
                    if (auto* const handleEquipmentElement = currentWindow->FindElementById(WindowInventoryElementId::HandleEquipment); handleEquipmentElement) handleEquipmentElement->mouseCallback = WindowInventory_DrawBlockedEquipment;
                    static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 77, 320));
                    inventory.currentItem = hovered + 8;
                    ++occupancy[inventory.currentItem];
                    static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
                    static_cast<void>(WindowDrag_Start(*callbackWindow.ownerSession, 1, 0, nullptr));
                } else {
                    if ((world::ReadPlayerActionFlags(*callbackWindow.ownerSession) & 0x80u) == 0
                        && world::IsObservationSceneTransitionActive_440B50(*callbackWindow.ownerSession) == 0) {
                        const std::int8_t mode = std::bit_cast<std::int8_t>(WindowRuntime_Settings(*callbackWindow.ownerSession).inventoryActorSelection);
                        inventory.currentItem = hovered + 8;
                        const std::int32_t group = mode > 0
                            ? WindowItemSelector_ReadSelectedPet(&inventory.normalSelector) + 1 : 0;
                        const std::int32_t y =
                            static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerY);
                        const std::int32_t x =
                            static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerX);
                        static_cast<void>(callbackWindow.ownerSession->Connection().BeginItemUseRequest(x, y, hovered + 8, group));
                        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 77, 320));
                    }
                    static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
                }
            } else {
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
                static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
            }
        }
        consumed = 1;
    } else if ((events & MouseFlag_Hover) != 0 && hovered >= 0) {
        if ((events & MouseFlag_LDownEvent) != 0) {
            if (callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].used != 0) {
                arcane::RememberCrystalDrag(*callbackWindow.ownerSession, hovered + 8);
                static_cast<void>(WindowItemDrag_Start(*callbackWindow.ownerSession, hovered + 8, 1));
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            }
            consumed = 1;
        }
        if ((platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession) & platform::LegacyMouseEdge_RDown) != 0) {
            if (callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].used != 0) {
                std::int32_t page = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value14);
                const std::int32_t pages = callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].pages;
                ++page;
                WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value14 = static_cast<std::uint32_t>(page);
                if (page >= pages) {
                    WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value14 = 0;
                }
            }
            consumed = 1;
        }
    }
    if (WindowDrag_ReadKind(*callbackWindow.ownerSession) == 2) {
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        if (source >= 8) {
            const WindowInstance* const window = currentWindow;
            auto* const elementPtr = window->FindElementById(elementId);
            if (elementPtr) {
                const WindowElement& element = (*elementPtr);
                const std::int32_t left = element.x + 50 * ((source - 8) % 5) + window->x + 15;
                const std::int32_t top = element.y + 50 * ((source - 8) / 5) + window->y + 48;
                cg::render::DrawGraphicHover(
                    static_cast<std::uint16_t>(left + 2), static_cast<std::uint16_t>(top + 2),
                    static_cast<std::uint16_t>(left + 46), static_cast<std::uint16_t>(top + 46),
                    223, 254, 0);
            }
        }
    }
    if (hovered >= 0) {
        const WindowInstance* const window = currentWindow;
        auto* const elementPtr = window->FindElementById(elementId);
        if (elementPtr) {
            const WindowElement& element = (*elementPtr);
            const std::int32_t left = element.x + 50 * (hovered % 5) + window->x + 15;
            const std::int32_t top = element.y + 50 * (hovered / 5) + window->y + 48;
            cg::render::DrawGraphicHover(
                static_cast<std::uint16_t>(left), static_cast<std::uint16_t>(top),
                static_cast<std::uint16_t>(left + 48), static_cast<std::uint16_t>(top + 48),
                223, callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex, 0);
        }
        const auto& item = callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8];
        if (item.used != 0) {
            WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value10 = static_cast<std::uint32_t>(hovered + 8);
            if (!item.memo.empty() && (item.flags & 0x100u) != 0) {
                uiFrame.hoverText = item.name + L"[kok]";
                uiFrame.itemHoverText = uiFrame.hoverText;
            } else if ((item.flags & 0x200u) != 0) {
                uiFrame.hoverText = item.memo + L"[han]";
            }
        }
    }
    WindowInventory_DrawBagItems(callbackWindow, elementId);
    return consumed;
}

// IER01：原584条；装备拖放/使用/显示保持，两物品BYTE及动作BYTE明确，selected先于hover写回；全生产消费/运行待。
// 原函数：0x00489760。
std::int32_t WindowInventory_HandleEquipment(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    static constexpr const wchar_t* playerHints[] {
        L"装备头部防具的位置。",
        L"装备身体防具的位置。",
        L"装备武器跟盾的位置。",
        L"装备武器跟盾的位置。",
        L"装备脚部防具的位置。",
        L"装备装饰品的位置。",
        L"装备装饰品的位置。",
        L"装备水晶的位置。",
    };
    static constexpr const wchar_t* petHints[] {
        L"装备晶石的位置。",
        L"装备防具的位置。",
        L"装备项圈的位置。",
        L"装备饰品的位置。",
        L"装备饰品的位置。",
        L"装备饰品的位置。",
    };
    world::PlayerItemRecord* items;
    std::int32_t count;
    if (!WindowItemSelector_GetItemList_4C72C0(*callbackWindow.ownerSession, &inventory.normalSelector, &items, &count)) {
        return 0;
    }
    auto* const occupancy = reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data());
    std::int32_t consumed = 0;
    std::uint8_t events = static_cast<std::uint8_t>(state);
    if ((events & (MouseFlag_Dragging | MouseFlag_DragFinish)) != 0 && (WindowDrag_ReadKind(*callbackWindow.ownerSession) != 2 || WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession) >= 100)) {
        events &= static_cast<std::uint8_t>(~(MouseFlag_Dragging | MouseFlag_DragFinish));
        consumed = 1;
    }
    if ((events & MouseFlag_DragFinish) != 0) {
        const std::int32_t dropX = WindowDrag_ReadX(*callbackWindow.ownerSession);
        const std::int32_t dropY = WindowDrag_ReadY(*callbackWindow.ownerSession);
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        for (std::int32_t position = 0; position < count; ++position) {
            if (occupancy[position] != 0) {
                continue;
            }
            const std::int32_t left = WindowItemSelector_ReadScreenX(&callbackWindow, &inventory.normalSelector, index, position, -24);
            const std::int32_t top = WindowItemSelector_ReadScreenY(&callbackWindow, &inventory.normalSelector, index, position, -24);
            if (dropX >= left + 48 || left > dropX || dropY >= top + 48 || top > dropY) {
                continue;
            }
            if (std::bit_cast<std::int8_t>(WindowRuntime_Settings(*callbackWindow.ownerSession).inventoryActorSelection) <= 0) {
                if (source != position) {
                    WindowItem_RequestTransfer(*callbackWindow.ownerSession, 14, index, source, position);
                }
            } else if (source < 6) {
                if (position >= 6) {
                    WindowItem_TransferQuantity(*callbackWindow.ownerSession, 1, source, 0, position);
                }
            } else if (position < 6) {
                WindowItem_TransferQuantity(*callbackWindow.ownerSession, 0, source, 1, position);
            } else {
                WindowItem_RequestTransfer(*callbackWindow.ownerSession, 14, index, source, position);
            }
            break;
        }
        WindowDrag_Reset(*callbackWindow.ownerSession);
    }
    std::int32_t hovered = -1;
    if ((events & (MouseFlag_Hover | MouseFlag_Dragging)) != 0) {
        for (std::int32_t position = 0; position < count; ++position) {
            if (occupancy[position] != 0) {
                continue;
            }
            const std::int32_t left = WindowItemSelector_ReadScreenX(&callbackWindow, &inventory.normalSelector, index, position, -24);
            const std::int32_t top = WindowItemSelector_ReadScreenY(&callbackWindow, &inventory.normalSelector, index, position, -24);
            if (cg::ui::HitTestMouseRect_5049A0(*callbackWindow.ownerSession, left, top, left + 48, top + 48, -1) != 0) {
                hovered = position;
                inventory.normalSelector.hoverIndex3F8 = position;
                break;
            }
        }
    }
    // 后续清hover不改变原来选中的物品引用及用于绘框的命中索引。
    auto* const item = items + hovered;
    const std::int32_t hitIndex = hovered;
    if ((events & MouseFlag_Hover) != 0 && hovered >= 0) {
        uiFrame.hoverText = WindowRuntime_Settings(*callbackWindow.ownerSession).inventoryActorSelection != 0 ? petHints[hovered] : playerHints[hovered];
    }
    if (WindowDrag_ReadKind(*callbackWindow.ownerSession) != 0 && (events & MouseFlag_Dragging) != 0 && WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession) >= 100) {
        hovered = -1;
    }
    if ((events & MouseFlag_LDownEvent) != 0) {
        currentWindow->state |= 0x2000u;
        if (hovered == -1 && callbackWindow.ownerSession->WorldScene().replyRecordF7C950.used != 0) {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            WindowInstance* const window = currentWindow;
            inventory.normalSelector.value3FC = 1;
            if (auto* const handleEquipmentElement = window->FindElementById(WindowInventoryElementId::HandleEquipment); handleEquipmentElement) handleEquipmentElement->mouseCallback = WindowInventory_TabPlayerAttributes;
            return consumed;
        }
    }
    if (inventory.equipmentHover != hovered) {
        WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value14 = 0;
    }
    const std::int32_t selectedItem = inventory.selectedItem;
    inventory.equipmentHover = hovered;
    if (selectedItem < 0 && hovered >= 0
        && (platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession) & platform::LegacyMouseEdge_LDblClick) != 0) {
        if (WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 14 || WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 0) {
            if (item->used != 0 && (*reinterpret_cast<const unsigned char*>(&item->canUseInField) & 1u) != 0) {
                if (item->imageNo == 26569) {
                    WindowInstance* const window = currentWindow;
                    inventory.selectionMode = 1;
                    if (auto* const handleItemsElement = window->FindElementById(WindowInventoryElementId::HandleItems); handleItemsElement) handleItemsElement->mouseCallback = WindowInventory_HandleItemSelection;
                    if (auto* const handleEquipmentElement = currentWindow->FindElementById(WindowInventoryElementId::HandleEquipment); handleEquipmentElement) handleEquipmentElement->mouseCallback = WindowInventory_DrawBlockedEquipment;
                    static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 77, 320));
                    const std::uint8_t previousOccupancy = occupancy[hovered];
                    inventory.currentItem = hovered;
                    occupancy[hovered] = static_cast<std::uint8_t>(previousOccupancy + 1u);
                    static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
                    static_cast<void>(WindowDrag_Start(*callbackWindow.ownerSession, 1, 0, nullptr));
                } else {
                    if ((world::ReadPlayerActionFlagsByte(*callbackWindow.ownerSession) & 0x80u) == 0
                        && world::IsObservationSceneTransitionActive_440B50(*callbackWindow.ownerSession) == 0) {
                        const std::int8_t mode = std::bit_cast<std::int8_t>(WindowRuntime_Settings(*callbackWindow.ownerSession).inventoryActorSelection);
                        inventory.currentItem = hovered;
                        if (mode > 0) {
                            const std::int32_t group = WindowItemSelector_ReadSelectedPet(&inventory.normalSelector) + 1;
                            static_cast<void>(callbackWindow.ownerSession->Connection().MoveItemBetweenOwnersRequest(group, hovered, 0, -1, -1));
                        } else {
                            const std::int32_t y =
                                static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerY);
                            const std::int32_t x =
                                static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerX);
                            static_cast<void>(callbackWindow.ownerSession->Connection().BeginItemUseRequest(x, y, hovered, 0));
                        }
                        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 77, 320));
                    }
                    static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
                }
            } else {
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
                static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
            }
        }
        consumed = 1;
    } else if ((events & MouseFlag_Hover) != 0 && hovered >= 0) {
        if ((events & MouseFlag_LDownEvent) != 0) {
            if (item->used != 0) {
                static_cast<void>(WindowItemDrag_Start(*callbackWindow.ownerSession, hovered, 1));
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            }
            consumed = 1;
        }
        if ((platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession) & platform::LegacyMouseEdge_RDown) != 0) {
            if (item->used != 0) {
                std::int32_t page = std::bit_cast<std::int32_t>(WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value14);
                ++page;
                WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value14 = static_cast<std::uint32_t>(page);
                if (page >= item->pages) {
                    WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value14 = 0;
                }
            }
            consumed = 1;
        }
    }
    if (WindowDrag_ReadKind(*callbackWindow.ownerSession) == 2) {
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        if (source < count) {
            const std::int32_t left = WindowItemSelector_ReadScreenX(&callbackWindow, &inventory.normalSelector, index, source, -24);
            const std::int32_t top = WindowItemSelector_ReadScreenY(&callbackWindow, &inventory.normalSelector, index, source, -24);
            cg::render::DrawGraphicHover(
                static_cast<std::uint16_t>(left + 2), static_cast<std::uint16_t>(top + 2),
                static_cast<std::uint16_t>(left + 46), static_cast<std::uint16_t>(top + 46),
                223, 254, 0);
        }
    }
    if (hovered >= 0) {
        const std::int32_t left = WindowItemSelector_ReadScreenX(&callbackWindow, &inventory.normalSelector, index, hitIndex, -24);
        const std::int32_t top = WindowItemSelector_ReadScreenY(&callbackWindow, &inventory.normalSelector, index, hitIndex, -24);
        cg::render::DrawGraphicHover(
            static_cast<std::uint16_t>(left), static_cast<std::uint16_t>(top),
            static_cast<std::uint16_t>(left + 48), static_cast<std::uint16_t>(top + 48),
            223, callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex, 0);
        if (item->used != 0) {
            WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Inventory].value10 = static_cast<std::uint32_t>(hovered);
            if (!item->memo.empty() && (item->flags & 0x100u) != 0) {
                uiFrame.hoverText = item->name + L"[kok]";
                uiFrame.itemHoverText = uiFrame.hoverText;
            } else if ((item->flags & 0x200u) != 0) {
                uiFrame.hoverText = item->memo + L"[han]";
            }
        }
    }
    WindowInventory_DrawEquipmentItems(callbackWindow, elementId);
    return consumed;
}

// 原函数：0x00489EE0。
static std::int32_t WindowInventory_TabPlayerAttributes(WindowInstance& callbackWindow, const ElementId, const std::int32_t state)
{
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    return WindowItemSelector_HandlePlayerAttributes(&callbackWindow, &inventory.normalSelector, state) ? 1 : 0;
}

// ISP01：原两mode选物/发送/独立取消及绘制保持，按钮和mode2 flags只读原BYTE。
// 原函数：0x00489F00。
std::int32_t WindowInventory_HandleItemSelection(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& npcDialog = callbackWindow.ownerSession->WorldScene().npcDialog;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    render::GraphicDescriptor16 descriptor {};
    descriptor.color = 0xFFFFFFFFu;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    std::uint8_t events = static_cast<std::uint8_t>(state);
    std::int32_t hovered = -1;
    std::int32_t consumed = 0;
    auto* const occupancy = reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data());
    if ((events & MouseFlag_Dragging) != 0 && WindowDrag_ReadKind(*callbackWindow.ownerSession) == 1 && WindowDrag_ReadFocusWindowId(*callbackWindow.ownerSession) == 14) {
        events |= MouseFlag_Hover;
        if ((static_cast<std::uint8_t>(platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession)) & platform::LegacyMouseEdge_LDown) != 0) {
            events |= MouseFlag_LDownEvent;
        }
    }
    if ((events & MouseFlag_Hover) != 0) {
        const std::int8_t mode = std::bit_cast<std::int8_t>(inventory.selectionMode);
        if (mode == 1 || mode == 2) {
            for (std::int32_t position = 0; position < 20; ++position) {
                const auto& item = callbackWindow.ownerSession->WorldScene().playerItems[position + 8];
                if (item.used == 0 || occupancy[position + 8] != 0) {
                    continue;
                }
                if (mode == 1 ? WindowInventory_IsMode1Blocked(item) : (*reinterpret_cast<const unsigned char*>(&item.flags) & 0x60u) != 0) {
                    continue;
                }
                const WindowInstance* const window = currentWindow;
                auto* const elementPtr = window->FindElementById(elementId);
                if (elementPtr) {
                    const WindowElement& element = (*elementPtr);
                    const std::int32_t left = element.x + 50 * (position % 5) + window->x + 15;
                    const std::int32_t top = element.y + 50 * (position / 5) + window->y + 48;
                    if (cg::ui::HitTestMouseRect_5049A0(*callbackWindow.ownerSession, left, top, left + 48, top + 48, -1) != 0) {
                        hovered = position;
                        break;
                    }
                }
            }
        }
    }
    if ((events & MouseFlag_LDownEvent) != 0) {
        currentWindow->state |= 0x2000u;
    }

    // 发送完成与右键取消各自执行；第二次退出不得因前面已清理而省略。
    const auto leaveSelection = [&]() {
        WindowInstance* const window = currentWindow;
        inventory.selectionMode = 0;
        if (auto* const handleItemsElement = window->FindElementById(WindowInventoryElementId::HandleItems); handleItemsElement) handleItemsElement->mouseCallback = WindowInventory_HandleItems;
        if (auto* const handleEquipmentElement = currentWindow->FindElementById(WindowInventoryElementId::HandleEquipment); handleEquipmentElement) handleEquipmentElement->mouseCallback = WindowInventory_HandleEquipment;
        const std::int32_t selected = inventory.currentItem;
        const std::int32_t dialog = npcDialog.type;
        --occupancy[selected];
        inventory.currentItem = -1;
        if (dialog == 29) {
            npcDialog.type = -1;
        }
        static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
    };
    std::wstring buffer;
    std::wstring escaped;
    if (hovered >= 0 && (events & MouseFlag_LDownEvent) != 0) {
        if (callbackWindow.ownerSession->WorldScene().playerItems[hovered + 8].used != 0) {
            const std::uint8_t mode = inventory.selectionMode;
            if (mode == 1) {
                const std::int32_t selected = inventory.currentItem;
                static_cast<void>(callbackWindow.ownerSession->Connection().SendItemTargetPair(hovered + 8, selected));
            } else if (mode == 2) {
                cg::text::FormatTo(buffer, L"{}", hovered + 8);
                escaped = input::EscapeTextAndNotify(buffer, 15);
                const std::int32_t target = npcDialog.target;
                const std::int32_t request = npcDialog.request;
                const std::int32_t y =
                    static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerY);
                const std::int32_t x =
                    static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerX);
                static_cast<void>(callbackWindow.ownerSession->Connection().SendDialogResponse(x, y, request, target, 0, escaped));
                leaveSelection();
            }
        }
        consumed = 1;
    }
    if ((static_cast<std::uint8_t>(platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession)) & platform::LegacyMouseEdge_RDown) != 0) {
        leaveSelection();
    }
    const std::int32_t imageNo = callbackWindow.ownerSession->WorldScene().playerItems[inventory.currentItem].imageNo;
    const std::int32_t mouseY =
        static_cast<std::int32_t>(callbackWindow.ownerSession->UiFrame().mouse.state->mouseY);
    const std::int32_t mouseX =
        static_cast<std::int32_t>(callbackWindow.ownerSession->UiFrame().mouse.state->mouseX);
    static_cast<void>(cg::render::DrawGraphic(mouseX, mouseY, 230, imageNo, 0, &descriptor));
    if (hovered >= 0) {
        const WindowInstance* const window = currentWindow;
        auto* const elementPtr = window->FindElementById(elementId);
        if (elementPtr) {
            const WindowElement& element = (*elementPtr);
            const std::int32_t left = element.x + 50 * (hovered % 5) + window->x + 15;
            const std::int32_t top = element.y + 50 * (hovered / 5) + window->y + 48;
            cg::render::DrawGraphicHover(
                static_cast<std::uint16_t>(left), static_cast<std::uint16_t>(top),
                static_cast<std::uint16_t>(left + 48), static_cast<std::uint16_t>(top + 48),
                223, callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex, 0);
        }
    }
    WindowInventory_DrawSelectionItems(callbackWindow, elementId);
    return consumed;
}

} // namespace detail

// 窗口函数实现。

// 原488400固定CF3B10；原内嵌+78预览借所属会话的固定对象。
// 原函数：0x00488400。
static detail::WindowItemSelectorState* WindowInventory_ConstructSelector(session::ClientSession& session)
{
    auto& inventory = session.UiFrame().native.inventory;
    return detail::WindowItemSelector_ConstructPreview(session, &inventory.normalSelector, 0);
}

// 原函数：0x004883F0；LCI01启动拥有者替代CRT构造／退出登记。
FirstItemSelectorStartup::FirstItemSelectorStartup(session::ClientSession& session)
{
    WindowInventory_ConstructSelector(session);
}

} // namespace cg::ui
