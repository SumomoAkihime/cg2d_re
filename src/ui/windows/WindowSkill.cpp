#include "cg/network/CgConnection.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "../FieldCareCost.hpp"
#include "../TacticalBattleWindows.hpp"
#include "../TacticalProfessionGuide.hpp"
#include "../FieldSkillPanel.hpp"
#include "../WindowComponents.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "../../world/BattleState.hpp"
#include "../../world/ChatHistory.hpp"
#include "../../world/PlayerState.hpp"
#include "../../world/WorldMapState.hpp"
#include "../../world/WorldUpdateDependencies.hpp"

namespace cg::ui {

// 固定元素ID；创建与业务查找使用同一枚举，0保留给自动分配。
enum class WindowSkillElementId : ElementId {
    ButtonClose = 1,
    Element2 = 2,
    Element3 = 3,
    Element4 = 4,
    ButtonBack = 5,
    Element6 = 6,
    ButtonUse = 7,
    Element8 = 8,
    ButtonPetSkillBack = 9,
    Element10 = 10,
    Element11 = 11,
    HandleVerticalScroll = 12,
    ButtonPreviousRow = 13,
    ButtonNextRow = 14,
    ButtonPreviousPage = 15,
    ButtonNextPage = 16,
    Scroll = 17,
    HandleSkillRow = 18,
    HandleSkillRow_19 = 19,
    HandleSkillRow_20 = 20,
    HandleSkillRow_21 = 21,
    HandleSkillRow_22 = 22,
    HandleSkillRow_23 = 23,
    HandleSkillRow_24 = 24,
    HandleSkillRow_25 = 25,
    HandleSkillRow_26 = 26,
    HandleSkillRow_27 = 27,
    Element28 = 28,
    Element29 = 29,
    HandleSideArea = 30,
    SkillTab = 31,
    ProfessionTab = 32,
};

namespace detail {

// 回调与内部函数前置声明。

// 原函数：0x004EF710。
static std::int32_t WindowSkill_ClassifyAttributeSkill(std::int32_t skillId); // 221..224分类0..3，其余-1。

// 原函数：0x004F0200。
static void WindowSkill_ReceiveTextTargets(session::ClientSession& session, const char* text); // ysVc完整名单生产；唯一回复调用方弃用混合返回。

// 原函数：0x004871B0。
static cg::yobi::YobiAction* WindowSkill_OpenTextTargets(session::ClientSession& session); // 技能目标名称/颜色借用及45创建，不回滚失败计数。

// 原函数：0x00487020。
static std::int32_t WindowSkill_SelectTextTarget(session::ClientSession& session, std::int32_t index, const wchar_t* text); // 请求属性/发送技能及释放通知。

// 原函数：0x00479B80。
static void WindowSkill_ShowSkillList(session::ClientSession& session, WindowInstance* window, std::int32_t skillIndex); // 技能列表定位，不以used过滤索引查找。

// 原函数：0x0047B6C0。
static void WindowSkill_DrawSkillRow(
    session::ClientSession& session,
    std::int16_t x, std::int16_t y, std::int8_t visualState, std::int32_t pairIndex,
    std::int32_t enabled, std::int32_t textLayer, std::int32_t graphicLayer,
    std::uint32_t color); // 固定配对对应技能，需求槽数按S8。

// 原函数：0x0047B820。
static std::int32_t WindowSkill_HandleSkillRow(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 列表排序请求、打开技术与右键拖动。

// 原函数：0x00479700。
static void WindowSkill_HandleDrag(
    session::ClientSession& session,
    std::int32_t message, std::int32_t unused, std::int32_t sourceIndex); // kind4拖动，仅message0推进。

// 原函数：0x004797A0。
static void WindowSkill_StartDrag(session::ClientSession& session, std::int32_t sourceIndex); // 安装479700拖动回调。

// 原函数：0x00479C80。
static void WindowSkill_ShowTechniques(session::ClientSession& session, WindowInstance* window, std::int32_t pairIndex); // 切技术模式，负参数保留原技能。

// 原函数：0x00479DA0。
static void WindowSkill_ShowRecipes(session::ClientSession& session, WindowInstance* window, std::int32_t level); // 切配方，滚动先用旧上限。

// 原函数：0x00479EA0。
static void WindowSkill_ShowBattleSkills(session::ClientSession& session, WindowInstance* window, std::int32_t skillIndex); // 战斗列表及原过滤表尾字节计数门槛。

// 原函数：0x0047A000。
static void WindowSkill_ShowBattleTechniques(session::ClientSession& session, WindowInstance* window, std::int32_t index, std::uint8_t directSkill); // 战斗技术初始化。

// 原函数：0x0047C570。
static std::int32_t WindowSkill_HandleBattleSkillRow(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 战斗列表行，技能标志决定可用。

// 原函数：0x0047C700。
static std::int32_t WindowSkill_SelectBattleTechnique(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 战斗技术选择，独立FP读取与回调后重取窗口。

// 原函数：0x0047A1A0。
static void WindowSkill_ShowPetSkills(session::ClientSession& session, WindowInstance* window); // 宠物模式初始化，保留弃用结果的FP读取。

// 原函数：0x0047A320。
static void WindowSkill_ShowRidingSkills(session::ClientSession& session, WindowInstance* window); // 骑乘模式初始化，名称借自身战斗对象。

// 原函数：0x0047CB00。
static void WindowSkill_DrawPetSkillRow(
    session::ClientSession& session,
    std::int16_t x, std::int16_t y, std::int8_t visualState, std::int32_t pairIndex,
    std::int32_t textLayer, std::int32_t graphicLayer, std::uint32_t color); // 宠物行绘制，两次宠物查询。

// 原函数：0x0047CE70。
static void WindowSkill_DrawRidingSkillRow(
    session::ClientSession& session,
    std::int16_t x, std::int16_t y, std::int8_t visualState, std::int32_t pairIndex,
    std::int32_t textLayer, std::int32_t graphicLayer, std::uint32_t color); // 骑乘行绘制，固定技术记录。

// 原函数：0x0047CC80。
static std::int32_t WindowSkill_SelectPetSkill(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 宠物选择，不加滚动偏移。

// 原函数：0x0047CFE0。
static std::int32_t WindowSkill_SelectRidingSkill(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 骑乘选择，FP不足不补失败音效。

// 原函数：0x0047B110。
static std::int32_t WindowSkill_ButtonBack(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 固定入口窗口的返回按钮。

// 原函数：0x0047B210。
static std::int32_t WindowSkill_ButtonUse(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // TUC01：先借元素再读U8动作标志；Y/X发送后更新同源占用。

// 原函数：0x0047C950。
static std::int32_t WindowSkill_ButtonPetSkillBack(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 无可用宠物技能时略过，通知-1。

// 原函数：0x0047B3D0。
static std::int32_t WindowSkill_ButtonPreviousRow(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 前一行，bit400。

// 原函数：0x0047B470。
static std::int32_t WindowSkill_ButtonNextRow(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 后一行，bit400。

// 原函数：0x0047B520。
static std::int32_t WindowSkill_ButtonPreviousPage(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 前十行，音效后重读页码。

// 原函数：0x0047B5D0。
static std::int32_t WindowSkill_ButtonNextPage(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 后十行，不额外钳制负上限。

// 原函数：0x0047B680。
static std::int32_t WindowSkill_Scroll(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 同源滚轮，恒返0。

// 原函数：0x0047B9B0。
static void WindowSkill_HandleTechniqueRow(
    session::ClientSession& session, std::int16_t x, std::int16_t y, std::int8_t visualState, std::int32_t technique,
    std::int32_t textLayer, std::int32_t graphicLayer, std::uint32_t color); // 技术行，>=100按战斗FP着色。

// 原函数：0x0047C240。
static void WindowSkill_HandleRecipeRow(
    session::ClientSession& session, std::int16_t x, std::int16_t y, std::int8_t visualState, std::int32_t recipe,
    std::int32_t textLayer, std::int32_t graphicLayer, std::uint32_t color); // 配方行与独立图号表。

// 原函数：0x0047BC00。
static std::int32_t WindowSkill_SelectSkillType(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 五类技能选择与完整失败音效。

// 原函数：0x0047C3A0。
static std::int32_t WindowSkill_SelectRecipe(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 转生一致才处理配方，恒返0。

// 原函数：0x004EF750。
static cg::yobi::YobiAction* WindowSkill_ReceiveAttributeTargets(session::ClientSession& session, const char* text); // ND自身/远端属性生产，分类1跳过人物行。

// 原函数：0x004874B0。
static cg::yobi::YobiAction* WindowSkill_OpenAttributeTargets(session::ClientSession& session); // 同源六属性视图与46创建，不回滚计数。

// 原函数：0x004872E0。
static std::int32_t WindowSkill_SelectAttributeTarget(session::ClientSession& session, std::int32_t index, const wchar_t* unusedText); // 按属性目标编号发送技能。

// 原函数：0x00479820。
static std::int32_t WindowSkill_FindSpecialSkill(session::ClientSession& session); // 技能索引对中查1009，按S16读取槽号。

// 原函数：0x00479920。
static std::int32_t WindowSkill_ReadCrystalElement(session::ClientSession& session); // 同一槽7的属性0..3；未用0，未知ID为-1。

// 原函数：0x00479A00。
static std::int32_t WindowSkill_FindPetTechnique(session::ClientSession& session, std::int32_t petIndex); // 宠物技术索引对中查40330..40332。

// 原函数：0x00479A70。
static std::int32_t WindowSkill_CheckPetLevel(session::ClientSession& session, std::int32_t petIndex, std::int32_t crystalLevel); // 宠物等级闭区间。

// 原函数：0x00486FE0。
static std::int32_t WindowSkill_MatchesCrystalLevel(session::ClientSession& session); // 当前技能技术value90与重读晶石等级等值。

// 原函数：0x0047A620。
static std::int32_t WindowSkill_Update(WindowInstance& callbackWindow, std::int32_t value);

// 原函数：0x0047A7A0。
static std::int32_t WindowSkill_Draw(WindowInstance& callbackWindow, std::int32_t value);

// 原函数：0x0047B0E0。
static void WindowSkill_Release(WindowInstance&);
static std::int32_t WindowSkill_SelectTab(WindowInstance& window, ElementId id, std::int32_t state);

// 控件载荷、窗口状态、组件表与原型。

static constexpr std::array<std::array<std::int32_t, 2>, 8> kPetCrystalItemRanges {{
    {0x24B9, 0x24C2}, {0x24C3, 0x24CC}, {0x24CD, 0x24D6}, {0x24D7, 0x24E0},
    {0x24E1, 0x24E5}, {0x24E6, 0x24EA}, {0x24EB, 0x24EF}, {0x24F0, 0x24F4},
}};

// 原54F2C8起的15对等级闭区间，晶石等级1对应首项。
static constexpr std::array<std::array<std::int32_t, 2>, 15> kPetCrystalLevels54F2C8 {{
    {1, 15}, {9, 22}, {16, 29}, {23, 36}, {30, 43},
    {37, 50}, {44, 57}, {51, 64}, {58, 71}, {65, 78},
    {72, 85}, {79, 92}, {86, 99}, {93, 106}, {100, 1000},
}};

static constexpr std::array<std::int32_t, 15> kPetCrystalFp54F340 { // 原常量参考：0x0054F340。
    1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8,
};

static constexpr std::array<std::int32_t, 18> kSkillListImages54F37C { // 原常量参考：0x0054F37C。
    0x3B59F, 0x3B5A0, 0x3B5A1, 0x3B5A5, 0x3B5A6, 0x3B5A7,
    0x3B5A5, 0x3B5A6, 0x3B5A7, 0x3B5A8, 0x3B5A9, 0x3B5AA,
    0x3B5A2, 0x3B5A3, 0x3B5A4, 0x3B59F, 0x3B5A0, 0x3B5A1,
};

static constexpr std::array<std::int32_t, 3> kPetSkillImages54F454 {0x3B5B7, 0x3B5B8, 0x3B5B9}; // 原常量参考：0x0054F454。

static constexpr std::array<std::int32_t, 18> kSkillTechniqueImages54F3C4 { // 原常量参考：0x0054F3C4。
    0x3B5AB, 0x3B5AC, 0x3B5AD, 0x3B5B1, 0x3B5B2, 0x3B5B3,
    0x3B5B1, 0x3B5B2, 0x3B5B3, 0x3B5B4, 0x3B5B5, 0x3B5B6,
    0x3B5AE, 0x3B5AF, 0x3B5B0, 0x3B5AB, 0x3B5AC, 0x3B5AD,
};

static constexpr std::array<std::int32_t, 18> kSkillRecipeImages54F40C { // 原常量参考：0x0054F40C。
    0x3B5B7, 0x3B5B8, 0x3B5B9, 0x3B5BD, 0x3B5BE, 0x3B5BF,
    0x3B5BD, 0x3B5BE, 0x3B5BF, 0x3B5C0, 0x3B5C1, 0x3B5C2,
    0x3B5BA, 0x3B5BB, 0x3B5BC, 0x3B5B7, 0x3B5B8, 0x3B5B9,
};

static WindowGraphicData gWindowGraphic561A40 {0x3B539, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00561A40。

static WindowGraphicData gWindowGraphic561A58 {0x3BA24, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00561A58。

static WindowGraphicData gWindowGraphic561A70 {0x3BA27, 0, 0, 0, 0, 0x80FFFFFFu}; // 原全局：0x00561A70。

static WindowGraphicData gWindowGraphic561A88 {0x3B598, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00561A88。

static WindowGraphicData gWindowGraphic561AA0 {0x3B592, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00561AA0。

static WindowGraphicData gWindowGraphic561AB8 {0x3B595, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00561AB8。

static WindowGraphicData gWindowGraphic561AD0 {0x3B571, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00561AD0。

static WindowGraphicData gWindowGraphic561AE8 {0x3B57A, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00561AE8。

static WindowGraphicData gWindowGraphic561B00 {0x3B57A, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00561B00。

static WindowGraphicData gWindowGraphic561B18 {0x3B556, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00561B18。

static WindowGraphicData gWindowGraphic561B30 {0x3B559, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00561B30。

static WindowTextPrototype gWindowText561B48 { // 原全局：0x00561B48。
    {0x7F, 12, 0, 0}, L"无职", // 原常量参考：0x005860A4。
};

static WindowTextPrototype gWindowText561B50 { // 原全局：0x00561B50。
    {0, 12, 0, 0}, L"10/10", // 原常量参考：0x0058609C。
};

static WindowTextPrototype gWindowText561B58 { // 原全局：0x00561B58。
    {0, 12, 0, 0}, L"经验值", // 原常量参考：0x005861E0。
};

static WindowTextPrototype gWindowText561B60 { // 原全局：0x00561B60。
    {0x7F, 12, 0, 0}, L"等级", // 原常量参考：0x00586228。
};

static WindowTextPrototype gWindowText561B68 { // 原全局：0x00561B68。
    {0x7F, 12, 0, 0}, L"技能", // 原常量参考：0x00586094。
};

static WindowTextPrototype gWindowText561B70 { // 原全局：0x00561B70。
    {0, 12, 0, 0}, L"魔力", // 原常量参考：0x005861C0。
};

static std::uint32_t gWindowMouseFlagsD67780 = 0; // 原全局：0x00D67780。

static WindowElementPrototype gWindowElements561B78[] { // 原全局：0x00561B78。
    {WindowElementType_Graphic, 222, 9, 11, 11, 1, {.graphic = &gWindowGraphic561A40}, &WindowRuntime_ButtonClose, -1, static_cast<ElementId>(WindowSkillElementId::ButtonClose)},
    {WindowElementType_Text, 82, 12, 0, 0, 1, {.text = &gWindowText561B48}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowSkillElementId::Element2)},
    {WindowElementType_Text, 87, 12, 0, 0, 1, {.text = &gWindowText561B68}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowSkillElementId::Element3)},
    {WindowElementType_Text, 66, 32, 0, 0, 1, {.text = &gWindowText561B50}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowSkillElementId::Element4)},
    {WindowElementType_Graphic, 16, 28, 50, 15, 1, {.graphic = &gWindowGraphic561AD0}, &WindowSkill_ButtonBack, -1, static_cast<ElementId>(WindowSkillElementId::ButtonBack)},
    {WindowElementType_Text, 103, 31, 0, 0, 1, {.text = &gWindowText561B58}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowSkillElementId::Element6)},
    {WindowElementType_Graphic, 184, 28, 50, 15, 1, {.graphic = &gWindowGraphic561AE8}, &WindowSkill_ButtonUse, -1, static_cast<ElementId>(WindowSkillElementId::ButtonUse)},
    {WindowElementType_Text, 95, 31, 0, 0, 1, {.text = &gWindowText561B70}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowSkillElementId::Element8)},
    {WindowElementType_Graphic, 16, 28, 49, 17, 1, {.graphic = &gWindowGraphic561B00}, &WindowSkill_ButtonPetSkillBack, -1, static_cast<ElementId>(WindowSkillElementId::ButtonPetSkillBack)},
    {WindowElementType_Text, 190, 13, 0, 0, 1, {.text = &gWindowText561B60}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowSkillElementId::Element10)},
    {WindowElementType_Graphic, 223, 57, 0, 14, 1, {.graphic = &gWindowGraphic561A88}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowSkillElementId::Element11)},
    {WindowElementType_MouseArea, 223, 57, 11, 140, 1, {.mouseFlags = &gWindowMouseFlagsD67780}, &WindowElement_HandleVerticalScroll, -1, static_cast<ElementId>(WindowSkillElementId::HandleVerticalScroll)},
    {WindowElementType_Graphic, 223, 47, 11, 11, 1, {.graphic = &gWindowGraphic561AA0}, &WindowSkill_ButtonPreviousRow, -1, static_cast<ElementId>(WindowSkillElementId::ButtonPreviousRow)},
    {WindowElementType_Graphic, 223, 196, 11, 11, 1, {.graphic = &gWindowGraphic561AB8}, &WindowSkill_ButtonNextRow, -1, static_cast<ElementId>(WindowSkillElementId::ButtonNextRow)},
    {WindowElementType_Graphic, 195, 28, 18, 18, 1, {.graphic = &gWindowGraphic561B18}, &WindowSkill_ButtonPreviousPage, -1, static_cast<ElementId>(WindowSkillElementId::ButtonPreviousPage)},
    {WindowElementType_Graphic, 215, 28, 18, 18, 1, {.graphic = &gWindowGraphic561B30}, &WindowSkill_ButtonNextPage, -1, static_cast<ElementId>(WindowSkillElementId::ButtonNextPage)},
    {WindowElementType_EventArea, 0, 0, 241, 258, 1, {.unusedValue = 0}, &WindowSkill_Scroll, -1, static_cast<ElementId>(WindowSkillElementId::Scroll)},
    {WindowElementType_EventArea, 14, 46, 207, 16, 1, {.unusedValue = 0}, &WindowSkill_HandleSkillRow, -1, static_cast<ElementId>(WindowSkillElementId::HandleSkillRow)},
    {WindowElementType_EventArea, 14, 62, 207, 16, 1, {.unusedValue = 0}, &WindowSkill_HandleSkillRow, -1, static_cast<ElementId>(WindowSkillElementId::HandleSkillRow_19)},
    {WindowElementType_EventArea, 14, 78, 207, 16, 1, {.unusedValue = 0}, &WindowSkill_HandleSkillRow, -1, static_cast<ElementId>(WindowSkillElementId::HandleSkillRow_20)},
    {WindowElementType_EventArea, 14, 94, 207, 16, 1, {.unusedValue = 0}, &WindowSkill_HandleSkillRow, -1, static_cast<ElementId>(WindowSkillElementId::HandleSkillRow_21)},
    {WindowElementType_EventArea, 14, 110, 207, 16, 1, {.unusedValue = 0}, &WindowSkill_HandleSkillRow, -1, static_cast<ElementId>(WindowSkillElementId::HandleSkillRow_22)},
    {WindowElementType_EventArea, 14, 126, 207, 16, 1, {.unusedValue = 0}, &WindowSkill_HandleSkillRow, -1, static_cast<ElementId>(WindowSkillElementId::HandleSkillRow_23)},
    {WindowElementType_EventArea, 14, 142, 207, 16, 1, {.unusedValue = 0}, &WindowSkill_HandleSkillRow, -1, static_cast<ElementId>(WindowSkillElementId::HandleSkillRow_24)},
    {WindowElementType_EventArea, 14, 158, 207, 16, 1, {.unusedValue = 0}, &WindowSkill_HandleSkillRow, -1, static_cast<ElementId>(WindowSkillElementId::HandleSkillRow_25)},
    {WindowElementType_EventArea, 14, 174, 207, 16, 1, {.unusedValue = 0}, &WindowSkill_HandleSkillRow, -1, static_cast<ElementId>(WindowSkillElementId::HandleSkillRow_26)},
    {WindowElementType_EventArea, 14, 190, 207, 16, 1, {.unusedValue = 0}, &WindowSkill_HandleSkillRow, -1, static_cast<ElementId>(WindowSkillElementId::HandleSkillRow_27)},
    {WindowElementType_Graphic, 0, 0, 0, 0, 1, {.graphic = &gWindowGraphic561A58}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowSkillElementId::Element28)},
    {WindowElementType_Graphic, 12, 27, 0, 0, 1, {.graphic = &gWindowGraphic561A70}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowSkillElementId::Element29)},
    {WindowElementType_EventArea, 243, 5, 18, 79, 1, {.unusedValue = 0}, &WindowElement_HandleSideArea, -1, static_cast<ElementId>(WindowSkillElementId::HandleSideArea)},
    // 先于滚动和技能行处理切页，避免同一帧把旧页内容压到新页上。
    {WindowElementType_EventArea, professionGuide::TabLeft, professionGuide::TabTop,
        professionGuide::TabWidth, professionGuide::TabHeight, 0, {.unusedValue = 0}, &WindowSkill_SelectTab, 1, static_cast<ElementId>(WindowSkillElementId::SkillTab)},
    {WindowElementType_EventArea, professionGuide::TabLeft + professionGuide::TabPitch, professionGuide::TabTop,
        professionGuide::TabWidth, professionGuide::TabHeight, 0, {.unusedValue = 0}, &WindowSkill_SelectTab, 1, static_cast<ElementId>(WindowSkillElementId::ProfessionTab)},
};

// 原型：窗口10；原全局：0x0054E420。
WindowPrototype gWindowPrototypeSkill {0, 4, 25, 122, 241, 258, 0x80010101u, static_cast<int>(std::size(gWindowElements561B78)), gWindowElements561B78, &WindowSkill_Update, &WindowSkill_Draw, &WindowSkill_Release}; // 10: 54E420

bool IsExpandedFieldSkillWindow(const WindowInstance& window)
{
    return window.update == WindowSkill_Update && window.width == fieldSkill::Width;
}

// 仅改变本次打开的日常技能实例，战斗、宠物、骑乘仍使用 241×258 原型。
static void WindowSkill_ResizeField(WindowInstance& window)
{
    using namespace fieldSkill;
    const int width = render::GetRendererLogicalWidth(), height = render::GetRendererLogicalHeight();
    if (width < 1280 || height < 960 || !window.ownerSession->Connection().TacticalEndpoint()
        || window.ownerSession->WorldScene().sceneType != 9 || window.ownerSession->Tactical().latest) return;

    window.width = Width;
    window.height = Height;
    // 仅在打开时修正小窗遗留的越界坐标，保留玩家之后的拖动自由。
    window.x = std::clamp(window.x, 0, width - Width - 23);
    window.y = std::clamp(window.y, 0, height - Height - 29);
    window.dragRects40[0] = {10, 0, Width - 31, 28};
    window.dragRects40[1] = {Width + 2, 5, 18, 79};
    const auto place = [&](WindowSkillElementId id, int x, int y, int w, int h) {
        if (auto* e = window.FindElementById(id)) {
            e->x = x; e->y = y; e->width = w; e->height = h;
        }
    };
    using enum WindowSkillElementId;
    place(ButtonClose, Width - 19, 9, 11, 11);
    place(HandleSideArea, Width + 2, 5, 18, 79);
    place(Scroll, 0, 0, Width, Height);
    place(ButtonPreviousPage, Width - 46, TabY + 5, 18, 18);
    place(ButtonNextPage, Width - 26, TabY + 5, 18, 18);
    place(ButtonBack, 16, TabY + 6, 50, 15);
    place(ButtonUse, Width - 57, TabY + 6, 50, 15);
    constexpr int trackTop = RowsY + 10, trackHeight = 10 * RowHeight - 20;
    place(Element11, ScrollX, trackTop, 0, 14);
    place(HandleVerticalScroll, ScrollX, trackTop, 11, trackHeight);
    place(ButtonPreviousRow, ScrollX, RowsY, 11, 11);
    place(ButtonNextRow, ScrollX, RowsY + 10 * RowHeight - 11, 11, 11);
}

static bool WindowSkill_HasTabs(session::ClientSession& session)
{
    return session.UiFrame().native.skill.mode == 0 && session.Connection().TacticalEndpoint()
        && session.WorldScene().sceneType == 9 && !session.Tactical().latest
        && session.TacticalProtocol().statusResistances.profession.has_value();
}

static void WindowSkill_SyncTabs(WindowInstance& window)
{
    auto& session = *window.ownerSession;
    auto& skill = session.UiFrame().native.skill;
    const bool tabs = WindowSkill_HasTabs(session);
    const bool expanded = IsExpandedFieldSkillWindow(window);
    for (const auto id : {WindowSkillElementId::SkillTab, WindowSkillElementId::ProfessionTab}) {
        if (auto* tab = window.FindElementById(id)) {
            tab->visible = tabs;
            if (expanded) {
                constexpr int width = fieldSkill::TabWidth;
                tab->x = fieldSkill::TabX + (id == WindowSkillElementId::SkillTab ? 0 : width + fieldSkill::TabGap);
                tab->y = fieldSkill::TabY;
                tab->width = width;
                tab->height = fieldSkill::TabHeight;
            }
        }
    }
    const bool profession = tabs && skill.professionRow >= 0;
    // 两个页签共用原生十行事件区。切页时同步行高和可见性，避免透明的旧行截走点击。
    if (skill.mode == 0 || skill.professionRow >= 0 || expanded) {
        const int rows = profession ? static_cast<int>(session.TacticalProtocol().statusResistances.profession->rows.size()) : 10;
        const int pitch = expanded ? (profession ? fieldSkill::CraftHeight : fieldSkill::RowHeight)
                                   : (profession ? professionGuide::RowHeight : professionGuide::NativeRowHeight);
        for (int i = 0; i < 10; ++i) {
            if (auto* row = window.FindElementById(NativeElementKey(17 + i))) {
                if (expanded) {
                    row->x = fieldSkill::Left;
                    row->width = fieldSkill::Right - fieldSkill::Left;
                }
                row->y = (expanded ? fieldSkill::RowsY : professionGuide::RowTop) + pitch * i;
                row->height = pitch;
                row->visible = i < rows;
            }
        }
    }
    if (!tabs) skill.professionRow = -1;
    if (auto* job = window.FindElementById(WindowSkillElementId::Element2)) {
        // 长职业名为右上角的技能格数留出间距，常用短称号保留原坐标。
        job->x = tabs ? std::clamp(164 - render::TextMeasure(world::GetPlayerJobName(session), 12), 54, 82) : 82;
    }
    if (skill.mode != 0) return;
    if (auto* slots = window.FindElementById(WindowSkillElementId::Element4)) slots->visible = !tabs;
    // 职业页不改技能滚动位置、滑块范围或技能格计数。
    for (int index = 11; index <= 16; ++index) {
        if (auto* element = window.FindElementById(NativeElementKey(index)))
            element->visible = skill.professionRow < 0;
    }
}

static std::int32_t WindowSkill_SelectTab(WindowInstance& window, ElementId id, std::int32_t state)
{
    auto& session = *window.ownerSession;
    if (!(state & MouseFlag_Hover) || !WindowSkill_HasTabs(session)) return 0;
    auto& skill = session.UiFrame().native.skill;
    const bool profession = id == static_cast<ElementId>(WindowSkillElementId::ProfessionTab);
    skill.hoveredSkillTab = profession ? 1 : 0;
    session.UiFrame().hoverText = profession ? L"查看本职业的战技和解锁条件。" : L"查看已经学会的技能。";
    if (!(state & MouseFlag_LDownEvent) || (state & (MouseFlag_Dragging | MouseFlag_DragFinish))) return 0;
    if (profession != (skill.professionRow >= 0)) {
        skill.professionRow = profession ? 0 : -1;
        skill.hover = -1;
        WindowSkill_SyncTabs(window);
        static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
    }
    return 1;
}

// 窗口函数实现。

// 原函数：0x004797C0。
void WindowSkill_AdjustSpecialHoverCount(session::ClientSession& session, const std::int32_t first, const std::int32_t second)
{
    auto& inventory = session.UiFrame().native.inventory;
    auto& skillOperation = session.UiFrame().native.skillOperation;
    if (skillOperation.rebirthEnabled == 0) {
        return;
    }
    auto* const hover = reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data());
    if (first == 7) {
        hover[7] = static_cast<unsigned char>(hover[7] + 1);
        hover[second] = static_cast<unsigned char>(hover[second] - 1);
    }
    if (second == 7) {
        hover[7] = static_cast<unsigned char>(hover[7] + 1);
        hover[first] = static_cast<unsigned char>(hover[first] - 1);
    }
}

// 原函数：0x00479820。
static std::int32_t WindowSkill_FindSpecialSkill(session::ClientSession& session)
{
    for (const auto& pair : session.WorldScene().playerSkills.pairs) {
        if (pair.used != 0) {
            const auto index = std::bit_cast<std::int16_t>(pair.index);
            if (session.WorldScene().playerSkills.skills[index].skillId == 1009) {
                return 1;
            }
        }
    }
    return 0;
}

// 原函数：0x00479860。
std::int32_t WindowSkill_ReadCrystalLevel(session::ClientSession& session)
{
    const auto& item = session.WorldScene().playerItems[7];
    if (item.used == 0) {
        return 0;
    }
    const std::int32_t id = item.itemId;
    for (std::int32_t index = 0; index < 8; ++index) {
        const auto& range = kPetCrystalItemRanges[index];
        if (id >= range[0] && id <= range[1]) {
            return id - range[0] + (index < 4 ? 1 : 11);
        }
    }
    return 0;
}

// 原函数：0x00479920。
static std::int32_t WindowSkill_ReadCrystalElement(session::ClientSession& session)
{
    const auto& item = session.WorldScene().playerItems[7];
    if (item.used == 0) {
        return 0;
    }
    const std::int32_t id = item.itemId;
    for (std::int32_t index = 0; index < 8; ++index) {
        const auto& range = kPetCrystalItemRanges[index];
        if (id >= range[0] && id <= range[1]) {
            return index % 4;
        }
    }
    return -1;
}

// 原函数：0x004799D0。
std::int32_t WindowSkill_ReadBattlePetImage(session::ClientSession& session)
{
    const std::int32_t index = world::FindBattlePetIndex_43C4B0(session);
    return index < 0 ? 0 : (*session.WorldScene().petRecords)[index].imageNo6A0;
}

// 原函数：0x00479A00。
static std::int32_t WindowSkill_FindPetTechnique(session::ClientSession& session, const std::int32_t petIndex)
{
    const auto& pet = (*session.WorldScene().petRecords)[petIndex];
    const std::int32_t count = pet.value6A4;
    for (std::int32_t index = 0; index < count; ++index) {
        const auto slot = std::bit_cast<std::int16_t>(pet.techniquePairs650[index].index);
        const auto& technique = pet.techniquesD8[slot];
        if (technique.name[0] != '\0') {
            const std::int32_t id = technique.techniqueId;
            if (id >= 40330 && id <= 40332) {
                return 1;
            }
        }
    }
    return 0;
}

// 原函数：0x00479A70。
static std::int32_t WindowSkill_CheckPetLevel(session::ClientSession& session, const std::int32_t petIndex, const std::int32_t crystalLevel)
{
    const std::int32_t level = (*session.WorldScene().petRecords)[petIndex].value08;
    const auto& range = kPetCrystalLevels54F2C8[crystalLevel - 1];
    if (level < range[0]) {
        return 0;
    }
    return level <= range[1] ? 1 : 0;
}

// 原函数：0x00479AB0。
std::int32_t WindowSkill_CheckPetFp(session::ClientSession& session)
{
    const std::int32_t index = world::FindBattlePetIndex_43C4B0(session);
    if (index < 0) {
        return 0;
    }
    const std::int32_t level = WindowSkill_ReadCrystalLevel(session);
    if (level < 1 || level > 15) {
        return 0;
    }
    const std::int32_t required = kPetCrystalFp54F340[level - 1];
    return ((*session.WorldScene().petRecords)[index].values0C[2] < static_cast<std::int32_t>(required)) ? 0 : 1;
}

// 原函数：0x00479B00。
std::int32_t WindowSkill_CanUseSpecialSkill(session::ClientSession& session)
{
    if (WindowSkill_FindSpecialSkill(session) == 0) {
        return 0;
    }
    const std::int32_t level = WindowSkill_ReadCrystalLevel(session);
    if (level < 1) {
        return 0;
    }
    const std::int32_t index = world::FindBattlePetIndex_43C4B0(session);
    if (index < 0 || WindowSkill_FindPetTechnique(session, index) == 0) {
        return 0;
    }
    const std::int32_t attribute = WindowSkill_ReadCrystalElement(session);
    if ((*session.WorldScene().petRecords)[index].values70[21 + attribute] < 50) {
        return 0;
    }
    return WindowSkill_CheckPetLevel(session, index, level) != 0 ? 1 : 0;
}

// 原函数：0x00486FE0。
static std::int32_t WindowSkill_MatchesCrystalLevel(session::ClientSession& session)
{
    auto& request = session.UiFrame().native.skillRequest;
    const std::int32_t crystalLevel = WindowSkill_ReadCrystalLevel(session);
    const std::int32_t skill = request.index;
    const std::int32_t level = request.level;
    return session.WorldScene().playerSkills.skills[skill].techniques3C[level].value90 == crystalLevel ? 1 : 0;
}

// 原函数：0x004872E0。
static std::int32_t WindowSkill_SelectAttributeTarget(session::ClientSession& session, const std::int32_t index, const wchar_t*)
{
    auto& skillOperation = session.UiFrame().native.skillOperation;
    auto& operations = session.UiFrame().native.operations;
    auto& request = session.UiFrame().native.skillRequest;
    auto& targets = session.UiFrame().native.skillTargets;
    if (index == -1) {
        WindowRuntime_DecrementOperationCount(session);
        const auto count = static_cast<std::uint8_t>(operations.skillCount - 1);
        const auto skillCount = static_cast<std::uint8_t>(operations.statusIconReferences - 1);
        operations.skillCount = count;
        operations.statusIconReferences = skillCount;
        if (skillCount == 0 && world::GetPlayerStatusIcon_51BEC0(session) == 13) {
            static_cast<void>(world::RequestPlayerStatusIcon_51BE50(session, 0));
        }
        return 1;
    }
    if (index == -3) {
        const std::int32_t skill = request.index;
        static_cast<void>(session.Connection().RequestSkillTargetAttributes(skill));
        return 0;
    }
    if (index == -2) {
        return 1;
    }
    skillOperation.sendMode = 0;
    if (WindowSkill_CanUseSpecialSkill(session) != 0 && WindowSkill_MatchesCrystalLevel(session) != 0 && WindowSkill_CheckPetFp(session) != 0) {
        skillOperation.sendMode = 1;
        skillOperation.petImage = WindowSkill_ReadBattlePetImage(session);
    }
    if (request.targetKind <= 1) {
        skillOperation.sendMode = 0;
    }
    char extra[256];
    extra[0] = '\0';
    request.targetName = targets.attributeNames[index];
    // 原509080只有ret；后续三分支均发送此空串，但不清局部其余字节。
    std::int32_t offset = 0;
    if (skillOperation.rebirthEnabled != 0) {
        offset = 100;
    } else if (skillOperation.sendMode != 0) {
        offset = 200;
    }
    const std::int32_t target = targets.targetIndices[index];
    const std::int32_t level = request.level;
    const std::int32_t skill = request.index;
    const auto networkSession = session.Connection().CaptureSession();
    static_cast<void>(session.Connection().SendSkillUseRequest(skill + offset, level, target, cg::text::FromGbkWide(extra)));
    return 0;
}

// 原函数：0x004874B0。
static cg::yobi::YobiAction* WindowSkill_OpenAttributeTargets(session::ClientSession& session)
{
    auto& skillOperation = session.UiFrame().native.skillOperation;
    auto& operations = session.UiFrame().native.operations;
    auto& targets = session.UiFrame().native.skillTargets;
    const std::int32_t count = targets.attributeCount;
    constexpr std::array<std::int32_t, 7> colors {5, 1, 0, 0, 0, 0, 0};
    skillOperation.sendMode = 0;
    for (std::int32_t index = 0; index < count; ++index) {
        auto& view = targets.attributeViews[index];
        const std::int32_t level = targets.levels[index];
        view.name = targets.attributeNames[index].data();
        view.level = level;
        view.hp = targets.hp[index];
        view.maxHp = targets.maxHp[index];
        view.fp = targets.fp[index];
        view.maxFp = targets.maxFp[index];
        view.injury = std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(targets.injuries[index]));
        view.color = static_cast<std::uint8_t>(colors[targets.attributeKinds[index]]);
    }
    WindowRuntime_IncrementOperationCount(session);
    const auto references = static_cast<std::uint8_t>(operations.skillCount + 1);
    const auto skillReferences = static_cast<std::uint8_t>(operations.statusIconReferences + 1);
    operations.skillCount = references;
    operations.statusIconReferences = skillReferences;
    constexpr std::array<std::int32_t, 5> windowIds {11, 12, 45, 46, 13};
    for (const std::int32_t id : windowIds) {
        WindowInstance* const window = WindowRuntime_States(session)[id].window;
        if (window != nullptr) {
            window->state |= 0x8000u;
        }
    }
    return WindowAttributeTarget_Open(session, targets.attributeViews.data(), targets.attributeCount, WindowSkill_SelectAttributeTarget);
}

// 原函数：0x004EF750。
static cg::yobi::YobiAction* WindowSkill_ReceiveAttributeTargets(session::ClientSession& session, const char* const text)
{
    auto& business = session.UiFrame().native.business;
    auto& request = session.UiFrame().native.skillRequest;
    auto& targets = session.UiFrame().native.skillTargets;
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    static_cast<void>(WindowProfile_SaveOrigin(session, x, y));
    const std::int32_t selected = targets.selected;
    const std::int32_t kind = targets.kinds[selected];
    targets.attributeCount = 0;
    if (kind == 0) {
        std::int32_t count = 0;
        if (request.targetKind != 1) {
            const wchar_t* const name = world::GetPlayerDisplayText(session, 1);
            targets.levels[0] = session.WorldScene().player->level;
            targets.attributeNames[0] = name;
            targets.injuries[0] = session.WorldScene().player->valueF4;
            const std::int32_t hp = static_cast<std::int32_t>(session.WorldScene().player->hp);
            targets.hp[targets.attributeCount] = hp;
            const std::int32_t maxHp = static_cast<std::int32_t>(session.WorldScene().player->maxHp);
            targets.maxHp[targets.attributeCount] = maxHp;
            const std::int32_t fp = static_cast<std::int32_t>(session.WorldScene().player->fp);
            const std::int32_t output = targets.attributeCount;
            targets.fp[output] = fp;
            const std::int32_t maxFp = static_cast<std::int32_t>(session.WorldScene().player->maxFp);
            count = targets.attributeCount + 1;
            targets.maxFp[output] = maxFp;
            targets.attributeKinds[output] = 0;
            targets.targetIndices[output] = 0;
            targets.attributeCount = count;
        }
        std::int32_t target = 1;
        for (std::int32_t slot = 0; slot < 5; ++slot) {
            auto& pet = (*session.WorldScene().petRecords)[slot];
            if (pet.used == 0 || business.valuesCC1A18[slot] == 3) {
                continue;
            }
            const wchar_t* const name = pet.name6BD[0] != '\0' ? pet.name6BD.data() : pet.name6AC.data();
            targets.attributeNames[count] = name;
            targets.injuries[count] = pet.values70[25];
            targets.levels[count] = pet.value08;
            const std::int32_t hp = static_cast<std::int32_t>(pet.values0C[0]);
            targets.hp[targets.attributeCount] = hp;
            const std::int32_t maxHp = static_cast<std::int32_t>(pet.values0C[1]);
            targets.maxHp[targets.attributeCount] = maxHp;
            const std::int32_t fp = static_cast<std::int32_t>(pet.values0C[2]);
            const std::int32_t output = targets.attributeCount;
            targets.fp[output] = fp;
            const std::int32_t maxFp = static_cast<std::int32_t>(pet.values0C[3]);
            count = targets.attributeCount + 1;
            targets.maxFp[output] = maxFp;
            targets.targetIndices[output] = target++;
            targets.attributeKinds[output] = 4;
            targets.attributeCount = count;
        }
        return WindowSkill_OpenAttributeTargets(session);
    }

    char name[128];
    std::int32_t field = 1;
    std::int32_t target = 0;
    for (std::int32_t row = 0; row < 6; ++row) {
        if (network::ExtractDelimitedField_52CED0(text, '|', field++, 127, name) == 1) {
            break;
        }
        if (request.targetKind == 1 && row == 0) {
            field += 6;
            ++target;
            continue;
        }
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        targets.attributeNames[targets.attributeCount] = cg::text::FromGbkWide(name);
        std::int32_t value = network::ParseDelimitedInteger_52CFA0(text, '|', field++);
        targets.levels[targets.attributeCount] = value;
        value = network::ParseDelimitedInteger_52CFA0(text, '|', field++);
        targets.injuries[targets.attributeCount] = value;
        value = network::ParseDelimitedInteger_52CFA0(text, '|', field++);
        targets.hp[targets.attributeCount] = value;
        value = network::ParseDelimitedInteger_52CFA0(text, '|', field++);
        targets.maxHp[targets.attributeCount] = value;
        value = network::ParseDelimitedInteger_52CFA0(text, '|', field++);
        const std::int32_t output = targets.attributeCount;
        targets.fp[output] = value;
        value = network::ParseDelimitedInteger_52CFA0(text, '|', field++);
        targets.maxFp[output] = value;
        switch (targets.kinds[targets.selected]) {
        case 1: targets.attributeKinds[output] = row == 0 ? 1 : 5; break;
        case 2: targets.attributeKinds[output] = row == 0 ? 2 : 6; break;
        case 3: targets.attributeKinds[output] = 3; break;
        }
        const std::int32_t count = targets.attributeCount + 1;
        targets.targetIndices[output] = target++;
        targets.attributeCount = count;
    }
    return WindowSkill_OpenAttributeTargets(session);
}

// 原函数：0x004EF710。
static std::int32_t WindowSkill_ClassifyAttributeSkill(const std::int32_t skillId)
{
    switch (skillId) {
    case 221: return 0;
    case 222: return 1;
    case 223: return 2;
    case 224: return 3;
    default: return -1;
    }
}

// 原函数：0x0047B6C0。
static void WindowSkill_DrawSkillRow(
    session::ClientSession& session,
    const std::int16_t x, const std::int16_t y, const std::int8_t visualState,
    const std::int32_t pairIndex, const std::int32_t enabled,
    const std::int32_t textLayer, const std::int32_t graphicLayer, const std::uint32_t color)
{
    render::GraphicDescriptor16 descriptor {};
    descriptor.color = color;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    if (session.WorldScene().playerSkills.pairs[pairIndex].used == 0) {
        return;
    }
    const auto skillIndex = std::bit_cast<std::int16_t>(session.WorldScene().playerSkills.pairs[pairIndex].index);
    const auto* const skill = &session.WorldScene().playerSkills.skills[skillIndex];
    render::ClearTextQueueTail_456D50(static_cast<std::int8_t>(textLayer));
    static_cast<void>(render::DrawText_456780(
        0, 0, static_cast<std::uint8_t>(textLayer), 12, 0, L"", 0, 0));
    const std::int8_t nameColor = enabled != 0 ? 0 : 7;
    static_cast<void>(render::DrawText_456780(
        static_cast<std::int16_t>(x + 7), static_cast<std::int16_t>(y + 2),
        static_cast<std::uint8_t>(textLayer), 12, nameColor, skill->name, 0, 0));
    std::wstring buffer;
    cg::text::FormatTo(buffer, L"{:2}", skill->level);
    WindowNumber_Draw(x + 155, y + 3, buffer, 0, 0, 0, static_cast<std::uint8_t>(graphicLayer));
    const std::int32_t requiredSlots = std::bit_cast<std::int8_t>(skill->requiredSlots19[0]);
    cg::text::FormatTo(buffer, L"{:2}", requiredSlots);
    WindowNumber_Draw(x + 193, y + 3, buffer, 0, 0, 0, static_cast<std::uint8_t>(graphicLayer));
    const std::int32_t kind = skill->canRebirth;
    if (kind >= 0 && kind < static_cast<std::int32_t>(kSkillListImages54F37C.size() / 3)) {
        const std::int32_t imageNo = kSkillListImages54F37C[kind * 3 + visualState];
        static_cast<void>(cg::render::DrawGraphic(
            x + 105, y + 8, static_cast<std::uint8_t>(graphicLayer), imageNo, 0, &descriptor));
    }
}

// 原函数：0x00479700。
static void WindowSkill_HandleDrag(
    session::ClientSession& session,
    const std::int32_t message, const std::int32_t, const std::int32_t sourceIndex)
{
    if (message != 0) {
        return;
    }
    if ((platform::ReadSessionMouseEdgeButtons(session) & platform::LegacyMouseEdge_RDown) != 0) {
        static_cast<void>(WindowDrag_ResetMouse(session));
        const auto x = static_cast<std::int16_t>(
            static_cast<std::int32_t>(session.UiFrame().mouse.state->mouseX));
        const auto y = static_cast<std::int16_t>(
            static_cast<std::int32_t>(session.UiFrame().mouse.state->mouseY));
        static_cast<void>(WindowDrag_StartAtPosition(session, 4, sourceIndex, x, y, WindowSkill_HandleDrag));
    }
    if ((platform::ReadSessionMouseEdgeButtons(session) & platform::LegacyMouseEdge_LDown) != 0) {
        WindowDrag_Cancel(session);
    }
    static_cast<void>(platform::RequestCursorState_506DE0(session, 1, 0));
    const std::int32_t y =
        (session.UiFrame().mouse.state->mouseY - 8);
    const std::int32_t x =
        (session.UiFrame().mouse.state->mouseX - 103);
    WindowSkill_DrawSkillRow(session, static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        2, sourceIndex, 1, 5, 230, 0x80FFFFFFu);
}

// 原函数：0x004797A0。
static void WindowSkill_StartDrag(session::ClientSession& session, const std::int32_t sourceIndex)
{
    static_cast<void>(WindowDrag_Start(session, 4, sourceIndex, WindowSkill_HandleDrag));
}

// 原函数：0x0047B820。
static std::int32_t WindowSkill_HandleSkillRow(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& operations = callbackWindow.ownerSession->UiFrame().native.operations;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    if (skillState.mode == 0 && skillState.professionRow >= 0) {
        const auto& guide = session.TacticalProtocol().statusResistances.profession;
        const int row = index - 17;
        if (!guide || row < 0 || static_cast<std::size_t>(row) >= guide->rows.size() ||
            !(state & MouseFlag_Hover) || (state & (MouseFlag_Dragging | MouseFlag_DragFinish))) return 0;
        skillState.hover = row;
        const auto& entry = guide->rows[row];
        if (guide->rank < entry.minimumRank)
            uiFrame.hoverText = std::format(L"达到第{}阶自动解锁，不占技能格。", entry.minimumRank);
        else
            uiFrame.hoverText = entry.tech ? L"战斗中从「战技」选择使用，不占技能格。" : L"战斗中使用相应物品时自动生效，不占技能格。";
        if (!(state & MouseFlag_LDownEvent)) return 0;
        skillState.professionRow = row;
        static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
        return 1;
    }
    const std::int32_t pairIndex = skillState.scroll + index - 17;
    if (callbackWindow.ownerSession->WorldScene().playerSkills.pairs[pairIndex].used == 0) {
        return 0;
    }
    std::int32_t consumed = 0;
    std::int8_t visualState = 0;
    std::uint32_t events = static_cast<std::uint32_t>(state);
    if ((events & (MouseFlag_Dragging | MouseFlag_DragFinish)) != 0 && WindowDrag_ReadKind(*callbackWindow.ownerSession) != 4) {
        events &= ~(MouseFlag_Dragging | MouseFlag_DragFinish);
        consumed = 1;
    }
    if ((events & MouseFlag_DragFinish) != 0) {
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        if (source != pairIndex && callbackWindow.ownerSession->WorldScene().skillReorderPending == 0) {
            const std::int32_t targetSkill =
                std::bit_cast<std::int16_t>(callbackWindow.ownerSession->WorldScene().playerSkills.pairs[pairIndex].index);
            const std::int32_t sourceSkill =
                std::bit_cast<std::int16_t>(callbackWindow.ownerSession->WorldScene().playerSkills.pairs[source].index);
            static_cast<void>(session.Connection().SwapPlayerSkillOrderRequest(sourceSkill, targetSkill));
            callbackWindow.ownerSession->WorldScene().skillReorderPending = 1;
        }
        WindowDrag_Reset(*callbackWindow.ownerSession);
    }
    const bool clicked = (events & MouseFlag_LDownEvent) != 0;
    if (clicked) {
        if ((events & (MouseFlag_Hover | MouseFlag_Dragging)) != 0) {
            WindowSkill_ShowTechniques(session, currentWindow, pairIndex);
            WindowRuntime_IncrementOperationCount(*callbackWindow.ownerSession);
            static_cast<void>(WindowDrag_ResetMouse(*callbackWindow.ownerSession));
            if (IsExpandedFieldSkillWindow(callbackWindow)) {
                skillState.hover = -1;
                return 1;
            }
            consumed = 1;
        }
    } else if ((events & MouseFlag_Hover) != 0 && (events & MouseFlag_RDownEvent) != 0 && operations.skillCount == 0) {
        WindowSkill_StartDrag(*callbackWindow.ownerSession, pairIndex);
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        consumed = 1;
    }
    if ((events & MouseFlag_Hover) != 0) {
        uiFrame.hoverText = L"打开这个技能的技能视窗。" /* 原常量参考：0x005864C8。 */;
    }
    if ((events & (MouseFlag_Hover | MouseFlag_Dragging)) != 0) {
        visualState = 2;
        skillState.hover = pairIndex;
    }
    if (clicked) {
        visualState = 1;
    }
    if (IsExpandedFieldSkillWindow(callbackWindow)) {
        const auto& slots = session.WorldScene().playerSkills;
        const auto& skill = slots.skills[std::bit_cast<std::int16_t>(slots.pairs[pairIndex].index)];
        const auto image = kSkillListImages54F37C[std::clamp(skill.canRebirth, 0, 5) * 3 + visualState];
        fieldSkill::SkillRow(callbackWindow, index - 17, image, skill.name, 0, skill.level,
            std::format(L"{:2}", std::bit_cast<std::int8_t>(skill.requiredSlots19[0])), true);
        return consumed;
    }
    const WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        const WindowElement* const element = elementPtr;
        const auto y = static_cast<std::int16_t>(element->y + window->y);
        const auto x = static_cast<std::int16_t>(element->x + window->x);
        WindowSkill_DrawSkillRow(*callbackWindow.ownerSession, x, y, visualState, pairIndex, 1, 3, 223, 0xFFFFFFFFu);
    }
    return consumed;
}

// 原函数：0x00479B80。
static void WindowSkill_ShowSkillList(session::ClientSession& session, WindowInstance* const window, const std::int32_t skillIndex)
{
    auto& skillState = session.UiFrame().native.skill;
    std::int32_t row = 0;
    while (row < world::kSkillSlotCount
        && std::bit_cast<std::int16_t>(session.WorldScene().playerSkills.pairs[row].index) != skillIndex) {
        ++row;
    }
    if (row >= world::kSkillSlotCount) {
        row = 0;
    }
    std::int32_t position = row - 9;
    skillState.mode = 0;
    skillState.professionRow = -1;
    skillState.scroll = position;
    if (position < 0) {
        position = 0;
        skillState.scroll = position;
    }
    if (skillIndex < 0) {
        position = 0;
        skillState.scroll = position;
    }
    const std::int32_t oldMaximum = skillState.maximum;
    auto* const handleVerticalScrollElement = window ? window->FindElementById(WindowSkillElementId::HandleVerticalScroll) : nullptr;
    if (handleVerticalScrollElement) {
        static_cast<void>(WindowScroll_SetPosition(handleVerticalScrollElement, oldMaximum, position));
    }
    for (std::int32_t index = 1; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 0;
    }
    if (auto* const element2 = window ? window->FindElementById(WindowSkillElementId::Element2) : nullptr; element2) element2->visible = 1;
    if (auto* const element4 = window ? window->FindElementById(WindowSkillElementId::Element4) : nullptr; element4) element4->visible = 1;
    std::int32_t count = 0;
    for (std::int32_t index = 0; index < world::kSkillSlotCount; ++index) {
        if (session.WorldScene().playerSkills.pairs[index].used != 0) {
            ++count;
        }
    }
    skillState.maximum = count - 10;
    if (skillState.maximum < 0) {
        skillState.maximum = 0;
    }
    // 从技能详情返回时，用技能列表自己的上限还原滑块，而非详情页的上限。
    if (window && IsExpandedFieldSkillWindow(*window)) {
        skillState.scroll = std::min(position, skillState.maximum);
        WindowScroll_SetPosition(handleVerticalScrollElement, skillState.maximum, skillState.scroll);
    }
    for (std::int32_t index = 10; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 1;
    }
    if (auto* const element28 = window ? window->FindElementById(WindowSkillElementId::Element28) : nullptr; element28) element28->data.graphic->imageNo = 0x3BA24;
    for (std::int32_t index = 17; index <= 26; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->mouseCallback = WindowSkill_HandleSkillRow;
    }
    if (window) WindowSkill_SyncTabs(*window);
}

// 原函数：0x0047B9B0。
static void WindowSkill_HandleTechniqueRow(
    session::ClientSession& session, const std::int16_t x, const std::int16_t y, const std::int8_t visualState,
    std::int32_t technique, const std::int32_t textLayer,
    const std::int32_t graphicLayer, const std::uint32_t color)
{
    auto& skillState = session.UiFrame().native.skill;
    render::GraphicDescriptor16 descriptor {};
    descriptor.color = color;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    const bool battle = technique >= 100;
    if (battle) {
        technique -= 100;
    }
    const auto* record = &session.WorldScene().playerSkills.skills[skillState.index];
    if (record->techniques3C[technique].name[0] == '\0') {
        return;
    }
    std::int8_t nameColor = 0;
    if (record->techniques3C[technique].value8C == 0) {
        nameColor = 7;
    } else if (battle) {
        const std::int32_t cost = record->techniques3C[technique].value7C * record->fpReduce / 100;
        const std::int32_t position = session.WorldScene().battle.currentPosition;
        cg::yobi::YobiAction* const action = session.WorldScene().battle.entries[position];
        if (cg::yobi::IsYobiActionFpLessThan(action, cost)) {
            nameColor = 6;
        }
    }
    render::ClearTextQueueTail_456D50(static_cast<std::int8_t>(textLayer));
    static_cast<void>(render::DrawText_456780(
        0, 0, static_cast<std::uint8_t>(textLayer), 12, 0, L"", 0, 0));
    const auto& name =
        session.WorldScene().playerSkills.skills[skillState.index].techniques3C[technique].name;
    static_cast<void>(render::DrawText_456780(
        static_cast<std::int16_t>(x + 7), static_cast<std::int16_t>(y + 2),
        static_cast<std::uint8_t>(textLayer), 12, nameColor, name, 0, 0));
    std::wstring buffer;
    const std::int32_t level =
        session.WorldScene().playerSkills.skills[skillState.index].techniques3C[technique].value90;
    cg::text::FormatTo(buffer, L"{:2}", level);
    WindowNumber_Draw(x + 155, y + 3, buffer, 0, 0, 0, static_cast<std::uint8_t>(graphicLayer));
    record = &session.WorldScene().playerSkills.skills[skillState.index];
    const std::int32_t kind = record->canRebirth;
    if (!battle && HasVariableCareCost(session.Connection().TacticalEndpoint(), *record, technique)) {
        static_cast<void>(render::DrawText_456780(
            static_cast<std::int16_t>(x + 189), static_cast<std::int16_t>(y + 3),
            static_cast<std::uint8_t>(textLayer), 12, nameColor, L"浮动", 0, 0));
    } else if (kind != 1 && kind != 2) {
        const std::int32_t cost = record->techniques3C[technique].value7C * record->fpReduce / 100;
        cg::text::FormatTo(buffer, L"{:3}", cost);
        WindowNumber_Draw(x + 186, y + 3, buffer, 0, 0, 0, static_cast<std::uint8_t>(graphicLayer));
    } else {
        static_cast<void>(render::DrawText_456780(
            static_cast<std::int16_t>(x + 189), static_cast<std::int16_t>(y + 3),
            static_cast<std::uint8_t>(textLayer), 12, nameColor, kWindow12Unknown554590, 0, 0));
    }
    const std::int32_t currentKind = session.WorldScene().playerSkills.skills[skillState.index].canRebirth;
    if (currentKind >= 0 && currentKind < static_cast<std::int32_t>(kSkillTechniqueImages54F3C4.size() / 3)) {
        const std::int32_t imageNo = kSkillTechniqueImages54F3C4[currentKind * 3 + visualState];
        static_cast<void>(cg::render::DrawGraphic(
            x + 105, y + 8, static_cast<std::uint8_t>(graphicLayer), imageNo, 0, &descriptor));
    }
}

// 原函数：0x0047C240。
static void WindowSkill_HandleRecipeRow(
    session::ClientSession& session, const std::int16_t x, const std::int16_t y, const std::int8_t visualState,
    const std::int32_t recipe, const std::int32_t textLayer,
    const std::int32_t graphicLayer, const std::uint32_t color)
{
    auto& skillState = session.UiFrame().native.skill;
    render::GraphicDescriptor16 descriptor {};
    descriptor.color = color;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    if (session.WorldScene().playerSkills.skills[skillState.index].recipes8E8[recipe].itemId < 0) {
        return;
    }
    render::ClearTextQueueTail_456D50(static_cast<std::int8_t>(textLayer));
    static_cast<void>(render::DrawText_456780(
        0, 0, static_cast<std::uint8_t>(textLayer), 12, 0, L"", 0, 0));
    const auto* const row = &session.WorldScene().playerSkills.skills[skillState.index].recipes8E8[recipe];
    const std::int8_t nameColor = row->value0C != 0 ? 0 : 7;
    static_cast<void>(render::DrawText_456780(
        static_cast<std::int16_t>(x + 7), static_cast<std::int16_t>(y + 2),
        static_cast<std::uint8_t>(textLayer), 12, nameColor, row->name, 0, 0));
    const auto* const record = &session.WorldScene().playerSkills.skills[skillState.index];
    const std::int32_t cost = record->recipes8E8[recipe].value04 * record->fpReduce / 100;
    std::wstring buffer;
    cg::text::FormatTo(buffer, L"{:3}", cost);
    WindowNumber_Draw(x + 186, y + 3, buffer, 0, 0, 0, static_cast<std::uint8_t>(graphicLayer));
    const std::int32_t kind = session.WorldScene().playerSkills.skills[skillState.index].canRebirth;
    if (kind >= 0 && kind < static_cast<std::int32_t>(kSkillRecipeImages54F40C.size() / 3)) {
        const std::int32_t imageNo = kSkillRecipeImages54F40C[kind * 3 + visualState];
        static_cast<void>(cg::render::DrawGraphic(
            x + 105, y + 8, static_cast<std::uint8_t>(graphicLayer), imageNo, 0, &descriptor));
    }
}

// 原函数：0x00479C80。
static void WindowSkill_ShowTechniques(session::ClientSession& session, WindowInstance* const window, const std::int32_t pairIndex)
{
    auto& skillState = session.UiFrame().native.skill;
    skillState.mode = 1;
    skillState.scroll = 0;
    if (pairIndex >= 0) {
        // cg2g 5013C6：采集回包和材料查询共用选中行，技术页刷新时保留。
        session.UiFrame().native.craft.lookupSkillPair = static_cast<std::uint8_t>(pairIndex);
        skillState.index = std::bit_cast<std::int16_t>(
            session.WorldScene().playerSkills.pairs[pairIndex].index);
    }
    const std::int32_t oldMaximum = skillState.maximum;
    auto* const handleVerticalScrollElement = window ? window->FindElementById(WindowSkillElementId::HandleVerticalScroll) : nullptr;
    if (handleVerticalScrollElement) {
        static_cast<void>(WindowScroll_SetPosition(handleVerticalScrollElement, oldMaximum, 0));
    }
    for (std::int32_t index = 1; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 0;
    }
    if (auto* const element3 = window ? window->FindElementById(WindowSkillElementId::Element3) : nullptr; element3) element3->visible = 1;
    if (auto* const buttonBackElement = window ? window->FindElementById(WindowSkillElementId::ButtonBack) : nullptr; buttonBackElement) buttonBackElement->visible = 1;
    if (auto* const element6 = window ? window->FindElementById(WindowSkillElementId::Element6) : nullptr; element6) element6->visible = 1;
    if (auto* const element10 = window ? window->FindElementById(WindowSkillElementId::Element10) : nullptr; element10) element10->visible = 1;
    if (auto* const buttonUseElement = window ? window->FindElementById(WindowSkillElementId::ButtonUse) : nullptr; buttonUseElement) buttonUseElement->visible = 0;
    const auto* const techniques =
        session.WorldScene().playerSkills.skills[skillState.index].techniques3C.data();
    std::int32_t count = 0;
    while (count < world::kTechniqueSlotCount && techniques[count].name[0] != '\0') {
        ++count;
    }
    skillState.maximum = count - 10;
    if (skillState.maximum < 0) {
        skillState.maximum = 0;
    }
    for (std::int32_t index = 10; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 1;
    }
    if (auto* const buttonPreviousPageElement = window ? window->FindElementById(WindowSkillElementId::ButtonPreviousPage) : nullptr; buttonPreviousPageElement) buttonPreviousPageElement->visible = 0;
    if (auto* const buttonNextPageElement = window ? window->FindElementById(WindowSkillElementId::ButtonNextPage) : nullptr; buttonNextPageElement) buttonNextPageElement->visible = 0;
    if (auto* const element28 = window ? window->FindElementById(WindowSkillElementId::Element28) : nullptr; element28) element28->data.graphic->imageNo = 0x3BA26;
    for (std::int32_t index = 17; index <= 26; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->mouseCallback = WindowSkill_SelectSkillType;
    }
}

// 原函数：0x0047B0E0。
static void WindowSkill_Release(WindowInstance& releasedWindow)
{
    auto& operations = releasedWindow.ownerSession->UiFrame().native.operations;
    auto& session = *releasedWindow.ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    skillState.professionRow = -1;
    const std::int32_t mode = skillState.mode;
    if (mode == 1 || mode == 2) {
        WindowRuntime_DecrementOperationCount(session);
        if (skillState.mode == 2) {
            WindowRuntime_DecrementGatherOperationCount(*releasedWindow.ownerSession);
            --operations.skillCount;
        }
    }
}

// 原函数：0x00479EA0。
static void WindowSkill_ShowBattleSkills(session::ClientSession& session, WindowInstance* const window, const std::int32_t skillIndex)
{
    auto& skillState = session.UiFrame().native.skill;
    std::int32_t row = 0;
    while (row < world::kSkillSlotCount
        && std::bit_cast<std::int16_t>(session.WorldScene().playerSkills.pairs[row].index) != skillIndex) {
        ++row;
    }
    if (row >= world::kSkillSlotCount) {
        row = 0;
    }
    skillState.mode = 3;
    skillState.scroll = row - 9;
    if (skillState.scroll < 0) {
        skillState.scroll = 0;
    }
    if (skillIndex < 0) {
        skillState.scroll = 0;
    }
    for (std::int32_t index = 1; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 0;
    }
    if (auto* const element2 = window ? window->FindElementById(WindowSkillElementId::Element2) : nullptr; element2) element2->visible = 1;
    if (auto* const element4 = window ? window->FindElementById(WindowSkillElementId::Element4) : nullptr; element4) element4->visible = 1;
    for (std::int32_t index = 10; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 1;
    }
    if (auto* const element28 = window ? window->FindElementById(WindowSkillElementId::Element28) : nullptr; element28) element28->data.graphic->imageNo = 0x3BA24;
    std::int32_t end = 0;
    for (std::int32_t index = 0; index < world::kSkillSlotCount; ++index) {
        if (session.WorldScene().playerSkills.pairs[index].used != 0) {
            const auto skill = std::bit_cast<std::int16_t>(session.WorldScene().playerSkills.pairs[index].index);
            const std::int32_t kind = session.WorldScene().playerSkills.skills[skill].canRebirth;
            if (kind == 0 || kind == 5) {
                skillState.battleRows[end++] = static_cast<std::int8_t>(index);
            }
        }
    }
    while (end < world::kSkillSlotCount) {
        skillState.battleRows[end++] = -1;
    }
    // 原479FA9／479FBE读取末尾及-1别名；按用户确认，仅统计有效槽，-1表示未选中。
    std::int32_t count = 0;
    for (std::int32_t index = 0; index < world::kSkillSlotCount; ++index) {
        if (world::ReadSkillPairUsed(session, skillState.battleRows[index]) != 0) {
            ++count;
        }
    }
    skillState.maximum = count - 10;
    if (skillState.maximum < 0) {
        skillState.maximum = 0;
    }
    for (std::int32_t index = 17; index <= 26; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->mouseCallback = WindowSkill_HandleBattleSkillRow;
    }
}

// 原函数：0x0047A000。
static void WindowSkill_ShowBattleTechniques(
    session::ClientSession& session, WindowInstance* const window, const std::int32_t index, const std::uint8_t directSkill)
{
    auto& skillState = session.UiFrame().native.skill;
    skillState.mode = 4;
    skillState.scroll = 0;
    if (directSkill != 0) {
        skillState.index = index;
    } else if (index >= 0) {
        skillState.index = std::bit_cast<std::int16_t>(session.WorldScene().playerSkills.pairs[index].index);
    }
    const std::int32_t oldMaximum = skillState.maximum;
    auto* const handleVerticalScrollElement = window ? window->FindElementById(WindowSkillElementId::HandleVerticalScroll) : nullptr;
    if (handleVerticalScrollElement) {
        static_cast<void>(WindowScroll_SetPosition(handleVerticalScrollElement, oldMaximum, 0));
    }
    for (std::int32_t element = 1; element <= 16; ++element) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(element)) : nullptr; indexedElement) indexedElement->visible = 0;
    }
    if (auto* const element3 = window ? window->FindElementById(WindowSkillElementId::Element3) : nullptr; element3) element3->visible = 1;
    if (auto* const buttonBackElement = window ? window->FindElementById(WindowSkillElementId::ButtonBack) : nullptr; buttonBackElement) buttonBackElement->visible = 1;
    if (auto* const element6 = window ? window->FindElementById(WindowSkillElementId::Element6) : nullptr; element6) element6->visible = 1;
    if (auto* const element10 = window ? window->FindElementById(WindowSkillElementId::Element10) : nullptr; element10) element10->visible = 1;
    std::int32_t selectedSkill = skillState.index;
    if (session.WorldScene().playerSkills.skills[selectedSkill].canRebirth != 0) {
        if (auto* const buttonUseElement = window ? window->FindElementById(WindowSkillElementId::ButtonUse) : nullptr; buttonUseElement) buttonUseElement->visible = 1;
        selectedSkill = skillState.index;
    }
    const auto* const techniques =
        session.WorldScene().playerSkills.skills[selectedSkill].techniques3C.data();
    std::int32_t count = 0;
    while (count < world::kTechniqueSlotCount && techniques[count].name[0] != '\0') {
        ++count;
    }
    skillState.maximum = count - 10;
    if (skillState.maximum < 0) {
        skillState.maximum = 0;
    }
    for (std::int32_t element = 10; element <= 16; ++element) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(element)) : nullptr; indexedElement) indexedElement->visible = 1;
    }
    if (auto* const buttonPreviousPageElement = window ? window->FindElementById(WindowSkillElementId::ButtonPreviousPage) : nullptr; buttonPreviousPageElement) buttonPreviousPageElement->visible = 0;
    if (auto* const buttonNextPageElement = window ? window->FindElementById(WindowSkillElementId::ButtonNextPage) : nullptr; buttonNextPageElement) buttonNextPageElement->visible = 0;
    if (auto* const element28 = window ? window->FindElementById(WindowSkillElementId::Element28) : nullptr; element28) element28->data.graphic->imageNo = 0x3BA26;
    for (std::int32_t element = 17; element <= 26; ++element) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(element)) : nullptr; indexedElement) indexedElement->mouseCallback = WindowSkill_SelectBattleTechnique;
    }
}

// 原函数：0x0047C570。
static std::int32_t WindowSkill_HandleBattleSkillRow(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    const std::int32_t pairIndex = skillState.battleRows[skillState.scroll + index - 17];
    if (pairIndex < 0 || callbackWindow.ownerSession->WorldScene().playerSkills.pairs[pairIndex].used == 0) {
        return 0;
    }
    std::int32_t consumed = 0;
    std::int8_t visualState = 0;
    const bool clicked = (state & MouseFlag_LDownEvent) != 0;
    if (clicked) {
        const std::int32_t skillIndex =
            std::bit_cast<std::int16_t>(callbackWindow.ownerSession->WorldScene().playerSkills.pairs[pairIndex].index);
        const std::uint32_t flags = callbackWindow.ownerSession->WorldScene().battle.skillFlags;
        const std::uint32_t mask = 1u << (static_cast<std::uint32_t>(skillIndex) & 31u);
        if ((flags & mask) != 0) {
            WindowSkill_ShowBattleTechniques(session, currentWindow, pairIndex, 0);
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            consumed = 1;
        } else {
            if (callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillIndex].skillId == 72
                && world::CountFreeInventorySlots_518C60(*callbackWindow.ownerSession) == 0) {
                world::AppendChatMessage_44B050(*callbackWindow.ownerSession, L"由于持有物品满了，无法使用。" /* 原常量参考：0x00586548。 */, 4, 3);
            }
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        }
    }
    const std::uint32_t flags = callbackWindow.ownerSession->WorldScene().battle.skillFlags;
    if ((state & MouseFlag_Hover) != 0) {
        const auto skillIndex = *reinterpret_cast<const std::uint8_t*>(
            &callbackWindow.ownerSession->WorldScene().playerSkills.pairs[pairIndex].index);
        visualState = 2;
        skillState.hover = pairIndex;
        if ((flags & (1u << (skillIndex & 31u))) != 0) {
            uiFrame.hoverText = L"打开这个技能的技能视窗。" /* 原常量参考：0x005864C8。 */;
        }
    }
    if (clicked) {
        visualState = 1;
    }
    const WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        const WindowElement* const element = elementPtr;
        const auto skillIndex = *reinterpret_cast<const std::uint8_t*>(
            &callbackWindow.ownerSession->WorldScene().playerSkills.pairs[pairIndex].index);
        const std::int32_t enabled = (flags & (1u << (skillIndex & 31u))) != 0 ? 1 : 0;
        // 原47C6DA..47C6E6依次读取元素Y/X、窗口Y/X低W16；共享坐标仍为W32。
        std::uint16_t elementY = static_cast<std::uint16_t>(element->y);
        std::uint16_t elementX = static_cast<std::uint16_t>(element->x);
        std::uint16_t windowY = static_cast<std::uint16_t>(window->y);
        const auto y = static_cast<std::int16_t>(
            std::bit_cast<std::int16_t>(elementY) + std::bit_cast<std::int16_t>(windowY));
        std::uint16_t windowX = static_cast<std::uint16_t>(window->x);
        const auto x = static_cast<std::int16_t>(
            std::bit_cast<std::int16_t>(elementX) + std::bit_cast<std::int16_t>(windowX));
        WindowSkill_DrawSkillRow(*callbackWindow.ownerSession, x, y, visualState, pairIndex, enabled, 3, 223, 0xFFFFFFFFu);
    }
    return consumed;
}

// 原函数：0x0047C700。
static std::int32_t WindowSkill_SelectBattleTechnique(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    const std::int32_t technique = skillState.scroll + index - 17;
    const auto* record = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index];
    if (record->techniques3C[technique].name[0] == '\0') {
        return 0;
    }
    const std::int32_t techniqueCost = record->techniques3C[technique].value7C;
    const std::int32_t fpReduce = record->fpReduce;
    const std::int32_t cost = techniqueCost * fpReduce / 100;
    std::int32_t consumed = 0;
    std::int8_t visualState = 0;
    bool allowed = record->techniques3C[technique].value8C != 0;
    if (allowed) {
        const std::int32_t position = callbackWindow.ownerSession->WorldScene().battle.currentPosition;
        allowed = cg::yobi::IsYobiActionFpGreaterEqual(callbackWindow.ownerSession->WorldScene().battle.entries[position], cost);
    }
    const bool clicked = (state & MouseFlag_LDownEvent) != 0;
    if (clicked) {
        if (allowed) {
            const SkillWindowSelectionCallback callback = skillState.selectionCallback;
            if (callback != nullptr) {
                callback(*currentWindow->ownerSession, skillState.index, technique);
            }
            currentWindow->state |= 0x8000u;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            consumed = 1;
        } else {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        }
    }
    if ((*reinterpret_cast<const std::uint8_t*>(&state) & MouseFlag_Hover) != 0) {
        record = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index];
        visualState = 2;
        skillState.hover = technique;
        const wchar_t* hint = L"由于能力不足，无法使用此技能。" /* 原常量参考：0x00586588。 */;
        if (record->techniques3C[technique].value8C != 0) {
            const std::int32_t position = callbackWindow.ownerSession->WorldScene().battle.currentPosition;
            hint = cg::yobi::IsYobiActionFpLessThan(callbackWindow.ownerSession->WorldScene().battle.entries[position], cost)
                ? L"由于魔力不足，无法使用此技能。" /* 原常量参考：0x00586568。 */ : L"使用此一等级的技能。" /* 原常量参考：0x00586518。 */;
        }
        uiFrame.hoverText = hint;
    }
    if (clicked && callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index].techniques3C[technique].value8C != 0) {
        const std::int32_t position = callbackWindow.ownerSession->WorldScene().battle.currentPosition;
        if (cg::yobi::IsYobiActionFpGreaterEqual(callbackWindow.ownerSession->WorldScene().battle.entries[position], cost)) {
            visualState = 1;
        }
    }
    const WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        const WindowElement* const element = elementPtr;
        // 原47C91F..47C92B依次读取元素Y/X、窗口Y/X低W16；共享坐标仍为W32。
        std::uint16_t elementY = static_cast<std::uint16_t>(element->y);
        std::uint16_t elementX = static_cast<std::uint16_t>(element->x);
        std::uint16_t windowY = static_cast<std::uint16_t>(window->y);
        const auto y = static_cast<std::int16_t>(
            std::bit_cast<std::int16_t>(elementY) + std::bit_cast<std::int16_t>(windowY));
        std::uint16_t windowX = static_cast<std::uint16_t>(window->x);
        const auto x = static_cast<std::int16_t>(
            std::bit_cast<std::int16_t>(elementX) + std::bit_cast<std::int16_t>(windowX));
        WindowSkill_HandleTechniqueRow(session, x, y, visualState, technique + 100, 3, 223, 0xFFFFFFFFu);
    }
    return consumed;
}

