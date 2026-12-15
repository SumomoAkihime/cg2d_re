// UTF-8；场景锚定主环与大技能窗，绘制和热区共用当前布局。
#include "../WindowRuntimeInternal.hpp"
#include "../WindowComponents.hpp"
#include "../TacticalBattleWindows.hpp"
#include "../TacticalMenuInput.hpp"
#include "../TacticalSkillDescriptions.hpp"
#include "cg/render/Canvas.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/tactical/CraftPresentation.hpp"
#include "cg/tactical/TacticalSkillMenu.hpp"
#include "../../world/BattleState.hpp"
#include "../../world/PlayerState.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace cg::ui::detail {
namespace {
constexpr ElementId kCommandFirst = 1001, kRowFirst = 1101, kSchoolFirst = 1201;
constexpr ElementId kClose = 1301, kBack = 1302, kPrevious = 1303, kNext = 1304;
constexpr ElementId kScroll = 1305, kDetailScroll = 1306;
constexpr int kMaxRows = 10;

struct CommandButton {
    const wchar_t* label;
    tactical::MenuAction menu;
    tactical::Kind kind;
    int direction;
};
// 顺时针方向：攻击、魔法、移动、道具、逃跑、战技。索引0只设焦点，不提交。
constexpr CommandButton kCommands[]{
    {L"攻击", tactical::MenuAction::Attack, tactical::Kind::Attack, 0},
    {L"战技", tactical::MenuAction::Crafts, tactical::Kind::Skill, 5},
    {L"魔法", tactical::MenuAction::Magic, tactical::Kind::Skill, 1},
    {L"逃跑", tactical::MenuAction::Commands, tactical::Kind::Escape, 4},
    {L"道具", tactical::MenuAction::Items, tactical::Kind::Item, 3},
    {L"移动", tactical::MenuAction::Move, tactical::Kind::Move, 2},
};
constexpr std::array<int, 6> kClockwise{0, 2, 5, 4, 3, 1};

WindowElement& AddArea(WindowInstance& window, ElementId id, WindowElementCallback callback)
{
    auto& element = WindowRuntime_AddElement(window, id);
    element.type = WindowElementType_MouseArea;
    element.data.mouse = static_cast<WindowMouseData*>(std::calloc(1, sizeof(WindowMouseData)));
    if (!element.data.mouse) throw std::bad_alloc{};
    element.visible = 1;
    element.seqNo = static_cast<int>(id);
    element.mouseCallback = callback;
    return element;
}

void SetArea(WindowInstance& window, ElementId id, int x, int y, int width, int height, bool visible = true)
{
    if (auto* element = window.FindElementById(id)) {
        element->x = x; element->y = y; element->width = width; element->height = height;
        element->visible = visible;
    }
}

int FontHeight(int font)
{
    const auto& metrics = render::GetFontMetrics(font);
    return std::max(1, metrics.fontHeight > 0 ? static_cast<int>(metrics.fontHeight)
        : metrics.doubleHeight > 0 ? metrics.doubleHeight : metrics.sHeight);
}

int MenuFont(int desired)
{
    if (desired >= 24) return render::ResolvePresentationFont(desired);
    int selected = 0;
    int difference = std::abs(FontHeight(0) - desired);
    for (const int candidate : {2, 5, 10, 11, 3}) {
        if (render::ResolveFontId(candidate) != candidate) continue;
        const int distance = std::abs(FontHeight(candidate) - desired);
        if (distance < difference) { selected = candidate; difference = distance; }
    }
    return selected;
}

void Text(int x, int y, std::wstring_view text, int font, bool enabled = true, int right = 0,
    int renderMode = 3, int color = 0)
{
    const std::array<std::int32_t, 4> clip{x, y, right, y + FontHeight(font) + 3};
    render::DrawText2_456670(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        static_cast<std::int8_t>(renderMode), static_cast<std::int8_t>(font), static_cast<std::int8_t>(enabled ? color : 7),
        text, 0, right > x ? &clip : nullptr);
}

void CenterText(int x, int y, int width, int height, std::wstring_view text, int font, bool enabled = true,
    int renderMode = 3, int color = 0)
{
    Text(x + std::max(0, (width - render::TextMeasure(text, font)) / 2),
        y + std::max(0, (height - FontHeight(font)) / 2), text, font, enabled, x + width, renderMode, color);
}

void Box(int x, int y, int width, int height, bool active, bool enabled = true)
{
    render::DrawRectangle(static_cast<std::int16_t>(x + 1), static_cast<std::int16_t>(y + 1),
        static_cast<std::int16_t>(width - 2), static_cast<std::int16_t>(height - 2), 223,
        active ? 0xF05B5034u : 0xE0353225u);
    render::DrawRectangle(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), 222,
        enabled ? active ? 0xFFE4C67Fu : 0xFF8D7951u : 0xFF555149u);
}

void NativePanel(const WindowInstance& window)
{
    // 原360×370底板来自cg-ui-background。九区按原像素重复裁切，角饰与15px按钮槽不缩放。
    constexpr std::array<int, 4> sourceX{0, 80, 252, 360}, sourceY{0, 181, 258, 370};
    const std::array targetX{0, 80, window.width - 108, window.width};
    const std::array targetY{0, 181, window.height - 112, window.height};
    bool failed = false;
    for (int row = 0; row < 3; ++row) for (int column = 0; column < 3; ++column) {
        const int tileWidth = sourceX[column + 1] - sourceX[column];
        const int tileHeight = sourceY[row + 1] - sourceY[row];
        for (int y = targetY[row]; y < targetY[row + 1]; y += tileHeight)
            for (int x = targetX[column]; x < targetX[column + 1]; x += tileWidth) {
                const int width = std::min(tileWidth, targetX[column + 1] - x);
                const int height = std::min(tileHeight, targetY[row + 1] - y);
                const render::PngRectangle source{sourceX[column], sourceY[row],
                    sourceX[column] + width, sourceY[row] + height};
                failed |= render::DrawPngImage(L"effects/arcane-ui/skills-background.png", &source,
                    window.x + x, window.y + y, width, height, 0xFFFFFFFFu, 221) < 0;
            }
    }
    if (failed) Box(window.x, window.y, window.width, window.height, false);
}

