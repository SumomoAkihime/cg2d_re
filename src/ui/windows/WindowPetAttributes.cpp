#include "cg/session/ClientSession.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/world/SceneState.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "../TacticalStatusResistance.hpp"
#include "../../world/PlayerState.hpp"
#include "../../world/NameColors.hpp"
#include "../../world/WorldMapState.hpp"
#include "../../world/WorldUpdateDependencies.hpp"

namespace cg::ui {

// 固定元素ID；创建与业务查找使用同一枚举，0保留给自动分配。
enum class WindowPetAttributesElementId : ElementId {
    EditName = 1,
    ButtonClose = 2,
    SwitchPage = 3,
    Element4 = 4,
    SwitchPage_5 = 5,
    HandleButtons = 6,
    HandleButtons_7 = 7,
    HandleButtons_8 = 8,
    HandleButtons_9 = 9,
    HandleButtons_10 = 10,
    HandleButtons_11 = 11,
    HandleButtons_12 = 12,
    HandleButtons_13 = 13,
    HandleButtons_14 = 14,
    Element15 = 15,
    Element16 = 16,
    Element17 = 17,
    Element18 = 18,
    Element19 = 19,
    Element20 = 20,
    Element21 = 21,
    Element22 = 22,
    Element23 = 23,
    Element24 = 24,
    Element25 = 25,
    Element26 = 26,
    Element27 = 27,
    Element28 = 28,
    Element29 = 29,
    Element30 = 30,
    Element31 = 31,
    Element32 = 32,
    Element33 = 33,
    Element34 = 34,
    Element35 = 35,
    Element36 = 36,
    Element37 = 37,
    Element38 = 38,
    Element39 = 39,
    Element40 = 40,
    Element41 = 41,
    Element42 = 42,
    Element43 = 43,
    Element44 = 44,
    Element45 = 45,
    HandleSideArea = 46,
    SwitchEquipment = 67, // 四个宠物详情页的装备页签统一ID。
};

namespace detail {

// 回调与内部函数前置声明。

// 原函数：0x0048E430。
static std::int32_t WindowPetAttributes_HandleButtons(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 宠物详细属性九按钮，9..13发送加点。

// 原函数：0x0048DAB0。
static std::int32_t WindowPetAttributes_Update(WindowInstance& callbackWindow, std::int32_t value);

// 原函数：0x0048DD00。
static void WindowPetAttributes_Release(WindowInstance&);

// 控件载荷、窗口状态、组件表与原型。

static WindowGraphicData gWindowGraphic565680 {0x3BAF0, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00565680。

static WindowGraphicData gWindowGraphic5658D8 {0x3B53B, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005658D8。

// 战斗数值中列的最后两行，沿用魔攻、魔防的列宽和 15 px 行距。
constexpr int kDistanceLeft = 88, kDistanceTop = 234, kDistanceWidth = 66, kAttributePitch = 15;
static std::array<CombatAttributeValue,7> PetCombatAttributes(session::ClientSession& session) {
    std::array<CombatAttributeValue,7> values{{{L"攻击",{}},{L"魔攻",{}},{L"防御",{}},{L"魔防",{}},
        {L"敏捷",{}},{L"移动",{}},{L"射程",{}}}};
    const int displayed=session.UiFrame().native.business.selectedPetCC3E5C;
    if(displayed<0 || displayed>=5 || !session.WorldScene().petRecords)return values;
    const int slot=std::bit_cast<std::int16_t>(session.WorldScene().petPairs[displayed].index);
    if(slot<0 || slot>=5)return values;
    const auto& pet=(*session.WorldScene().petRecords)[slot];
    if(pet.used==0)return values;
    values[0].value=pet.values70[5];values[2].value=pet.values70[6];
    values[4].value=pet.values70[7];
    const auto& status=session.TacticalProtocol().statusResistances;
    const auto& magic=status.attributes[static_cast<std::size_t>(slot+1)];
    if(magic){values[1].value=magic->magicAttack;values[3].value=magic->magicDefense;}
    if(const auto& distances=status.distances[static_cast<std::size_t>(slot+1)]) {
        values[5].value=distances->movement;
        values[6].value=distances->range;
    }
    return values;
}
static std::int32_t PetCombatHover(WindowInstance& window,ElementId,std::int32_t state) {
    if (ShowAttributeHint(window, state))
        window.ownerSession->UiFrame().hoverText=L"魔防主要由强度提供基础成长。\n"+CombatAttributesText(PetCombatAttributes(*window.ownerSession));
    return 0;
}
static std::int32_t PetResistanceHover(WindowInstance& window,ElementId,std::int32_t state) {
    if (!ShowAttributeHint(window, state)) return 0;
    const int displayed=window.ownerSession->UiFrame().native.business.selectedPetCC3E5C;
    if(displayed>=0 && displayed<5) {
        const int slot=std::bit_cast<std::int16_t>(window.ownerSession->WorldScene().petPairs[displayed].index);
        if(slot>=0 && slot<5)window.ownerSession->UiFrame().hoverText=StatusResistancesText(*window.ownerSession,slot+1);
    }
    return 0;
}
static WindowElementPrototype gWindowElements566200[50] { // 原全局：0x00566200。
    {WindowElementType_Graphic, 186, 275, 35, 25, 1, {.graphic = &gPetEquipmentPageGraphic}, &WindowPetDetail_SwitchPage, -1, static_cast<ElementId>(WindowPetAttributesElementId::SwitchEquipment)},
    {WindowElementType_Input, 66, 31, 96, 12, 1, {.unusedValue = 0}, &WindowPetDetail_EditName, -1, static_cast<ElementId>(WindowPetAttributesElementId::EditName)},
    {WindowElementType_Graphic, 225, 9, 12, 12, 1, {.graphic = &gWindowGraphic565638}, &WindowRuntime_ButtonClose, -1, static_cast<ElementId>(WindowPetAttributesElementId::ButtonClose)},
    {WindowElementType_Graphic, 27, 275, 35, 25, 1, {.graphic = &gWindowGraphic5656B0}, &WindowPetDetail_SwitchPage, -1, static_cast<ElementId>(WindowPetAttributesElementId::SwitchPage)},
    {WindowElementType_Graphic, 80, 275, 35, 25, 1, {.graphic = &gWindowGraphic5656C8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element4)},
    {WindowElementType_Graphic, 133, 275, 35, 25, 1, {.graphic = &gWindowGraphic5656E0}, &WindowPetDetail_SwitchPage, -1, static_cast<ElementId>(WindowPetAttributesElementId::SwitchPage_5)},
    {WindowElementType_Graphic, 187, 28, 32, 16, 1, {.graphic = &gWindowGraphic565650}, &WindowPetAttributes_HandleButtons, -1, static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons)},
    {WindowElementType_Graphic, 175, 253, 49, 15, 1, {.graphic = &gWindowGraphic5658C0}, &WindowPetAttributes_HandleButtons, -1, static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_7)},
    {WindowElementType_Graphic, 21, 253, 13, 15, 1, {.graphic = &gWindowGraphic565878}, &WindowPetAttributes_HandleButtons, -1, static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_8)},
    {WindowElementType_Graphic, 65, 253, 13, 15, 1, {.graphic = &gWindowGraphic565890}, &WindowPetAttributes_HandleButtons, -1, static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_9)},
    {WindowElementType_Graphic, 61, 113, 10, 10, 1, {.graphic = &gWindowGraphic5658D8}, &WindowPetAttributes_HandleButtons, -1, static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_10)},
    {WindowElementType_Graphic, 61, 128, 10, 10, 1, {.graphic = &gWindowGraphic5658D8}, &WindowPetAttributes_HandleButtons, -1, static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_11)},
    {WindowElementType_Graphic, 61, 143, 10, 10, 1, {.graphic = &gWindowGraphic5658D8}, &WindowPetAttributes_HandleButtons, -1, static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_12)},
    {WindowElementType_Graphic, 61, 158, 10, 10, 1, {.graphic = &gWindowGraphic5658D8}, &WindowPetAttributes_HandleButtons, -1, static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_13)},
    {WindowElementType_Graphic, 61, 173, 10, 10, 1, {.graphic = &gWindowGraphic5658D8}, &WindowPetAttributes_HandleButtons, -1, static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_14)},
    {WindowElementType_Text, 66, 31, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element15)},
    {WindowElementType_Text, 63, 48, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element16)},
    {WindowElementType_Text, 55, 65, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element17)},
    {WindowElementType_Text, 140, 65, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element18)},
    {WindowElementType_Text, 44, 256, 0, 0, 1, {.text = &gWindowText565988}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element19)},
    {WindowElementType_Text, 93, 98, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element20)},
    {WindowElementType_Text, 93, 114, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element21)},
    {WindowElementType_Text, 93, 129, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element22)},
    {WindowElementType_Text, 93, 144, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element23)},
    {WindowElementType_Text, 93, 159, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element24)},
    {WindowElementType_Text, 93, 174, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element25)},
    {WindowElementType_Text, 93, 197, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element26)},
    {WindowElementType_Text, 93, 212, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element27)},
    {WindowElementType_Text, 155, 97, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element28)},
    {WindowElementType_Text, 205, 98, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element29)},
    {WindowElementType_Text, 155, 114, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element30)},
    {WindowElementType_Text, 205, 113, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element31)},
    {WindowElementType_Text, 155, 144, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element32)},
    {WindowElementType_Text, 205, 144, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element33)},
    {WindowElementType_Text, 155, 159, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element34)},
    {WindowElementType_Text, 205, 159, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element35)},
    {WindowElementType_Text, 155, 174, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element36)},
    {WindowElementType_Text, 205, 174, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element37)},
    {WindowElementType_Text, 155, 197, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element38)},
    {WindowElementType_Text, 205, 197, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element39)},
    {WindowElementType_Text, 155, 212, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element40)},
    {WindowElementType_Text, 205, 212, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element41)},
    {WindowElementType_Text, 155, 227, 0, 0, 1, {.text = &gWindowText565950}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element42)},
    {WindowElementType_Graphic, 18, 32, 0, 0, 1, {.graphic = &gWindowGraphic565680}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element43)},
    {WindowElementType_Graphic, 0, 0, 0, 0, 1, {.graphic = &gWindowGraphic565608}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element44)},
    {WindowElementType_Graphic, 14, 25, 0, 0, 1, {.graphic = &gWindowGraphic565620}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowPetAttributesElementId::Element45)},
    {WindowElementType_EventArea, 250, 0, 20, 130, 1, {.unusedValue = 0}, &WindowElement_HandleSideArea, -1, static_cast<ElementId>(WindowPetAttributesElementId::HandleSideArea)},
    {WindowElementType_EventArea, 18, 189, 130, 60, 1, {.unusedValue = 0}, &PetCombatHover, -1, 700},
    {WindowElementType_EventArea, 121, 81, 104, 90, 1, {.unusedValue = 0}, &PetResistanceHover, -1, 701},
    {WindowElementType_EventArea, kDistanceLeft, kDistanceTop, kDistanceWidth, 2*kAttributePitch, 1, {.unusedValue = 0}, &CombatDistanceHover, -1, 702},
};