// 原函数：0x0047A490。
cg::yobi::YobiAction* WindowSkill_Open(session::ClientSession& session)
{
    auto& skillState = session.UiFrame().native.skill;
    WindowInstance* const window = WindowRuntime_States(session)[WindowId_Skill].window;
    const bool hasWindow = window != nullptr;
    skillState.selectionCallback = nullptr;
    skillState.mode = 0;
    skillState.professionRow = -1;
    if (hasWindow) {
        window->state &= ~0x8000u;
    }
    return WindowRuntime_CreateAnimation(session, WindowId_Skill, 1, 0, nullptr);
}

// 原函数：0x0047A4C0。
cg::yobi::YobiAction* WindowSkill_OpenBattleSkills(
    session::ClientSession& session, const SkillWindowSelectionCallback callback)
{
    auto& skillState = session.UiFrame().native.skill;
    skillState.mode = 3;
    skillState.selectionCallback = callback;
    WindowInstance* const window = WindowRuntime_States(session)[WindowId_Skill].window;
    if (window != nullptr) {
        window->state &= ~0x8000u;
    }
    return WindowRuntime_CreateAnimation(session, WindowId_Skill, 1, 0, nullptr);
}

// 原函数：0x0047A500。
cg::yobi::YobiAction* WindowSkill_OpenBattleTechniques(
    session::ClientSession& session, const std::int32_t skillIndex, const SkillWindowSelectionCallback callback)
{
    auto& skillState = session.UiFrame().native.skill;
    skillState.selectionCallback = callback;
    WindowInstance* const window = WindowRuntime_States(session)[WindowId_Skill].window;
    skillState.mode = 4;
    skillState.index = skillIndex;
    if (window != nullptr) {
        window->state &= ~0x8000u;
    }
    return WindowRuntime_CreateAnimation(session, WindowId_Skill, 1, 0, nullptr);
}