bool MouseSelects(session::ClientSession& session)
{
    auto& controls = *session.Tactical().controls;
    const auto* mouse = session.UiFrame().mouse.state.get();
    if (!mouse) return false;
    const int x = mouse->mouseX.Peek(), y = mouse->mouseY.Peek();
    if (controls.menuPointerX != x || controls.menuPointerY != y) controls.menuKeyboardFocus = false;
    controls.menuPointerX = x; controls.menuPointerY = y;
    return !controls.menuKeyboardFocus;
}

std::array<int, 4> CommandRect(const tactical::CommandMenuLayout& layout, int index)
{
    const double angle = kCommands[index].direction * std::numbers::pi / 3.0;
    const double rx = (layout.width - layout.buttonWidth) / 2.0 - 4.0;
    const double ry = (layout.height - layout.buttonHeight) / 2.0 - 12.0;
    return {static_cast<int>(std::lround(layout.width / 2.0 + std::cos(angle) * rx)) - layout.buttonWidth / 2,
        static_cast<int>(std::lround(layout.height / 2.0 + std::sin(angle) * ry)) - layout.buttonHeight / 2,
        layout.buttonWidth, layout.buttonHeight};
}

bool CommandEnabled(session::ClientSession& session, const CommandButton& button)
{
    const auto* actor = tactical::CommandUnit(session);
    if (!actor) return false;
    if (button.menu == tactical::MenuAction::Crafts) return true;
    if (button.menu == tactical::MenuAction::Magic)
        return std::ranges::any_of(actor->skills, tactical::IsMagicMenuSkill);
    if (button.kind == tactical::Kind::Item) return tactical::OptionMenuAvailable(session, button.kind);
    return tactical::ActionAvailable(session, {button.kind});
}

std::wstring CommandReason(session::ClientSession& session, const CommandButton& button)
{
    if (CommandEnabled(session, button)) return {};
    if (button.menu == tactical::MenuAction::Magic) return L"当前行动者没有可用魔法";
    if (button.kind == tactical::Kind::Item) return L"当前行动者不能使用道具";
    return tactical::ActionUnavailableReason(session, {button.kind});
}

void ActivateCommand(session::ClientSession& session, int index)
{
    if (index < 0 || index >= 6 || !tactical::CommandFrameReady(session)) return;
    const auto& button = kCommands[index];
    if (!CommandEnabled(session, button)) audio::PlaySe_52C450(session, 55, 320);
    else if (button.menu == tactical::MenuAction::Crafts || button.menu == tactical::MenuAction::Magic) {
        tactical::ToggleSkills(session, button.menu == tactical::MenuAction::Magic
            ? tactical::SkillMenu::Magic : tactical::SkillMenu::Crafts);
        audio::PlaySe_52C450(session, 51, 320);
    } else if (button.kind == tactical::Kind::Item) tactical::ToggleOptionMenu(session, button.kind);
    else tactical::ChooseAction(session, {button.kind});
}

std::int32_t CommandClick(WindowInstance& window, ElementId id, std::int32_t mouse)
{
    auto& session = *window.ownerSession;
    if (!tactical::CommandFrameReady(session) || id < kCommandFirst || id >= kCommandFirst + 6) return 0;
    auto& controls = *session.Tactical().controls;
    const int index = static_cast<int>(id - kCommandFirst);
    const auto& button = kCommands[index];
    if ((mouse & MouseFlag_Hover) != 0 && MouseSelects(session)) {
        controls.commandFocus = index;
        session.UiFrame().hoverText = std::wstring(button.label);
        const auto reason = CommandReason(session, button);
        if (!reason.empty()) session.UiFrame().hoverText += L"：" + reason;
        if (CommandEnabled(session, button) && button.kind != tactical::Kind::Skill && button.kind != tactical::Kind::Item)
            controls.hoveredAction = tactical::ActionChoice{button.kind};
    }
    if ((mouse & MouseFlag_LDownEvent) == 0) return 0;
    controls.pointerCaptured = true;
    ActivateCommand(session, index);
    return 1;
}

std::int32_t CommandUpdate(WindowInstance& window, std::int32_t)
{
    const auto layout = tactical::ReadCommandMenuLayout(platform::gWindowWidth, platform::gWindowHeight);
    window.width = layout.width; window.height = layout.height;
    for (int index = 0; index < 6; ++index) {
        const auto rect = CommandRect(layout, index);
        SetArea(window, kCommandFirst + index, rect[0], rect[1], rect[2], rect[3]);
    }
    return 1;
}

void DrawRing(const WindowInstance& window, const tactical::CommandMenuLayout& layout)
{
    const int width = layout.width - layout.buttonWidth + 20;
    const int height = layout.height - layout.buttonHeight + 4;
    render::DrawPngImage(L"effects/arcane-ui/command-compass-v2.png", nullptr,
        window.x + (layout.width - width) / 2, window.y + (layout.height - height) / 2,
        width, height, 0xDFFFFFFFu, 221);
}

void DrawCommandPlaque(const WindowInstance& window, const std::array<int, 4>& rect, bool focused, bool pressed, bool enabled)
{
    const auto color = !enabled ? 0xFF777C78u : pressed ? 0xFFB8AC84u
        : focused ? 0xFFFFFFFFu : 0xFFD3C8ADu;
    const int inset = pressed ? 1 : 0;
    // 生成美术中的透明留白只在源矩形裁去，图标、文字和命中仍由同一布局控制。
    const render::PngRectangle source {0, 128, 1774, 748};
    const int height = std::max(26, rect[2] * 620 / 1774);
    render::DrawPngImage(L"effects/arcane-ui/command-plaque-v2.png", &source,
        window.x + rect[0] + inset, window.y + rect[1] + (rect[3] - height) / 2 + inset,
        rect[2], height, color, 223);
    if (focused && enabled) {
        render::CanvasShape marker;
        marker.type = render::CanvasShapeType::Path;
        marker.color = 0xFFFFE2A0u;
        const float cx = static_cast<float>(rect[0] + rect[2] / 2);
        const float y = static_cast<float>(rect[1] - 2);
        marker.triangles = {{cx - 4, y - 5}, {cx + 4, y - 5}, {cx, y}};
        render::DrawCanvasClipped(window.x, window.y, window.width, window.height, 224,
            std::span<const render::CanvasShape>(&marker, 1));
    }
}

