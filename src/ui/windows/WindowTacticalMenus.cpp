// UTF-8；行动者旁的浮动指令窗与大技能窗，绘制和热区共用当前布局。
#include "../WindowRuntimeInternal.hpp"
#include "../WindowComponents.hpp"
#include "../ArcaneButtonSkin.hpp"
#include "../NativeMenuSkin.hpp"
#include "../TacticalBattleWindows.hpp"
#include "../TacticalMenuInput.hpp"
#include "../TacticalProfessionGuide.hpp"
#include "../TacticalSkillDescriptions.hpp"
#include "cg/render/Palette.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/tactical/CraftPresentation.hpp"
#include "cg/tactical/TacticalSkillMenu.hpp"
#include "../../world/BattleState.hpp"
#include "../../world/PlayerState.hpp"

#include <algorithm>
#include <cstdlib>

namespace cg::ui::detail {
namespace {
constexpr ElementId kCommandFirst = 1001, kRowFirst = 1101, kSchoolFirst = 1201;

constexpr int MagicFilterForTab(int tab)
{
    return tab == 0 ? tactical::kAllMagicSchools : tab - 1;
}
constexpr ElementId kClose = 1301, kBack = 1302, kPrevious = 1303, kNext = 1304;
constexpr ElementId kScroll = 1305, kDetailScroll = 1306;
constexpr int kTitleInk = 0x8C;
constexpr int kBodyInk = 0x8C;
constexpr int kMutedInk = 0xFC;
constexpr std::uint32_t kIvoryLight = 0xFFF0E1C4u;
constexpr std::uint32_t kIvoryShade = 0xFFE8D5B3u, kBronze = 0xFF9A7E50u;
constexpr std::uint32_t kAmber = 0xFFD1A96Du;
constexpr int kSkillPreviousGraphic = 0x3B556, kSkillNextGraphic = 0x3B559;

struct CommandButton {
    const wchar_t* label;
    tactical::MenuAction menu;
    tactical::Kind kind;
    int icon;
};

// 显示、热区、键盘及手柄导航共用这里的行序。图标保留原图集编号。
constexpr CommandButton kCommands[]{
    {L"攻击", tactical::MenuAction::Attack, tactical::Kind::Attack, 0},
    {L"移动", tactical::MenuAction::Move, tactical::Kind::Move, 5},
    {L"战技", tactical::MenuAction::Crafts, tactical::Kind::Skill, 1},
    {L"魔法", tactical::MenuAction::Magic, tactical::Kind::Skill, 2},
    {L"道具", tactical::MenuAction::Items, tactical::Kind::Item, 4},
    {L"逃跑", tactical::MenuAction::Commands, tactical::Kind::Escape, 3},
};
constexpr int kCommandCount = static_cast<int>(std::size(kCommands));
static_assert(kCommandCount == tactical::CommandMenuLayout::rows);
constexpr CommandButton kMercenaryCommands[]{
    kCommands[0], kCommands[1],
    kCommands[2], kCommands[3], kCommands[4],
    {L"防御", tactical::MenuAction::Commands, tactical::Kind::Defend, 6},
    kCommands[5],
};
static_assert(std::size(kMercenaryCommands) == tactical::CommandMenuLayout::fullMercenaryRows);
constexpr CommandButton kLinkCommand{L"连携", tactical::MenuAction::Commands, tactical::Kind::Link, 9};
constexpr int kCommandElementCount = tactical::CommandMenuLayout::fullMercenaryRows + 1;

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

void Text(int x, int y, std::wstring_view text, int font, bool enabled = true, int right = 0,
    int renderMode = 3, int color = 0)
{
    const int viewportWidth = platform::gWindowWidth;
    const std::array<std::int32_t, 4> clip{std::max(0, x), std::max(0, y),
        right == 0 ? viewportWidth : std::min(right, viewportWidth),
        std::min(y + FontHeight(font) + 3, platform::gWindowHeight)};
    if (clip[0] >= clip[2] || clip[1] >= clip[3]) return;
    render::DrawText2_456670(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        static_cast<std::int8_t>(renderMode), static_cast<std::int8_t>(font), static_cast<std::int8_t>(enabled ? color : 7),
        text, 0, &clip);
}

void CenterText(int x, int y, int width, int height, std::wstring_view text, int font, bool enabled = true,
    int renderMode = 3, int color = 0)
{
    Text(x + std::max(0, (width - render::TextMeasure(text, font)) / 2),
        y + std::max(0, (height - FontHeight(font)) / 2), text, font, enabled, x + width, renderMode, color);
}

void DrawBadge(int index, int x, int y, int diameter, bool enabled = true)
{
    const int size = diameter <= 18 ? 18 : 32;
    const int top = size == 18 ? 32 : 0;
    const render::PngRectangle src{index*size, top, (index+1)*size, top+size};
    constexpr render::PngImageStyle linear{};
    render::DrawPngImage(L"effects/arcane-ui/battle-icons.png", &src, x, y, diameter, diameter,
        enabled ? 0xFFFFFFFFu : 0xC3BFB6ABu, 224, nullptr, size == diameter ? nullptr : &linear);
}

void MenuButton(const WindowInstance& window, const WindowElement& e, std::wstring_view name, bool selected = false)
{
    const bool pressed = e.mouseState == WindowMouseState_Press;
    const bool down = pressed || selected;
    const int x = window.x + e.x, y = window.y + e.y;
    const int image = down ? 243049 : e.mouseState == WindowMouseState_Hover ? 243050 : 243048;
    nativeMenuSkin::DrawDialogButton(x, y, e.width, image);
    const bool elementTab=e.elementId>=kSchoolFirst && e.elementId<kSchoolFirst+tactical::kMagicSchoolCount;
    if (elementTab) {
        const int iconX=x+(e.width-31)/2+int(down);
        const int u=static_cast<int>(e.elementId-kSchoolFirst)*16;
        const render::PngRectangle icon{u,0,u+13,13};
        render::DrawPngImage(L"effects/arcane-ui/quartz-icons-original.png",&icon,iconX,y+4+int(down),
            13,13,0xFFFFFFFFu,224);
        Text(iconX+18,y+4+int(down),name,12,true,x+e.width,3,pressed?79:0);
    } else CenterText(x + int(down), y + int(down), e.width, 20, name, 12, true, 3, pressed ? 79 : 0);
}

void PageArrow(const WindowInstance& window, const WindowElement& e, int image, bool enabled)
{
    const int offset = !enabled ? 0 : e.mouseState == WindowMouseState_Press ? 1 :
        e.mouseState == WindowMouseState_Hover ? 2 : 0;
    render::GraphicDescriptor16 paint{};
    paint.color = enabled ? 0xFFFFFFFFu : 0xFF888880u;
    paint.mixFlags = render::GraphicMixFlag_OriginalPalette;
    render::DrawGraphic3_520970(window.x + e.x, window.y + e.y, 223, image + offset, 0, 1, 0, &paint);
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

const CommandButton& CommandFor(session::ClientSession& session, int index)
{
    const auto* actor = tactical::CommandUnit(session);
    if (actor && session.Tactical().latest && session.Tactical().latest->linkEnabled
        && index == tactical::CurrentCommandMenuLayout(session).rowCount - 1) return kLinkCommand;
    if (actor && actor->mercenary) {
        const auto& state = *tactical::CommandSession(session)->Tactical().latest;
        const bool extended = state.mercenaryActors;
        if (!extended) {
            constexpr int legacy[]{0, 1, 5};
            return kMercenaryCommands[legacy[index]];
        }
        return kMercenaryCommands[index];
    }
    return kCommands[index];
}

void ActivateCommand(session::ClientSession& session, int index)
{
    if (!tactical::CommandFrameReady(session) || index < 0 ||
        index >= tactical::CurrentCommandMenuLayout(session).rowCount) return;
    const auto button = CommandFor(session, index);
    if (!CommandEnabled(session, button)) {
        if (button.kind == tactical::Kind::Link) {
            if (auto* source = tactical::CommandSession(session))
                source->Tactical().feedback = tactical::ActionUnavailableReason(session, {button.kind});
        }
        audio::PlaySe_52C450(session, 55, 320);
    }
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
    if (!tactical::CommandFrameReady(session) || id < kCommandFirst || id >= kCommandFirst + kCommandElementCount) return 0;
    auto& controls = *session.Tactical().controls;
    const int index = static_cast<int>(id - kCommandFirst);
    if (index >= tactical::CurrentCommandMenuLayout(session).rowCount) return 0;
    const auto button = CommandFor(session, index);
    if ((mouse & MouseFlag_Hover) != 0 && MouseSelects(session)) {
        controls.commandFocus = index;
        if ((button.kind == tactical::Kind::Link || CommandEnabled(session, button))
            && button.kind != tactical::Kind::Skill && button.kind != tactical::Kind::Item)
            controls.hoveredAction = tactical::ActionChoice{button.kind};
    }
    if ((mouse & MouseFlag_LDownEvent) == 0) return 0;
    controls.pointerCaptured = true;
    ActivateCommand(session, index);
    return 1;
}

std::int32_t CommandUpdate(WindowInstance& window, std::int32_t)
{
    auto& session = *window.ownerSession;
    const auto* controls = session.Tactical().controls.get();
    if (!controls) return 0;
    const auto layout = tactical::CurrentCommandMenuLayout(session);
    window.width = layout.width;
    window.height = layout.height;
    for (int index = 0; index < kCommandElementCount; ++index) {
        const auto [x, y, w, h] = layout.ButtonRect(index, controls->commandsOnLeft);
        SetArea(window, kCommandFirst + index, x, y, w, h, index < layout.rowCount);
    }
    return 1;
}

std::int32_t CommandDraw(WindowInstance& window, std::int32_t)
{
    auto& session = *window.ownerSession;
    if (!tactical::CommandUnit(session)) return 1;
    const auto& controls = *session.Tactical().controls;
    const auto layout = tactical::CurrentCommandMenuLayout(session);
    constexpr auto atlas = L"effects/arcane-ui/command-float.png";
    constexpr render::PngRectangle panelBottom{12, 200, 145, 208};
    constexpr render::PngRectangle pointer{150, 165, 169, 189};
    constexpr render::PngRectangle highlight{150, 125, 267, 154};
    constexpr std::array bakedDividers{39, 71, 103, 135, 167};
    const int panelX = window.x + (controls.commandsOnLeft ? 0 : layout.pointer);
    const int panelWidth = layout.width - layout.pointer;
    const bool compact = layout.rowCount == tactical::CommandMenuLayout::mercenaryRows;
    const int bodyHeight = compact ? layout.height - 8 : layout.height;
    const int sourceHeight = compact ? 104 : 208;
    const auto drawSlice = [&](int sourceTop, int sourceBottom, int top, int bottom) {
        const int first = top * bodyHeight / sourceHeight;
        const int last = bottom * bodyHeight / sourceHeight;
        if (last <= first) return true;
        const render::PngRectangle slice{12, sourceTop, 145, sourceBottom};
        return render::DrawPngImage(atlas, &slice, panelX, window.y + first,
            panelWidth, last - first, 0xFFFFFFFFu, 221) >= 0;
    };
    // Keep the original frame and gradient. Replace the baked dividers with adjacent
    // clean texture rows so the live layout draws each divider exactly once.
    int top = 0;
    bool textured = true;
    for (const int baked : bakedDividers) {
        if (baked >= sourceHeight) break;
        const int end = std::min(baked + 2, sourceHeight);
        textured = drawSlice(top, baked, top, baked) && drawSlice(baked - 1, baked, baked, end);
        if (!textured) break;
        top = end;
    }
    if (textured) textured = drawSlice(top, sourceHeight, top, sourceHeight);
    if (textured) {
        if (compact) render::DrawPngImage(atlas, &panelBottom, panelX, window.y + bodyHeight,
            panelWidth, 8, 0xFFFFFFFFu, 221);
        const render::PngImageStyle style{.flipX = controls.commandsOnLeft};
        const int pointerX = controls.commandsOnLeft ? window.x + layout.width - 19 : window.x;
        render::DrawPngImage(atlas, &pointer, pointerX, window.y + controls.commandPointerY - 12,
            19, 24, 0xFFFFFFFFu, 222, nullptr, &style);
    } else {
        nativeMenuSkin::Panel(panelX, window.y, panelWidth, layout.height, kBronze, kIvoryLight, 221);
    }

    for (int i = 0; i < layout.rowCount; ++i) {
        const auto* row = window.FindElementById(kCommandFirst + i);
        if (!row || !row->visible) continue;
        const auto command = CommandFor(session, i);
        const bool enabled = CommandEnabled(session, command);
        const bool pressed = enabled && row->mouseState == WindowMouseState_Press;
        const bool focused = controls.commandFocus == i;
        const int x = window.x + row->x, y = window.y + row->y;
        const int center = y + layout.rowHeight / 2 + int(pressed);
        if (i > 0)
            nativeMenuSkin::DrawDivider(x + 8, y - 1, row->width - 16);
        if (focused) {
            if (textured) {
                render::DrawPngImage(atlas, &highlight, x, y + 2, row->width, layout.rowHeight - 3,
                    0xFFFFFFFFu, 222);
            } else {
                nativeMenuSkin::Panel(x, y + 2, row->width, layout.rowHeight - 3, 0xFF95A65Eu, 0xFFCDD9A1u, 222);
            }
        }
        DrawBadge(command.icon, x + 7 + int(pressed), center - layout.iconSize / 2, layout.iconSize, enabled);
        // 绿色选中，金色常态，按下与不可用使用原生灰色字图。
        const int state = !enabled || pressed ? 2 : focused ? 1 : 0;
        const bool defend = command.kind == tactical::Kind::Defend;
        const int sx = (defend ? 0 : 150) + state * 64;
        // 佣兵菜单插入防御后，逃跑仍使用原字图的最后一行。
        const int labelRow = command.kind == tactical::Kind::Escape ? kCommandCount - 1 : i;
        const int sy = defend ? 0 : labelRow * 20;
        const render::PngRectangle source{sx, sy, sx + 64, sy + 20};
        // 数字跟随可见行，不与图标号或指令枚举绑定。完整佣兵的第七行保持原操作。
        const bool numbered = i < kCommandCount;
        const int labelX = x + row->width - (numbered ? 80 : 78) + int(pressed);
        if (command.kind == tactical::Kind::Link) {
            arcaneButtonSkin::DrawTextButton(labelX - int(pressed), center - 10 - int(pressed), 64, 20,
                command.label, false, focused, pressed, enabled);
        } else if (render::DrawPngImage(defend ? L"effects/arcane-ui/command-defend.png" : atlas,
                &source, labelX, center - 10, 64, 20,
                0xFFFFFFFFu, 223) < 0) {
            CenterText(labelX, center - 10, 64, 20, command.label, 12, true, 3, enabled ? kTitleInk : kMutedInk);
        }
        if (numbered) {
            CenterText(x + row->width - 15, center - 10, 14, 20, std::to_wstring(i + 1),
                12, true, 3, enabled ? kTitleInk : kMutedInk);
        }
    }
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
        return (tactical::IsNewCraft(skill->tech) && skill->level == 3 ? L"三阶 · " : L"专属 · ")
            + std::wstring(tactical::JobCraftName(skill->tech));
    if (row.group >= 0 && actor.id == actor.owner) {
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
    if (actor->mercenary || actor->master >= 0) return;
    if (controls.skillMenu == tactical::SkillMenu::Magic && controls.magicSchool >= 0 && controls.magicSchool < tactical::kMagicFilterCount) {
        const int subject = actor->id == actor->owner ? 0 : 1;
        battle.magicSchool[subject] = controls.magicSchool;
        if (controls.magicSchool != tactical::kAllMagicSchools)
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
    controls.skillRows = tactical::BuildSkillMenu(*actor, controls.skillMenu, controls.magicSchool, controls.skillGroup);
    const auto layout = tactical::ReadSkillMenuLayout(platform::gWindowWidth, platform::gWindowHeight,
        static_cast<int>(controls.skillRows.size()));
    window.width = layout.width; window.height = layout.height;
    WindowRuntime_UsePopupPosition(window, 0x54414354u);
    window.secondaryCount = 1;
    window.dragRects40[0] = {24, 0, layout.width - 84, 34};
    controls.skillScroll = std::clamp(controls.skillScroll, 0, MaximumScroll(controls, layout.rows));
    FocusRow(controls, controls.skillFocus);
    EnsureVisibleFocus(controls, layout.rows);
    const int contentWidth = layout.width - layout.margin - 32;
    constexpr int gap = 4;
    for (int tab = 0; tab < tactical::kMagicFilterCount; ++tab) {
        const int x = tab * (contentWidth + gap) / tactical::kMagicFilterCount;
        const int right = (tab + 1) * (contentWidth + gap) / tactical::kMagicFilterCount - gap;
        SetArea(window, kSchoolFirst + MagicFilterForTab(tab), layout.margin + x, layout.schoolY,
            right - x, layout.schoolHeight, controls.skillMenu == tactical::SkillMenu::Magic);
    }
    for (int row = 0; row < tactical::kSkillMenuMaxRows; ++row)
        SetArea(window, kRowFirst + row, layout.margin, layout.rowY + row * layout.rowHeight,
            contentWidth, layout.rowHeight, row < layout.rows && controls.skillScroll + row < static_cast<int>(controls.skillRows.size()));
    SetArea(window, kClose, layout.width - nativeMenuSkin::CloseInset, nativeMenuSkin::CloseY,
        nativeMenuSkin::CloseSize, nativeMenuSkin::CloseSize);
    SetArea(window, kBack, layout.margin, layout.footerY + 4, 76, 20);
    // Reserve space for the widest range in the list so the arrows stay fixed while paging.
    const auto digits = std::wstring(std::to_wstring(controls.skillRows.size()).size(), L'8');
    const int pageWidth = std::max(70, render::TextMeasure(digits + L"–" + digits + L" / " + digits,
        layout.bodyFont) + 16);
    const int pageLeft = layout.margin + (contentWidth - pageWidth) / 2;
    SetArea(window, kPrevious, pageLeft - 18, layout.footerY + 5, 18, 18);
    SetArea(window, kNext, pageLeft + pageWidth, layout.footerY + 5, 18, 18);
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
    if (!tactical::CommandFrameReady(session) || id < kRowFirst || id >= kRowFirst + tactical::kSkillMenuMaxRows) return 0;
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
    if (!source || !actor || school < 0 || school >= tactical::kMagicFilterCount) return;
    auto& controls = *session.Tactical().controls;
    SaveScroll(session);
    controls.magicSchool = school;
    const int subject = actor->id == actor->owner ? 0 : 1;
    controls.skillScroll = actor->mercenary || actor->master >= 0 || school == tactical::kAllMagicSchools
        ? 0 : source->Tactical().magicSkillScroll[subject][school];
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
    } else if (id >= kSchoolFirst && id < kSchoolFirst + tactical::kMagicFilterCount)
        SelectSchool(session, static_cast<int>(id - kSchoolFirst));
    else if (id == kPrevious || id == kNext) ScrollRows(session, id == kPrevious ? -layout.rows : layout.rows);
    return 1;
}

std::wstring RowDescription(session::ClientSession& source, const tactical::Unit& actor,
    const tactical::SkillMenuEntry& row)
{
    if (row.group >= 0) return L"选择已学技能的实际等级。各等级费用与可用条件分别核对。";
    if (const auto* skill = FindSkill(actor, row)) {
        if (tactical::IsNewCraft(skill->tech)) {
            tactical::ProfessionGuideEntry entry{};
            entry.tech = skill->tech;
            const auto& description = professionGuide::Describe(entry);
            std::wstring result;
            for (const auto& line : description.effects) result += line;
            if (skill->level >= 3) for (const auto& line : description.notes) result += line;
            return result;
        }
        switch (skill->tech) {
        case tactical::kGaleSlashTech:
            return L"持剑。可先接近，连续两击，各造成 55% 物理伤害。首击击倒则结束。造成伤害后，出手位置相邻的其他友军中，生命比例最低者移动 +1 格，持续 1 次行动。";
        case tactical::kBladeStormTech:
            return L"持剑。原地蓄力后接近敌人，追不上时改选可达敌人。主目标受到 135%、周围敌人受到 95% 物理伤害。命中后，出手位置相邻的其他友军回避 +10 点，持续 1 次行动。";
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
            return L"持斧。原地蓄力后接近敌人，追不上时改选可达敌人。造成 135% 物理伤害；实际受击者已处于降防状态时提高到 150%，不消耗降防效果。";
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
            return L"持剑或枪，可先接近。造成 130% 物理伤害。出手时支付最大生命的 8%，向下取整且至少消耗 1 HP，必须保留 1 HP。未命中也扣除，自损不回 CP。";
        case tactical::kSoulReturnTech:
            return L"持剑或枪，可先接近。造成 110% 物理伤害，将实际扣血的 45% 转为自身生命。回复上限为最大生命的 20%，出手时生命不高于一半则提高到 30%。过量伤害、免疫和反伤不计入。";
        case tactical::kHomeHymnTech:
            return L"原地锁定一名可复苏的倒地队友。蓄力结束时复核目标，复苏至最大生命的 20%，至少 1 HP。按正常复苏规则安排站位及行动。";
        case tactical::kLeafWardTech:
            return L"原地选定友军或自己。圈内存活友军各获得 1 次挡伤护盾，最多持续各自 2 次行动。护盾不叠层，不能抵消自损。";
        case tactical::kNeutralOrbTech:
            return L"原地发射无属性魔弹，威力 160，造成 100% 魔法伤害。按魔攻、魔防与魔法防护结算。消耗 CP，无需魔晶或 MP，受封技限制。";
        case tactical::kResonanceTech:
            return L"原地蓄力，威力 240。选中时预览，释放时取主目标七系中有效率最高的一系。并列依次取地、水、火、风、时、空、幻。全圈同系，各自按有效率结算。";
        case tactical::kDualFormTech:
            return row.choice.key == 1
                ? L"自身攻击 +15%、防御 −10%，持续接下来 3 次行动。切换时替换守姿，不触发返璞归真；不能重复进入攻姿。"
                : L"自身防御 +20%、攻击 −10%，持续接下来 3 次行动。切换时替换攻姿，不触发返璞归真；不能重复进入守姿。";
        case tactical::kReturnOriginTech:
            return L"主动解除当前姿态。散攻姿使其他友军攻击 +12%，散守姿使其防御 +15%，各持续 2 次行动。圈内须有其他存活友军，自身不受益。";
        case tactical::kInsightTech:
            return L"向全队揭示目标最怕的属性，并列时全部显示，四系持平时显示中性。另有基础 90% 概率降低闪避 10 点。均持续目标 2 次行动，抵抗降闪不影响洞察。";
        case tactical::kSacredSwapTech:
            return L"原地与友军交换位置，射程等于当前移动力。双方须可移动且路径畅通。其他玩家须允许换位。固定落区不变，锁人攻击仍跟随原目标。";
        case tactical::kRadiantVerdictTech:
            return L"剑或枪造成95%物理伤害。按实伤40%回复出手格3格内生命比例最低的其他友军，最多为其最大生命15%。未造成实伤时不回复。";
        case tactical::kEarlyWarningTech:
            return L"选择已公开固定落区的准备敌人。落区内存活友军（含自己）防御、魔防各 +20%，持续各自 1 次行动。不打断敌人，之后进入落区不补发。";
        default: break;
        }
        const auto description = LocalTacticalSkillDescription(skill->tech, skill->name,
            source.Tactical().latest && source.Tactical().latest->statusV2);
        if (!description.empty()) return std::wstring(description);
        if (const auto* tech = PlayerTechnique(source, *skill); tech && !tech->description.empty()) return tech->description;
        return L"此技能未提供本地效果说明。对象、范围、消耗与 AT 以上方当前数据为准。";
    }
    switch (row.choice.kind) {
    case tactical::Kind::Defend: return L"进入防御姿态，减轻受到的伤害。";
    case tactical::Kind::Interrupt: return L"攻击正在吟唱魔法的敌人，可先移动。命中可打断吟唱，不击退。落空也消耗 CP。";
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
    const int font = layout.bodyFont, lineHeight = FontHeight(font) + 3;
    const int x = window.x + layout.margin, right = window.x + window.width - 32;
    const int top = window.y + layout.detailY;
    const int textX = x + 9, textRight = right - 9;
    nativeMenuSkin::DrawIvoryPane(x, top, right - x, layout.footerY - layout.detailY - 4);
    if (controls.skillRows.empty()) {
        Text(textX,top+6,controls.skillMenu==tactical::SkillMenu::Magic ?
            L"切换上方属性，查看其他已解锁的魔法。" : L"按返回键回到战斗指令。",font,true,textRight,3,kBodyInk);
        return;
    }
    const int focus = std::clamp(controls.skillFocus, 0, static_cast<int>(controls.skillRows.size()) - 1);
    const auto& row = controls.skillRows[focus];
    const auto* skill = FindSkill(*actor, row);
    const auto reason = row.group >= 0 ? std::wstring{} : row.choice.kind == tactical::Kind::Pet
        ? (RowEnabled(session, row) ? std::wstring{} : L"当前人物的宠物选项不可用")
        : tactical::ActionUnavailableReason(session, row.choice);
    std::wstring pinned = row.choice.kind == tactical::Kind::Interrupt ? InterruptCost(*source)
        : skill && row.group < 0 ? tactical::SkillCostText(session, *skill, true) : L"";
    if (!pinned.empty()) pinned += L"　";
    pinned += !reason.empty() ? reason : row.group >= 0 ? L"选择具体等级" : L"可以选择";
    // 费用和不可用原因固定可见；其余内容按真实字宽换行并可滚动，不裁掉长说明。
    std::vector<std::wstring> lines;
    const auto append = [&](std::wstring_view paragraph) {
        auto wrapped = render::Font::split(paragraph, font, textRight - textX);
        lines.insert(lines.end(), wrapped.begin(), wrapped.end());
    };
    append(RowName(*source, *actor, row));
    if (skill && row.group < 0) {
        append(tactical::ActionScopeText(session, row.choice));
        if (tactical::IsJobCraftTech(skill->tech)) {
            const auto prepare = skill->cast > 0 ? (skill->prepare == tactical::Preparation::Magic ? L"基础咏唱 " : L"基础蓄力 ")
                + std::to_wstring(skill->cast) + L" AT" : std::wstring(L"瞬发");
            append(prepare + L" / 基础再动 " + std::to_wstring(skill->recovery) + L" AT");
        } else {
            const auto timing = skill->cast == 0 ? std::wstring(L"瞬发") :
                (skill->prepare == tactical::Preparation::Physical ? L"基础准备 " : L"基础咏唱 ") +
                std::to_wstring(skill->cast) + L" AT";
            append(timing + L" / 基础恢复 " + std::to_wstring(skill->recovery) + L" AT");
        }
    } else if (row.choice.kind == tactical::Kind::Interrupt) {
        append(tactical::ActionScopeText(session, row.choice));
        const auto& state = source->Tactical().latest;
        if (state && state->preview && state->preview->interrupt.timing.at >= state->now)
            append(L"瞬发 · 预计再动 " + std::to_wstring(state->preview->interrupt.timing.at - state->now) + L" AT");
    }
    append(RowDescription(*source, *actor, row));

    int pinnedRight = textRight;
    auto pinnedLines = render::Font::split(pinned, font, pinnedRight - textX);
    const int startY = top + 7;
    const int lineBudget = std::max(0, (window.y + layout.footerY - startY - 8) / lineHeight);
    if (pinnedLines.size() + lines.size() > static_cast<std::size_t>(lineBudget)) {
        constexpr std::wstring_view scrollHint = L"详情滚动";
        const int hintX = textRight - render::TextMeasure(scrollHint, font);
        pinnedRight = hintX - 8;
        pinnedLines = render::Font::split(pinned, font, pinnedRight - textX);
        Text(hintX, startY, scrollHint, font, true, textRight + 2, 3, kBodyInk);
    }
    int y = startY;
    int remaining = lineBudget;
    for (const auto& line : pinnedLines) {
        if (remaining == 0) break;
        Text(textX, y, line, font, true, pinnedRight, 3, kTitleInk);
        y += lineHeight;
        --remaining;
    }
    const int visibleLines = remaining;
    const int maximum = std::max(0, static_cast<int>(lines.size()) - visibleLines);
    controls.skillDetailScroll = std::clamp(controls.skillDetailScroll, 0, maximum);
    for (int line = 0; line < visibleLines && line + controls.skillDetailScroll < static_cast<int>(lines.size()); ++line)
        Text(textX, y + line * lineHeight, lines[line + controls.skillDetailScroll], font, true, textRight,
            3, nativeMenuSkin::PanelBodyInk);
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
    const auto layout = tactical::ReadSkillMenuLayout(platform::gWindowWidth, platform::gWindowHeight,
        static_cast<int>(controls.skillRows.size()));
    const int titleFont = layout.titleFont, rowFont = layout.rowFont, bodyFont = layout.bodyFont;
    const bool magic = controls.skillMenu == tactical::SkillMenu::Magic;
    const int contentWidth = window.width - layout.margin - 32;
    const int listLeft = window.x + layout.margin, costRight = listLeft + contentWidth - 8;
    render::ClearTextQueueTail_456D50(3);
    nativeMenuSkin::DrawIvoryFrame(window);
    const std::wstring resourceText = magic ? L"MP " + std::to_wstring(actor->mp) : L"CP " + std::to_wstring(actor->cp);
    const int headerRight = window.x + window.width - 64;
    const int resourceX = headerRight - render::TextMeasure(resourceText, titleFont);
    const auto title = std::wstring(magic ? L"魔法 · " : L"战技 · ") + actor->name;
    nativeMenuSkin::DrawPanelTitle(window, title, 3, resourceX - 10);
    Text(resourceX, window.y + nativeMenuSkin::TitleY, resourceText, titleFont, true, headerRight + 2, 3, kTitleInk);
    if (magic) {
        for (int school = 0; school < tactical::kMagicFilterCount; ++school) {
            const auto* tab = window.FindElementById(kSchoolFirst + school);
            if (tab) MenuButton(window,*tab,tactical::MagicSchoolName(school),controls.magicSchool==school);
        }
    } else {
        const int y = window.y + layout.schoolY + 3;
        nativeMenuSkin::DrawNameplate(listLeft, window.y + layout.schoolY, 102,
            controls.skillGroup >= 0 ? L"技能等级" : L"战技名称", 3);
        constexpr std::wstring_view costLabel = L"消耗";
        Text(costRight - render::TextMeasure(costLabel, bodyFont), y, costLabel,
            bodyFont, true, costRight + 2, 3, kBodyInk);
    }
    const int rows = std::clamp(static_cast<int>(controls.skillRows.size()) - controls.skillScroll, 0, layout.rows);
    const auto listRect = [](int x, int y, int width, int height, std::uint32_t color) {
        render::DrawRectangle(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
            static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), 223, color);
    };
    if (rows > 0) {
        const int top = window.y + layout.rowY, height = rows * layout.rowHeight;
        listRect(listLeft + 1, top, contentWidth - 2, 1, kBronze);
        listRect(listLeft + 1, top + height - 1, contentWidth - 2, 1, kBronze);
        listRect(listLeft, top + 1, 1, height - 2, kBronze);
        listRect(listLeft + contentWidth - 1, top + 1, 1, height - 2, kBronze);
    }
    for (int row = 0; row < rows; ++row) {
        const int index = controls.skillScroll + row;
        const auto& entry = controls.skillRows[index];
        const bool enabled = RowEnabled(session, entry);
        const int y = window.y + layout.rowY + row * layout.rowHeight;
        const auto* element = window.FindElementById(kRowFirst + row);
        const bool focused = controls.skillFocus == index;
        const bool hovered = focused && !controls.menuKeyboardFocus && element
            && element->mouseState != WindowMouseState_None;
        if (row > 0) nativeMenuSkin::DrawDivider(listLeft + 2, y, contentWidth - 4);
        if (focused || hovered) {
            const auto frameIndex = hovered ? static_cast<std::uint8_t>(session.UiFrame().hoverFramePaletteIndex)
                                            : static_cast<std::uint8_t>(254);
            const auto edge = 0xFF000000u | render::gPaletteAutoMap[frameIndex];
            listRect(listLeft + 2, y + 1, contentWidth - 4, 1, edge);
            listRect(listLeft + 2, y + layout.rowHeight - 2, contentWidth - 4, 1, edge);
            listRect(listLeft + 1, y + 2, 1, layout.rowHeight - 4, edge);
            listRect(listLeft + contentWidth - 2, y + 2, 1, layout.rowHeight - 4, edge);
        }
        const auto fill = hovered ? 0xFFE3C99Cu : focused ? kAmber : (row & 1) ? kIvoryShade : 0xFFEBD9B9u;
        listRect(listLeft + 1, y + 1, contentWidth - 2, layout.rowHeight - 1, fill);
        const auto* skill = FindSkill(*actor, entry);
        const std::wstring cost = entry.group >= 0 ? L"等级 >"
            : skill ? tactical::SkillCostText(session, *skill, true)
            : entry.choice.kind == tactical::Kind::Interrupt ? InterruptCost(*source)
            : entry.choice.kind == tactical::Kind::Pet ? L">" : L"";
        const int costX = costRight - render::TextMeasure(cost, bodyFont);
        const int ink = enabled ? 0xFB : kMutedInk;
        if (magic && skill) {
            const int offset = static_cast<int>(skill->school) * 16;
            const render::PngRectangle src{offset,0,offset+13,13};
            render::DrawPngImage(L"effects/arcane-ui/quartz-icons-original.png",&src,
                listLeft+7,y+(layout.rowHeight-13)/2,13,13,enabled?0xFFFFFFFFu:0xB8FFFFFFu,224);
        } else if (!magic) {
            const int badge = entry.choice.kind==tactical::Kind::Pet ? 8 : entry.choice.kind==tactical::Kind::Defend ? 6 :
                entry.choice.kind==tactical::Kind::Transform ? 7 : entry.choice.kind==tactical::Kind::Interrupt ? 9 : 1;
            DrawBadge(badge,listLeft+5,y+(layout.rowHeight-18+1)/2,18,enabled);
        }
        Text(listLeft + 29, y + (layout.rowHeight - FontHeight(rowFont)) / 2,
            RowName(*source, *actor, entry), rowFont, true, std::min(costX - 12, costRight - 88), 3, ink);
        Text(costX, y + (layout.rowHeight - FontHeight(bodyFont)) / 2,
            cost, bodyFont, true, costRight + 2, 3, ink);
    }
    if (controls.skillRows.empty()) Text(window.x + layout.margin + 8, window.y + layout.rowY + 15,
        magic && controls.magicSchool != tactical::kAllMagicSchools ? L"当前属性没有可用魔法"
            : magic ? L"当前没有可用魔法" : L"当前没有可用战技", bodyFont, true, 0, 3, kBodyInk);
    DrawDetails(window, layout);
    if (const auto* back = window.FindElementById(kBack))
        MenuButton(window,*back,L"返回");
    const auto* previous = window.FindElementById(kPrevious);
    const auto* next = window.FindElementById(kNext);
    if (previous) PageArrow(window,*previous,kSkillPreviousGraphic,controls.skillScroll>0);
    if (next) PageArrow(window,*next,kSkillNextGraphic,
        controls.skillScroll < MaximumScroll(controls, layout.rows));
    nativeMenuSkin::DrawDivider(listLeft + 2, window.y + layout.footerY - 3, contentWidth - 4);
    const int count = static_cast<int>(controls.skillRows.size());
    const auto page = count == 0 ? std::wstring(L"0 / 0") : std::to_wstring(controls.skillScroll + 1) + L"–"
        + std::to_wstring(std::min(count, controls.skillScroll + layout.rows)) + L" / " + std::to_wstring(count);
    if (previous && next) {
        const int pageX = previous->x + previous->width;
        CenterText(window.x + pageX, window.y + layout.footerY, next->x - pageX, 28, page, bodyFont,
            true, 3, kBodyInk);
    }
    const auto countText = L"共" + std::to_wstring(count) + L"项";
    Text(costRight - render::TextMeasure(countText,bodyFont),window.y+layout.footerY+8,countText,bodyFont,true,0,3,kBodyInk);
    nativeMenuSkin::DrawClose(window, kClose);
    render::ClearTextQueueTail_456D50(3);
    return 1;
}
} // namespace

void OpenTacticalCommands(session::ClientSession& session, const tactical::Unit&)
{
    auto* window = WindowRuntime_Open(session, WindowId_BattleCommand);
    if (!window) return;
    window->state &= ~0x8001u;
    window->update = CommandUpdate; window->draw = CommandDraw; window->release = ReleaseTacticalWindow;
    window->secondaryCount = 0;
    WindowRuntime_ClearElements(*window);
    for (int index = 0; index < kCommandElementCount; ++index) AddArea(*window, kCommandFirst + index, CommandClick);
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
    // 战技窗使用普通弹窗的整窗命中与标题栏拖动。
    window->state &= ~0x8001u;
    window->update = SkillUpdate; window->draw = SkillDraw; window->release = ReleaseTacticalWindow;
    WindowRuntime_ClearElements(*window);
    for (const auto id : {kClose, kBack, kPrevious, kNext, kScroll, kDetailScroll}) AddArea(*window, id, SkillNavigation);
    for (int row = 0; row < tactical::kSkillMenuMaxRows; ++row) AddArea(*window, kRowFirst + row, SkillRowClick);
    for (int school = 0; school < tactical::kMagicFilterCount; ++school)
        AddArea(*window, kSchoolFirst + school, SkillNavigation);
    SkillUpdate(*window, -1);
    WindowRuntime_UpdateElementOrder(*window);
}

std::wstring TacticalSkillRowName(session::ClientSession& source, const tactical::Unit& actor,
    const tactical::SkillMenuEntry& row)
{
    return RowName(source, actor, row);
}

bool HandleTacticalMenuKey(session::ClientSession& session, int key)
{
    if (!tactical::CommandFrameReady(session) || !session.Tactical().controls) return false;
    auto& controls = *session.Tactical().controls;
    if (controls.optionMenu || controls.selection) return false;
    if (key >= '1' && key < '1' + kCommandCount) {
        const int index = key - '1';
        if (!controls.commands || controls.commandsCollapsed || controls.skills
            || index >= tactical::CurrentCommandMenuLayout(session).rowCount) return false;
        controls.commandFocus = index;
        controls.menuKeyboardFocus = CommandEnabled(session, CommandFor(session, index));
        ActivateCommand(session, index);
        return true;
    }
    controls.menuKeyboardFocus = true;
    if (controls.skills) {
        const auto layout = tactical::ReadSkillMenuLayout(platform::gWindowWidth, platform::gWindowHeight);
        // 原生窗口更新与键盘路由的调用先后不影响改窗后的可见焦点。
        EnsureVisibleFocus(controls, layout.rows);
        if (key == 0x0D) ActivateRow(session, controls.skillFocus);
        else if (key == 0x25 || key == 0x27) {
            if (controls.skillMenu == tactical::SkillMenu::Magic)
                SelectSchool(session, (controls.magicSchool + (key == 0x25 ? tactical::kMagicSchoolCount : 1))
                    % tactical::kMagicFilterCount);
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
    const int rows = tactical::CurrentCommandMenuLayout(session).rowCount;
    if (controls.commandFocus >= rows) controls.commandFocus = 0;
    if (key == 0x0D) ActivateCommand(session, controls.commandFocus);
    else if (key >= 0x25 && key <= 0x28) {
        const int step = (key == 0x25 || key == 0x26) ? -1 : 1;
        controls.commandFocus = (controls.commandFocus + step + rows) % rows;
    } else return false;
    return true;
}
} // namespace cg::ui::detail