// 原函数：0x0047CB00。
static void WindowSkill_DrawPetSkillRow(
    session::ClientSession& session,
    const std::int16_t x, const std::int16_t y, const std::int8_t visualState,
    const std::int32_t pairIndex, const std::int32_t textLayer,
    const std::int32_t graphicLayer, const std::uint32_t color)
{
    const std::int32_t petIndex = world::FindBattlePetIndex_43C4B0(session);
    const std::int32_t pairPetIndex = world::FindBattlePetIndex_43C4B0(session);
    const auto technique = std::bit_cast<std::int16_t>(
        (*session.WorldScene().petRecords)[pairPetIndex].techniquePairs650[pairIndex].index);
    render::GraphicDescriptor16 descriptor {};
    descriptor.color = color;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    const auto* const record = &(*session.WorldScene().petRecords)[petIndex].techniquesD8[technique];
    if (record->name[0] == '\0') {
        return;
    }
    render::ClearTextQueueTail_456D50(static_cast<std::int8_t>(textLayer));
    static_cast<void>(render::DrawText_456780(
        0, 0, static_cast<std::uint8_t>(textLayer), 12, 0, L"", 0, 0));
    const std::int32_t position = world::GetBattlePetPosition_405B40(
        session.WorldScene().battle.currentPosition);
    cg::yobi::YobiAction* const action = session.WorldScene().battle.entries[position];
    const std::int32_t cost = record->fp;
    std::int8_t nameColor = cg::yobi::IsCostGreaterThanYobiActionFp(cost, action) ? 6 : 0;
    const std::uint32_t flags = session.WorldScene().battle.petSkillFlags;
    if ((flags & (1u << (static_cast<std::uint32_t>(pairIndex) & 31u))) == 0) {
        nameColor = 7;
    }
    static_cast<void>(render::DrawText_456780(
        static_cast<std::int16_t>(x + 7), static_cast<std::int16_t>(y + 2),
        static_cast<std::uint8_t>(textLayer), 12, nameColor, record->name, 0, 0));
    std::wstring buffer;
    cg::text::FormatTo(buffer, L"{:3}", record->fp);
    WindowNumber_Draw(x + 186, y + 3, buffer, 0, 0, 0, static_cast<std::uint8_t>(graphicLayer));
    static_cast<void>(cg::render::DrawGraphic(
        x + 105, y + 8, static_cast<std::uint8_t>(graphicLayer), kPetSkillImages54F454[visualState], 0, &descriptor));
}