void DrawCommandSymbol(const WindowInstance& window, int index, int x, int y, int size, bool enabled)
{
    std::vector<render::CanvasShape> shapes;
    const float drawX = static_cast<float>(x), drawY = static_cast<float>(y), drawSize = static_cast<float>(size);
    const auto line = [&](float x1, float y1, float x2, float y2) {
        render::CanvasShape shape;
        shape.type = render::CanvasShapeType::Line;
        shape.thickness = 2;
        shape.color = enabled ? 0xFFE4C67Fu : 0xFF777260u;
        shape.x1 = drawX + x1 * drawSize; shape.y1 = drawY + y1 * drawSize;
        shape.x2 = drawX + x2 * drawSize; shape.y2 = drawY + y2 * drawSize;
        shapes.push_back(shape);
    };
    switch (index) {
    case 0: // 剑与护手。
        line(.18f,.85f,.83f,.17f); line(.18f,.56f,.45f,.83f);
        line(.83f,.17f,.79f,.42f); line(.83f,.17f,.59f,.22f); break;
    case 1: // 交叉战技。
        line(.15f,.15f,.85f,.85f); line(.85f,.15f,.15f,.85f);
        line(.15f,.15f,.38f,.18f); line(.85f,.15f,.62f,.18f); break;
    case 2: // 四向术式。
        line(.50f,.05f,.65f,.35f); line(.65f,.35f,.95f,.50f);
        line(.95f,.50f,.65f,.65f); line(.65f,.65f,.50f,.95f);
        line(.50f,.95f,.35f,.65f); line(.35f,.65f,.05f,.50f);
        line(.05f,.50f,.35f,.35f); line(.35f,.35f,.50f,.05f); break;
    case 3: // 出口与朝外箭头。
        line(.15f,.10f,.15f,.90f); line(.15f,.10f,.55f,.10f); line(.15f,.90f,.55f,.90f);
        line(.40f,.50f,.95f,.50f); line(.72f,.28f,.95f,.50f); line(.72f,.72f,.95f,.50f); break;
    case 4: // 道具袋。
        line(.15f,.35f,.85f,.35f); line(.85f,.35f,.80f,.90f); line(.80f,.90f,.20f,.90f);
        line(.20f,.90f,.15f,.35f); line(.35f,.35f,.35f,.12f); line(.35f,.12f,.65f,.12f); line(.65f,.12f,.65f,.35f); break;
    case 5: // 拐弯路线。
        line(.15f,.85f,.15f,.32f); line(.15f,.32f,.85f,.32f);
        line(.62f,.10f,.85f,.32f); line(.62f,.56f,.85f,.32f); break;
    }
    render::DrawCanvasClipped(window.x, window.y, window.width, window.height, 224, shapes);
}

std::int32_t CommandDraw(WindowInstance& window, std::int32_t)
{
    auto& session = *window.ownerSession;
    if (!tactical::CommandUnit(session)) return 1;
    const auto& controls = *session.Tactical().controls;
    const auto layout = tactical::ReadCommandMenuLayout(platform::gWindowWidth, platform::gWindowHeight);
    const int font = MenuFont(layout.fontSize);
    render::ClearTextQueueTail_456D50(4);
    DrawRing(window, layout);
    for (int index = 0; index < 6; ++index) {
        const auto rect = CommandRect(layout, index);
        const bool enabled = CommandEnabled(session, kCommands[index]);
        const auto* element = window.FindElementById(kCommandFirst + index);
        const bool pressed = element && element->mouseState == WindowMouseState_Press;
        DrawCommandPlaque(window, rect, controls.commandFocus == index, pressed, enabled);
        const int symbolSize = std::min(24, layout.fontSize);
        DrawCommandSymbol(window, index, rect[0] + rect[2] * 22 / 100 - symbolSize / 2,
            rect[1] + (rect[3] - symbolSize) / 2, symbolSize, enabled);
        CenterText(window.x + rect[0] + rect[2] * 38 / 100, window.y + rect[1],
            rect[2] * 62 / 100 - 8, rect[3], kCommands[index].label, font, enabled, 4, controls.commandFocus == index ? 4 : 0);
    }
    // 中央完全透明，姓名与身份继续由场上标记及队伍HUD承担。
    render::ClearTextQueueTail_456D50(4);
    return 1;
}

const tactical::Skill* FindSkill(const tactical::Unit& actor, const tactical::SkillMenuEntry& row)
{
    if (row.choice.kind != tactical::Kind::Skill) return nullptr;
    const auto it = std::ranges::find(actor.skills, row.choice.tech, &tactical::Skill::tech);
    return it == actor.skills.end() ? nullptr : &*it;
}

const world::SkillTechniqueRecord* PlayerTechnique(session::ClientSession& source, const tactical::Skill& skill)
{
    const auto& skills = source.WorldScene().playerSkills.skills;
    if (skill.skillSlot < 0 || skill.skillSlot >= static_cast<int>(skills.size())) return nullptr;
    const auto& main = skills[skill.skillSlot];
    if (main.name.empty() || (skill.effectCommand >= 0 && main.skillId != skill.effectCommand)
        || skill.subSlot < 0 || skill.subSlot >= static_cast<int>(main.techniques3C.size())) return nullptr;
    const auto& tech = main.techniques3C[skill.subSlot];
    return tech.used88 && tech.value90 == skill.level && !tech.name.empty()
        && (skill.name.empty() || tech.name.starts_with(skill.name)) ? &tech : nullptr;
}

std::wstring RowName(session::ClientSession& source, const tactical::Unit& actor, const tactical::SkillMenuEntry& row)
{
    switch (row.choice.kind) {
    case tactical::Kind::Defend: return L"防御";
    case tactical::Kind::Interrupt: return L"专属 · 破咏击";
    case tactical::Kind::Transform: return actor.transformed ? L"解除精灵变身" : L"精灵变身";
    case tactical::Kind::Pet: return L"召唤 / 收回 / 更换宠物";
    default: break;
    }
    const auto* skill = FindSkill(actor, row);
    if (!skill) return {};
    if (skill->tech == tactical::kDualFormTech)
        return row.choice.key == 1 ? L"两仪化身 · 攻姿" : L"两仪化身 · 守姿";
    if (tactical::IsJobCraftTech(skill->tech))
        return L"专属 · " + std::wstring(tactical::JobCraftName(skill->tech));
    if (row.group >= 0) {
        const auto& skills = source.WorldScene().playerSkills.skills;
        const auto it = std::ranges::find(skills, row.group, &world::SkillRuntimeRecord::skillId);
        if (it != skills.end() && !it->name.empty()) return it->name;
    }
    if (actor.id == actor.owner) {
        if (const auto* tech = PlayerTechnique(source, *skill)) return tech->name;
    }
    return !skill->name.empty() ? skill->name : L"技能 " + std::to_wstring(skill->tech);
}