static bool DrawPetAttributeLabels(const WindowInstance& window) {
    // 只替换中列末格，保留原图的敏捷、闪躲及其余所有分隔线。
    constexpr int left=18, top=32, splitX=kDistanceLeft-left, splitY=kDistanceTop-top;
    const auto draw=[&](int x,int y,int right,int bottom) {
        const render::PngRectangle source{x,y,right,bottom};
        return render::DrawPngImage(L"effects/arcane-ui/status-pet-labels.png",&source,
            window.x+left+x,window.y+top+y,right-x,bottom-y,0xFFFFFFFFu,0xDF)>=0;
    };
    if(!draw(0,0,208,splitY))return false;
    draw(0,splitY,splitX,217);
    draw(splitX+kDistanceWidth,splitY,208,217);
    const int x=window.x+kDistanceLeft, y=window.y+kDistanceTop;
    if(render::DrawPngImage(L"effects/arcane-ui/status-pet-distances.png",nullptr,
            x,y,kDistanceWidth,2*kAttributePitch,0xFFFFFFFFu,0xDF)<0) {
        // 旧资源目录缺少新标签时，使用客户端原生文字和同列的点线。
        const render::PngRectangle line{splitX,216,splitX+kDistanceWidth,217};
        for(int i=0;i<2;++i) {
            const int row=y+i*kAttributePitch;
            render::DrawText2_456670(static_cast<std::int16_t>(x),static_cast<std::int16_t>(row+1),
                3,12,100,i==0?L"移动":L"射程",0);
            render::DrawPngImage(L"effects/arcane-ui/status-pet-labels.png",&line,
                x,row+kAttributePitch-1,kDistanceWidth,1,0xFFFFFFFFu,0xDF);
        }
    }
    return true;
}