// 原函数：0x0047CE70。
static void WindowSkill_DrawRidingSkillRow(
    session::ClientSession& session,
    const std::int16_t x, const std::int16_t y, const std::int8_t visualState,
    const std::int32_t pairIndex, const std::int32_t textLayer,
    const std::int32_t graphicLayer, const std::uint32_t color)
{
    const auto petIndex = std::bit_cast<std::int32_t>(session.WorldScene().battle.ridePet);
    render::GraphicDescriptor16 descriptor {};
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    const auto technique = std::bit_cast<std::int16_t>(
        (*session.WorldScene().petRecords)[petIndex].techniquePairs650[pairIndex].index);
    descriptor.color = color;
    const auto* const record = &(*session.WorldScene().petRecords)[petIndex].techniquesD8[technique];
    if (record->name[0] == '\0') {
        return;
    }
    render::ClearTextQueueTail_456D50(static_cast<std::int8_t>(textLayer));
    static_cast<void>(render::DrawText_456780(
        0, 0, static_cast<std::uint8_t>(textLayer), 12, 0, L"", 0, 0));
    const std::int32_t position = session.WorldScene().battle.currentPosition;
    const std::int32_t cost = record->fp;
    cg::yobi::YobiAction* const action = session.WorldScene().battle.entries[position];
    std::int8_t nameColor = cg::yobi::IsCostGreaterThanYobiActionFp(cost, action) ? 6 : 0;
    const std::uint32_t flags = session.WorldScene().battle.petSkillFlags;
    if ((flags & (1u << (static_cast<std::uint32_t>(pairIndex) & 31u))) == 0) {
        nameColor = 7;
    }
    static_cast<void>(render::DrawText_456780(
        static_cast<std::int16_t>(x + 7), static_cast<std::int16_t>(y + 2),
        static_cast<std::uint8_t>(textLayer), 12, nameColor, record->name, 0, 0));
    std::wstring buffer;
    cg::text::FormatTo(buffer, L"{:3}", record->fp);
    WindowNumber_Draw(x + 186, y + 3, buffer, 0, 0, 0, static_cast<std::uint8_t>(graphicLayer));
    static_cast<void>(cg::render::DrawGraphic(
        x + 105, y + 8, static_cast<std::uint8_t>(graphicLayer), kPetSkillImages54F454[visualState], 0, &descriptor));
}