std::wstring InterruptCost(session::ClientSession& source)
{
    const auto& state = source.Tactical().latest;
    if (!state || !state->preview) return L"CP 待确认";
    return L"CP " + std::to_wstring(state->preview->interrupt.cp);
}

bool RowEnabled(session::ClientSession& session, const tactical::SkillMenuEntry& row)
{
    return row.group >= 0 || (row.choice.kind == tactical::Kind::Pet
        ? tactical::OptionMenuAvailable(session, tactical::Kind::Pet) : tactical::ActionAvailable(session, row.choice));
}

void SaveScroll(session::ClientSession& session)
{
    auto* source = tactical::CommandSession(session);
    const auto* actor = tactical::CommandUnit(session);
    if (!source || !actor) return;
    const auto& controls = *session.Tactical().controls;
    if (controls.skillGroup >= 0) return;
    auto& battle = source->Tactical();
    if (controls.skillMenu == tactical::SkillMenu::Magic && controls.magicSchool >= 0 && controls.magicSchool < 7) {
        const int subject = actor->id == actor->owner ? 0 : 1;
        battle.magicSchool[subject] = controls.magicSchool;
        battle.magicSkillScroll[subject][controls.magicSchool] = controls.skillScroll;
    } else (actor->id == actor->owner ? battle.playerSkillScroll : battle.petSkillScroll) = controls.skillScroll;
}

int MaximumScroll(const tactical::ControlsState& controls, int rows)
{
    return std::max(0, static_cast<int>(controls.skillRows.size()) - rows);
}

void FocusRow(tactical::ControlsState& controls, int index)
{
    const int count = static_cast<int>(controls.skillRows.size());
    index = std::clamp(index, 0, std::max(0, count - 1));
    if (controls.skillFocus != index) controls.skillDetailScroll = 0;
    controls.skillFocus = index;
    controls.skillHover = count > 0 ? index : -1;
}

void EnsureVisibleFocus(tactical::ControlsState& controls, int rows)
{
    // 改窗、返回子槽或列表更新后，确认键焦点必须保持在实际可见行。
    FocusRow(controls, controls.skillFocus);
    if (controls.skillFocus < controls.skillScroll) controls.skillScroll = controls.skillFocus;
    if (controls.skillFocus >= controls.skillScroll + rows)
        controls.skillScroll = controls.skillFocus - rows + 1;
    controls.skillScroll = std::clamp(controls.skillScroll, 0, MaximumScroll(controls, rows));
}

std::int32_t SkillUpdate(WindowInstance& window, std::int32_t)
{
    auto& session = *window.ownerSession;
    const auto* actor = tactical::CommandUnit(session);
    if (!actor) return 1;
    auto& controls = *session.Tactical().controls;
    const auto layout = tactical::ReadSkillMenuLayout(platform::gWindowWidth, platform::gWindowHeight);
    window.width = layout.width; window.height = layout.height;
    controls.skillRows = tactical::BuildSkillMenu(*actor, controls.skillMenu, controls.magicSchool, controls.skillGroup);
    controls.skillScroll = std::clamp(controls.skillScroll, 0, MaximumScroll(controls, layout.rows));
    FocusRow(controls, controls.skillFocus);
    EnsureVisibleFocus(controls, layout.rows);
    const int contentWidth = layout.width - layout.margin - 32;
    const int schoolWidth = contentWidth / 7;
    for (int school = 0; school < 7; ++school)
        SetArea(window, kSchoolFirst + school, layout.margin + school * schoolWidth, layout.schoolY,
            schoolWidth - 4, layout.schoolHeight, controls.skillMenu == tactical::SkillMenu::Magic);
    for (int row = 0; row < kMaxRows; ++row)
        SetArea(window, kRowFirst + row, layout.margin, layout.rowY + row * layout.rowHeight,
            contentWidth, layout.rowHeight, row < layout.rows && controls.skillScroll + row < static_cast<int>(controls.skillRows.size()));
    SetArea(window, kClose, layout.width - 56, 1, 40, 36);
    SetArea(window, kBack, layout.margin, layout.footerY, 76, 32);
    SetArea(window, kPrevious, layout.width / 2 - 96, layout.footerY, 90, 32);
    SetArea(window, kNext, layout.width - 124, layout.footerY, 90, 32);
    SetArea(window, kScroll, layout.margin, layout.rowY, contentWidth, layout.rows * layout.rowHeight);
    SetArea(window, kDetailScroll, layout.margin, layout.detailY, contentWidth, layout.footerY - layout.detailY - 4);
    SaveScroll(session);
    return 1;
}

void ActivateRow(session::ClientSession& session, int index)
{
    if (!tactical::CommandFrameReady(session)) return;
    auto& controls = *session.Tactical().controls;
    if (index < 0 || index >= static_cast<int>(controls.skillRows.size())) return;
    const auto row = controls.skillRows[index];
    FocusRow(controls, index);
    if (!RowEnabled(session, row)) audio::PlaySe_52C450(session, 55, 320);
    else if (row.group >= 0) {
        controls.skillParentScroll = controls.skillScroll;
        controls.skillParentFocus = controls.skillFocus;
        controls.skillGroup = row.group;
        controls.skillScroll = 0;
        FocusRow(controls, 0);
        audio::PlaySe_52C450(session, 51, 320);
    } else if (row.choice.kind == tactical::Kind::Pet) tactical::ToggleOptionMenu(session, tactical::Kind::Pet);
    else tactical::ChooseAction(session, row.choice);
}