// 原型：窗口17；原全局：0x0054E5A0。
static std::int32_t DrawPetAttributes(WindowInstance& window, std::int32_t value) {
    if ((window.state & 0x8000u) || window.scriptHidden) return WindowRuntime_DrawDefault(window, value);
    // 旧图包可能未带宠物装备页签。按原控件当前图号回退，不替换命中区域及切页回调。
    if (const auto* tab = window.FindElementById(WindowPetAttributesElementId::SwitchEquipment);
        tab && tab->visible && tab->data.graphic) {
        const int image = tab->data.graphic->imageNo;
        std::int32_t sequence = 0;
        resource::GetGraphicMapNoIndex(image, &sequence);
        if (sequence == 0 && image >= 244474 && image <= 244476) {
            const int x = (image - 244474) * 40;
            const render::PngRectangle source{x, 0, x + 40, 25};
            render::DrawPngImage(L"effects/arcane-ui/status-equipment-tab.png", &source,
                window.x + tab->x, window.y + tab->y, 40, 25, 0xFFFFFFFFu, 0xDF);
        }
    }
    // 同层按入队逆序绘制。先登记透明标签和数值，原生底色、外框及按钮仍交给窗口绘制。
    const bool labels = DrawPetAttributeLabels(window);
    if (auto* original = window.FindElementById(WindowPetAttributesElementId::Element43))
        original->visible = labels ? 0 : 1;
    const bool noLegacyResistance = !labels && tactical::UnifiedAilmentsActive(*window.ownerSession);
    for (int index = 25; index <= 41; ++index) {
        if (auto* element = window.FindElementById(NativeElementKey(index)))
            element->visible = labels || (noLegacyResistance && index >= 31 && index <= 36) ? 0 : 1;
    }
    if (!labels) return WindowRuntime_DrawDefault(window, value);
    auto& session = *window.ownerSession;
    render::ClearTextQueueTail_456D50(3);
    std::array<CombatAttributeValue,3> modifiers{{{L"必杀",{}},{L"命中",{}},{L"闪躲",{}}}};
    std::array<CombatAttributeValue,1> loyalty{{{L"忠诚",{}}}};
    int subject=-1;
    const int displayed=session.UiFrame().native.business.selectedPetCC3E5C;
    if(displayed>=0 && displayed<5 && session.WorldScene().petRecords) {
        const int slot=std::bit_cast<std::int16_t>(session.WorldScene().petPairs[displayed].index);
        if(slot>=0 && slot<5) {
            const auto& pet=(*session.WorldScene().petRecords)[slot];
            if(pet.used!=0) {
                subject=slot+1;
                // 次属性包依次是必杀、反击、命中、闪躲。忠诚与宠物状态页取自主属性包同一字段。
                modifiers[0].value = pet.values70[17];
                modifiers[1].value = pet.values70[19];
                modifiers[2].value = pet.values70[20];
                loyalty[0].value = pet.values70[10];
            }
        }
    }
    DrawResistanceNumbers(session, subject, window.x + 170, window.y + 97, 53, 15, 21);
    DrawAttributeNumber(window.x + 223, window.y + 173, 34, loyalty[0].value);
    const auto combat=PetCombatAttributes(session);
    DrawCombatNumbers(std::span{combat}.first<6>(), window.x + 82, window.y + 205, 70, kAttributePitch);
    DrawAttributeNumber(window.x + 152, window.y + kDistanceTop + kAttributePitch + 1, 34, combat[6].value);
    for (int row = 0; row < 3; ++row)
        DrawAttributeNumber(window.x + 222, window.y + 205 + row * 15, 34, modifiers[row].value);
    render::ClearTextQueueTail_456D50(3);
    return WindowRuntime_DrawDefault(window, value);
}