// 原函数：0x0047CC80。
static std::int32_t WindowSkill_SelectPetSkill(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    const std::int32_t pairIndex = index - 17;
    std::int32_t pairPet = world::FindBattlePetIndex_43C4B0(*callbackWindow.ownerSession);
    auto technique = std::bit_cast<std::int16_t>(
        (*callbackWindow.ownerSession->WorldScene().petRecords)[pairPet].techniquePairs650[pairIndex].index);
    const std::int32_t namePet = world::FindBattlePetIndex_43C4B0(*callbackWindow.ownerSession);
    if ((*callbackWindow.ownerSession->WorldScene().petRecords)[namePet].techniquesD8[technique].name[0] == '\0') {
        return 0;
    }
    std::int32_t consumed = 0;
    std::int8_t visualState = 0;
    const std::uint32_t flags = callbackWindow.ownerSession->WorldScene().battle.petSkillFlags;
    if ((flags & (1u << (static_cast<std::uint32_t>(pairIndex) & 31u))) != 0) {
        pairPet = world::FindBattlePetIndex_43C4B0(*callbackWindow.ownerSession);
        technique = std::bit_cast<std::int16_t>(
            (*callbackWindow.ownerSession->WorldScene().petRecords)[pairPet].techniquePairs650[pairIndex].index);
        const std::int32_t costPet = world::FindBattlePetIndex_43C4B0(*callbackWindow.ownerSession);
        const std::int32_t playerPosition = callbackWindow.ownerSession->WorldScene().battle.currentPosition;
        const std::int32_t cost = (*callbackWindow.ownerSession->WorldScene().petRecords)[costPet].techniquesD8[technique].fp;
        const std::int32_t position = world::GetBattlePetPosition_405B40(playerPosition);
        if (cg::yobi::IsYobiActionFpGreaterEqual(callbackWindow.ownerSession->WorldScene().battle.entries[position], cost)
            && (reinterpret_cast<const std::uint8_t*>(&state)[0] & MouseFlag_LDownEvent) != 0) {
            if (skillState.petSelectionCallback != nullptr) {
                const std::int32_t pet = world::FindBattlePetIndex_43C4B0(*callbackWindow.ownerSession);
                const auto selected = std::bit_cast<std::int16_t>(
                    (*callbackWindow.ownerSession->WorldScene().petRecords)[pet].techniquePairs650[pairIndex].index);
                skillState.petSelectionCallback(*currentWindow->ownerSession, selected);
            }
            currentWindow->state |= 0x8000u;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            consumed = 1;
        }
    } else if ((reinterpret_cast<const std::uint8_t*>(&state)[0] & MouseFlag_LDownEvent) != 0) {
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
    }
    const std::uint8_t visualFlags = reinterpret_cast<const std::uint8_t*>(&state)[0];
    if ((visualFlags & MouseFlag_Hover) != 0) {
        visualState = 2;
        skillState.hover = pairIndex;
        uiFrame.hoverText = L"使用此一等级的技能。" /* 原常量参考：0x00586518。 */;
    }
    if ((visualFlags & MouseFlag_LDownEvent) != 0) {
        visualState = 1;
    }
    const WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        const WindowElement* const element = elementPtr;
        // 原坐标按element Y/X、window Y/X取低W16，避免宽指针别名。
        std::uint16_t elementYBits;
        std::uint16_t elementXBits;
        std::uint16_t windowYBits;
        std::uint16_t windowXBits;
        elementYBits = static_cast<std::uint16_t>(element->y);
        elementXBits = static_cast<std::uint16_t>(element->x);
        windowYBits = static_cast<std::uint16_t>(window->y);
        windowXBits = static_cast<std::uint16_t>(window->x);
        const auto y = static_cast<std::int16_t>(
            std::bit_cast<std::int16_t>(elementYBits) + std::bit_cast<std::int16_t>(windowYBits));
        const auto x = static_cast<std::int16_t>(
            std::bit_cast<std::int16_t>(elementXBits) + std::bit_cast<std::int16_t>(windowXBits));
        WindowSkill_DrawPetSkillRow(*callbackWindow.ownerSession, x, y, visualState, pairIndex, 3, 223, 0xFFFFFFFFu);
    }
    return consumed;
}

// 原函数：0x0047CFE0。
static std::int32_t WindowSkill_SelectRidingSkill(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    const auto petIndex = std::bit_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().battle.ridePet);
    const std::int32_t pairIndex = index - 17;
    const auto technique = std::bit_cast<std::int16_t>(
        (*callbackWindow.ownerSession->WorldScene().petRecords)[petIndex].techniquePairs650[pairIndex].index);
    const auto* const record = &(*callbackWindow.ownerSession->WorldScene().petRecords)[petIndex].techniquesD8[technique];
    if (record->name[0] == '\0') {
        return 0;
    }
    std::int32_t consumed = 0;
    std::int8_t visualState = 0;
    if ((callbackWindow.ownerSession->WorldScene().battle.petSkillFlags & (1u << (static_cast<std::uint32_t>(pairIndex) & 31u))) != 0) {
        const std::int32_t position = callbackWindow.ownerSession->WorldScene().battle.currentPosition;
        const std::int32_t cost = record->fp;
        if (cg::yobi::IsYobiActionFpGreaterEqual(callbackWindow.ownerSession->WorldScene().battle.entries[position], cost)
            && (reinterpret_cast<const std::uint8_t*>(&state)[0] & MouseFlag_LDownEvent) != 0) {
            const PetSkillSelectionCallback callback = skillState.petSelectionCallback;
            if (callback != nullptr) {
                const auto pet = std::bit_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().battle.ridePet);
                const auto selected = std::bit_cast<std::int16_t>(
                    (*callbackWindow.ownerSession->WorldScene().petRecords)[pet].techniquePairs650[pairIndex].index);
                callback(*currentWindow->ownerSession, selected);
            }
            currentWindow->state |= 0x8000u;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            consumed = 1;
        }
    } else if ((reinterpret_cast<const std::uint8_t*>(&state)[0] & MouseFlag_LDownEvent) != 0) {
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
    }
    const std::uint8_t visualFlags = reinterpret_cast<const std::uint8_t*>(&state)[0];
    if ((visualFlags & MouseFlag_Hover) != 0) {
        visualState = 2;
        skillState.hover = pairIndex;
        uiFrame.hoverText = L"使用此一等级的技能。" /* 原常量参考：0x00586518。 */;
    }
    if ((visualFlags & MouseFlag_LDownEvent) != 0) {
        visualState = 1;
    }
    const WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        const WindowElement* const element = elementPtr;
        // 原坐标按element Y/X、window Y/X取低W16，避免宽指针别名。
        std::uint16_t elementYBits;
        std::uint16_t elementXBits;
        std::uint16_t windowYBits;
        std::uint16_t windowXBits;
        elementYBits = static_cast<std::uint16_t>(element->y);
        elementXBits = static_cast<std::uint16_t>(element->x);
        windowYBits = static_cast<std::uint16_t>(window->y);
        windowXBits = static_cast<std::uint16_t>(window->x);
        const auto y = static_cast<std::int16_t>(
            std::bit_cast<std::int16_t>(elementYBits) + std::bit_cast<std::int16_t>(windowYBits));
        const auto x = static_cast<std::int16_t>(
            std::bit_cast<std::int16_t>(elementXBits) + std::bit_cast<std::int16_t>(windowXBits));
        WindowSkill_DrawRidingSkillRow(*callbackWindow.ownerSession, x, y, visualState, pairIndex, 3, 223, 0xFFFFFFFFu);
    }
    return consumed;
}

// 原函数：0x0047A1A0。
static void WindowSkill_ShowPetSkills(session::ClientSession& session, WindowInstance* const window)
{
    auto& skillState = session.UiFrame().native.skill;
    skillState.mode = 5;
    skillState.scroll = 0;
    for (std::int32_t index = 1; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 0;
    }
    if (auto* const element3 = window ? window->FindElementById(WindowSkillElementId::Element3) : nullptr; element3) element3->visible = 1;
    skillState.maximum = 0;
    for (std::int32_t index = 10; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 1;
    }
    const std::int32_t petIndex = world::FindBattlePetIndex_43C4B0(session);
    if (petIndex < 0) {
        return;
    }
    const auto* const pet = &(*session.WorldScene().petRecords)[petIndex];
    const wchar_t* name = pet->name6BD.data();
    if (name[0] == '\0') {
        name = pet->name6AC.data();
    }
    if (auto* const element32 = window ? window->FindElementById(WindowSkillElementId::Element3) : nullptr; element32) element32->data.text->text = name;
    std::int32_t index = 0;
    std::int32_t count = std::min(pet->value6A4, world::kPetTechniqueSlotCount);
    while (index < count) {
        const auto technique = std::bit_cast<std::int16_t>(pet->techniquePairs650[index].index);
        const auto* const record = &pet->techniquesD8[technique];
        if (record->name[0] != '\0') {
            const std::int32_t position = world::GetBattlePetPosition_405B40(
                session.WorldScene().battle.currentPosition);
            cg::yobi::YobiAction* const action = session.WorldScene().battle.entries[position];
            const std::int32_t cost = record->fp;
            static_cast<void>(cg::yobi::IsCostGreaterThanYobiActionFp(cost, action));
        }
        count = std::min(pet->value6A4, world::kPetTechniqueSlotCount);
        ++index;
    }
    if (auto* const buttonPetSkillBackElement = window ? window->FindElementById(WindowSkillElementId::ButtonPetSkillBack) : nullptr; buttonPetSkillBackElement) buttonPetSkillBackElement->visible = 1;
    skillState.maximum = std::max(0, std::min(pet->value6A4, world::kPetTechniqueSlotCount) - 10);
    if (auto* const element8 = window ? window->FindElementById(WindowSkillElementId::Element8) : nullptr; element8) element8->visible = 1;
    if (auto* const element28 = window ? window->FindElementById(WindowSkillElementId::Element28) : nullptr; element28) element28->data.graphic->imageNo = 0x3BA28;
    for (std::int32_t elementIndex = 17; elementIndex <= 26; ++elementIndex) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(elementIndex)) : nullptr; indexedElement) indexedElement->mouseCallback = WindowSkill_SelectPetSkill;
    }
}