std::int32_t SkillRowClick(WindowInstance& window, ElementId id, std::int32_t mouse)
{
    auto& session = *window.ownerSession;
    if (!tactical::CommandFrameReady(session) || id < kRowFirst || id >= kRowFirst + kMaxRows) return 0;
    auto& controls = *session.Tactical().controls;
    const int index = controls.skillScroll + static_cast<int>(id - kRowFirst);
    if (index < 0 || index >= static_cast<int>(controls.skillRows.size())) return 0;
    const auto row = controls.skillRows[index];
    if ((mouse & MouseFlag_Hover) != 0 && MouseSelects(session)) {
        FocusRow(controls, index);
        if (RowEnabled(session, row) && row.group < 0 && row.choice.kind != tactical::Kind::Pet)
            controls.hoveredAction = row.choice;
    }
    if ((mouse & MouseFlag_LDownEvent) == 0) return 0;
    controls.pointerCaptured = true;
    ActivateRow(session, index);
    return 1;
}

void SelectSchool(session::ClientSession& session, int school)
{
    auto* source = tactical::CommandSession(session);
    const auto* actor = tactical::CommandUnit(session);
    if (!source || !actor || school < 0 || school >= 7) return;
    auto& controls = *session.Tactical().controls;
    SaveScroll(session);
    controls.magicSchool = school;
    const int subject = actor->id == actor->owner ? 0 : 1;
    controls.skillScroll = source->Tactical().magicSkillScroll[subject][school];
    controls.skillFocus = controls.skillScroll;
    controls.skillDetailScroll = 0;
    controls.skillGroup = -1;
    controls.skillRows = tactical::BuildSkillMenu(*actor, controls.skillMenu, school, -1);
    const auto layout = tactical::ReadSkillMenuLayout(platform::gWindowWidth, platform::gWindowHeight);
    controls.skillScroll = std::clamp(controls.skillScroll, 0, MaximumScroll(controls, layout.rows));
    FocusRow(controls, controls.skillScroll);
}

void ScrollRows(session::ClientSession& session, int distance)
{
    auto& controls = *session.Tactical().controls;
    const auto layout = tactical::ReadSkillMenuLayout(platform::gWindowWidth, platform::gWindowHeight);
    controls.skillScroll = std::clamp(controls.skillScroll + distance, 0, MaximumScroll(controls, layout.rows));
    FocusRow(controls, std::clamp(controls.skillFocus, controls.skillScroll, controls.skillScroll + layout.rows - 1));
    SaveScroll(session);
}

std::int32_t SkillNavigation(WindowInstance& window, ElementId id, std::int32_t mouse)
{
    auto& session = *window.ownerSession;
    if (!tactical::CommandFrameReady(session)) return 0;
    auto& controls = *session.Tactical().controls;
    const auto layout = tactical::ReadSkillMenuLayout(platform::gWindowWidth, platform::gWindowHeight);
    if ((id == kScroll || id == kDetailScroll) && (mouse & MouseFlag_Hover) != 0) {
        const int wheel = WindowPeekMouseWheelDelta(session);
        if (wheel) {
            if (id == kScroll) ScrollRows(session, wheel > 0 ? -1 : 1);
            else controls.skillDetailScroll = std::clamp(controls.skillDetailScroll + (wheel > 0 ? -1 : 1), 0, 1024);
            WindowConsumeMouseWheelDelta(session);
        }
    }
    if ((mouse & MouseFlag_LDownEvent) == 0) return 0;
    controls.pointerCaptured = true;
    if (id == kClose || id == kBack) {
        if (id == kClose) controls.skillGroup = -1;
        tactical::BackFromSkills(session);
    } else if (id >= kSchoolFirst && id < kSchoolFirst + 7)
        SelectSchool(session, static_cast<int>(id - kSchoolFirst));
    else if (id == kPrevious || id == kNext) ScrollRows(session, id == kPrevious ? -layout.rows : layout.rows);
    return 1;
}