WindowPrototype gWindowPrototypePetAttributes {0, 4, 365, 83, 245, 306, 0x80010101u, 50, gWindowElements566200, &WindowPetAttributes_Update, &DrawPetAttributes, &WindowPetAttributes_Release}; // 17: 54E5A0

// 窗口函数实现。

// 按钮显隐和长按期间的每次请求共用同一单项上限。
static std::int32_t WindowPetAttributes_AllocationLimit(const world::PetRuntimeRecord& pet)
{
    std::int32_t total = 0;
    for (std::int32_t attribute = 0; attribute < 5; ++attribute) {
        total += pet.values70[attribute];
    }
    total += pet.lvFlag6C;
    return total / 2;
}

// 窗口17完整属性刷新；显示逐项取号，加点判断单独固定宠物，见window_17.md。
// 原函数：0x00490780。
static std::uint32_t WindowPetAttributes_Refresh(WindowInstance* callbackWindow)
{
    WindowInstance* const currentWindow = callbackWindow;
    if (!currentWindow) return 0;
    auto& business = callbackWindow->ownerSession->UiFrame().native.business;
    world::PollPetNameColors(*callbackWindow->ownerSession);
    auto& inputs = currentWindow->ownerSession->UiFrame().native.inputs;
    const auto selectedPet = [&business, callbackWindow]() -> world::PetRuntimeRecord& {
        const auto index = std::bit_cast<std::int16_t>(
            callbackWindow->ownerSession->WorldScene().petPairs[business.selectedPetCC3E5C].index);
        return (*callbackWindow->ownerSession->WorldScene().petRecords)[index];
    };
    const auto copyTextAfterScan = [currentWindow](const std::int32_t element, const std::wstring_view text) {
        auto* elementsWindow = currentWindow;
        auto* const dataElement = elementsWindow->FindElementById(NativeElementKey(element));
        if (dataElement) {
            auto* const data = dataElement->data.text;
            data->text = text;
        }
        return;
    };
    const auto copyTextBeforeScan = [currentWindow](const std::int32_t element, const std::wstring_view text) -> std::size_t {
        auto* const dataElement = currentWindow->FindElementById(NativeElementKey(element));
        if (dataElement) {
            auto* const data = dataElement->data.text;
            const std::size_t length = text.size() + 1;
            data->text = text;
            return length;
        }
        return 0;
    };
    constexpr std::int32_t valueElements[] {
        14, 15, 16, 17, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28,
        29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41,
    };
    std::wstring buffer;
    const auto writeNumber = [&](const std::int32_t element, const std::int32_t value) {
        buffer = std::format(L"{:>3}", value);
        static_cast<void>(copyTextBeforeScan(element, buffer));
    };
    if (selectedPet().used != 0) {
        if (auto* const nameElement = currentWindow->FindElementById(WindowPetAttributesElementId::Element15); nameElement) {
            const std::int16_t nameColor = selectedPet().nameColor;
            nameElement->data.text->style.color = nameColor >= 0
                ? static_cast<std::uint8_t>(nameColor) : 0;
        }
        for (const std::int32_t element : valueElements) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(element)); indexedElement) indexedElement->visible = 1;
        }
        const bool customName = selectedPet().name6BD[0] != '\0';
        input::InputContext* const activeInput = currentWindow->ownerSession->UiFrame().inputState.currentContext;
        // 原名分支在输入身份判断前固定elements，自定义名分支在判断后读取。
        auto* originalNameElement = customName ? nullptr : currentWindow->FindElementById(WindowPetAttributesElementId::Element15);
        const bool battle = WindowRuntime_UsesTacticalHud(*currentWindow->ownerSession);
        if (battle) {
            const auto& pet = selectedPet();
            copyTextAfterScan(14, customName ? pet.name6BD.data() : pet.name6AC.data());
        } else if (activeInput == &inputs.petName) {
            if (customName) {
                if (auto* const element15 = currentWindow->FindElementById(WindowPetAttributesElementId::Element15); element15) element15->visible = 0;
            } else {
                if (originalNameElement) originalNameElement->visible = 0;
            }
            const std::wstring text = input::ContextText(*inputs.petNamePrototype.input.context);
            WindowInstance* const window = currentWindow;
            business.petNameDraftD45E74 = text;
            const std::int32_t y = window->y;
            const std::int32_t x = window->x;
            static_cast<void>(WindowInput_ActivateElement(*currentWindow->ownerSession, &inputs.petNamePrototype, x, y, 1));
        } else {
            if (customName) {
                if (auto* const element15 = currentWindow->FindElementById(WindowPetAttributesElementId::Element15); element15) element15->visible = 1;
                static_cast<void>(copyTextBeforeScan(14, business.petNameDraftD45E74));
            } else {
                if (originalNameElement) originalNameElement->visible = 1;
                copyTextAfterScan(14, business.petNameDraftD45E74);
            }
            const auto& compared = selectedPet();
            const wchar_t* const name = customName ? compared.name6BD.data() : compared.name6AC.data();
            const bool changed = business.petNameDraftD45E74.compare(name) != 0;
            auto* const element15 = currentWindow->FindElementById(WindowPetAttributesElementId::Element15);
            if (element15) {
                auto* const data = element15->data.text;
                data->style.color = changed ? 6
                    : compared.nameColor >= 0 ? static_cast<std::uint8_t>(compared.nameColor) : 0;
            }
        }
        const auto& compared = selectedPet();
        const wchar_t* const name = customName ? compared.name6BD.data() : compared.name6AC.data();
        const bool changed = business.petNameDraftD45E74.compare(name) != 0;
        if (auto* const handleButtonsElement = currentWindow->FindElementById(WindowPetAttributesElementId::HandleButtons); handleButtonsElement) handleButtonsElement->visible = !battle && changed ? 1 : 0;

        writeNumber(15, selectedPet().value08);
        const tactical::Unit* active = nullptr;
        const auto& snapshot = currentWindow->ownerSession->Tactical().latest;
        if (battle && snapshot && selectedPet().flags6AA == 2) {
            for (const auto& unit : snapshot->units) {
                if (unit.owner == snapshot->owner && unit.id != unit.owner && !unit.escaped) {
                    active = &unit;
                    break;
                }
            }
        }
        const std::int32_t maxHp = active ? active->maxHp : static_cast<std::int32_t>(selectedPet().values0C[1]);
        const std::int32_t hp = active ? active->hp : static_cast<std::int32_t>(selectedPet().values0C[0]);
        buffer = std::format(L"{:>4}/{:>4}", hp, maxHp);
        copyTextAfterScan(16, buffer);
        const std::int32_t maxFp = active ? active->maxMp : static_cast<std::int32_t>(selectedPet().values0C[3]);
        const std::int32_t fp = active ? active->mp : static_cast<std::int32_t>(selectedPet().values0C[2]);
        buffer = std::format(L"{:>4}/{:>4}", fp, maxFp);
        copyTextAfterScan(17, buffer);
        writeNumber(19, selectedPet().lvFlag6C);
        for (std::int32_t attribute = 0; attribute < 5; ++attribute) {
            writeNumber(20 + attribute, selectedPet().values70[attribute]);
        }
        writeNumber(25, selectedPet().values70[10]);
        writeNumber(26, selectedPet().value6A4);
        constexpr std::int32_t valueIndexes[] {17, 19, 18, 20, 11, 14, 12, 15, 13, 16, 5, 8, 6, 9, 7};
        const bool newResistances=tactical::UnifiedAilmentsActive(*callbackWindow->ownerSession);
        for (std::int32_t index = 0; index < 15; ++index) {
            const bool resistance=index>=4 && index<=9;
            if(resistance) {
                if(auto* element=currentWindow->FindElementById(NativeElementKey(27+index)))element->visible=newResistances?0:1;
            }
            if(!resistance || !newResistances)writeNumber(27 + index, selectedPet().values70[valueIndexes[index]]);
        }

        for (std::int32_t element = 9; element <= 13; ++element) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(element)); indexedElement) indexedElement->visible = 0;
        }
        const auto& allocationPet = selectedPet();
        if (!battle && allocationPet.lvFlag6C > 0) {
            const std::int32_t threshold = WindowPetAttributes_AllocationLimit(allocationPet);
            for (std::int32_t attribute = 0; attribute < 5; ++attribute) {
                if (allocationPet.values70[attribute] < threshold) {
                    if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(9 + attribute)); indexedElement) indexedElement->visible = 1;
                }
            }
        }
    } else {
        for (const std::int32_t element : valueElements) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(element)); indexedElement) indexedElement->visible = 0;
        }
        for (std::int32_t element = 9; element <= 13; ++element) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(element)); indexedElement) indexedElement->visible = 0;
        }
    }
    buffer = std::format(L"{}/{}", business.selectedPetCC3E5C + 1, 5);
    return static_cast<std::uint32_t>(copyTextBeforeScan(18, buffer));
}