// 原函数：0x0047A320。
static void WindowSkill_ShowRidingSkills(session::ClientSession& session, WindowInstance* const window)
{
    auto& skillState = session.UiFrame().native.skill;
    skillState.mode = 6;
    skillState.scroll = 0;
    for (std::int32_t index = 1; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 0;
    }
    if (auto* const element3 = window ? window->FindElementById(WindowSkillElementId::Element3) : nullptr; element3) element3->visible = 1;
    skillState.maximum = 0;
    for (std::int32_t index = 10; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 1;
    }
    const auto petIndex = std::bit_cast<std::int32_t>(session.WorldScene().battle.ridePet);
    if (petIndex < 0) {
        return;
    }
    const std::int32_t position = session.WorldScene().battle.currentPosition;
    auto* elementsWindow = window;
    cg::yobi::YobiAction* const displayAction = session.WorldScene().battle.entries[position];
    auto* const element32 = elementsWindow ? elementsWindow->FindElementById(WindowSkillElementId::Element3) : nullptr;
    if (element32) {
        auto* const textData = element32->data.text;
        const wchar_t* const name = cg::yobi::GetYobiName(displayAction);
        textData->text = name;
    }
    const auto* const pet = &(*session.WorldScene().petRecords)[petIndex];
    std::int32_t index = 0;
    std::int32_t count = std::min(pet->value6A4, world::kPetTechniqueSlotCount);
    while (index < count) {
        const auto technique = std::bit_cast<std::int16_t>(pet->techniquePairs650[index].index);
        const auto* const record = &pet->techniquesD8[technique];
        if (record->name[0] != '\0') {
            const std::int32_t currentPosition = session.WorldScene().battle.currentPosition;
            cg::yobi::YobiAction* const action = session.WorldScene().battle.entries[currentPosition];
            const std::int32_t cost = record->fp;
            static_cast<void>(cg::yobi::IsCostGreaterThanYobiActionFp(cost, action));
        }
        count = std::min(pet->value6A4, world::kPetTechniqueSlotCount);
        ++index;
    }
    if (auto* const buttonPetSkillBackElement = window ? window->FindElementById(WindowSkillElementId::ButtonPetSkillBack) : nullptr; buttonPetSkillBackElement) buttonPetSkillBackElement->visible = 1;
    skillState.maximum = std::max(0, std::min(pet->value6A4, world::kPetTechniqueSlotCount) - 10);
    if (auto* const element8 = window ? window->FindElementById(WindowSkillElementId::Element8) : nullptr; element8) element8->visible = 1;
    if (auto* const element28 = window ? window->FindElementById(WindowSkillElementId::Element28) : nullptr; element28) element28->data.graphic->imageNo = 0x3BA28;
    for (std::int32_t elementIndex = 17; elementIndex <= 26; ++elementIndex) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(elementIndex)) : nullptr; indexedElement) indexedElement->mouseCallback = WindowSkill_SelectRidingSkill;
    }
}

// 原函数：0x0047A540。
cg::yobi::YobiAction* WindowSkill_OpenPetSkills(
    session::ClientSession& session, const PetSkillSelectionCallback callback)
{
    auto& skillState = session.UiFrame().native.skill;
    skillState.mode = 5;
    skillState.petSelectionCallback = callback;
    WindowInstance* const window = WindowRuntime_States(session)[WindowId_Skill].window;
    if (window != nullptr) {
        window->state &= ~0x8000u;
    }
    return WindowRuntime_CreateAnimation(session, WindowId_Skill, 1, 0, nullptr);
}

// 原函数：0x0047A580。
cg::yobi::YobiAction* WindowSkill_OpenRidingSkills(
    session::ClientSession& session, const PetSkillSelectionCallback callback)
{
    auto& skillState = session.UiFrame().native.skill;
    skillState.mode = 6;
    skillState.petSelectionCallback = callback;
    WindowInstance* const window = WindowRuntime_States(session)[WindowId_Skill].window;
    if (window != nullptr) {
        window->state &= ~0x8000u;
    }
    return WindowRuntime_CreateAnimation(session, WindowId_Skill, 1, 0, nullptr);
}

// 原函数：0x0047B110。
static std::int32_t WindowSkill_ButtonBack(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& operations = callbackWindow.ownerSession->UiFrame().native.operations;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (!elementPtr) { return 0; }
    const WindowElement* const element = elementPtr;
    const bool hovered = (state & MouseFlag_Hover) != 0;
    auto* const graphic = element->data.graphic;
    std::int32_t consumed = 0;
    if (hovered) {
        const std::int32_t mode = skillState.mode;
        if (mode == 1 || mode == 4) {
            uiFrame.hoverText = L"切换回技能一览视窗。" /* 原常量参考：0x00586488。 */;
        } else if (mode == 2) {
            uiFrame.hoverText = L"切换回技能等级视窗。" /* 原常量参考：0x00586470。 */;
        }
    }
    if ((*reinterpret_cast<const std::uint8_t*>(&state) & MouseFlag_LDownEvent) != 0) {
        switch (skillState.mode) {
        case 1:
            WindowSkill_ShowSkillList(session, window, skillState.index);
            WindowRuntime_DecrementOperationCount(session);
            break;
        case 2:
            WindowSkill_ShowTechniques(session, window, -1);
            WindowRuntime_DecrementGatherOperationCount(*callbackWindow.ownerSession);
            --operations.skillCount;
            break;
        case 4:
            WindowSkill_ShowBattleSkills(session, window, skillState.index);
            break;
        default:
            break;
        }
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        consumed = 1;
    }
    graphic->imageNo = 0x3B571;
    if (hovered) {
        graphic->imageNo = 0x3B573;
    }
    if ((*reinterpret_cast<const std::uint8_t*>(&state) & MouseFlag_LHoldPhysical) != 0) {
        graphic->imageNo = 0x3B572;
    }
    return consumed;
}

// 原函数：0x0047A5C0。
std::int32_t WindowSkill_Back(session::ClientSession& session)
{
    auto& skillState = session.UiFrame().native.skill;
    WindowInstance* const window = WindowRuntime_States(session)[WindowId_Skill].window;
    if (window == nullptr) {
        return 0;
    }
    switch (skillState.mode) {
    case 0:
    case 3:
    case 5:
    case 6:
        window->state |= 0x8000u;
        return 1;
    case 4:
        WindowSkill_ShowBattleSkills(session, window, skillState.index);
        return 0;
    default:
        return 0;
    }
}

// TUC01：初始元素→单字节动作标志→图形；持有 hover，Y/X发送后按原序发布转生/占用。
// 原函数：0x0047B210。
static std::int32_t WindowSkill_ButtonUse(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& skillOperation = callbackWindow.ownerSession->UiFrame().native.skillOperation;
    auto& operations = callbackWindow.ownerSession->UiFrame().native.operations;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    WindowInstance* const initialWindow = currentWindow;
    auto* elementsWindow = initialWindow;
    const std::uint8_t actionFlags = world::ReadPlayerActionFlagsByte(*callbackWindow.ownerSession);
    auto* const graphicElement = elementsWindow->FindElementById(elementId);
    if (graphicElement) {
        auto* const graphic = graphicElement->data.graphic;
        if ((actionFlags & 0x80u) != 0
            || world::IsObservationSceneTransitionActive_440B50(*callbackWindow.ownerSession) != 0
            || callbackWindow.ownerSession->WorldScene().player->value08 == 0
            || callbackWindow.ownerSession->WorldScene().player->timerRemaining0C <= 0
            || callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index].canRebirth == 0) {
            if (auto* const indexedElement = currentWindow->FindElementById(elementId); indexedElement) indexedElement->visible = 0;
            return 0;
        }
        const std::uint8_t rebirth = skillOperation.rebirthEnabled;
        const bool hover = (state & MouseFlag_Hover) != 0;
        if (hover) {
            uiFrame.hoverText = rebirth != 0
                ? kSkillDisableRebirth5864B4 : kSkillEnableRebirth5864A0;
        }
        std::int32_t consumed = 0;
        if (operations.gatherCount != 0) {
            if ((state & MouseFlag_LDownEvent) != 0) {
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
            }
        } else if ((state & MouseFlag_LDownEvent) != 0) {
            const std::int32_t y = static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerY);
            const std::int32_t x = static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerX);
            static_cast<void>(session.Connection().SendWorldActionRequest(x, y, rebirth != 0 ? 62 : 61));
            auto* const occupancy = reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data());
            const std::uint8_t previous = occupancy[7];
            skillOperation.rebirthEnabled = rebirth != 0 ? 0 : 1;
            occupancy[7] = static_cast<std::uint8_t>(previous + (rebirth != 0 ? -1 : 1));
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            consumed = 1;
        }
        graphic->imageNo = 0x3B57A;
        if (hover) {
            graphic->imageNo = 0x3B57C;
        }
        if ((state & MouseFlag_LHoldPhysical) != 0) {
            graphic->imageNo = 0x3B57B;
        }
        if (operations.gatherCount != 0) {
            graphic->imageNo = 0x3B57B;
        }
        return consumed;
    }
    return 0;
}

// 原函数：0x0047C950。
static std::int32_t WindowSkill_ButtonPetSkillBack(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    const std::int32_t mode = skillState.mode;
    std::int32_t petIndex;
    std::int32_t position; // 原仅mode5/6写入；其他模式未初始化路径不模拟，见SPEC。
    if (mode == 5) {
        petIndex = world::FindBattlePetIndex_43C4B0(*callbackWindow.ownerSession);
        position = world::GetBattlePetPosition_405B40(callbackWindow.ownerSession->WorldScene().battle.currentPosition);
    } else if (mode == 6) {
        position = callbackWindow.ownerSession->WorldScene().battle.currentPosition;
        petIndex = std::bit_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().battle.ridePet);
    } else {
        petIndex = state;
    }
    const auto* const pet = &(*callbackWindow.ownerSession->WorldScene().petRecords)[petIndex];
    std::int32_t count = 0;
    std::int32_t unavailable = 0;
    std::int32_t row = 0;
    std::int32_t capacity = pet->value6A4;
    while (row < capacity) {
        const auto technique = std::bit_cast<std::int16_t>(pet->techniquePairs650[row].index);
        const auto* const record = &pet->techniquesD8[technique];
        if (record->name[0] != '\0') {
            const std::int32_t cost = record->fp;
            cg::yobi::YobiAction* const action = callbackWindow.ownerSession->WorldScene().battle.entries[position];
            if (cg::yobi::IsCostGreaterThanYobiActionFp(cost, action)
                || (callbackWindow.ownerSession->WorldScene().battle.petSkillFlags & (1u << (static_cast<std::uint32_t>(row) & 31u))) == 0) {
                ++unavailable;
            }
            ++count;
        }
        capacity = pet->value6A4;
        ++row;
    }
    if (count > unavailable) {
        if (auto* const buttonPetSkillBackElement = currentWindow->FindElementById(WindowSkillElementId::ButtonPetSkillBack); buttonPetSkillBackElement) buttonPetSkillBackElement->visible = 0;
        return 0;
    }
    const bool hovered = (state & MouseFlag_Hover) != 0;
    if (hovered) {
        uiFrame.hoverText = L"略过此回合。" /* 原常量参考：0x005865A8。 */;
    }
    std::int32_t consumed = 0;
    if ((state & MouseFlag_LDownEvent) != 0) {
        const PetSkillSelectionCallback callback = skillState.petSelectionCallback;
        if (callback != nullptr) {
            callback(*currentWindow->ownerSession, -1);
        }
        currentWindow->state |= 0x8000u;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        consumed = 1;
    }
    if (graphic) graphic->imageNo = 0x3BE7E;
    if (hovered) {
        if (graphic) graphic->imageNo = 0x3BE80;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 0x3BE7F;
    }
    return consumed;
}

// 原函数：0x0047A620。
static std::int32_t WindowSkill_Update(WindowInstance& callbackWindow, const std::int32_t value)
{
    auto& operations = callbackWindow.ownerSession->UiFrame().native.operations;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    if (value == -1 && session.Tactical().controls && session.Tactical().controls->skills) {
        return 1;
    }
    auto& skillState = session.UiFrame().native.skill;
    if (value == -1) {
        const std::int32_t mode = skillState.mode;
        skillState.scroll = 0;
        switch (mode) {
        case 0:
            WindowSkill_ResizeField(callbackWindow);
            WindowSkill_ShowSkillList(session, currentWindow, -1);
            break;
        case 3:
            WindowSkill_ShowBattleSkills(session, currentWindow, -1);
            break;
        case 4: {
            const std::int32_t skillIndex = skillState.index;
            WindowSkill_ShowBattleTechniques(session, currentWindow, skillIndex, 1);
            break;
        }
        case 5:
            WindowSkill_ShowPetSkills(session, currentWindow);
            break;
        case 6:
            WindowSkill_ShowRidingSkills(session, currentWindow);
            break;
        default:
            break;
        }
    }
    const std::int32_t mode = skillState.mode;
    skillState.hover = -1;
    if ((mode == 1 || mode == 2 || mode == 4)
        && callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index].name[0] == '\0') {
        if (mode == 2) {
            WindowRuntime_DecrementGatherOperationCount(*callbackWindow.ownerSession);
            --operations.skillCount;
        }
        if (mode == 1 || mode == 2) {
            WindowRuntime_DecrementOperationCount(session);
        }
        WindowSkill_ShowSkillList(session, currentWindow, 0);
    }
    if (auto* const buttonUseElement = currentWindow->FindElementById(WindowSkillElementId::ButtonUse); buttonUseElement) buttonUseElement->visible = 0;
    if (skillState.mode == 1) {
        if (auto* const buttonUseElement2 = currentWindow->FindElementById(WindowSkillElementId::ButtonUse); buttonUseElement2) buttonUseElement2->visible = 1;
    }
    if (auto* const buttonPetSkillBackElement = currentWindow->FindElementById(WindowSkillElementId::ButtonPetSkillBack); buttonPetSkillBackElement) buttonPetSkillBackElement->visible = 0;
    if (skillState.mode == 5) {
        if (auto* const buttonPetSkillBackElement2 = currentWindow->FindElementById(WindowSkillElementId::ButtonPetSkillBack); buttonPetSkillBackElement2) buttonPetSkillBackElement2->visible = 1;
    }
    if (skillState.mode == 6) {
        if (auto* const buttonPetSkillBackElement2 = currentWindow->FindElementById(WindowSkillElementId::ButtonPetSkillBack); buttonPetSkillBackElement2) buttonPetSkillBackElement2->visible = 1;
    }
    skillState.hoveredSkillTab = -1;
    if (skillState.mode == 0 && session.Connection().TacticalEndpoint() && session.WorldScene().sceneType == 9
        && !session.Tactical().latest && session.TacticalProtocol().capability >= tactical::kProfessionCraftCapability4) {
        const auto& status = session.TacticalProtocol().statusResistances;
        if (!status.profession && (!status.enabled || status.dirty || status.pending))
            static_cast<void>(tactical::RequestStatusResistances(session));
    }
    WindowSkill_SyncTabs(callbackWindow);
    return 1;
}

static void WindowSkill_DrawFieldChrome(WindowInstance& window, bool profession)
{
    if (const auto* frame = window.FindElementById(WindowSkillElementId::Element28); frame && frame->data.graphic)
        fieldSkill::Frame(window, frame->data.graphic->imageNo, WindowSkill_HasTabs(*window.ownerSession));
    if (!profession) {
        for (const auto id : {WindowSkillElementId::ButtonBack, WindowSkillElementId::ButtonUse,
            WindowSkillElementId::Element11, WindowSkillElementId::ButtonPreviousRow, WindowSkillElementId::ButtonNextRow,
            WindowSkillElementId::ButtonPreviousPage, WindowSkillElementId::ButtonNextPage})
            WindowRuntime_DrawElement(window, static_cast<ElementId>(id), window.x, window.y, nullptr);
    }
    WindowRuntime_DrawElement(window, static_cast<ElementId>(WindowSkillElementId::ButtonClose), window.x, window.y, nullptr);
    render::ClearTextQueueTail_456D50(3);
    world::DrawChatRangeOverlay_476680(*window.ownerSession);
}

static void WindowSkill_DrawFieldList(WindowInstance& window, int usedSlots = 0, int totalSlots = 0)
{
    auto& session = *window.ownerSession;
    const auto& state = session.UiFrame().native.skill;
    const auto& slots = session.WorldScene().playerSkills;
    if (state.mode == 0) {
        fieldSkill::Title(window, world::GetPlayerJobName(session), std::format(L"{}/{}格", usedSlots, totalSlots));
        if (WindowSkill_HasTabs(session)) fieldSkill::Tabs(window, false, state.hoveredSkillTab);
    } else {
        const auto& skill = slots.skills[state.index];
        if (state.mode == 1) {
            fieldSkill::Title(window, skill.name, std::format(L"{}/{}", skill.level, skill.maxLevel));
            const auto next = skill.level < skill.maxLevel ? std::to_wstring(skill.nextExperience) : L"--";
            professionGuide::Text(window, 150, fieldSkill::TabY + 5,
                std::format(L"{} / {}", skill.experience, next), 0, fieldSkill::Right - 40, fieldSkill::Font);
            if (state.hover >= 0 && state.hover < world::kTechniqueSlotCount)
                fieldSkill::Description(window, skill.techniques3C[state.hover].description);
        } else {
            fieldSkill::Title(window, skill.techniques3C[state.recipeLevel].name, std::to_wstring(skill.level));
            if (state.hover >= 0 && state.hover < static_cast<int>(skill.recipes8E8.size()))
                fieldSkill::Description(window, skill.recipes8E8[state.hover].description);
        }
    }
    WindowSkill_DrawFieldChrome(window, false);
}