std::wstring RowDescription(session::ClientSession& source, const tactical::Unit& actor,
    const tactical::SkillMenuEntry& row)
{
    if (row.group >= 0) return L"选择已学技能的实际等级。各等级费用与可用条件分别核对。";
    if (const auto* skill = FindSkill(actor, row)) {
        switch (skill->tech) {
        case tactical::kGaleSlashTech:
            return L"持剑。可先接近，连续两击，各造成 55% 物理伤害。首击击倒则结束。造成伤害后，出手位置相邻的其他友军中，生命比例最低者移动 +1 格，持续 1 次行动。";
        case tactical::kBladeStormTech:
            return L"持剑。可先接近，蓄力锁定敌人，释放时不追身。主目标受到 135%、周围敌人受到 95% 物理伤害。命中后，出手位置相邻的其他友军回避 +10 点，持续 1 次行动。";
        case tactical::kArrowRainTech:
            return L"持弓。原地蓄力，锁定地点。落箭时对圈内敌人造成物理伤害，亮色内圈 115%，外圈 90%。跨越两圈的敌人按内圈计算一次。";
        case tactical::kRallyOrderTech:
            return L"不限武器。原地选定一名友军，可选自己。圈内存活友军的攻击、防御各提高 12%，持续 2 次行动。施令者在圈外时不受益。";
        case tactical::kPinArrowTech:
            return L"持弓，原地射击。造成 90% 物理伤害。造成实际伤害后，基础 80% 概率使对方移动 −2 格，持续 1 次行动，最低为 1 格。";
        case tactical::kMarchOrderTech:
            return L"原地向周围同伴发令，使仍在等待的其他友军和随宠提前至当前时刻行动。无法提前正在准备的行动，也不能相互连续催动。施令后自身再动较慢。";
        case tactical::kOathGuardTech:
            return L"可先接近，选择另一名友军。到自己下次行动前，在 3 格内替其挡下 1 次可护卫的物理攻击，代受伤害减少 25%。双方不换位，不连锁代挡。";
        case tactical::kArmorBreakTech:
            return L"持斧，可先接近。造成 95% 物理伤害，命中后基础 85% 概率使对方防御降低 15%，持续 2 次行动。本击不享受此次降防。";
        case tactical::kMountainCleaverTech:
            return L"持斧，可先接近。锁定敌人蓄力，释放时不再追身。造成 135% 物理伤害；实际受击者已处于降防状态时提高到 150%，不消耗降防效果。";
        case tactical::kMountainPalmTech:
            return L"空手，可先接近。造成 90% 物理伤害，造成实际伤害后将原目标击退 1 格。受阻、免疫或被代挡时不击退，不造成碰撞伤害。";
        case tactical::kSmokeVeilTech:
            return L"原地展开烟幕。自己和施放时圈内的存活友军回避 +15 点、移动 +1 格，持续 1 次行动。不会隐身，事后进入范围不补发效果。";
        case tactical::kFatalKnifeTech:
            return L"持小刀，可先接近。造成 85% 物理伤害；实际受击者命中前生命不高于 35% 时提高到 125%。双刀光只结算一次，不偷取物品。";
        case tactical::kQuickPrayerTech:
            return L"原地为一名存活友军回复 60 + 魔攻 × 0.9 的生命，可选自己。目标生命不高于 30% 时，回复量再提高 25%。不能复活。";
        case tactical::kShadowBindTech:
            return L"原地选定覆盖敌人的落点。圈内每个敌人各有基础 75% 概率移动 −2 格，持续 2 次行动，最低为 1 格。不造成伤害，全部抵抗仍消耗 CP。";
        case tactical::kLanceWallTech:
            return L"持枪，原地布阵。保护自己上、下、左、右的其他友军，直到自己下次行动前。布阵后在 3 格内代挡，全阵共享 3 次，不换位，不叠加誓约守护的减伤。";
        case tactical::kPiercingFistTech:
            return L"空手，原地沿八个方向之一出拳。直线前两名敌人分别受到 85%、120% 物理伤害。遇障碍停止，友军不挡。多格敌人只算一次，首击闪避也不改变顺序。";
        case tactical::kPincerStrikeTech:
            return L"不限武器，可先接近。造成 95% 物理伤害。按实际出手位置判断，目标正后方一格有存活友军或随宠时提高到 125%。";
        case tactical::kReliefBladeTech:
            return L"持小刀，原地选定友军或自己。对紧邻该友军的敌人造成 70% 物理伤害，包括斜角。造成实际伤害后，基础 80% 概率使敌人攻击降低 15%，持续 1 次行动。";
        case tactical::kBloodOathTech:
            return L"持剑，可先接近。造成 130% 物理伤害。出手时支付最大生命的 8%，向下取整且至少消耗 1 HP，必须保留 1 HP。未命中也扣除，自损不回 CP。";
        case tactical::kSoulReturnTech:
            return L"持剑，可先接近。造成 110% 物理伤害，将实际扣血的 45% 转为自身生命。回复上限为最大生命的 20%，出手时生命不高于一半则提高到 30%。过量伤害、免疫和反伤不计入。";
        case tactical::kHomeHymnTech:
            return L"原地锁定一名可复苏的倒地队友。蓄力结束时复核目标，复苏至最大生命的 20%，至少 1 HP。按正常复苏规则安排站位及行动。";
        case tactical::kLeafWardTech:
            return L"原地选定友军或自己。圈内存活友军各获得 1 次挡伤护盾，最多持续各自 2 次行动。护盾不叠层，不能抵消自损。";
        case tactical::kNeutralOrbTech:
            return L"原地发射无属性魔弹，威力 160，造成 100% 魔法伤害。按魔攻、魔防与魔法防护结算。消耗 CP，无需魔晶或 MP，受封技限制。";
        case tactical::kResonanceTech:
            return L"原地蓄力，锁定主目标。威力 240，按主目标选择最有利的一系，并列依次取地、水、火、风。全圈使用同一系，各自计算相克。选中时显示预计系别。";
        case tactical::kDualFormTech:
            return row.choice.key == 1
                ? L"自身攻击 +15%、防御 −10%，持续接下来 3 次行动。切换时替换守姿，不触发返璞归真；不能重复进入攻姿。"
                : L"自身防御 +20%、攻击 −10%，持续接下来 3 次行动。切换时替换攻姿，不触发返璞归真；不能重复进入守姿。";
        case tactical::kReturnOriginTech:
            return L"主动解除当前姿态。散攻姿使其他友军攻击 +12%，散守姿使其防御 +15%，各持续 2 次行动。圈内须有其他存活友军，自身不受益。";
        case tactical::kInsightTech:
            return L"向全队揭示目标最怕的属性，并列时全部显示，四系持平时显示中性。另有基础 90% 概率降低闪避 10 点。均持续目标 2 次行动，抵抗降闪不影响洞察。";
        case tactical::kEarlyWarningTech:
            return L"选择已公开固定落区的准备敌人。落区内存活友军（含自己）防御、魔防各 +20%，持续各自 1 次行动。不打断敌人，之后进入落区不补发。";
        default: break;
        }
        if (const auto* tech = PlayerTechnique(source, *skill); tech && !tech->description.empty()) return tech->description;
        const auto description = LocalTacticalSkillDescription(skill->tech, skill->name);
        if (!description.empty()) return std::wstring(description);
        return L"此技能未提供本地效果说明。对象、范围、消耗与 AT 以上方当前数据为准。";
    }
    switch (row.choice.kind) {
    case tactical::Kind::Defend: return L"采用当前防御行动；消耗和再动由当前战斗规则决定。";
    case tactical::Kind::Interrupt: return L"攻击正在吟唱魔法的敌人，可先移动。命中可打断实际受击者的吟唱，不击退。落空也消耗 CP。";
    case tactical::Kind::Transform: return actor.transformed ? L"解除当前精灵变身。" : L"使用当前允许的精灵变身模式。";
    case tactical::Kind::Pet: return L"打开当前人物的宠物选项，选择召唤、收回或更换。";
    default: return {};
    }
}