// 窗口17初始化仅采样名称/序号并发声，不代替窗口16的拖动槽初始化。
// 原函数：0x0048DAB0。
static std::int32_t WindowPetAttributes_Update(WindowInstance& callbackWindow, const std::int32_t value)
{
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    auto& inputs = callbackWindow.ownerSession->UiFrame().native.inputs;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    if (WindowRuntime_UsesTacticalHud(*callbackWindow.ownerSession)) {
        // 信息卡为只读视图，不能启动改名输入或写回地图上的宠物编辑草稿。
        auto& session = *callbackWindow.ownerSession;
        const int row = session.UiFrame().tacticalHud.battlePetRow;
        const auto& world = session.WorldScene();
        const int slot = row >= 0 && row < 5 ? world.petPairs[row].index : -1;
        if (!world.petRecords || slot < 0 || slot >= 5 || !(*world.petRecords)[slot].used
            || (*world.petRecords)[slot].flags6AA != 2) {
            callbackWindow.state |= 0x8000u;
            return 1;
        }
        business.selectedPetCC3E5C = row;
        if (value == -1) static_cast<void>(audio::PlaySe_52C450(session, 56, 320));
        static_cast<void>(WindowPetAttributes_Refresh(&callbackWindow));
        return 1;
    }
    if (value == -1) {
        static_cast<void>(WindowPetDetail_SavePetSequences(*callbackWindow.ownerSession));
        WindowPetDetail_InitializeDraft(&callbackWindow);
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 56, 320));
        return 1;
    }
    if (business.selectedPetCC3E5C != business.previousPetCC4888) {
        WindowPetDetail_InitializeDraft(&callbackWindow);
    }
    business.previousPetCC4888 = business.selectedPetCC3E5C;
    if (WindowPetDetail_HasPetSequenceChanges(*callbackWindow.ownerSession) != 0 || WindowPetDetail_ReadDraftFlag(*callbackWindow.ownerSession) != 0) {
        static_cast<void>(WindowPetDetail_SavePetSequences(*callbackWindow.ownerSession));
        WindowPetDetail_InitializeDraft(&callbackWindow);
        WindowPetDetail_ResetDraftFlag(*callbackWindow.ownerSession);
        WindowInstance* const window = currentWindow;
        inputs.petNamePrototype.text = business.petNameDraftD45E74;
        const std::int32_t y = window->y;
        const std::int32_t x = window->x;
        static_cast<void>(WindowInput_ActivateElement(*callbackWindow.ownerSession, &inputs.petNamePrototype, x, y, 0));
    }
    const auto selected = std::bit_cast<std::int16_t>(
        callbackWindow.ownerSession->WorldScene().petPairs[business.selectedPetCC3E5C].index);
    if ((*callbackWindow.ownerSession->WorldScene().petRecords)[selected].used == 0) {
        currentWindow->state |= 0x8000u;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
    }
    static_cast<void>(WindowPetAttributes_Refresh(&callbackWindow));
    return 1;
}