// 原函数：0x0047A7A0。
static std::int32_t WindowSkill_Draw(WindowInstance& callbackWindow, const std::int32_t)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    auto* elementsWindow = currentWindow;
    auto* const handleVerticalScrollElement = elementsWindow->FindElementById(WindowSkillElementId::HandleVerticalScroll);
    if (auto* const element11 = elementsWindow->FindElementById(WindowSkillElementId::Element11); element11) element11->visible = 0;
    if (WindowSkill_HasTabs(session) && skillState.professionRow >= 0) {
        if (auto* job = currentWindow->FindElementById(WindowSkillElementId::Element2))
            job->data.text->text = world::GetPlayerJobName(session);
        const auto& guide = *session.TacticalProtocol().statusResistances.profession;
        if (IsExpandedFieldSkillWindow(callbackWindow)) {
            fieldSkill::Title(callbackWindow, world::GetPlayerJobName(session),
                guide.rows.empty() ? std::wstring{} : std::format(L"第{}阶", guide.rank));
            fieldSkill::Tabs(callbackWindow, true, skillState.hoveredSkillTab);
            fieldSkill::Guide(callbackWindow, guide, skillState.professionRow, skillState.hover);
            WindowSkill_DrawFieldChrome(callbackWindow, true);
            return 1;
        }
        professionGuide::DrawTabs(callbackWindow, true, skillState.hoveredSkillTab,
            !guide.rows.empty() ? std::format(L"第{}阶", guide.rank) : std::wstring{});
        professionGuide::DrawPage(callbackWindow, guide, skillState.professionRow, skillState.hover);
        WindowRuntime_DrawCurrent(callbackWindow);
        return 1;
    }
    std::int32_t mode = skillState.mode;
    if (mode >= 0 && mode <= 5 && skillState.maximum > 0) {
        if (auto* const element112 = currentWindow->FindElementById(WindowSkillElementId::Element11); element112) element112->visible = 1;
        mode = skillState.mode;
    }
    std::int32_t position;
    if (handleVerticalScrollElement && (handleVerticalScrollElement->data.mouse->flags & 1u) != 0) {
        const std::int32_t maximum = skillState.maximum;
        position = WindowScroll_ReadPosition(handleVerticalScrollElement, maximum);
        mode = skillState.mode;
        skillState.scroll = position;
    } else {
        position = skillState.scroll;
    }
    std::wstring buffer;
    const auto drawDescription = [&](std::wstring_view text, const std::int32_t line, const std::int32_t columns) {
        if (input::ExtractTextLine(buffer, text, line, columns) != 0) {
            const WindowInstance* const window = currentWindow;
            const auto y = static_cast<std::int16_t>(window->y + 208 + 12 * line);
            const auto x = static_cast<std::int16_t>(window->x + 23);
            static_cast<void>(render::DrawText_456780(x, y, 3, 12, 0, buffer, 0, 0));
        }
    };
    switch (mode) {
    case 0:
    case 3: {
        std::int32_t count = 0;
        if (mode == 0) {
            for (std::int32_t index = 0; index < world::kSkillSlotCount; ++index) {
                if (callbackWindow.ownerSession->WorldScene().playerSkills.pairs[index].used != 0) {
                    ++count;
                }
            }
            skillState.maximum = count - 10;
            if (skillState.maximum < 0) {
                skillState.maximum = 0;
            }
            if (position > skillState.maximum) {
                skillState.scroll = skillState.maximum;
            }
        }
        if (auto* const element2 = currentWindow->FindElementById(WindowSkillElementId::Element2); element2) element2->data.text->text = world::GetPlayerJobName(*callbackWindow.ownerSession);
        std::int32_t usedSlots = 0;
        for (std::int32_t index = 0; index < world::kSkillSlotCount; ++index) {
            if (callbackWindow.ownerSession->WorldScene().playerSkills.pairs[index].used != 0) {
                const auto skill = std::bit_cast<std::int16_t>(callbackWindow.ownerSession->WorldScene().playerSkills.pairs[index].index);
                const auto* const record = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skill];
                if (mode == 3) {
                    const std::int32_t kind = record->canRebirth;
                    if (kind != 0 && kind != 5) {
                        continue;
                    }
                }
                usedSlots += std::bit_cast<std::int8_t>(record->requiredSlots19[0]);
            }
        }
        const std::int32_t totalSlots = callbackWindow.ownerSession->WorldScene().player->value16C;
        if (mode == 0 && IsExpandedFieldSkillWindow(callbackWindow)) {
            WindowSkill_DrawFieldList(callbackWindow, usedSlots, totalSlots);
            return 1;
        }
        cg::text::FormatTo(buffer, L"{:2}/{:2}", usedSlots, totalSlots);
        if (auto* const element4 = currentWindow->FindElementById(WindowSkillElementId::Element4); element4) element4->data.text->text = buffer;
        if (mode == 0 && WindowSkill_HasTabs(session))
            professionGuide::DrawTabs(callbackWindow, false, skillState.hoveredSkillTab,
                std::format(L"{}/{}格", usedSlots, totalSlots));
        break;
    }
    case 1:
    case 4: {
        const auto* record = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index];
        if (mode == 1) {
            std::int32_t count = 0;
            while (count < world::kTechniqueSlotCount && record->techniques3C[count].name[0] != '\0') {
                ++count;
            }
            skillState.maximum = count - 10;
            if (skillState.maximum < 0) {
                skillState.maximum = 0;
            }
            if (position > skillState.maximum) {
                skillState.scroll = skillState.maximum;
            }
            if (IsExpandedFieldSkillWindow(callbackWindow)) {
                WindowSkill_DrawFieldList(callbackWindow);
                return 1;
            }
        }
        if (auto* const element3 = currentWindow->FindElementById(WindowSkillElementId::Element3); element3) element3->data.text->text = record->name;
        record = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index];
        if (record->level < record->maxLevel) {
            const std::int32_t next = record->nextExperience;
            const std::int32_t experience = record->experience;
            cg::text::FormatTo(buffer, L"{:4}/{:4}", experience, next);
        } else {
            cg::text::FormatTo(buffer, L"{:4}/ -- ", record->experience);
        }
        if (auto* const element6 = currentWindow->FindElementById(WindowSkillElementId::Element6); element6) element6->data.text->text = buffer;
        record = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index];
        const std::int32_t maximum = record->maxLevel;
        const std::int32_t level = record->level;
        cg::text::FormatTo(buffer, L"{:2}/{:2}", level, maximum);
        if (auto* const element10 = currentWindow->FindElementById(WindowSkillElementId::Element10); element10) element10->data.text->text = buffer;
        if (skillState.hover >= 0) {
            for (std::int32_t line = 0; line < 4; ++line) {
                const std::int32_t hover = skillState.hover;
                const std::int32_t skill = skillState.index;
                drawDescription(callbackWindow.ownerSession->WorldScene().playerSkills.skills[skill].techniques3C[hover].description.data(), line, 26);
            }
        }
        break;
    }
    case 2: {
        const auto* const record = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index];
        std::int32_t count = 0;
        while (count < static_cast<std::int32_t>(record->recipes8E8.size())
            && record->recipes8E8[count].itemId >= 0) {
            ++count;
        }
        skillState.maximum = count - 10;
        if (skillState.maximum < 0) {
            skillState.maximum = 0;
        }
        if (position > skillState.maximum) {
            skillState.scroll = skillState.maximum;
        }
        if (IsExpandedFieldSkillWindow(callbackWindow)) {
            WindowSkill_DrawFieldList(callbackWindow);
            return 1;
        }
        const std::int32_t levelIndex = skillState.recipeLevel;
        if (auto* const element3 = currentWindow->FindElementById(WindowSkillElementId::Element3); element3) element3->data.text->text = record->techniques3C[levelIndex].name;
        const std::int32_t level = callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index].level;
        cg::text::FormatTo(buffer, L"{:5}", level);
        if (auto* const element10 = currentWindow->FindElementById(WindowSkillElementId::Element10); element10) element10->data.text->text = buffer;
        for (std::int32_t line = 0; line < 2; ++line) {
            const std::int32_t skill = skillState.index;
            const std::int32_t hover = skillState.hover;
            // IWT01：未悬停(-1)不读前一条记录区域，有效索引直接读取配方说明。
            const auto& recipes = callbackWindow.ownerSession->WorldScene().playerSkills.skills[skill].recipes8E8;
            if (hover >= 0 && hover < static_cast<std::int32_t>(recipes.size()))
                drawDescription(recipes[hover].description, line, 28);
        }
        break;
    }
    case 5:
    case 6: {
        std::int32_t maximumPosition = callbackWindow.ownerSession->WorldScene().battle.currentPosition;
        if (mode == 5) {
            maximumPosition = world::GetBattlePetPosition_405B40(maximumPosition);
        }
        const std::int32_t maximum =
            cg::yobi::ReadYobiActionMaxFpOnce(callbackWindow.ownerSession->WorldScene().battle.entries[maximumPosition]);
        std::int32_t currentPosition = callbackWindow.ownerSession->WorldScene().battle.currentPosition;
        if (mode == 5) {
            currentPosition = world::GetBattlePetPosition_405B40(currentPosition);
        }
        const std::int32_t current =
            cg::yobi::ReadYobiActionFpOnce(callbackWindow.ownerSession->WorldScene().battle.entries[currentPosition]);
        auto* const element8 = currentWindow->FindElementById(WindowSkillElementId::Element8);
        if (element8) {
            cg::text::FormatTo(element8->data.text->text, L"{:4}/{:4}", current, maximum);
        }
        if (skillState.hover >= 0) {
            for (std::int32_t line = 0; line < 4; ++line) {
                std::int32_t pet;
                std::int32_t hover;
                if (mode == 5) {
                    pet = world::FindBattlePetIndex_43C4B0(*callbackWindow.ownerSession);
                    hover = skillState.hover;
                } else {
                    hover = skillState.hover;
                    pet = std::bit_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().battle.ridePet);
                }
                drawDescription((*callbackWindow.ownerSession->WorldScene().petRecords)[pet].techniquesD8[hover].description, line, 26);
            }
        }
        break;
    }
    default:
        break;
    }
    WindowRuntime_DrawCurrent(callbackWindow);
    return 1;
}

// 原函数：0x0047B3D0。
static std::int32_t WindowSkill_ButtonPreviousRow(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    std::int32_t consumed = 0;
    if ((state & MouseFlag_LRepeatDown) != 0) {
        if (skillState.scroll > 0) {
            --skillState.scroll;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        } else {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        }
        const std::int32_t position = skillState.scroll;
        WindowInstance* const window = currentWindow;
        const std::int32_t maximum = skillState.maximum;
        auto* const handleVerticalScrollElement = window->FindElementById(WindowSkillElementId::HandleVerticalScroll);
        if (handleVerticalScrollElement) {
            static_cast<void>(WindowScroll_SetPosition(handleVerticalScrollElement, maximum, position));
        }
        consumed = 1;
    }
    if (graphic) graphic->imageNo = 0x3B592;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 0x3B594;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 0x3B593;
    }
    return consumed;
}

// 原函数：0x0047B470。
static std::int32_t WindowSkill_ButtonNextRow(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    std::int32_t consumed = 0;
    if ((state & MouseFlag_LRepeatDown) != 0) {
        const std::int32_t position = skillState.scroll;
        const std::int32_t maximum = skillState.maximum;
        if (position < maximum) {
            skillState.scroll = position + 1;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        } else {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        }
        const std::int32_t current = skillState.scroll;
        WindowInstance* const window = currentWindow;
        const std::int32_t currentMaximum = skillState.maximum;
        auto* const handleVerticalScrollElement = window->FindElementById(WindowSkillElementId::HandleVerticalScroll);
        if (handleVerticalScrollElement) {
            static_cast<void>(WindowScroll_SetPosition(handleVerticalScrollElement, currentMaximum, current));
        }
        consumed = 1;
    }
    if (graphic) graphic->imageNo = 0x3B595;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 0x3B597;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 0x3B596;
    }
    return consumed;
}

// 原函数：0x0047B520。
static std::int32_t WindowSkill_ButtonPreviousPage(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    std::int32_t consumed = 0;
    if ((state & MouseFlag_LDownEvent) != 0) {
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, skillState.scroll > 0 ? 51 : 55, 320));
        skillState.scroll -= 10;
        if (skillState.scroll < 0) {
            skillState.scroll = 0;
        }
        const std::int32_t position = skillState.scroll;
        WindowInstance* const window = currentWindow;
        const std::int32_t maximum = skillState.maximum;
        auto* const handleVerticalScrollElement = window->FindElementById(WindowSkillElementId::HandleVerticalScroll);
        if (handleVerticalScrollElement) {
            static_cast<void>(WindowScroll_SetPosition(handleVerticalScrollElement, maximum, position));
        }
        consumed = 1;
    }
    if (graphic) graphic->imageNo = 0x3B556;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 0x3B558;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 0x3B557;
    }
    return consumed;
}

// 原函数：0x0047B5D0。
static std::int32_t WindowSkill_ButtonNextPage(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    std::int32_t consumed = 0;
    if ((state & MouseFlag_LDownEvent) != 0) {
        const std::int32_t initialMaximum = skillState.maximum;
        const bool canAdvance = initialMaximum > 0 && skillState.scroll < initialMaximum;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, canAdvance ? 51 : 55, 320));
        std::int32_t position = skillState.scroll;
        const std::int32_t maximum = skillState.maximum;
        position += 10;
        skillState.scroll = position;
        if (position > maximum) {
            position = maximum;
            skillState.scroll = position;
        }
        auto* const handleVerticalScrollElement = currentWindow->FindElementById(WindowSkillElementId::HandleVerticalScroll);
        if (handleVerticalScrollElement) {
            static_cast<void>(WindowScroll_SetPosition(handleVerticalScrollElement, maximum, position));
        }
        consumed = 1;
    }
    if (graphic) graphic->imageNo = 0x3B559;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 0x3B55B;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 0x3B55A;
    }
    return consumed;
}

// 原函数：0x0047B680。
static std::int32_t WindowSkill_Scroll(WindowInstance& callbackWindow, const ElementId, const std::int32_t state)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    if (skillState.mode == 0 && skillState.professionRow >= 0) return 0;
    if ((state & (MouseFlag_Hover | MouseFlag_Dragging)) != 0) {
        const auto wheel = std::bit_cast<std::int32_t>(platform::ReadSessionMouseWheelDelta(*callbackWindow.ownerSession));
        const std::int32_t maximum = skillState.maximum;
        const std::int32_t position = skillState.scroll;
        auto* const handleVerticalScrollElement = currentWindow->FindElementById(WindowSkillElementId::HandleVerticalScroll);
        if (handleVerticalScrollElement && maximum > 0) {
            skillState.scroll =
                WindowScroll_ApplyWheel(handleVerticalScrollElement, position, maximum, wheel);
        }
    }
    return 0;
}

// 原函数：0x00479DA0。
static void WindowSkill_ShowRecipes(session::ClientSession& session, WindowInstance* const window, const std::int32_t level)
{
    auto& skillState = session.UiFrame().native.skill;
    if (level >= 0) {
        skillState.recipeLevel = level;
    }
    const std::int32_t oldMaximum = skillState.maximum;
    skillState.mode = 2;
    skillState.scroll = 0;
    auto* const handleVerticalScrollElement = window ? window->FindElementById(WindowSkillElementId::HandleVerticalScroll) : nullptr;
    if (handleVerticalScrollElement) {
        static_cast<void>(WindowScroll_SetPosition(handleVerticalScrollElement, oldMaximum, 0));
    }
    for (std::int32_t index = 1; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 0;
    }
    if (auto* const element3 = window ? window->FindElementById(WindowSkillElementId::Element3) : nullptr; element3) element3->visible = 1;
    if (auto* const buttonBackElement = window ? window->FindElementById(WindowSkillElementId::ButtonBack) : nullptr; buttonBackElement) buttonBackElement->visible = 1;
    if (auto* const element10 = window ? window->FindElementById(WindowSkillElementId::Element10) : nullptr; element10) element10->visible = 1;
    const auto& recipes = session.WorldScene().playerSkills.skills[skillState.index].recipes8E8;
    std::int32_t count = 0;
    while (count < static_cast<std::int32_t>(recipes.size()) && recipes[count].itemId >= 0) {
        ++count;
    }
    skillState.maximum = count - 10;
    for (std::int32_t index = 10; index <= 16; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 1;
    }
    if (auto* const element28 = window ? window->FindElementById(WindowSkillElementId::Element28) : nullptr; element28) element28->data.graphic->imageNo = 0x3BA25;
    for (std::int32_t index = 17; index <= 26; ++index) {
        if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->mouseCallback = WindowSkill_SelectRecipe;
    }
}