void DrawDetails(WindowInstance& window, const tactical::SkillMenuLayout& layout)
{
    auto& session = *window.ownerSession;
    auto* source = tactical::CommandSession(session);
    const auto* actor = tactical::CommandUnit(session);
    if (!source || !actor) return;
    auto& controls = *session.Tactical().controls;
    const int font = MenuFont(layout.bodyFont), lineHeight = FontHeight(font) + 4;
    const int x = window.x + layout.margin, right = window.x + window.width - 32;
    const int top = window.y + layout.detailY;
    render::DrawRectangle(static_cast<std::int16_t>(x), static_cast<std::int16_t>(top),
        static_cast<std::int16_t>(right - x), 1, 222, 0xFF8D7951u);
    if (controls.skillRows.empty()) { Text(x + 4, top + 10, L"当前分类没有可用条目", font); return; }
    const int focus = std::clamp(controls.skillFocus, 0, static_cast<int>(controls.skillRows.size()) - 1);
    const auto& row = controls.skillRows[focus];
    const auto* skill = FindSkill(*actor, row);
    const auto reason = row.group >= 0 ? std::wstring{} : row.choice.kind == tactical::Kind::Pet
        ? (RowEnabled(session, row) ? std::wstring{} : L"当前人物的宠物选项不可用")
        : tactical::ActionUnavailableReason(session, row.choice);
    std::wstring pinned = row.choice.kind == tactical::Kind::Interrupt ? InterruptCost(*source)
        : skill && row.group < 0 ? tactical::SkillCostText(session, *skill, true) : L"";
    if (!pinned.empty()) pinned += L" · ";
    pinned += !reason.empty() ? reason : row.group >= 0 ? L"选择具体等级" : L"可以选择";
    // 费用和不可用原因固定可见；其余内容按真实字宽换行并可滚动，不裁掉长说明。
    const auto pinnedLines = render::Font::split(pinned, font, right - x - 82);
    Text(right - 72, top + 7, L"详情滚动", font, true, right);
    int y = top + 7;
    for (const auto& line : pinnedLines) { Text(x + 4, y, line, font, reason.empty(), right); y += lineHeight; }
    std::vector<std::wstring> lines;
    const auto append = [&](std::wstring_view paragraph) {
        auto wrapped = render::Font::split(paragraph, font, right - x - 10);
        lines.insert(lines.end(), wrapped.begin(), wrapped.end());
    };
    append(RowName(*source, *actor, row));
    if (skill && row.group < 0) {
        append(tactical::ActionScopeText(session, row.choice));
        if (tactical::IsJobCraftTech(skill->tech)) {
            const auto prepare = skill->cast > 0 ? L"基础蓄力 " + std::to_wstring(skill->cast) + L" AT" : std::wstring(L"瞬发");
            append(prepare + L" / 基础再动 " + std::to_wstring(skill->recovery) + L" AT");
        } else {
            append(L"基础咏唱 " + std::to_wstring(skill->cast) + L" AT / 基础恢复 " + std::to_wstring(skill->recovery) + L" AT");
        }
    } else if (row.choice.kind == tactical::Kind::Interrupt) {
        append(tactical::ActionScopeText(session, row.choice));
        const auto& state = source->Tactical().latest;
        if (state && state->preview && state->preview->interrupt.timing.at >= state->now)
            append(L"瞬发 · 预计再动 " + std::to_wstring(state->preview->interrupt.timing.at - state->now) + L" AT");
    }
    append(RowDescription(*source, *actor, row));
    const int visibleLines = std::max(0, (window.y + layout.footerY - y - 4) / lineHeight);
    const int maximum = std::max(0, static_cast<int>(lines.size()) - visibleLines);
    controls.skillDetailScroll = std::clamp(controls.skillDetailScroll, 0, maximum);
    for (int line = 0; line < visibleLines && line + controls.skillDetailScroll < static_cast<int>(lines.size()); ++line)
        Text(x + 4, y + line * lineHeight, lines[line + controls.skillDetailScroll], font, true, right);
    if (maximum > 0) {
        const auto* detail = window.FindElementById(kDetailScroll);
        if (detail && detail->mouseState != WindowMouseState_None)
            session.UiFrame().hoverText = L"在说明区滚动可查看完整名称、范围、AT 与效果说明。";
    }
}

std::int32_t SkillDraw(WindowInstance& window, std::int32_t)
{
    auto& session = *window.ownerSession;
    const auto* actor = tactical::CommandUnit(session);
    auto* source = tactical::CommandSession(session);
    if (!actor || !source) return 1;
    const auto& controls = *session.Tactical().controls;
    const auto layout = tactical::ReadSkillMenuLayout(platform::gWindowWidth, platform::gWindowHeight);
    const int titleFont = MenuFont(layout.titleFont), rowFont = MenuFont(layout.rowFont), bodyFont = MenuFont(layout.bodyFont);
    const bool magic = controls.skillMenu == tactical::SkillMenu::Magic;
    const int contentWidth = window.width - layout.margin - 32;
    render::ClearTextQueueTail_456D50(3);
    NativePanel(window);
    Text(window.x + layout.margin, window.y + 25, std::wstring(magic ? L"魔法 · " : L"战技 · ") + actor->name,
        titleFont, true, window.x + window.width - 190);
    Text(window.x + window.width - 172, window.y + 27,
        magic ? L"MP " + std::to_wstring(actor->mp) : L"CP " + std::to_wstring(actor->cp), bodyFont, true, window.x + window.width - 32);
    if (magic) {
        const int schoolWidth = contentWidth / 7;
        for (int school = 0; school < 7; ++school) {
            const int x = window.x + layout.margin + school * schoolWidth;
            Box(x, window.y + layout.schoolY, schoolWidth - 4, layout.schoolHeight, controls.magicSchool == school);
            CenterText(x, window.y + layout.schoolY, schoolWidth - 4, layout.schoolHeight,
                tactical::MagicSchoolName(school), bodyFont);
        }
    } else Text(window.x + layout.margin + 4, window.y + layout.schoolY + 3,
        controls.skillGroup >= 0 ? L"选择技能等级" : L"选择战技或战斗动作", bodyFont);
    for (int row = 0; row < layout.rows; ++row) {
        const int index = controls.skillScroll + row;
        if (index >= static_cast<int>(controls.skillRows.size())) break;
        const auto& entry = controls.skillRows[index];
        const bool enabled = RowEnabled(session, entry);
        const int y = window.y + layout.rowY + row * layout.rowHeight;
        const int x = window.x + layout.margin;
        Box(x, y, contentWidth, layout.rowHeight - 3, controls.skillFocus == index, enabled);
        const auto* skill = FindSkill(*actor, entry);
        const std::wstring cost = entry.group >= 0 ? L"等级 >"
            : skill ? tactical::SkillCostText(session, *skill, true)
            : entry.choice.kind == tactical::Kind::Interrupt ? InterruptCost(*source)
            : entry.choice.kind == tactical::Kind::Pet ? L">" : L"";
        const int costWidth = std::max(96, render::TextMeasure(cost, bodyFont) + 12);
        Text(x + 9, y + (layout.rowHeight - FontHeight(rowFont)) / 2 - 1,
            RowName(*source, *actor, entry), rowFont, enabled, x + contentWidth - costWidth - 8);
        Text(x + contentWidth - costWidth, y + (layout.rowHeight - FontHeight(bodyFont)) / 2 - 1,
            cost, bodyFont, enabled, x + contentWidth - 6);
    }
    if (controls.skillRows.empty()) Text(window.x + layout.margin + 8, window.y + layout.rowY + 15,
        magic ? L"当前属性没有可用魔法" : L"当前没有可用战技", bodyFont);
    DrawDetails(window, layout);
    for (const auto [id, label] : {std::pair{kBack, L"返回"}, std::pair{kPrevious, L"上一页"}, std::pair{kNext, L"下一页"}}) {
        const auto* element = window.FindElementById(id);
        if (!element) continue;
        const bool enabled = id == kBack || (id == kPrevious ? controls.skillScroll > 0
            : controls.skillScroll < MaximumScroll(controls, layout.rows));
        Box(window.x + element->x, window.y + element->y, element->width, element->height,
            element->mouseState != WindowMouseState_None, enabled);
        CenterText(window.x + element->x, window.y + element->y, element->width, element->height, label, bodyFont, enabled);
    }
    const int count = static_cast<int>(controls.skillRows.size());
    const auto page = count == 0 ? std::wstring(L"0 / 0") : std::to_wstring(controls.skillScroll + 1) + L"–"
        + std::to_wstring(std::min(count, controls.skillScroll + layout.rows)) + L" / " + std::to_wstring(count);
    CenterText(window.x + window.width / 2, window.y + layout.footerY, window.width / 2 - 130, 32, page, bodyFont);
    const auto* close = window.FindElementById(kClose);
    const wchar_t* closePath = close && close->mouseState == WindowMouseState_Press ? L"effects/arcane-ui/close-pressed.png"
        : close && close->mouseState == WindowMouseState_Hover ? L"effects/arcane-ui/close-hover.png" : L"effects/arcane-ui/close.png";
    render::DrawPngImage(closePath, nullptr, window.x + window.width - 44, window.y + 6, 17, 17, 0xFFFFFFFFu, 223);
    render::ClearTextQueueTail_456D50(3);
    return 1;
}
} // namespace