// 原函数：0x0048DD00。
static void WindowPetAttributes_Release(WindowInstance& releasedWindow)
{
    WindowInstance* const window = WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_PetAttributes].window;
    if (window != nullptr) {
        WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_PetDetail].x = window->x;
        WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_PetDetail].y = window->y;
        WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_PetSkills].x = window->x;
        WindowRuntime_States(*releasedWindow.ownerSession)[WindowId_PetSkills].y = window->y;
    }
}

// 原函数：0x0048E430。
static std::int32_t WindowPetAttributes_HandleButtons(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    if (WindowRuntime_UsesTacticalHud(*callbackWindow.ownerSession)) return 0;
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    auto& inputs = callbackWindow.ownerSession->UiFrame().native.inputs;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    std::int32_t consumed = 0;
    const auto setImage = [elementId, currentWindow](const std::int32_t image) {
        if (auto* const indexedElement = currentWindow->FindElementById(elementId); indexedElement) indexedElement->data.graphic->imageNo = image;
    };
    const auto petIndex = [&callbackWindow](const std::int32_t position) {
        return std::bit_cast<std::int16_t>(callbackWindow.ownerSession->WorldScene().petPairs[position].index);
    };
    switch (static_cast<WindowPetAttributesElementId>(elementId)) {
    case WindowPetAttributesElementId::HandleButtons:
        if ((state & MouseFlag_Hover) != 0) {
            setImage(0x3B570);
            uiFrame.hoverText = kPetRenameHint586D38;
            consumed = 1;
        } else {
            setImage(0x3B56E);
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            const std::wstring text = input::ContextText(inputs.petName);
            const std::wstring escapedText = input::EscapeTextAndNotify(text, 256);
            const std::int32_t position = business.selectedPetCC3E5C;
            const auto networkSession = callbackWindow.ownerSession->Connection().CaptureSession();
            const std::int16_t pet = petIndex(position);
            static_cast<void>(callbackWindow.ownerSession->Connection().RenamePetRequest(pet, escapedText));
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 78, 320));
            WindowChat_RestoreInput(*callbackWindow.ownerSession);
            if (text.empty()) {
                const std::int16_t selected = petIndex(business.selectedPetCC3E5C);
                const wchar_t* const name = (*callbackWindow.ownerSession->WorldScene().petRecords)[selected].name6AC.data();
                business.petNameDraftD45E74 = name;
                auto* const element15 = currentWindow->FindElementById(WindowPetAttributesElementId::Element15);
                if (element15) {
                    auto* const data = element15->data.text;
                    data->text = name;
                }
            }
            consumed = 1;
        }
        if ((state & MouseFlag_LHoldPhysical) != 0) {
            setImage(0x3B56F);
        }
        return consumed;
    case WindowPetAttributesElementId::HandleButtons_7:
        if ((state & MouseFlag_Hover) != 0) {
            setImage(0x3BAF9);
            uiFrame.hoverText = kPetPlaceHint586C14;
            consumed = 1;
        } else {
            setImage(0x3BAF7);
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            if (callbackWindow.ownerSession->WorldScene().petPairs[business.selectedPetCC3E5C].used != 0
                && (world::ReadPlayerActionFlags(*callbackWindow.ownerSession) & 0x80u) == 0
                && world::IsObservationSceneTransitionActive_440B50(*callbackWindow.ownerSession) == 0) {
                const std::int16_t pet = petIndex(business.selectedPetCC3E5C);
                const std::int32_t y = static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerY);
                const std::int32_t x = static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerX);
                const auto networkSession = callbackWindow.ownerSession->Connection().CaptureSession();
                static_cast<void>(callbackWindow.ownerSession->Connection().DropPetRequest(x, y, pet));
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 79, 320));
                const std::int16_t selected = petIndex(business.selectedPetCC3E5C);
                if ((*callbackWindow.ownerSession->WorldScene().petRecords)[selected].flags6AA == 2) {
                    WindowCraft_ResetItemSelection(*callbackWindow.ownerSession);
                }
            }
            consumed = 1;
        }
        if ((state & MouseFlag_LHoldPhysical) != 0) {
            setImage(0x3BAF8);
        }
        return consumed;
    case WindowPetAttributesElementId::HandleButtons_8:
    case WindowPetAttributesElementId::HandleButtons_9:
        if ((state & MouseFlag_Hover) != 0) {
            setImage(elementId == static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_8) ? 0x3B558 : 0x3B55B);
            uiFrame.hoverText = kPetSelectHint586D2C;
            consumed = 1;
        } else {
            setImage(elementId == static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_8) ? 0x3B556 : 0x3B559);
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            std::int32_t position = business.selectedPetCC3E5C;
            for (std::int32_t attempt = 0; attempt < 6; ++attempt) {
                if (elementId == static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_8)) {
                    --position;
                    if (position < 0) {
                        position = 4;
                    }
                } else {
                    ++position;
                    if (position >= 5) {
                        position = 0;
                    }
                }
                if ((*callbackWindow.ownerSession->WorldScene().petRecords)[petIndex(position)].used != 0) {
                    break;
                }
            }
            const std::int16_t selected = petIndex(position);
            business.selectedPetCC3E5C = position;
            const auto& pet = (*callbackWindow.ownerSession->WorldScene().petRecords)[selected];
            const wchar_t* const name = pet.name6BD[0] != '\0' ? pet.name6BD.data() : pet.name6AC.data();
            inputs.petNamePrototype.text = name;
            WindowInstance* const window = currentWindow;
            const std::int32_t y = window->y;
            const std::int32_t x = window->x;
            static_cast<void>(WindowInput_ActivateElement(*callbackWindow.ownerSession, &inputs.petNamePrototype, x, y, 0));
            static_cast<void>(WindowPetAttributes_Update(*currentWindow, -1));
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            consumed = 1;
        }
        if ((state & MouseFlag_LHoldPhysical) != 0) {
            setImage(elementId == static_cast<ElementId>(WindowPetAttributesElementId::HandleButtons_8) ? 0x3B557 : 0x3B55A);
        }
        return consumed;
    case WindowPetAttributesElementId::HandleButtons_10:
    case WindowPetAttributesElementId::HandleButtons_11:
    case WindowPetAttributesElementId::HandleButtons_12:
    case WindowPetAttributesElementId::HandleButtons_13:
    case WindowPetAttributesElementId::HandleButtons_14:
        if ((state & MouseFlag_Hover) != 0) {
            setImage(0x3B53D);
            uiFrame.hoverText = L"分配点数至目前的能力数值。" /* 原常量参考：0x005863A4。 */;
            consumed = 1;
        } else {
            setImage(0x3B53B);
        }
        if ((state & (MouseFlag_LDownEvent | MouseFlag_LRepeatDown)) != 0) {
            const std::int32_t attribute = index - 9;
            const std::int32_t position = business.selectedPetCC3E5C;
            if (!world::IsValidPetIndex_51C410(position)) return 1;
            const auto networkSession = callbackWindow.ownerSession->Connection().CaptureSession();
            const std::int16_t pet = petIndex(position);
            if (!world::IsValidPetIndex_51C410(pet)) return 1;
            const auto& record = (*callbackWindow.ownerSession->WorldScene().petRecords)[pet];
            if (record.used == 0 || record.lvFlag6C <= 0
                || record.values70[attribute] >= WindowPetAttributes_AllocationLimit(record)) return 1;
            const auto result = callbackWindow.ownerSession->Connection().IncreasePetAttributeRequest(pet, attribute);
            if (result == network::SendResult::Queued) {
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 78, 320));
            }
            return 1;
        }
        return consumed;
    default:
        return 0;
    }
}

} // namespace detail

} // namespace cg::ui