// 原函数：0x0047C3A0。
static std::int32_t WindowSkill_SelectRecipe(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& skillOperation = callbackWindow.ownerSession->UiFrame().native.skillOperation;
    auto& craft = callbackWindow.ownerSession->UiFrame().native.craft;
    auto& operations = callbackWindow.ownerSession->UiFrame().native.operations;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& skillState = session.UiFrame().native.skill;
    const std::int32_t recipe = skillState.scroll + index - 17;
    const auto* const record = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index];
    const std::uint8_t rebirthMode = skillOperation.rebirthEnabled;
    if ((record->rebirthState4C48 != 0) != (rebirthMode != 0)
        || record->recipes8E8[recipe].itemId < 0) {
        return 0;
    }
    std::int8_t visualState = 0;
    const bool clicked = (state & MouseFlag_LDownEvent) != 0;
    if (clicked) {
        bool allowed = (world::ReadPlayerActionFlags(*callbackWindow.ownerSession) & 0x80u) == 0
            && world::IsObservationSceneTransitionActive_440B50(*callbackWindow.ownerSession) == 0;
        if (allowed) {
            const std::int32_t skill = skillState.index;
            allowed = callbackWindow.ownerSession->WorldScene().playerSkills.skills[skill].recipes8E8[recipe].value0C != 0;
            if (allowed) {
                bool create;
                if (WindowRuntime_States(session)[WindowId_Craft].window != nullptr) {
                    create = craft.skillIndex != skill
                        || craft.requestValue != skillState.recipeLevel
                        || craft.recipeIndex != recipe;
                } else {
                    create = operations.craftOpening == nullptr;
                }
                if (create) {
                    operations.craftOpening = WindowCraft_OpenRecipe(*callbackWindow.ownerSession, skill, recipe, skillState.recipeLevel);
                }
            }
        }
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, allowed ? 51 : 55, 320));
    }
    if ((state & MouseFlag_Hover) != 0) {
        visualState = 2;
        skillState.hover = recipe;
        uiFrame.hoverText = L"制作此配方内容的物品。" /* 原常量参考：0x00586530。 */;
    }
    if (clicked) {
        visualState = 1;
    }
    if (WindowRuntime_States(session)[WindowId_Craft].window != nullptr
        && craft.skillIndex == skillState.index
        && craft.requestValue == skillState.recipeLevel
        && craft.recipeIndex == recipe) {
        visualState = 1;
    }
    if (IsExpandedFieldSkillWindow(callbackWindow)) {
        const auto& row = record->recipes8E8[recipe];
        const auto image = kSkillRecipeImages54F40C[std::clamp(record->canRebirth, 0, 5) * 3 + visualState];
        fieldSkill::SkillRow(callbackWindow, index - 17, image, row.name, row.value0C ? 0 : 7, -1,
            std::format(L"{:3}", row.value04 * record->fpReduce / 100), false);
        return 0;
    }
    const WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        const WindowElement* const element = elementPtr;
        const auto y = static_cast<std::int16_t>(element->y + window->y);
        const auto x = static_cast<std::int16_t>(element->x + window->x);
        WindowSkill_HandleRecipeRow(session, x, y, visualState, recipe, 3, 223, 0xFFFFFFFFu);
    }
    return 0;
}

// 原函数：0x0047BC00。
static std::int32_t WindowSkill_SelectSkillType(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& skillOperation = callbackWindow.ownerSession->UiFrame().native.skillOperation;
    auto& craft = callbackWindow.ownerSession->UiFrame().native.craft;
    auto& operations = callbackWindow.ownerSession->UiFrame().native.operations;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& session = *currentWindow->ownerSession;
    auto& request = session.UiFrame().native.skillRequest;
    auto& skillState = session.UiFrame().native.skill;
    const std::int32_t technique = skillState.scroll + index - 17;
    const auto* record = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index];
    if (record->techniques3C[technique].name[0] == '\0') {
        return 0;
    }
    std::int32_t consumed = 0;
    std::int8_t visualState = 0;
    if ((state & MouseFlag_Hover) != 0) {
        uiFrame.hoverText = record->techniques3C[technique].value8C != 0 ? L"使用此一等级的技能。" /* 原常量参考：0x00586518。 */ : L"无法使用此一等级的技能。" /* 原常量参考：0x005864FC。 */;
        if (record->canRebirth >= 3 && record->canRebirth <= 4) {
            const bool tactical = session.Connection().TacticalEndpoint();
            if (record->techniques3C[technique].value8C != 0 && HasVariableCareCost(tactical, *record, technique)) {
                uiFrame.hoverText = record->skillId == 223
                    ? L"每恢复100点生命消耗1 MP，不足100点向上取整。治愈师半价，失败消耗1 MP。"
                    : L"白、黄、紫、红伤分别消耗2、4、6、8 MP。治愈师半价，失败消耗1 MP。";
            }
            const std::int32_t cost = FieldSkillMinimumMp(tactical, *record, technique);
            if ((callbackWindow.ownerSession->WorldScene().player->fp < cost)) {
                uiFrame.hoverText = kWindow12NoFp5864F0;
            }
        }
        visualState = 2;
        skillState.hover = technique;
    }
    if ((state & MouseFlag_LDownEvent) != 0) {
        record = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index];
        if (record->techniques3C[technique].value8C == 0) {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        } else {
            // 可用技术所有分支最终还播放SE51，包括动作门禁与部分FP失败。
            const auto activate = [&] {
                const auto actionBlocked = [&callbackWindow] {
                    return (world::ReadPlayerActionFlags(*callbackWindow.ownerSession) & 0x80u) != 0
                        || world::IsObservationSceneTransitionActive_440B50(*callbackWindow.ownerSession) != 0;
                };
                const auto insufficientFp = [&] {
                    const auto* const current = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[skillState.index];
                    const std::int32_t cost = FieldSkillMinimumMp(session.Connection().TacticalEndpoint(), *current, technique);
                    return (callbackWindow.ownerSession->WorldScene().player->fp < cost);
                };
                const auto fail = [&callbackWindow] {
                    static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
                };
                switch (record->canRebirth) {
                case 4:
                    if (actionBlocked()) {
                        fail();
                        return;
                    }
                    if (insufficientFp()) {
                        world::AppendChatMessage_44B050(*callbackWindow.ownerSession, kWindow12NoFp5864F0, 4, 3);
                        fail();
                        return;
                    }
                    if (world::CountFreeInventorySlots_518C60(*callbackWindow.ownerSession) <= 0) {
                        world::AppendChatMessage_44B050(*callbackWindow.ownerSession, L"物品栏已满" /* 原常量参考：0x005864E4。 */, 4, 3);
                        fail();
                        return;
                    }
                    if (record->skillId == 254) {
                        // cg2g 500A26：选饵接手当前技能后关闭技术选择页。
                        if (operations.gatherOpening == nullptr
                            && WindowFishingBait_Open(session, skillState.index, technique)) {
                            currentWindow->state |= 0x8000u;
                        }
                        return;
                    }
                    if (WindowRuntime_States(session)[WindowId_Gather].window != nullptr) {
                        const std::int32_t current = std::bit_cast<std::int8_t>(session.UiFrame().native.gather.skillIndex);
                        const std::int32_t skill = skillState.index;
                        if (current != skill || request.level != technique) {
                            operations.gatherOpening = WindowGather_Open(session, skill, technique);
                        }
                    } else if (operations.gatherOpening == nullptr) {
                        operations.gatherOpening = WindowGather_Open(session, skillState.index, technique);
                    }
                    return;
                case 3: {
                    if (actionBlocked()) {
                        fail();
                        return;
                    }
                    if (insufficientFp()) {
                        return;
                    }
                    const std::int32_t skill = skillState.index;
                    const auto networkSession = session.Connection().CaptureSession();
                    request.index = skill;
                    request.level = technique;
                    static_cast<void>(session.Connection().RequestSkillTargetAttributes(skill));
                    return;
                }
                case 2:
                    if (actionBlocked()) {
                        fail();
                        return;
                    }
                    if (WindowRuntime_States(session)[WindowId_Craft].window != nullptr) {
                        const std::int32_t skill = skillState.index;
                        if (craft.skillIndex != skill || craft.requestValue != technique) {
                            operations.craftOpening = WindowCraft_OpenItemWork(*callbackWindow.ownerSession, skill, technique);
                        }
                    } else if (operations.craftOpening == nullptr) {
                        operations.craftOpening = WindowCraft_OpenItemWork(*callbackWindow.ownerSession, skillState.index, technique);
                    }
                    return;
                case 1: {
                    const std::int32_t skillId = record->skillId;
                    if (skillId == 255 || skillId == 606 || skillId == 2025 || skillId == 2026) {
                        if (actionBlocked()) {
                            fail();
                            return;
                        }
                        const std::int32_t skill = skillState.index;
                        if (skillId == 255 || skillId == 606) {
                            static_cast<void>(WindowCraft_OpenDecoration(*callbackWindow.ownerSession, skill, technique, skillId == 606 ? 1 : 0));
                        } else if (skillId == 2025) {
                            static_cast<void>(WindowCraft_OpenRefining(*callbackWindow.ownerSession, skill, technique));
                        } else {
                            static_cast<void>(WindowCraft_OpenMaterials(*callbackWindow.ownerSession, skill, technique));
                        }
                        return;
                    }
                    WindowRuntime_IncrementGatherOperationCount(*callbackWindow.ownerSession);
                    const std::uint8_t previous = operations.skillCount;
                    const std::int32_t skill = skillState.index;
                    operations.skillCount = static_cast<std::uint8_t>(previous + 1);
                    const std::int32_t rebirth = callbackWindow.ownerSession->WorldScene().playerSkills.skills[skill].rebirthState4C48;
                    const bool enabled = skillOperation.rebirthEnabled != 0;
                    if ((rebirth != 0) != enabled) {
                        static_cast<void>(session.Connection().SendSkillRebirthSelection(skill + (enabled ? 100 : 0)));
                    }
                    WindowSkill_ShowRecipes(session, currentWindow, technique);
                    return;
                }
                case 5: {
                    if (actionBlocked()) {
                        fail();
                        return;
                    }
                    if (cg::yobi::ReadMapActorAttachment44(callbackWindow.ownerSession->WorldScene().player->action) == nullptr
                        && insufficientFp()) {
                        world::AppendChatMessage_44B050(*callbackWindow.ownerSession, kWindow12NoFp5864F0, 4, 3);
                        fail();
                        return;
                    }
                    const std::uint8_t rebirth = skillOperation.rebirthEnabled;
                    const std::int32_t skill = skillState.index;
                    const auto networkSession = session.Connection().CaptureSession();
                    static_cast<void>(session.Connection().SendSkillUseRequest(skill + (rebirth != 0 ? 100 : 0), technique, -1, L""));
                    return;
                }
                default:
                    return;
                }
            };
            activate();
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        }
        consumed = 1;
        visualState = 1;
    }
    if (IsExpandedFieldSkillWindow(callbackWindow)) {
        if (skillState.mode != 1) return consumed;
        const auto& row = record->techniques3C[technique];
        const int kind = std::clamp(record->canRebirth, 0, 5);
        const auto image = kSkillTechniqueImages54F3C4[kind * 3 + visualState];
        const auto cost = HasVariableCareCost(session.Connection().TacticalEndpoint(), *record, technique) ? L"浮动"
            : kind == 1 || kind == 2 ? kWindow12Unknown554590
            : std::format(L"{:3}", row.value7C * record->fpReduce / 100);
        fieldSkill::SkillRow(callbackWindow, index - 17, image, row.name, row.value8C ? 0 : 7, row.value90, cost, false);
        return consumed;
    }
    const WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        const WindowElement* const element = elementPtr;
        const auto y = static_cast<std::int16_t>(element->y + window->y);
        const auto x = static_cast<std::int16_t>(element->x + window->x);
        WindowSkill_HandleTechniqueRow(session, x, y, visualState, technique, 3, 223, 0xFFFFFFFFu);
    }
    return consumed;
}

// 原函数：0x0047A140。
void WindowSkill_SyncStates(session::ClientSession& session)
{
    auto& skillOperation = session.UiFrame().native.skillOperation;
    auto& skillState = session.UiFrame().native.skill;
    if (WindowRuntime_States(session)[WindowId_Skill].window == nullptr || skillState.mode != 2) {
        return;
    }
    const std::int32_t index = skillState.index;
    const std::int32_t rebirth = session.WorldScene().playerSkills.skills[index].rebirthState4C48;
    const bool enabled = skillOperation.rebirthEnabled != 0;
    if ((rebirth != 0) != enabled) {
        static_cast<void>(session.Connection().SendSkillRebirthSelection(index + (enabled ? 100 : 0)));
    }
}

// 原函数：0x00487020。
static std::int32_t WindowSkill_SelectTextTarget(session::ClientSession& session, const std::int32_t index, const wchar_t* const text)
{
    auto& skillOperation = session.UiFrame().native.skillOperation;
    auto& operations = session.UiFrame().native.operations;
    auto& request = session.UiFrame().native.skillRequest;
    auto& targets = session.UiFrame().native.skillTargets;
    if (index == -1) {
        WindowRuntime_DecrementOperationCount(session);
        const auto count = static_cast<std::uint8_t>(operations.skillCount - 1);
        const auto skillCount = static_cast<std::uint8_t>(operations.statusIconReferences - 1);
        operations.skillCount = count;
        operations.statusIconReferences = skillCount;
        if (skillCount == 0 && world::GetPlayerStatusIcon_51BEC0(session) == 13) {
            static_cast<void>(world::RequestPlayerStatusIcon_51BE50(session, 0));
        }
        return 1;
    }
    if (index == -2) {
        return 1;
    }
    if (index >= 0 && targets.pending == 0) {
        if (request.targetKind != 0 && targets.kinds[index] != 3) {
            static_cast<void>(session.Connection().SelectSkillTextTarget(index));
            targets.selected = index;
            targets.pending = 1;
            return 0;
        }
        skillOperation.sendMode = 0;
        char extra[256];
        extra[0] = '\0';
        request.targetName = text;
        // 原509080只有ret；保留调用前的文本和状态写入，不伪造文本生产。
        std::int32_t skill;
        std::int32_t level;
        if (skillOperation.rebirthEnabled != 0) {
            skill = request.index;
            level = request.level;
            skill += 100;
        } else if (skillOperation.sendMode != 0) {
            skill = request.index;
            level = request.level;
            skill += 200;
        } else {
            level = request.level;
            skill = request.index;
        }
        static_cast<void>(session.Connection().SendSkillUseRequest(skill, level, index, cg::text::FromGbkWide(extra)));
    }
    targets.pending = 1;
    return 0;
}

// 原函数：0x004871B0。
static cg::yobi::YobiAction* WindowSkill_OpenTextTargets(session::ClientSession& session)
{
    auto& skillOperation = session.UiFrame().native.skillOperation;
    auto& operations = session.UiFrame().native.operations;
    auto& request = session.UiFrame().native.skillRequest;
    auto& targets = session.UiFrame().native.skillTargets;
    constexpr std::array<std::int32_t, 7> colors {5, 1, 0, 0, 0, 0, 0};
    skillOperation.sendMode = 0;
    for (std::int32_t index = 0; index < 10; ++index) {
        const std::int32_t kind = targets.kinds[index];
        targets.nameViews[index] = targets.names[index].data();
        targets.colors[index] = static_cast<std::uint8_t>(colors[kind]);
    }
    const std::int32_t skillIndex = request.index;
    ++operations.statusIconReferences;
    const std::int32_t kind = WindowSkill_ClassifyAttributeSkill(session.WorldScene().playerSkills.skills[skillIndex].skillId);
    if (kind >= 2 && kind <= 3) {
        if (world::GetPlayerStatusIcon_51BEC0(session) != 13) {
            static_cast<void>(world::RequestPlayerStatusIcon_51BE50(session, 13));
        }
    } else {
        static_cast<void>(world::RequestPlayerStatusIcon_51BE50(session, 0));
    }
    WindowRuntime_IncrementOperationCount(session);
    ++operations.skillCount;
    constexpr std::array<std::int32_t, 5> windowIds {11, 12, 45, 46, 13};
    for (const std::int32_t id : windowIds) {
        WindowInstance* const window = WindowRuntime_States(session)[id].window;
        if (window != nullptr) {
            window->state |= 0x8000u;
        }
    }
    const std::int32_t count = targets.count;
    targets.pending = 0;
    return WindowTextTarget_Open(
        session, targets.nameViews.data(), targets.colors.data(), count, WindowSkill_SelectTextTarget);
}

// 原函数：0x004F0200。
static void WindowSkill_ReceiveTextTargets(session::ClientSession& session, const char* const text)
{
    auto& request = session.UiFrame().native.skillRequest;
    auto& targets = session.UiFrame().native.skillTargets;
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    static_cast<void>(WindowProfile_SaveOrigin(session, x, y));
    const std::int32_t kind = WindowSkill_ClassifyAttributeSkill(session.WorldScene().playerSkills.skills[request.index].skillId);
    request.targetKind = kind;
    targets.count = 0;
    targets.page = 0;
    targets.pageCount = 1;
    for (auto& name : targets.names) {
        name.clear();
    }
    std::int32_t count = 0;
    if (kind != 0) {
        const wchar_t* const name = world::GetPlayerDisplayText(session, 1);
        count = 1;
        targets.kinds[0] = 0;
        targets.count = count;
        targets.names[0] = name;
    }
    for (std::int16_t slot = 0; slot < 5; ++slot) {
        if (world::ReadPetMapFlags(session, slot) == 0) {
            continue;
        }
        const std::uint32_t ownIndex = session.WorldScene().player->objectIndex;
        if (world::ReadPetMapObjectIndex(session, slot) == ownIndex) {
            continue;
        }
        cg::yobi::YobiAction* const action = world::ReadPetMapAction(session, slot);
        if (action != nullptr) {
            targets.names[count] = cg::yobi::GetYobiName(action);
        }
        targets.kinds[count] = 1;
        targets.count = ++count;
    }
    char name[256];
    std::int32_t field = 1;
    std::int32_t appended = 0;
    while (count < 10) {
        if (network::ExtractDelimitedField_52CED0(text, '|', field++, 255, name) == 1) {
            count = targets.count;
            break;
        }
        const std::int32_t flag = network::ParseDelimitedInteger_52CFA0(text, '|', field++);
        if (request.targetKind == 0 && flag == 1) {
            count = targets.count;
            break;
        }
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        const std::int32_t index = targets.count;
        targets.names[index] = cg::text::FromGbkWide(name);
        targets.kinds[index] = flag != 0 ? 3 : 2;
        count = index + 1;
        targets.count = count;
        if (++appended >= 10) {
            break;
        }
    }
    targets.pageCount = (count + 4) / 5;
    if (count > 0) {
        static_cast<void>(WindowSkill_OpenTextTargets(session));
    } else if (request.targetKind == 0) {
        world::AppendChatMessage_44B050(session, L"没有可变装的角色！", 4, 3);
        static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
    }
}

} // namespace detail

// 窗口函数实现。

// 原函数：0x0050E340。
void WindowSkill_ReceiveTextTargetReply(cg::network::CgConnection& connection, const char* const text)
{
    if (world::ReadRippleGateOnce(connection.Owner()) != 0) {
        return;
    }
    detail::WindowSkill_ReceiveTextTargets(connection.Owner(), text);
}

// 原函数：0x0050E360。
void WindowSkill_ReceiveAttributeTargetReply(cg::network::CgConnection& connection, const char* const text)
{
    if (world::ReadRippleGateOnce(connection.Owner()) != 0) {
        return;
    }
    static_cast<void>(detail::WindowSkill_ReceiveAttributeTargets(connection.Owner(), text));
}

} // namespace cg::ui