void OpenTacticalCommands(session::ClientSession& session, const tactical::Unit&)
{
    auto* window = WindowRuntime_Open(session, WindowId_BattleCommand);
    if (!window) return;
    window->state &= ~0x8000u;
    window->update = CommandUpdate; window->draw = CommandDraw; window->release = ReleaseTacticalWindow;
    window->secondaryCount = 0;
    WindowRuntime_ClearElements(*window);
    for (int index = 0; index < 6; ++index) AddArea(*window, kCommandFirst + index, CommandClick);
    CommandUpdate(*window, -1);
    WindowRuntime_UpdateElementOrder(*window);
}

bool IsTacticalSkillWindow(const WindowInstance& window) { return window.update == SkillUpdate; }

void OpenTacticalSkills(session::ClientSession& session)
{
    if (auto* old = WindowRuntime_States(session)[WindowId_Skill].window; old && !IsTacticalSkillWindow(*old)) {
        old->state |= 0x8000u;
        return;
    }
    auto* window = WindowRuntime_Open(session, WindowId_Skill);
    if (!window) return;
    window->state &= ~0x8000u;
    window->update = SkillUpdate; window->draw = SkillDraw; window->release = ReleaseTacticalWindow;
    window->secondaryCount = 0;
    WindowRuntime_ClearElements(*window);
    for (const auto id : {kClose, kBack, kPrevious, kNext, kScroll, kDetailScroll}) AddArea(*window, id, SkillNavigation);
    for (int row = 0; row < kMaxRows; ++row) AddArea(*window, kRowFirst + row, SkillRowClick);
    for (int school = 0; school < 7; ++school) AddArea(*window, kSchoolFirst + school, SkillNavigation);
    SkillUpdate(*window, -1);
    WindowRuntime_UpdateElementOrder(*window);
}

bool HandleTacticalMenuKey(session::ClientSession& session, int key)
{
    if (!tactical::CommandFrameReady(session) || !session.Tactical().controls) return false;
    auto& controls = *session.Tactical().controls;
    if (controls.optionMenu || controls.selection) return false;
    controls.menuKeyboardFocus = true;
    if (controls.skills) {
        const auto layout = tactical::ReadSkillMenuLayout(platform::gWindowWidth, platform::gWindowHeight);
        // 原生窗口更新与键盘路由的调用先后不影响改窗后的可见焦点。
        EnsureVisibleFocus(controls, layout.rows);
        if (key == 0x0D) ActivateRow(session, controls.skillFocus);
        else if (key == 0x25 || key == 0x27) {
            if (controls.skillMenu == tactical::SkillMenu::Magic)
                SelectSchool(session, (controls.magicSchool + (key == 0x25 ? 6 : 1)) % 7);
        } else if (key == 0x21 || key == 0x22) ScrollRows(session, key == 0x21 ? -layout.rows : layout.rows);
        else if (key == 0x26 || key == 0x28) {
            FocusRow(controls, controls.skillFocus + (key == 0x26 ? -1 : 1));
            if (controls.skillFocus < controls.skillScroll) controls.skillScroll = controls.skillFocus;
            if (controls.skillFocus >= controls.skillScroll + layout.rows) controls.skillScroll = controls.skillFocus - layout.rows + 1;
            SaveScroll(session);
        } else return false;
        return true;
    }
    if (!controls.commands) return false;
    if (key == 0x0D) ActivateCommand(session, controls.commandFocus);
    else if (key >= 0x25 && key <= 0x28) {
        const auto current = std::ranges::find(kClockwise, controls.commandFocus);
        const int index = current == kClockwise.end() ? 0 : static_cast<int>(current - kClockwise.begin());
        controls.commandFocus = kClockwise[(index + ((key == 0x25 || key == 0x26) ? 5 : 1)) % 6];
    } else return false;
    return true;
}
} // namespace cg::ui::detail
