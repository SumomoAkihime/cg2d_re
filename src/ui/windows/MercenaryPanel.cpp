#include "MercenaryPanel.hpp"
#include "MercenaryDialogLayout.hpp"

#include "../WindowRuntimeState.hpp"
#include "../NativeMenuSkin.hpp"
#include "../ArcaneButtonSkin.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicCacheState.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/render/Palette.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/text/Encoding.hpp"
#include "cg/resource/AnimationRuntime.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicRead.hpp"
#include "../../resource/AnimationRuntimeState.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <numeric>
#include <string>

namespace cg::ui::detail {
namespace {

constexpr std::array<std::wstring_view, 7> kCommands {
    L"让佣兵归队", L"整备佣兵", L"查看行装", L"出战宠物",
    L"培养角色与宠物", L"佣兵星盘", L"遣返佣兵"
};
constexpr std::uint32_t kListBorder = 0xFF9A7E50u;
constexpr std::uint32_t kRowDivider = 0xFFAD936Au;
constexpr std::uint32_t kDetailBackground = 0xFF665742u;
constexpr std::uint32_t kGuildInk = 0xFF263C3Du;
constexpr std::uint32_t kGuildFocus = 0xFF3C5856u;
constexpr std::uint32_t kGuildGold = 0xFFD6AD66u;
constexpr std::uint32_t kGuildPaper = 0xFFF3E2BFu;
constexpr std::int8_t kTitleText = static_cast<std::int8_t>(nativeMenuSkin::PanelTitleInk);
constexpr std::int8_t kText = static_cast<std::int8_t>(nativeMenuSkin::PanelBodyInk);
constexpr std::int8_t kStrongText = static_cast<std::int8_t>(nativeMenuSkin::NoTextShadow | 122);
constexpr std::int8_t kLightText = static_cast<std::int8_t>(nativeMenuSkin::NoTextShadow);
constexpr int kTitleFont = nativeMenuSkin::PanelTitleFont;
constexpr int kBodyFont = nativeMenuSkin::PanelBodyFont, kListX = 22, kListY = 62;

struct Layout {
    int leftWidth, detailX, detailWidth, detailHeight;
};

Layout layout(int width, int height)
{
    const int detailX = width / 2 + 3;
    return {detailX - kListX - 26, detailX, width - detailX - 34, height - 136};
}

bool horizontal(MercenaryPanelKind kind, int width)
{
    return kind == MercenaryPanelKind::catalogue || (kind == MercenaryPanelKind::roster && width >= 600);
}

std::wstring_view trim(std::wstring_view value)
{
    constexpr std::wstring_view spaces = L" \t\r\n\u3000";
    const auto first = value.find_first_not_of(spaces);
    if (first == std::wstring_view::npos) return {};
    return value.substr(first, value.find_last_not_of(spaces) - first + 1);
}

bool readNumber(std::wstring_view& value, std::uint64_t& number)
{
    value = trim(value);
    number = 0;
    std::size_t length = 0;
    while (length < value.size() && value[length] >= L'0' && value[length] <= L'9') {
        const auto digit = static_cast<std::uint64_t>(value[length] - L'0');
        if (number > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) return false;
        number = number * 10 + digit;
        ++length;
    }
    value.remove_prefix(length);
    return length != 0;
}

bool numberedName(std::wstring_view value, std::wstring_view prefix)
{
    value = trim(value);
    if (!value.starts_with(prefix)) return false;
    value = trim(value.substr(prefix.size()));
    return value.size() == 1 && value.front() >= L'1' && value.front() <= L'4';
}

struct RosterEntry {
    bool valid = false;
    bool vacant = false;
    bool inParty = false;
    std::wstring_view name;
    std::uint64_t hp = 0;
    std::uint64_t maxHp = 0;
};

RosterEntry parseEntry(std::wstring_view row)
{
    row = trim(row);
    if (numberedName(row, L"招募佣兵")) return {true, true, false, row};
    const auto first = row.find(L'·');
    if (first == std::wstring_view::npos) return {};
    const auto name = trim(row.substr(0, first));
    if (!numberedName(name, L"见习剑士")) return {};
    row.remove_prefix(first + 1);
    const auto second = row.find(L'·');
    if (second == std::wstring_view::npos) return {};
    const auto status = trim(row.substr(0, second));
    if (status != L"在队" && status != L"离队") return {};
    row = trim(row.substr(second + 1));
    if (!row.starts_with(L"生命")) return {};
    row.remove_prefix(2);
    std::uint64_t hp = 0, maxHp = 0;
    if (!readNumber(row, hp)) return {};
    row = trim(row);
    if (row.empty() || row.front() != L'/') return {};
    row.remove_prefix(1);
    if (!readNumber(row, maxHp) || !trim(row).empty()) return {};
    return {true, false, status == L"在队", name, hp, maxHp};
}

void rectangle(int x, int y, int width, int height, std::uint32_t color, std::uint8_t layer = 222)
{
    if (width <= 0 || height <= 0) return;
    render::DrawRectangle(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), layer, color);
}

void outline(int x, int y, int width, int height, std::uint32_t color, std::uint8_t layer = 223)
{
    rectangle(x, y, width, 1, color, layer);
    rectangle(x, y + height - 1, width, 1, color, layer);
    rectangle(x, y, 1, height, color, layer);
    rectangle(x + width - 1, y, 1, height, color, layer);
}

void text(int x, int y, int width, std::wstring_view value, std::int8_t color = kText, int font = kBodyFont)
{
    if (width <= 0) return;
    const std::array<std::int32_t, 4> clip {x, y, x + width, y + 24};
    render::DrawText2_456670(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        4, static_cast<std::int8_t>(font), color, value, 0, &clip);
}

void centered(int x, int y, int width, std::wstring_view value, std::int8_t color = kText, int font = kBodyFont)
{
    const auto offset = std::max(0, (width - render::TextMeasure(value, font)) / 2);
    text(x + offset, y, width - offset, value, color, font);
}

void fittedText(int x, int y, int width, std::wstring_view value, std::int8_t color = kText,
    int font = kBodyFont, bool center = false)
{
    if (width <= 0) return;
    if (font == kBodyFont && render::TextMeasure(value, font) > width) font = nativeMenuSkin::PanelCompactFont;
    std::wstring label(value);
    if (render::TextMeasure(label, font) > width) {
        constexpr std::wstring_view ellipsis = L"…";
        const int available = width - render::TextMeasure(ellipsis, font);
        if (available < 0) return;
        auto count = value.size();
        while (count > 0 && render::TextMeasure(value.substr(0, count), font) > available)
            count = cg::text::Previous(value, count);
        label.assign(value.substr(0, count));
        label.append(ellipsis);
    }
    if (center) centered(x, y, width, label, color, font);
    else text(x, y, width, label, color, font);
}

void panelButton(const WindowInstance& window, const MercenaryPanelRect& rect, std::wstring_view label,
    bool hovered, bool pressed, bool enabled = true)
{
    if (rect.width <= 0 || rect.height <= 0) return;
    const int x = window.x + rect.x, y = window.y + rect.y;
    arcaneButtonSkin::DrawTextButton(x, y, rect.width, rect.height, label, hovered, false, pressed, enabled);
}

void rule(int x, int y, int width, std::uint8_t layer = 222)
{
    for (int offset = 0; offset < width; offset += 432) {
        const int span = std::min(width - offset, 432);
        const render::PngRectangle source {0, 2, span, 3};
        render::DrawPngImage(L"effects/arcane-ui/astrolabe-rules.png", &source,
            x + offset, y, span, 1, 0xFF9D854Fu, layer);
    }
}

void paragraph(int x, int y, int width, int bottom, std::wstring_view value,
    std::int8_t color = kLightText)
{
    if (width <= 0) return;
    for (const auto& line : render::Font::split(value, kBodyFont, width)) {
        if (y + 16 > bottom) break;
        text(x, y, width, line, color);
        y += 20;
    }
}

void drawRow(const WindowInstance& window, const MercenaryPanelRect& rect,
    MercenaryPanelKind kind, std::wstring_view value, int row, bool selected, bool hovered)
{
    const int x = window.x + rect.x, y = window.y + rect.y;
    const auto fill = selected ? (hovered ? 0xFFD9B680u : 0xFFD1A96Du) :
        hovered ? 0xFFE3C99Cu : row % 2 ? 0xFFE8D5B3u : 0xFFEBD9B9u;
    if (selected || hovered) {
        const auto palette = selected ? 254 : window.ownerSession->UiFrame().hoverFramePaletteIndex;
        outline(x + 1, y + 1, rect.width - 2, rect.height - 2,
            0xFF000000u | render::gPaletteAutoMap[palette]);
    }
    if (row > 0) rectangle(x + 1, y, rect.width - 2, 1, kRowDivider, 223);
    rectangle(x + 1, y + 1, rect.width - 2, rect.height - 1, fill);
    if (kind == MercenaryPanelKind::roster) {
        const auto entry = parseEntry(value);
        const auto state = entry.vacant ? L"空闲" : entry.inParty ? L"在队" : L"离队";
        const int stateWidth = render::TextMeasure(state, nativeMenuSkin::PanelCompactFont);
        const int stateX = x + rect.width - 9 - stateWidth;
        fittedText(x + 9, y + 7, stateX - x - 19, entry.name, kText);
        text(stateX, y + 9, stateWidth + 1, state, kText, nativeMenuSkin::PanelCompactFont);
        const auto health = entry.vacant ? std::wstring(L"等待招募") :
            L"生命 " + std::to_wstring(entry.hp) + L"/" + std::to_wstring(entry.maxHp);
        fittedText(x + 9, y + 29, rect.width - 18, health, kText, nativeMenuSkin::PanelCompactFont);
    } else {
        text(x + 10, y + 9, 20, std::to_wstring(row + 1), kText, nativeMenuSkin::PanelCompactFont);
        fittedText(x + 30, y + 7, rect.width - 39, trim(value), kText);
    }
    if (hovered) window.ownerSession->UiFrame().hoverText = value;
}

void drawHealth(int x, int y, int width, const RosterEntry& entry)
{
    const auto ratio = entry.maxHp == 0 ? 0.0L :
        static_cast<long double>(std::min(entry.hp, entry.maxHp)) / static_cast<long double>(entry.maxHp);
    const int fill = static_cast<int>((width - 2) * ratio);
    outline(x, y, width, 9, 0xFF5E5439u);
    rectangle(x + 1, y + 1, width - 2, 7, 0xFF645A46u, 223);
    rectangle(x + 1, y + 1, fill, 7,
        ratio <= 0.25L ? 0xFFBB654Bu : ratio <= 0.5L ? 0xFFC49B45u : 0xFF87A75Fu, 224);
}

std::wstring_view commandDescription(std::wstring_view command)
{
    if (command == L"背包管理") return L"查看佣兵背包，整理物品并管理佣兵和宠物装备。";
    if (command == L"佣兵与宠物加点") return L"查看佣兵与携带宠物的属性，分配可用升级点。";
    if (command == L"独立星盘") return L"打开佣兵独立星盘，查看魔晶与星盘配置。";
    if (command == L"让佣兵离队") return L"暂时离队，保留装备和档案。可随时召回。";
    if (command == L"物品与宠物交换") return L"与这名佣兵互换装备、道具或宠物。选择空位可以单向转交。";
    if (command == L"遣返佣兵") return L"遣返这名佣兵。此操作需要单独确认。";
    if (command == kCommands[0]) return L"让这名离队佣兵重新归队。";
    if (command == kCommands[1]) return L"恢复生命和魔力，或治疗佣兵与宠物的伤势。";
    if (command == kCommands[2]) return L"查看这名佣兵的随身行装。";
    if (command == kCommands[3]) return L"选择这名佣兵的出战宠物。";
    if (command == kCommands[4]) return L"进入角色与宠物培养。";
    if (command == kCommands[5]) return L"打开佣兵星盘，查看魔晶与星盘配置。";
    return L"遣返这名佣兵。请确认当前选择后再执行。";
}

void drawDetail(const WindowInstance& window, const Layout& box, MercenaryPanelKind kind,
    std::wstring_view value)
{
    const int x = window.x + box.detailX, y = window.y + kListY;
    const int left = x + 10, width = box.detailWidth - 20, bottom = y + box.detailHeight - 10;
    rectangle(x, y, box.detailWidth, box.detailHeight, kDetailBackground);
    if (kind == MercenaryPanelKind::management) {
        fittedText(left, y + 12, width, trim(value), kLightText);
        paragraph(left, y + 45, width, bottom, commandDescription(trim(value)));
        text(left, bottom - 16, width, L"按确定执行所选指令。", kLightText, kBodyFont);
        return;
    }
    const auto entry = parseEntry(value);
    fittedText(left, y + 12, width, entry.name, kLightText);
    if (entry.vacant) {
        text(left, y + 42, width, L"空闲席位", kLightText);
        paragraph(left, y + 79, width, bottom, L"招募新的佣兵加入队伍。招募后可在这里查看状态、整备与培养伙伴。");
        return;
    }
    fittedText(left, y + 42, width, entry.inParty ? L"在队 · 随行中" : L"离队 · 可召回", kLightText);
    fittedText(left, y + 75, width,
        L"生命 " + std::to_wstring(entry.hp) + L"/" + std::to_wstring(entry.maxHp), kLightText);
    drawHealth(left, y + 100, width, entry);
    paragraph(left, y + 128, width, bottom, entry.inParty ?
        L"选择管理，整备佣兵、查看行装或培养伙伴。" :
        L"选择管理后，可让佣兵归队，也可整备与培养伙伴。");
}

std::wstring_view gradeName(int grade)
{
    constexpr std::array<std::wstring_view, 4> names {L"全部", L"普通", L"优秀", L"精英"};
    return grade >= 0 && grade < static_cast<int>(names.size()) ? names[grade] : L"未知";
}

std::uint32_t gradeColor(int grade)
{
    constexpr std::array<std::uint32_t, 4> colors {0xFFB39A72u, 0xFFB39A72u, 0xFF86A565u, 0xFF6C9AA5u};
    return colors[std::clamp(grade, 0, 3)];
}

void drawGuildPlate(int x, int y, int width, int height, std::uint32_t fill, std::uint32_t edge,
    std::uint8_t layer = 222)
{
    rectangle(x + 1, y + 1, width - 2, height - 2, fill, layer);
    outline(x, y, width, height, edge, static_cast<std::uint8_t>(layer + 1));
}

void drawGuildScene(int x, int y, int width, int height)
{
    if (width <= 0 || height <= 0) return;
    constexpr int artWidth = 1536, artHeight = 1024;
    const int cropWidth = std::min(artWidth, artHeight * width / height);
    const int cropHeight = std::min(artHeight, artWidth * height / width);
    const int left = (artWidth - cropWidth) / 2;
    const int top = (artHeight - cropHeight) * 2 / 3;
    const render::PngRectangle source{left, top, left + cropWidth, top + cropHeight};
    if (render::DrawPngImage(L"effects/arcane-ui/mercenary-guild-hall.png", &source,
            x, y, width, height, 0xFFFFFFFFu, 222) < 0)
        rectangle(x, y, width, height, 0xFFCBB17Eu);
    outline(x, y, width, height, kListBorder);
}

// Borrow only one standing frame from the native animation cache. No Yobi
// action, world entity, sound event, or pointer survives this draw call.
bool drawPlayerPreview(const MercenaryVisualEntry& entry, int x, int y, int width, int height, int direction = 4)
{
    if (entry.graphic < 100000) return false;
    const auto index = resource::animation::GetIndex_45B400(static_cast<std::uint32_t>(entry.graphic - 100000));
    if (index < 0) return false;
    const resource::animation::detail::ActionEntry* action = nullptr;
    if (!resource::animation::ResolveAnimationAction(index, direction, 0, action) || !action ||
        action->frameCount == 0 || !action->frames) return false;
    const auto frame = action->frames[0];
    const auto palette = action->paletteIndex;
    const auto flags = action->revert;
    const auto* info = resource::gGraphicInfo.Find(frame.graphicIndex);
    if (!info || info->w <= 0 || info->h <= 0) return false;
    render::GraphicDescriptor16 descriptor {};
    descriptor.color = 0xFFFFFFFFu;
    descriptor.paletteIndex = resource::ResolveAnimationPalette(palette, static_cast<std::uint32_t>(entry.graphic));
    descriptor.mixFlags = static_cast<std::uint8_t>(flags & 0x0F);
    descriptor.sourceWidth = static_cast<std::int16_t>(std::min(width, static_cast<int>(info->w)));
    descriptor.sourceHeight = static_cast<std::int16_t>(std::min(height, static_cast<int>(info->h)));
    descriptor.clipMode = 1;
    const int left = x + (width - descriptor.sourceWidth) / 2;
    const int top = y + height - descriptor.sourceHeight;
    return render::DrawGraphic2_521DD0(left - info->x, top - info->y, 224,
        static_cast<std::int32_t>(frame.graphicIndex), 0, 0, &descriptor) >= 0;
}

void drawVisualCard(const WindowInstance& window, MercenaryPanelKind kind,
    const MercenaryPanelRect& card, const MercenaryVisualEntry& entry, bool selected, bool hovered)
{
    const int x = window.x + card.x, y = window.y + card.y, width = card.width;
    if (width <= 12 || card.height < 224) return;
    drawGuildPlate(x, y, width, card.height,
        selected ? 0xFFFFE9B7u : hovered ? 0xFFE8C892u : kGuildPaper,
        selected ? kGuildGold : kListBorder, 221);
    if (selected) outline(x + 2, y + 2, width - 4, card.height - 4, 0xFF8C6136u);
    const bool vacant = entry.graphic <= 0;
    const int sceneHeight = card.height - 103;
    drawGuildScene(x + 5, y + 5, width - 10, sceneHeight);
    const int labelTop = y + sceneHeight + 5;
    if (!vacant) {
        const int foot = sceneHeight * 84 / 100;
        if (!drawPlayerPreview(entry, x + 8, y + 10, width - 16, foot - 5, 5))
            centered(x + 8, y + sceneHeight / 2, width - 16, L"外观待载入", kText, kBodyFont);
    }
    drawGuildPlate(x + 5, labelTop, width - 10, 25, selected ? kGuildFocus : kGuildInk, kListBorder);
    fittedText(x + 9, labelTop + 6, width - 18, entry.name.empty() ? L"空闲席位" : entry.name, kLightText, kBodyFont, true);
    if (vacant) {
        centered(x + 8, labelTop + 40, width - 16, L"选择招募伙伴", kText, kBodyFont);
        return;
    }
    const auto level = L"Lv." + std::to_wstring(std::max(0, entry.level));
    if (kind == MercenaryPanelKind::roster) text(x + 10, labelTop + 31, width - 66, level, kText, kBodyFont);
    else centered(x + 8, labelTop + 31, width - 16, level, kText, kBodyFont);
    const auto job = entry.jobName.empty() ? L"职业 " + std::to_wstring(entry.jobId) : std::wstring(entry.jobName);
    fittedText(x + 8, labelTop + 49, width - 16, job, kText, kBodyFont, true);
    if (hovered) window.ownerSession->UiFrame().hoverText = std::wstring(entry.name) + L" · " + level + L" · " + job;
    drawGuildPlate(x + 10, labelTop + 71, width - 20, 18, gradeColor(entry.grade), kListBorder, 223);
    centered(x + 10, labelTop + 72, width - 20, gradeName(entry.grade), kStrongText);
    if (kind == MercenaryPanelKind::roster) {
        const auto state = entry.state == 1 ? L"在队" : entry.state == 2 ? L"离队" :
            entry.state == 3 ? L"可召回" : entry.state == 4 ? L"待遣返" : L"已招募";
        text(x + width - 56, labelTop + 31, 48, state, kText, kBodyFont);
        if (hovered) window.ownerSession->UiFrame().hoverText += L" · " + std::wstring(state);
    }
}

void drawCatalogue(WindowInstance& window, MercenaryPanelKind kind, std::wstring_view title,
    const MercenaryPanelInteraction& input, const MercenaryCatalogueLayout& catalogue)
{
    render::ClearTextQueueTail_456D50(4);
    nativeMenuSkin::DrawIvoryFrame(window);
    nativeMenuSkin::DrawPanelTitle(window, title);
    const auto filter = MercenaryPanelFilterRect(kind, window.width, window.height);
    const auto previous = MercenaryPanelPreviousRect(kind, window.width, window.height);
    const auto next = MercenaryPanelNextRect(kind, window.width, window.height);
    if (catalogue.filter) {
        const auto label = L"品级 · " + std::wstring(gradeName(catalogue.grade));
        panelButton(window, filter, label, input.filterHovered, input.filterPressed);
    }
    if (kind == MercenaryPanelKind::catalogue) {
        panelButton(window, previous, L"上一页", input.previousHovered, input.previousPressed, catalogue.previous);
        panelButton(window, next, L"下一页", input.nextHovered, input.nextPressed, catalogue.next);
        centered(window.x + previous.x + previous.width, window.y + 45, next.x - previous.x - previous.width,
            std::to_wstring(std::clamp(catalogue.page, 1, std::max(1, catalogue.pages))) + L" / " +
            std::to_wstring(std::max(1, catalogue.pages)), kText, kBodyFont);
    } else {
        const auto occupied = std::ranges::count_if(catalogue.entries, [](const auto& entry) { return entry.graphic > 0; });
        text(window.x + 22, window.y + 44, window.width - 56,
            L"已招募 " + std::to_wstring(occupied) + L"/" + std::to_wstring(catalogue.entries.size()), kText, nativeMenuSkin::PanelCompactFont);
    }
    nativeMenuSkin::DrawDivider(window.x + 22, window.y + 71, window.width - 56);
    const int count = std::min(4, static_cast<int>(catalogue.entries.size()));
    const int selected = std::clamp(input.selectedRow, 0, std::max(0, count - 1));
    for (int index = 0; index < count; ++index) {
        const auto card = MercenaryPanelRowRect(kind, window.width, window.height, index, count);
        drawVisualCard(window, kind, card, catalogue.entries[index], index == selected, index == input.hoveredRow);
    }
    if (count == 0) centered(window.x + 22, window.y + 160, window.width - 56, L"暂无符合品级的佣兵", kText);
    const auto primary = MercenaryPanelPrimaryRect(kind, window.width, window.height);
    const auto back = MercenaryPanelBackRect(kind, window.width, window.height);
    const bool owned = kind == MercenaryPanelKind::roster && count > 0 && catalogue.entries[selected].graphic > 0;
    const bool retiring = owned && catalogue.entries[selected].state == 4;
    const bool stored = owned && catalogue.entries[selected].state == 3;
    panelButton(window, primary, stored ? L"召回" : owned ? L"管理" : L"招募",
        input.primaryHovered, input.primaryPressed, count > 0 && !retiring);
    panelButton(window, back, catalogue.back ? L"返回" : L"关闭", input.backHovered, input.backPressed);
    if (catalogue.archive) {
        const auto archive = MercenaryPanelArchiveRect(kind, window.width, window.height);
        panelButton(window, archive, L"佣兵档案", input.archiveHovered, input.archivePressed);
    }
    if (owned && catalogue.entries[selected].maxHp > 0) {
        const auto& entry = catalogue.entries[selected];
        const auto health = L"生命 " + std::to_wstring(std::max(0, entry.hp)) + L"/" + std::to_wstring(std::max(0, entry.maxHp));
        text(window.x + 22, window.y + window.height - 86, 250, health, kText, kBodyFont);
        const RosterEntry healthEntry {true, false, entry.state == 1, entry.name,
            static_cast<std::uint64_t>(std::max(0, entry.hp)), static_cast<std::uint64_t>(std::max(0, entry.maxHp))};
        drawHealth(window.x + 280, window.y + window.height - 84, 132, healthEntry);
    } else if (stored) {
        text(window.x + 22, window.y + window.height - 86, window.width - 56, L"档案已保存", kText, kBodyFont);
    }
    if (kind == MercenaryPanelKind::catalogue || input.gamepad)
        centered(window.x + 22, window.y + window.height - 30, window.width - 56,
        kind == MercenaryPanelKind::roster ? (catalogue.archive ? L"← → 选择   A 确定   Y 档案   B 关闭" :
            L"← → 选择   A 确定   B 关闭") :
        catalogue.pages > 1 ? L"← → 选择   LB/RB 翻页   Y 品级   A 确定   B 返回" :
        L"← → 选择   Y 品级   A 确定   B 返回", kText, kBodyFont);
    nativeMenuSkin::DrawClose(window, 2, 225);
    render::ClearTextQueueTail_456D50(4);
}

std::wstring_view dashboardStatus(const MercenaryVisualEntry& entry)
{
    if (entry.graphic <= 0) return L"空闲席位";
    switch (entry.state) {
    case 1: return L"在队 · 随行中";
    case 2: return L"离队 · 可归队";
    case 3: return L"已保存 · 可召回";
    case 4: return L"待遣返";
    default: return L"佣兵档案";
    }
}

void sectionHeading(int x, int y, int width, std::wstring_view label)
{
    nativeMenuSkin::DrawNameplate(x, y, width, label);
}

void drawDashboardRow(const WindowInstance& window, const MercenaryPanelRect& row,
    const MercenaryVisualEntry& entry, int index, bool selected, bool hovered)
{
    const int x = window.x + row.x, y = window.y + row.y;
    const bool occupied = entry.graphic > 0;
    const int height = row.height - 4;
    drawGuildPlate(x, y, row.width, height,
        selected ? kGuildFocus : hovered ? 0xFFE8C892u : index % 2 ? 0xFFEAD6AEu : kGuildPaper,
        selected ? kGuildGold : kListBorder);
    if (selected || occupied)
        rectangle(x + 1, y + 1, 3, height - 2, selected ? kGuildGold : gradeColor(entry.grade), 223);
    const auto foreground = selected ? kLightText : kText;
    fittedText(x + 12, y + 5, row.width - 24, entry.name.empty() ? L"空闲席位" : entry.name, foreground);
    if (occupied) {
        const auto level = L"Lv." + std::to_wstring(std::max(0, entry.level));
        const int levelWidth = render::TextMeasure(level, kBodyFont);
        text(x + 12, y + 24, levelWidth + 1, level, foreground, kBodyFont);
        fittedText(x + 12 + levelWidth + 10, y + 24, row.width - levelWidth - 34, entry.jobName, foreground);
        drawGuildPlate(x + row.width - 61, y + 39, 49, 17, gradeColor(entry.grade), kListBorder, 223);
        centered(x + row.width - 61, y + 39, 49, gradeName(entry.grade), kStrongText);
    }
    fittedText(x + 12, y + 40, row.width - 85, occupied ? dashboardStatus(entry) : L"可招募", foreground);
    if (row.height >= 90) {
        if (occupied && entry.maxHp > 0) {
            const auto health = L"生命 " + std::to_wstring(entry.hp) + L"/" + std::to_wstring(entry.maxHp);
            fittedText(x + 12, y + 62, row.width - 24, health, foreground);
            drawHealth(x + 12, y + 81, row.width - 24,
                RosterEntry{true, false, entry.state == 1, entry.name,
                    static_cast<std::uint64_t>(std::max(0, entry.hp)),
                    static_cast<std::uint64_t>(entry.maxHp)});
        } else {
            fittedText(x + 12, y + 62, row.width - 24, L"选择此席位查看招募名录", foreground);
        }
    }
    if (hovered && occupied)
        window.ownerSession->UiFrame().hoverText = std::wstring(entry.name) + L" · " +
            std::wstring(entry.jobName) + L" · " + std::wstring(dashboardStatus(entry));
}

void drawDashboardGauge(int x, int y, int width, int current, int maximum, bool magic)
{
    if (current < 0 || maximum <= 0 || width < 4) return;
    const auto ratio = static_cast<double>(std::clamp(current, 0, maximum)) / maximum;
    drawGuildPlate(x, y, width, 7, 0xFF625441u, kListBorder);
    const int fill = static_cast<int>((width - 2) * ratio);
    rectangle(x + 1, y + 1, fill, 5,
        magic ? 0xFF478D9Au : ratio <= 0.25 ? 0xFFB65336u : 0xFF648839u, 223);
    rectangle(x + 1, y + 1, fill, 1,
        magic ? 0xFF9CCAD2u : ratio <= 0.25 ? 0xFFF29D76u : 0xFFB9CF81u, 224);
}

void drawDashboardProfile(const WindowInstance& window, const MercenaryVisualEntry& entry,
    int localX, int localY, int width, bool compact)
{
    const int x = window.x + localX, y = window.y + localY;
    sectionHeading(x, y - 19, width, L"佣兵档案");
    // Three independent identity lines keep names, level/job and state from sharing a clip region.
    const int sceneTop = y + 4, sceneHeight = compact ? 131 : 163;
    drawGuildScene(x, sceneTop, width, sceneHeight);
    const int identityTop = sceneTop + sceneHeight + 2;
    drawGuildPlate(x, identityTop, width, 66, kGuildInk, kListBorder);
    if (entry.graphic <= 0) {
        text(x + 11, identityTop + 8, width - 22, L"空闲席位", kLightText);
        text(x + 11, identityTop + 29, width - 22, L"打开招募名录选择伙伴", kLightText, kBodyFont);
        return;
    }
    if (!drawPlayerPreview(entry, x + 6, sceneTop + 6, width - 12, sceneHeight * 84 / 100 - 6, 5))
        centered(x + 10, sceneTop + sceneHeight / 2, width - 20, L"外观待载入", kText, kBodyFont);
    fittedText(x + 11, identityTop + 6, width - 22, entry.name, kLightText);
    const auto level = L"Lv." + std::to_wstring(std::max(0, entry.level));
    const int levelWidth = render::TextMeasure(level, kBodyFont);
    text(x + 11, identityTop + 27, levelWidth + 1, level, kLightText, kBodyFont);
    fittedText(x + 11 + levelWidth + 10, identityTop + 27, width - levelWidth - 92, entry.jobName, kLightText);
    drawGuildPlate(x + width - 62, identityTop + 24, 52, 19, gradeColor(entry.grade), kListBorder, 223);
    centered(x + width - 62, identityTop + 25, 52, gradeName(entry.grade), kStrongText);
    fittedText(x + 11, identityTop + 47, width - 22, dashboardStatus(entry), kLightText);
    const auto& mouse = window.ownerSession->UiFrame().mouse.state;
    if (mouse && mouse->mouseX.Peek() >= x && mouse->mouseX.Peek() < x + width &&
        mouse->mouseY.Peek() >= identityTop && mouse->mouseY.Peek() < identityTop + 66)
        window.ownerSession->UiFrame().hoverText = std::wstring(entry.name) + L" · " +
            std::wstring(entry.jobName) + L" · " + std::wstring(dashboardStatus(entry));
    const int gaugeTop = identityTop + 74;
    const int gaugeWidth = (width - 26) / 2;
    const auto resource = [&](int left, std::wstring_view label, int current, int maximum, bool magic) {
        if (current < 0 || maximum <= 0) return;
        const auto value = std::wstring(label) + L" " + std::to_wstring(current) + L"/" + std::to_wstring(maximum);
        const int font = render::TextMeasure(value, kBodyFont) <= gaugeWidth ? kBodyFont : nativeMenuSkin::PanelCompactFont;
        text(left, gaugeTop, gaugeWidth, value, kText, font);
        drawDashboardGauge(left, gaugeTop + 17, gaugeWidth, current, maximum, magic);
    };
    resource(x + 5, L"生命", entry.hp, entry.maxHp, false);
    resource(x + width - gaugeWidth - 5, L"魔力", entry.mp, entry.maxMp, true);
    if (entry.bp >= 0)
        text(x + 5, gaugeTop + 29, width - 10, L"可加属性点 " + std::to_wstring(entry.bp), kText, kBodyFont);
}

void drawDashboardCommand(const WindowInstance& window, const MercenaryPanelRect& row,
    std::wstring_view command, bool selected, bool hovered)
{
    const int x = window.x + row.x, y = window.y + row.y + 3;
    const int height = row.height - 4;
    drawGuildPlate(x, y, row.width, height, selected ? kGuildFocus : hovered ? 0xFFE8C892u : kGuildPaper,
        selected ? kGuildGold : kListBorder);
    if (selected) rectangle(x + 1, y + 1, 3, height - 2, kGuildGold, 223);
    text(x + 13, y + 6, row.width - 22, trim(command), selected ? kLightText : kText);
}

void drawDashboard(WindowInstance& window, MercenaryPanelKind kind, std::wstring_view title,
    std::span<const std::wstring_view> rows, const MercenaryPanelInteraction& input,
    const MercenaryCatalogueLayout& dashboard)
{
    render::ClearTextQueueTail_456D50(4);
    nativeMenuSkin::DrawIvoryFrame(window);
    nativeMenuSkin::DrawPanelTitle(window, title);
    const bool roster = kind == MercenaryPanelKind::roster;
    const int count = roster ? std::min(4, static_cast<int>(dashboard.entries.size())) : static_cast<int>(rows.size());
    const int selected = std::clamp(input.selectedRow, 0, std::max(0, count - 1));
    const bool twoSeats = roster && dashboard.entries.size() == 2;
    const int right = roster ? (twoSeats ? 300 : 278) : 300;
    const int rightWidth = window.width - right - 34;
    nativeMenuSkin::DrawSpine(window.x + right - 14, window.y + 57, window.height - 128);
    if (roster) {
        sectionHeading(window.x + 22, window.y + 47, twoSeats ? 258 : 230, L"佣兵名单");
        for (int row = 0; row < count; ++row) {
            const auto rect = MercenaryPanelRowRect(kind, window.width, window.height, row, count, true);
            drawDashboardRow(window, rect, dashboard.entries[row], row, row == selected, row == input.hoveredRow);
        }
        if (count > 0) drawDashboardProfile(window, dashboard.entries[selected], right, 66, rightWidth, false);
        const auto occupied = std::ranges::count_if(dashboard.entries, [](const auto& entry) { return entry.graphic > 0; });
        text(window.x + 22, window.y + window.height - 88, 230,
            L"已招募 " + std::to_wstring(occupied) + L" / " + std::to_wstring(count), kText, kBodyFont);
    } else {
        if (!dashboard.entries.empty()) drawDashboardProfile(window, dashboard.entries[0], 22, 66, 248, true);
        sectionHeading(window.x + right, window.y + 47, rightWidth, L"佣兵指令");
        for (int row = 0; row < count; ++row) {
            const auto rect = MercenaryPanelRowRect(kind, window.width, window.height, row, count, true);
            if (rect.width > 0)
                drawDashboardCommand(window, rect, rows[row], row == selected, row == input.hoveredRow);
        }
        if (count > 0) {
            const int top = window.y + window.height - 132;
            drawGuildPlate(window.x + right, top, rightWidth, 56, kGuildInk, kListBorder);
            int lineY = top + 13;
            for (const auto& line : render::Font::split(commandDescription(trim(rows[selected])), kBodyFont, rightWidth - 20)) {
                if (lineY + 12 > top + 50) break;
                text(window.x + right + 10, lineY, rightWidth - 20, line, kLightText, kBodyFont);
                lineY += 16;
            }
        }
    }
    const auto primary = MercenaryPanelPrimaryRect(kind, window.width, window.height, true);
    const auto back = MercenaryPanelBackRect(kind, window.width, window.height, true);
    const auto* entry = dashboard.entries.empty() ? nullptr : &dashboard.entries[roster ? selected : 0];
    const bool vacant = roster && entry && entry->graphic <= 0;
    const bool stored = roster && entry && entry->state == 3;
    const auto label = roster ? (vacant ? L"招募" : stored ? L"召回" : L"管理") : L"确定";
    panelButton(window, primary, label, input.primaryHovered, input.primaryPressed,
        count > 0 && (!entry || entry->state != 4));
    panelButton(window, back, roster ? L"关闭" : L"返回", input.backHovered, input.backPressed);
    if (roster && dashboard.recallAll) {
        const auto recall = MercenaryPanelRecallAllRect(kind, window.width, window.height);
        panelButton(window, recall, twoSeats ? L"档案与召回" : L"全部召回", input.recallHovered, input.recallPressed);
    }
    centered(window.x + 22, window.y + window.height - 30, window.width - 56,
        roster ? (dashboard.recallAll ? (twoSeats ? L"↑ ↓ 选择   A 确定   X 档案与召回   B 关闭" :
            L"↑ ↓ 选择   A 确定   X 全部召回   B 关闭") : L"↑ ↓ 选择   A 确定   B 关闭") :
        L"↑ ↓ 选择   A 确定   B 返回", kText, nativeMenuSkin::PanelCompactFont);
    nativeMenuSkin::DrawClose(window, 2, 225);
    render::ClearTextQueueTail_456D50(4);
}

void drawWorkbenchIcon(int x, int y, int size, wchar_t page, const MercenaryWorkbenchEntry& entry)
{
    bool drawn = false;
    if (page == L'X' && entry.icon >= 100000) {
        const auto index = resource::animation::GetIndex_45B400(entry.icon - 100000);
        const resource::animation::detail::ActionEntry* animation = nullptr;
        if (index >= 0 && resource::animation::ResolveAnimationAction(index, 5, 0, animation)
            && animation && animation->frameCount && animation->frames) {
            const auto frame = animation->frames[0].graphicIndex;
            const auto* info = resource::gGraphicInfo.Find(frame);
            if (info && info->w > 0 && info->h > 0) {
                const int extent = std::max(info->w, info->h);
                const int width = std::max(1, size * info->w / extent);
                const int height = std::max(1, size * info->h / extent);
                drawn = render::DrawGraphicImage(frame, x + (size - width) / 2, y + (size - height) / 2,
                    width, height, 224) >= 0;
            }
        }
    } else if (entry.icon > 0 && (page == L'I' || page == L'X')) {
        int graphicIndex = 0;
        resource::GetGraphicMapNoIndex(entry.icon, &graphicIndex);
        if (graphicIndex > 0) drawn = render::DrawGraphicImage(graphicIndex, x, y, size, size, 224) >= 0;
    } else if (entry.icon > 0 && page == L'A') {
        drawn = render::DrawArcaneCrystalIcon(entry.icon, x, y, size, 224, 0xFFFFFFFFu, true) >= 0;
    }
    if (drawn) return;
    // Use the native battle sheet's actual 18/32 px badges for generic actions.
    const auto name = entry.name;
    const int badge = name.starts_with(L"学习") ? 5 : name.starts_with(L"提升") ? 9 :
        name.starts_with(L"修复") ? 4 : name.starts_with(L"拆卸") ? 3 :
        name.starts_with(L"制作") ? 2 : name.starts_with(L"开放") ? 6 :
        name.starts_with(L"升级") ? 9 : name.starts_with(L"刷新") ? 5 :
        name.find(L"宠物") != name.npos ? 8 : name.find(L"装备") != name.npos ? 4 :
        name.find(L"物品") != name.npos ? 2 : page == L'A' ? 7 : page == L'G' ? 1 : 5;
    const int diameter = size >= 32 ? 32 : 18;
    const int top = diameter == 18 ? 32 : 0;
    const auto offset = (size - diameter) / 2;
    const render::PngRectangle icon{badge * diameter, top, (badge + 1) * diameter, top + diameter};
    render::DrawPngImage(L"effects/arcane-ui/battle-icons.png", &icon,
        x + offset, y + offset, diameter, diameter, 0xFFFFFFFFu, 224);
}

constexpr int kNativeFont = 13;
constexpr int kNativeSmall = nativeMenuSkin::PanelCompactFont;
constexpr std::uint32_t kPaper = 0xFFF7EED9u;
constexpr std::uint32_t kTrim = 0xFFA9905Cu;
void nativeButton(const WindowInstance& window, MercenaryPanelRect rect, std::wstring_view label,
    bool hover, bool down, bool enabled = true)
{
    panelButton(window, rect, label, hover, down, enabled);
}

void nativeMeter(int x, int y, int width, int kind, const MercenaryDialogLayout& panel)
{
    constexpr std::array<std::wstring_view, 3> names{L"生命", L"魔力", L"经验"};
    constexpr std::array<std::uint32_t, 3> colors{0xFFBD5241u, 0xFF306BB0u, 0xFFD29826u};
    const int current = panel.resources[kind * 2], maximum = panel.resources[kind * 2 + 1];
    if (current < 0) return;
    // Draw the HP, MP and experience jewels at the party strip's original pixel size.
    const int sourceY = 23 + kind * 20;
    const render::PngRectangle jewel{67, sourceY, 79, sourceY + 12};
    render::DrawPngImage(L"effects/arcane-ui/battle-party-rows.png", &jewel,
        x, y + 1, 12, 12, 0xFFFFFFFFu, 224);
    text(x + 16, y, 33, names[kind], kStrongText, kNativeFont);
    std::wstring value = std::to_wstring(current);
    if (maximum > 0) value += L"/" + std::to_wstring(maximum);
    else if (kind == 2 && maximum < 0 && panel.level >= 999) value += L"  满级";
    const int valueFont = render::TextMeasure(value, kNativeFont) <= width - 49 ? kNativeFont : kNativeSmall;
    const int offset = std::max(49, width - render::TextMeasure(value, valueFont));
    text(x + offset, y, width - offset, value, kText, valueFont);
    if (maximum <= 0) return;
    drawGuildPlate(x, y + 16, width, 6, 0xFF766453u, 0xFFBDA878u);
    const int filled = static_cast<int>(std::int64_t(width - 2) * std::min(current, maximum) / maximum);
    rectangle(x + 1, y + 17, filled, 4, colors[kind], 223);
    rectangle(x + 1, y + 17, filled, 1, 0x80FFFFFFu, 224);
    for (int stop = 1; stop < 4; ++stop) {
        const int tick = x + width * stop / 4;
        rectangle(tick, y + 17, 1, 4, 0x80512D12u, 224);
        rectangle(tick + 1, y + 17, 1, 4, 0x54FFFFFFu, 224);
    }
}

void nativePortrait(const MercenaryDialogLayout& panel, int x, int y, int width, int height)
{
    MercenaryVisualEntry entry;
    entry.graphic = panel.graphic;
    drawGuildScene(x, y, width, height);
    for (int left : {x + 2, x + width - 11}) for (int top : {y + 2, y + height - 11}) {
        rectangle(left, top == y + 2 ? top : top + 8, 9, 1, kGuildGold, 223);
        rectangle(left == x + 2 ? left : left + 8, top, 1, 9, kGuildGold, 223);
    }
    drawPlayerPreview(entry, x + 2, y + 3, width - 4, height - 9, 5);
}

void statHeading(int x, int y, int width, std::wstring_view title)
{
    nativeMenuSkin::DrawNameplate(x, y, width, title, 4, 4);
}

void drawNativeStatDetails(const WindowInstance& w, const MercenaryDialogLayout& panel)
{
    const auto& stats = panel.statValues;
    const bool pet = panel.workbenchPage == L'T';
    const auto x = w.x, y = w.y;
    // Match the player/pet details window. Zero is a real value. An older server
    // can omit a field, in which case we must not invent a combat stat.
    const auto field = [&](int left, int top, int width, std::wstring_view label,
        const std::optional<int>& value, int font = kBodyFont) {
        const auto number = value ? std::to_wstring(*value) : std::wstring(L"—");
        const int digits = render::TextMeasure(number, font);
        const int nameWidth = render::TextMeasure(label, font);
        const int face = digits + nameWidth + 3 <= width ? font : kNativeSmall;
        const int anchor = width - render::TextMeasure(number, face);
        text(x + left, y + top, anchor - 2, label, kTitleText, face);
        text(x + left + anchor, y + top, width - anchor + 1, number, kText, face);
    };
    const auto section = [&](int left, int top, int width, int height, std::wstring_view title) {
        nativeMenuSkin::DrawIvoryPane(x + left, y + top, width, height);
        statHeading(x + left + 3, y + top + 2, width - 6, title);
    };
    constexpr std::array<std::wstring_view, 10> ailments{
        L"中毒", L"昏睡", L"石化", L"混乱", L"冻结", L"气绝", L"封技", L"封魔", L"即死", L"弱化"};
    section(574, 71, 172, 221, L"抵抗值");
    nativeMenuSkin::DrawSpine(x + 660, y + 104, 179);
    for (int row = 0; row < 5; ++row) {
        const int top = 112 + row * 37;
        for (int col = 0; col < 2; ++col) {
            const auto index = row * 2 + col;
            if (row) nativeMenuSkin::DrawDivider(x + 583 + col * 83, y + top - 11, 71);
            field(584 + col * 82, top, 70, ailments[index], stats.resistances[index]);
        }
    }

    const int battleWidth = pet ? 310 : 264;
    const int modifiers = 22 + battleWidth + 8;
    const int column = pet ? 199 : 145;
    const int health = modifiers + column + 8;
    const int production = health + column + 8;
    constexpr int detailTop = 299, detailHeight = 122, firstRow = detailTop + 33, pitch = 22;
    nativeMenuSkin::DrawDivider(x + 25, y + 295, 718);
    section(22, detailTop, battleWidth, detailHeight, L"战斗数值");
    section(modifiers, detailTop, column, detailHeight, L"修正值");
    section(health, detailTop, pet ? 746 - health : column, detailHeight, pet ? L"宠物状态" : L"人物状态");
    if (!pet) section(production, detailTop, 746 - production, detailHeight, L"生产能力");
    const auto half = battleWidth / 2;
    nativeMenuSkin::DrawSpine(x + 22 + half, y + firstRow, 82);
    const auto stat = [&](int left, int width, int row, std::wstring_view name, const std::optional<int>& n) {
        const bool craft = !pet && left == production;
        const int top = craft ? firstRow + 4 + row * 29 : firstRow + row * pitch;
        if (row) nativeMenuSkin::DrawDivider(x + left + 9, y + top - (craft ? 7 : 4), width - 18);
        field(left + 13, top, width - 26, name, n);
    };
    stat(22, half, 0, L"攻击", stats.attack);
    stat(22, half, 1, L"防御", stats.defense);
    stat(22, half, 2, L"敏捷", stats.agility);
    stat(22, half, 3, L"精神", stats.spirit);
    stat(22 + half, half, 0, L"魔攻", stats.magicAttack);
    stat(22 + half, half, 1, L"魔防", stats.magicDefense);
    stat(22 + half, half, 2, L"移动", stats.movement);
    stat(22 + half, half, 3, L"射程", stats.range);
    stat(modifiers, column, 0, L"必杀", stats.critical);
    stat(modifiers, column, 1, L"反击", stats.counter);
    stat(modifiers, column, 2, L"命中", stats.accuracy);
    stat(modifiers, column, 3, L"闪躲", stats.dodge);
    const int statusWidth = pet ? 746 - health : column;
    stat(health, statusWidth, 0, L"等级", panel.level);
    stat(health, statusWidth, 1, L"回复", stats.recovery);
    stat(health, statusWidth, 2, pet ? L"忠诚" : L"魅力", pet ? stats.loyalty : stats.charisma);
    stat(health, statusWidth, 3, L"受伤度", stats.injury);
    if (!pet) {
        stat(production, 746 - production, 0, L"耐力", stats.endurance);
        stat(production, 746 - production, 1, L"灵巧", stats.dexterity);
        stat(production, 746 - production, 2, L"智力", stats.intelligence);
    }
}

void nativeStatPage(const WindowInstance& w, const MercenaryDialogLayout& panel,
    const MercenaryPanelInteraction& input)
{
    const auto x = w.x, y = w.y;
    const int spent = std::accumulate(input.draft.begin(), input.draft.end(), 0);
    const int remaining = panel.points - spent;
    nativeMenuSkin::DrawIvoryPane(x + 22, y + 71, 220, 221);
    nativeMenuSkin::DrawIvoryPane(x + 250, y + 71, 316, 221);
    nativeMenuSkin::DrawSpine(x + 246, y + 78, 207);
    nativePortrait(panel, x + 29, y + 78, 206, 97);
    statHeading(x + 29, y + 177, 206, std::wstring(panel.subject) + L"   Lv." + std::to_wstring(panel.level));
    for (int i = 0; i < 3; ++i) nativeMeter(x + 37, y + 208 + i * 27, 190, i, panel);
    statHeading(x + 253, y + 73, 310, L"基本数值");
    text(x + 266, y + 103, 100, L"剩余点数", kText, kNativeSmall);
    centered(x + 357, y + 103, 68, std::to_wstring(remaining), kStrongText, kNativeFont);
    centered(x + 440, y + 103, 116, L"本次加点", kText, kNativeSmall);
    nativeMenuSkin::DrawDivider(x + 261, y + 118, 294);
    bool canAdd = false;
    for (int i = 0; i < 5; ++i) {
        const auto rect = MercenaryNativeControl(panel, i);
        const auto& entry = panel.workbenchEntries[i];
        const int rowY = y + rect.y;
        if (i > 0) nativeMenuSkin::DrawDivider(x + 261, rowY - 2, 294);
        if (input.selectedRow == i || input.hoveredRow == i)
            drawGuildPlate(x + rect.x - 3, rowY, rect.width + 6, rect.height,
                input.hoveredRow == i ? 0xFFFFEFBEu : 0xFFF4DEABu, kTrim);
        rectangle(x + 431, rowY + 7, 1, 17, 0xFFCFB98Au, 223);
        rectangle(x + 432, rowY + 7, 1, 17, nativeMenuSkin::IvoryGlint, 223);
        constexpr std::array badges{4, 0, 6, 3, 2};
        const int sourceX = badges[i] * 18;
        const render::PngRectangle icon{sourceX, 32, sourceX + 18, 50};
        render::DrawPngImage(L"effects/arcane-ui/battle-icons.png", &icon,
            x + 270, rowY + 6, 18, 18, 0xFFFFFFFFu, 224);
        text(x + 298, rowY + 7, 48, entry.name, kText, kBodyFont);
        centered(x + 349, rowY + 7, 81, entry.value, kText, kBodyFont);
        centered(x + 471, rowY + 8, 55, input.draft[i] ? L"+" + std::to_wstring(input.draft[i]) : L"0",
            input.draft[i] ? static_cast<std::int8_t>(nativeMenuSkin::NoTextShadow | 19) : kText, kNativeFont);
        const bool canAddPoint = remaining > 0 && input.draft[i] < std::min(9999, panel.pointLimits[i]);
        canAdd |= canAddPoint;
        for (const int change : {-1, 1}) {
            if (change < 0 ? !input.draft[i] : !canAddPoint) continue;
            const auto button = MercenaryNativeAdjust(i, change);
            const bool hover = input.hoveredRow == i && input.pointerX >= x + button.x &&
                input.pointerX < x + button.x + button.width && input.pointerY >= y + button.y &&
                input.pointerY < y + button.y + button.height;
            nativeButton(w, button, change > 0 ? L"＋" : L"－", hover, hover && input.held);
        }
    }
    drawNativeStatDetails(w, panel);
    nativeMenuSkin::DrawDivider(x + 24, y + 425, w.width - 58);
    nativeButton(w, MercenaryNativePrimary(panel), L"确定", input.primaryHovered, input.primaryPressed, spent > 0);
    const auto notice = !panel.notice.empty() && !spent ? panel.notice :
        panel.points == 0 ? L"没有可分配的升级点。" : spent ? L"确定后分配，取消可撤销本次调整。" : L"选择属性后调整点数。";
    centered(x + 111, y + 435, 511, notice, kText, kBodyFont);
    std::wstring keys = L"↑↓ 选择";
    if (spent > 0) keys += L"   ← 减点";
    if (canAdd) keys += L"   → 加点";
    keys += spent > 0 ? L"   A 确定   B 取消" : L"   X 切换对象   Y 技能   LB/RB 行装   B 返回";
    centered(x + 21, y + 460, w.width - 54, keys, kText, kNativeSmall);
}

void nativeItemTooltip(const WindowInstance& w, const MercenaryDialogLayout& panel,
    const MercenaryPanelInteraction& input, int row)
{
    const auto& entry = panel.workbenchEntries[row];
    if (entry.icon <= 0) return;
    const auto cell = MercenaryNativeControl(panel, row);
    const int pointerX = input.gamepad ? w.x + cell.x + 24 : input.pointerX;
    const int pointerY = input.gamepad ? w.y + cell.y + 24 : input.pointerY;
    const int anchorX = pointerX >= 230 ? pointerX - 230 : pointerX + 26;
    const int anchorY = pointerY >= 174 ? pointerY - 174 : pointerY + 26;
    const int x = std::clamp(anchorX, 0, std::max(0, render::GetRendererLogicalWidth() - 216));
    const int y = std::clamp(anchorY, 0, std::max(0, render::GetRendererLogicalHeight() - 149));
    render::GraphicDescriptor16 descriptor{};
    descriptor.color = 0xFFFFFFFFu;
    descriptor.mixFlags = render::GraphicMixFlag_OriginalPalette;
    render::ClearTextQueueTail_456D50(5);
    const auto line = [&](int top, std::wstring_view value, int color, int font) {
        const std::array<std::int32_t, 4> clip{x + 9, top, x + 207, top + 18};
        render::DrawText2_456670(static_cast<std::int16_t>(x + 11), static_cast<std::int16_t>(top),
            5, static_cast<std::int8_t>(font), static_cast<std::int8_t>(color), value, 0, &clip);
    };
    line(y + 10, entry.name, 0, kNativeFont);
    int top = y + 31;
    for (const auto& part : render::Font::split(entry.detail, kNativeSmall, 191)) {
        if (top > y + 105) break;
        line(top, part, 0, kNativeSmall);
        top += 15;
    }
    if (!entry.value.empty()) line(y + 124, L"数量  " + std::wstring(entry.value), 5, kNativeSmall);
    render::DrawGraphic3_520970(x, y, 230, 244317, 0, 1, 0, &descriptor);
}

void appendMercenaryPageHints(std::wstring& keys, const MercenaryDialogLayout& panel)
{
    if (panel.previousRow >= 0) keys += L"   LB 上页";
    if (panel.nextRow >= 0) keys += L"   RB 下页";
}

void nativeInventory(const WindowInstance& w, const MercenaryDialogLayout& panel,
    const MercenaryPanelInteraction& input)
{
    constexpr std::array<std::wstring_view, 8> roleLabels{
        L"头部", L"防具", L"武器", L"副手", L"足部", L"饰品1", L"饰品2", L"水晶"};
    constexpr std::array<std::wstring_view, 5> petLabels{L"晶石", L"防具", L"项圈", L"饰品1", L"饰品2"};
    const bool moving = panel.workbenchPage == L'M';
    const bool owner = panel.workbenchPage == L'O';
    const bool pet = panel.workbenchPage == L'E';
    const int x = w.x, y = w.y;
    nativeMenuSkin::DrawIvoryPane(x + 22, y + 90, 247, 216);
    nativeMenuSkin::DrawIvoryPane(x + 297, y + 90, 274, 216);
    nativeMenuSkin::DrawSpine(x + 283, y + 72, 230);
    nativeMenuSkin::DrawNameplate(x + 23, y + 69, 245, std::wstring(panel.subject) + L"   Lv." + std::to_wstring(panel.level));
    const bool paged = panel.previousRow >= 0 || panel.nextRow >= 0;
    nativeMenuSkin::DrawNameplate(x + 298, y + 69, paged ? 135 : 272,
        owner ? L"主人背包" : moving ? L"移动目标" : L"佣兵背包");
    if (panel.EquipmentCount()) {
        nativePortrait(panel, x + 91, y + (pet ? 100 : 150), 108, pet ? 140 : 95);
        nativeMeter(x + 36, y + 250, 157, 0, panel);
        nativeMeter(x + 36, y + 276, 157, 1, panel);
    } else {
        nativePortrait(panel, x + 29, y + 98, 233, 139);
        if (owner) {
            nativeMeter(x + 39, y + 249, 212, 0, panel);
            nativeMeter(x + 39, y + 275, 212, 1, panel);
        } else centered(x + 25, y + 259, 241, L"选择空格放入物品", kText, kNativeFont);
    }
    render::GraphicDescriptor16 paint{};
    paint.color = 0xFFFFFFFFu;
    paint.mixFlags = render::GraphicMixFlag_OriginalPalette;
    std::int32_t graphic = 0;
    resource::GetGraphicMapNoIndex(244290, &graphic);
    const auto* info = resource::gGraphicInfo.Find(graphic);
    for (int row = 0; row < panel.SlotCount(); ++row) {
        const auto cell = MercenaryNativeControl(panel, row);
        const auto& item = panel.workbenchEntries[row];
        const int left = x + cell.x, top = y + cell.y;
        const bool closed = item.name == L"未开放";
        drawGuildPlate(left, top, 48, 48, closed ? 0xFFC3BAA1u : 0xFFFEF8E8u, 0xFFBCAB81u);
        if (!closed) {
            // Use the same 48 px ivory socket as the first native inventory cell.
            if (info) {
                auto slot = paint;
                slot.clipMode = 1;
                slot.sourceX = 15;
                slot.sourceY = 49;
                slot.sourceWidth = slot.sourceHeight = 48;
                render::DrawGraphic2_521DD0(left - info->x, top - info->y, 223, graphic, 0, 0, &slot);
            }
            if (item.icon > 0) {
                render::DrawGraphic(left + 24, top + 24, 224, item.icon, 0, &paint);
                if (!item.value.empty() && item.value != L"1")
                    render::DrawText_456780(static_cast<std::int16_t>(left + 44 - render::TextMeasure(item.value, 4)),
                        static_cast<std::int16_t>(top + 31), 4, 4, 1, item.value, 0, 0);
            } else if (row >= 20) {
                const auto name = pet ? petLabels[row - 20] : roleLabels[row - 20];
                centered(left, top + 17, 48, name, kTitleText, kNativeFont);
            }
        }
        if (row == input.selectedRow || row == input.hoveredRow) {
            const auto tint = row == input.hoveredRow ? 0xFF00FF00u : 0xFF00FFFFu;
            outline(left - 1, top - 1, 50, 50, tint, 225);
            outline(left, top, 48, 48, tint, 225);
        }
    }
    const int selected = input.selectedRow;
    const bool gear = selected >= 20 && selected < panel.SlotCount();
    const auto caption = moving ? L"移到此处" : gear ? L"卸下" : L"物品操作";
    nativeButton(w, MercenaryNativePrimary(panel), caption, input.primaryHovered,
        input.primaryPressed, selected < panel.SlotCount() && MercenaryNativeEnabled(panel, selected));
    const int inspected = input.hoveredRow >= 0 ? input.hoveredRow : selected;
    const auto& entry = panel.workbenchEntries[inspected];
    const auto description = inspected >= panel.SlotCount() ? panel.labels[inspected] :
        entry.icon > 0 ? entry.name : inspected >= 20 ?
        (pet ? petLabels[inspected - 20] : roleLabels[inspected - 20]) : entry.name;
    centered(x + 21, y + 315, 550, description, kStrongText, kNativeFont);
    nativeMenuSkin::DrawOrnament(x + 296, y + 321, 268, description, kNativeFont);
    centered(x + 113, y + 350, 338, panel.notice, kText, kNativeFont);
    std::wstring keys = moving ? L"方向键 选择空格   A 移动   B 返回" :
        L"方向键 选格   A 操作   B 返回   X 切换背包   Y 更换对象";
    appendMercenaryPageHints(keys, panel);
    centered(x + 21, y + 378, 546, keys, kText, kNativeSmall);
    if ((input.hoveredRow >= 0 || input.gamepad) && inspected < panel.SlotCount())
        nativeItemTooltip(w, panel, input, inspected);
}

void drawNativeWorkbench(WindowInstance& window, const MercenaryDialogLayout& panel,
    const MercenaryPanelInteraction& input)
{
    render::ClearTextQueueTail_456D50(4);
    nativeMenuSkin::DrawIvoryFrame(window);
    const auto title = panel.IsStatPanel() ?
        (panel.workbenchPage == L'S' ? std::wstring_view(L"佣兵加点") : std::wstring_view(L"宠物加点")) : panel.title;
    nativeMenuSkin::DrawPanelTitle(window, title);
    if (!panel.IsListPanel()) nativeMenuSkin::DrawDivider(window.x + 23, window.y + 65, window.width - 57);
    const int firstButton = panel.IsListPanel() ? 0 : panel.IsStatPanel() ? 5 : panel.SlotCount();
    for (int row = firstButton; row < panel.count; ++row) {
        const auto rect = MercenaryNativeControl(panel, row);
        const bool hover = input.hoveredRow == row;
        const bool focused = input.gamepad && input.selectedRow == row;
        std::wstring_view caption = panel.labels[row];
        if (row == panel.backRow && panel.IsStatPanel() &&
            std::ranges::any_of(input.draft, [](int n){return n != 0;})) caption = L"取消";
        if (panel.IsListPanel()) {
            const bool active = row == (input.hoveredRow >= 0 ? input.hoveredRow : input.selectedRow);
            const int x = window.x + rect.x, y = window.y + rect.y;
            if (active) {
                drawGuildPlate(x, y, rect.width, rect.height, kGuildFocus, kGuildGold);
                rectangle(x + 2, y + 2, 2, rect.height - 4, kGuildGold, 224);
                rectangle(x + rect.width - 4, y + 2, 2, rect.height - 4, kGuildGold, 224);
            } else {
                drawGuildPlate(x, y, rect.width, rect.height, kPaper, kTrim);
                rectangle(x + 1, y + 1, rect.width - 2, 1, nativeMenuSkin::IvoryGlint, 223);
            }
            centered(x + 3, y + 6, rect.width - 6, caption, active ? kLightText : kText, kNativeFont);
        } else {
            const bool locked = panel.IsStatPanel() && row != panel.backRow &&
                std::ranges::any_of(input.draft, [](int n){return n != 0;});
            nativeButton(window, rect, caption, hover || focused, hover && input.held, !locked);
        }
    }
    if (panel.IsListPanel()) {
        const int top = window.y + 54 + panel.count * 32;
        nativeMenuSkin::DrawDivider(window.x + 32, top - 5, 261);
        if (panel.workbenchPage == L'P') {
            const int row = input.hoveredRow >= 0 ? input.hoveredRow : input.selectedRow;
            MercenaryVisualEntry preview;
            preview.graphic = row == panel.backRow ? panel.graphic : panel.workbenchEntries[row].icon;
            const int height = std::min(105, window.height - (top - window.y) - 42);
            if (height > 65) {
                drawGuildScene(window.x + 32, top, 262, height);
                drawPlayerPreview(preview, window.x + 33, top + 2, 260, height - 9, 5);
            }
        } else {
            const auto& item = panel.workbenchEntries[0];
            const bool showIcon = item.icon > 0 && top + 50 <= window.y + window.height - 55;
            const int labelX = window.x + (showIcon ? 90 : 32);
            const int detailWidth = showIcon ? 205 : 262;
            if (showIcon) {
                nativeMenuSkin::DrawIvoryPane(window.x + 31, top, 50, 50);
                drawWorkbenchIcon(window.x + 36, top + 5, 40, L'I', item);
            }
            int dy = top + 5;
            for (const auto& part : render::Font::split(item.detail, kNativeSmall, detailWidth)) {
                if (dy + 15 > window.y + window.height - 56) break;
                text(labelX, dy, detailWidth, part, kText, kNativeSmall);
                dy += 16;
            }
        }
        centered(window.x + 23, window.y + window.height - 53, 280, panel.notice, kText, kNativeSmall);
        centered(window.x + 23, window.y + window.height - 32, 280, L"↑↓ 选择    A 确定    B 返回", kText, kNativeSmall);
    } else if (panel.IsStatPanel()) {
        nativeStatPage(window, panel, input);
    } else {
        nativeInventory(window, panel, input);
    }
    nativeMenuSkin::DrawClose(window, 2, 225);
    render::ClearTextQueueTail_456D50(4);
}

void drawWorkbench(WindowInstance& window, std::wstring_view title,
    std::span<const std::wstring_view> rows, const MercenaryPanelInteraction& input,
    const MercenaryDialogLayout& data)
{
    if (data.nativePanel) {
        drawNativeWorkbench(window, data, input);
        return;
    }
    if (rows.empty() || rows.size() > data.workbenchEntries.size() ||
        window.width < 680 || window.height < 420) return;
    render::ClearTextQueueTail_456D50(4);
    nativeMenuSkin::DrawIvoryFrame(window);
    constexpr std::wstring_view overviewPrefix = L"佣兵星盘 · ";
    std::array<std::wstring_view, 7> fragments{};
    bool overview = data.workbenchPage == L'A' && title.starts_with(overviewPrefix);
    if (overview) {
        auto tail = title.substr(overviewPrefix.size());
        for (int i = 0; i < 7; ++i) {
            const auto end = tail.find(L'/');
            const auto amount = tail.substr(0, end);
            if (amount.empty() || amount.find_first_not_of(L"0123456789") != amount.npos ||
                ((end == tail.npos) != (i == 6))) { overview = false; break; }
            fragments[i] = amount;
            if (end != tail.npos) tail.remove_prefix(end + 1);
        }
    }
    nativeMenuSkin::DrawPanelTitle(window, overview ? L"佣兵星盘" : title);
    const int left = window.x + 22, right = window.x + 362;
    const int rightWidth = window.width - 396;
    const int top = window.y;
    nativeMenuSkin::DrawSpine(right - 10, top + 49, window.height - 128);
    sectionHeading(left, top + 47, 320, data.workbenchPage == L'A' ? L"星盘操作" :
        data.workbenchPage == L'G' ? L"技能培养" : data.workbenchPage == L'X' ? L"物品与宠物交换" : L"操作列表");
    sectionHeading(right, top + 47, rightWidth, data.workbenchPage == L'S' || data.workbenchPage == L'P' ?
        L"培养对象" : L"佣兵资料");
    const int selected = std::clamp(input.selectedRow, 0, static_cast<int>(rows.size()) - 1);
    for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
        const auto rect = MercenaryPanelRowRect(MercenaryPanelKind::workbench,
            window.width, window.height, row, static_cast<int>(rows.size()));
        const int x = window.x + rect.x, y = window.y + rect.y;
        const bool active = row == selected;
        const auto& entry = data.workbenchEntries[row];
        drawGuildPlate(x, y, rect.width, rect.height - 2,
            active ? kGuildFocus : row == input.hoveredRow ? 0xFFE8C892u :
            row % 2 ? 0xFFEAD6AEu : kGuildPaper, active ? kGuildGold : kListBorder);
        if (active) rectangle(x + 1, y + 1, 3, rect.height - 4, kGuildGold, 223);
        const bool navigation = row == data.backRow || row == data.previousRow || row == data.nextRow;
        if (!navigation) drawWorkbenchIcon(x + 7, y + 3, 27, data.workbenchPage, entry);
        const int labelX = navigation ? x + 12 : x + 38;
        const auto foreground = active ? kLightText : kText;
        auto label = entry.name.empty() ? rows[row] : entry.name;
        auto value = entry.value;
        if (value.empty() && !navigation) {
            const auto split = label.find(L" · ");
            if (split != label.npos) {
                value = label.substr(split + 3);
                label = label.substr(0, split);
            }
        }
        const int valueWidth = value.empty() ? 0 :
            std::min(177, render::TextMeasure(value, kNativeSmall) + 4);
        const int room = x + rect.width - valueWidth - labelX - 9;
        const int face = render::TextMeasure(label, kBodyFont) <= room ? kBodyFont : kNativeSmall;
        text(labelX, y + (face == kBodyFont ? 8 : 10), room, label, foreground, face);
        if (valueWidth) text(x + rect.width - valueWidth - 7, y + 10, valueWidth, value, foreground, kNativeSmall);
    }
    const auto& entry = data.workbenchEntries[selected];
    const int sceneY = top + 72;
    drawGuildScene(right, sceneY, rightWidth, 80);
    MercenaryVisualEntry profile;
    profile.graphic = data.graphic;
    if (data.graphic > 0) drawPlayerPreview(profile, right + 8, sceneY + 3, rightWidth - 16, 72, 5);
    if ((data.workbenchPage == L'I' || data.workbenchPage == L'A') && entry.icon > 0) {
        drawGuildPlate(right + rightWidth - 59, sceneY + 11, 49, 49, kGuildInk, kGuildGold, 223);
        drawWorkbenchIcon(right + rightWidth - 55, sceneY + 15, 41, data.workbenchPage, entry);
    }
    const int identityY = top + 154;
    drawGuildPlate(right, identityY, rightWidth, 47, kGuildInk, kListBorder);
    text(right + 10, identityY + 5, rightWidth - 20, data.subject.empty() ? title : data.subject, kLightText);
    std::wstring stats;
    if (data.level >= 0) stats = L"等级 " + std::to_wstring(data.level);
    if (data.workbenchPage == L'S' && data.points >= 0) {
        if (!stats.empty()) stats += L"  ·  ";
        stats += L"剩余点数 " + std::to_wstring(data.points);
    }
    text(right + 10, identityY + 26, rightWidth - 20, stats, kLightText, kBodyFont);
    text(right + 3, top + 205, rightWidth - 6, data.summary, kText, kBodyFont);
    const int detailY = top + (data.summary.empty() ? 211 : 229);
    const int detailHeight = window.height - (detailY - top) - (data.workbenchPage == L'X' ? 148 : 107);
    nativeMenuSkin::DrawIvoryPane(right, detailY, rightWidth, detailHeight);
    const auto detailTitle = entry.name.empty() ? rows[selected] : entry.name;
    if (overview) {
        nativeMenuSkin::DrawNameplate(right + 3, detailY + 2, rightWidth - 6, L"持有碎片");
        constexpr std::array<std::wstring_view, 7> schools{L"地",L"水",L"火",L"风",L"时",L"空",L"幻"};
        for (int school = 0; school < 7; ++school) {
            const int itemX = right + 10 + school % 4 * 87 + (school >= 4 ? 43 : 0);
            const int itemY = detailY + 31 + school / 4 * 34;
            drawGuildPlate(itemX, itemY, 82, 29, kGuildPaper, 0xFFC0A778u);
            if (render::DrawArcaneFragmentIcon(school, itemX + 4, itemY + 3, 23, 224, 0xFFFFFFFFu, true) < 0)
                text(itemX + 6, itemY + 6, 20, schools[school], kText, kBodyFont);
            const int countWidth = render::TextMeasure(fragments[school], kNativeFont);
            text(itemX + std::max(28, 76 - countWidth), itemY + 8, 49, fragments[school], kText, kNativeFont);
        }
        nativeMenuSkin::DrawDivider(right + 13, detailY + 104, rightWidth - 26);
        centered(right + 12, detailY + 113, rightWidth - 24, detailTitle, kTitleText, kBodyFont);
    } else {
        const auto split = detailTitle.find(L" · ");
        const auto heading = detailTitle.substr(0, split);
        text(right + 12, detailY + 9, rightWidth - 24, heading, kTitleText, kTitleFont);
        nativeMenuSkin::DrawDivider(right + 12, detailY + 31, rightWidth - 24);
        const auto description = !entry.detail.empty() ? entry.detail :
            split != detailTitle.npos ? detailTitle.substr(split + 3) :
            detailTitle == L"学习技能" ? std::wstring_view(L"查看可学习的技能、教学费用和职业上限。") :
            detailTitle == L"提升技能" ? std::wstring_view(L"查看已学技能、当前经验和可提升的等级。") : std::wstring_view{};
        if (data.workbenchPage == L'X' && selected >= 2 && rows.size() == 4
            && (title == L"确认双方互换" || title == L"确认单向给予")) {
            for (int i = 0; i < 2; ++i) {
                const auto& item = data.workbenchEntries[i];
                const auto position = item.detail.substr(0, item.detail.find(L" · "));
                const auto line = std::wstring(i ? L"佣兵  " : L"主人  ") + std::wstring(position) +
                    L"    " + std::wstring(item.value);
                text(right + 12, detailY + 41 + i * 23, rightWidth - 24, line, kText, kNativeFont);
            }
        } else paragraph(right + 12, detailY + 41, rightWidth - 24, detailY + detailHeight - 6, description, kText);
    }
    const int noticeY = detailY + detailHeight + 4;
    const int noticeHeight = std::max(0, window.height - 72 - (noticeY - top));
    if (noticeHeight > 0 && !data.notice.empty()) {
        drawGuildPlate(right, noticeY, rightWidth, noticeHeight, kGuildInk, kListBorder);
        paragraph(right + 10, noticeY + 3, rightWidth - 20, noticeY + noticeHeight - 2, data.notice);
    }
    const auto primary = MercenaryPanelPrimaryRect(MercenaryPanelKind::workbench, window.width, window.height);
    const auto back = MercenaryPanelBackRect(MercenaryPanelKind::workbench, window.width, window.height);
    panelButton(window, primary, L"确定", input.primaryHovered, input.primaryPressed, data.count > 0);
    panelButton(window, back, L"返回", input.backHovered, input.backPressed);
    std::wstring keys = L"↑ ↓ 选择   A 确定   B 返回";
    appendMercenaryPageHints(keys, data);
    centered(window.x + 22, top + window.height - 30, window.width - 56, keys, kText, nativeMenuSkin::PanelCompactFont);
    nativeMenuSkin::DrawClose(window, 2, 225);
    render::ClearTextQueueTail_456D50(4);
}

} // namespace

void DrawMercenaryCarePanel(WindowInstance& window, MercenaryCareDialog care)
{
    const auto& message = window.ownerSession->UiFrame().native.dialog.message;
    const int x = window.x, y = window.y, inner = window.width - 56;
    render::ClearTextQueueTail_456D50(4);
    nativeMenuSkin::DrawIvoryFrame(window);
    const bool menu = care == MercenaryCareDialog::menu;
    nativeMenuSkin::DrawPanelTitle(window, menu ? L"佣兵整备" : L"确认治疗");
    nativeMenuSkin::DrawIvoryPane(x + 22, y + 42, inner, menu ? 65 : 163);
    if (menu) {
        const auto title = std::wstring_view(message.lines[0].text);
        const auto dot = title.find(L'·');
        const auto name = dot == title.npos ? title : trim(title.substr(dot + 1));
        nativeMenuSkin::DrawNameplate(x + 25, y + 44, inner - 6, name);
        if (message.firstSelectableLine > 1)
            centered(x + 30, y + 75, inner - 16, message.lines[1].text, kText);
        for (int i = 0; i < 2; ++i) {
            const int row = message.firstSelectableLine + i;
            const auto rect = MercenaryCareChoice(window.width, i);
            const auto& mouse = window.ownerSession->UiFrame().mouse.state;
            const bool hover = mouse && mouse->mouseX.Peek() >= x + rect.x &&
                mouse->mouseX.Peek() < x + rect.x + rect.width && mouse->mouseY.Peek() >= y + rect.y &&
                mouse->mouseY.Peek() < y + rect.y + rect.height;
            panelButton(window, rect, message.lines[row].text, hover, false);
        }
        nativeMenuSkin::DrawDivider(x + 26, y + 218, inner - 8);
        centered(x + 22, y + 233, inner, L"治疗前可查看本次费用", kTitleText, kBodyFont);
    } else {
        int top = y + 68;
        for (int row = 0; row < message.lineCount; ++row) {
            const auto line = trim(message.lines[row].text);
            if (line.empty()) continue;
            const bool fee = line.starts_with(L"治疗费用 ");
            for (const auto& part : render::Font::split(line, kBodyFont, inner - 28)) {
                centered(x + 34, top, inner - 24, part, fee ? kStrongText : kText, kBodyFont);
                top += 22;
            }
            top += 8;
        }
        for (int i = 0; i < 2; ++i) {
            const auto* button = window.FindElementById(static_cast<ElementId>(3 + i));
            if (!button) continue;
            panelButton(window, {button->x, button->y, button->width, button->height},
                i == 0 ? L"确认治疗" : L"取消", button->mouseState == WindowMouseState_Hover,
                button->mouseState == WindowMouseState_Press);
        }
    }
    centered(x + 22, y + window.height - 34, inner, menu ? L"↑↓ 选择   A 确定   B 关闭" :
        L"← → 选择   A 确定   B 取消", kText, kNativeSmall);
    nativeMenuSkin::DrawClose(window, 2, 225);
    render::ClearTextQueueTail_456D50(4);
}

MercenaryPanelKind ClassifyMercenaryPanel(
    std::wstring_view title, const std::span<const std::wstring_view> rows)
{
    title = trim(title);
    if (title == L"佣兵队伍管理" && (rows.size() == 2 || rows.size() == 4) &&
        std::all_of(rows.begin(), rows.end(), [](auto row) { return parseEntry(row).valid; })) {
        return MercenaryPanelKind::roster;
    }
    if (numberedName(title, L"见习剑士") && (rows.size() == 6 || rows.size() == 7)) {
        const std::size_t offset = kCommands.size() - rows.size();
        for (std::size_t index = 0; index < rows.size(); ++index) {
            if (trim(rows[index]) != kCommands[index + offset]) return MercenaryPanelKind::none;
        }
        return MercenaryPanelKind::management;
    }
    return MercenaryPanelKind::none;
}

MercenaryPanelRect MercenaryPanelRowRect(const MercenaryPanelKind kind,
    const int panelWidth, const int panelHeight, const int row, const int rowCount, const bool dashboard)
{
    if (row < 0 || row >= rowCount || panelWidth < 480 || panelHeight < 320) return {};
    if (kind == MercenaryPanelKind::workbench) {
        if (panelWidth < 680 || panelHeight < 420 || rowCount > 8) return {};
        return {22, 72 + row * 35, 320, 35};
    }
    if (dashboard) {
        if (panelWidth < 680 || panelHeight < 420) return {};
        if (kind == MercenaryPanelKind::roster && rowCount == 2) return {22, 70 + row * 106, 258, 100};
        if (kind == MercenaryPanelKind::roster && rowCount <= 4) return {22, 70 + row * 62, 230, 62};
        if (kind == MercenaryPanelKind::management && rowCount <= 8) {
            const int pitch = rowCount == 8 ? (panelHeight - 202) / 8 : 31;
            return {300, 66 + row * pitch, panelWidth - 334, pitch};
        }
        return {};
    }
    if (horizontal(kind, panelWidth)) {
        if (rowCount > 4 || panelHeight < 410) return {};
        const int cards = kind == MercenaryPanelKind::roster && rowCount == 2 ? 2 : 4;
        const int width = (panelWidth - 56 - (cards - 1) * 10) / cards;
        return {22 + row * (width + 10), 80, width, panelHeight - 178};
    }
    const bool roster = kind == MercenaryPanelKind::roster && (rowCount == 2 || rowCount == 4);
    const bool management = kind == MercenaryPanelKind::management && (rowCount == 6 || rowCount == 7);
    if (!roster && !management) return {};
    const int height = roster ? (rowCount == 2 ? 90 : 49) : 29;
    const MercenaryPanelRect result {kListX, kListY + row * height, layout(panelWidth, panelHeight).leftWidth, height};
    return result.y + result.height <= panelHeight - 84 ? result : MercenaryPanelRect {};
}

MercenaryPanelRect MercenaryPanelPrimaryRect(MercenaryPanelKind kind, int panelWidth, int panelHeight, bool dashboard)
{
    if (kind == MercenaryPanelKind::none || panelWidth < 480 || panelHeight < 320) return {};
    if (kind == MercenaryPanelKind::workbench || dashboard) return {panelWidth - 214, panelHeight - 62, 180, 28};
    if (horizontal(kind, panelWidth)) return {panelWidth - 238, panelHeight - 62, 204, 28};
    const auto box = layout(panelWidth, panelHeight);
    return {box.detailX, panelHeight - 62, box.detailWidth, 28};
}

MercenaryPanelRect MercenaryPanelBackRect(MercenaryPanelKind kind, int panelWidth, int panelHeight, bool dashboard)
{
    if (kind == MercenaryPanelKind::none || panelWidth < 480 || panelHeight < 320) return {};
    if (kind == MercenaryPanelKind::workbench || dashboard) return {22, panelHeight - 62, 110, 28};
    return {kListX, panelHeight - 62, 110, 28};
}

MercenaryPanelRect MercenaryPanelArchiveRect(MercenaryPanelKind kind, int panelWidth, int panelHeight)
{
    if (kind != MercenaryPanelKind::roster || panelWidth < 600 || panelHeight < 410) return {};
    return {146, panelHeight - 62, 132, 28};
}

MercenaryPanelRect MercenaryPanelRecallAllRect(MercenaryPanelKind kind, int panelWidth, int panelHeight)
{
    if (kind != MercenaryPanelKind::roster || panelWidth < 680 || panelHeight < 420) return {};
    return {146, panelHeight - 62, 132, 28};
}

MercenaryPanelRect MercenaryPanelCloseRect(int panelWidth)
{
    return panelWidth >= nativeMenuSkin::CloseInset ?
        MercenaryPanelRect {panelWidth - nativeMenuSkin::CloseInset, nativeMenuSkin::CloseY,
            nativeMenuSkin::CloseSize, nativeMenuSkin::CloseSize} : MercenaryPanelRect {};
}

MercenaryPanelRect MercenaryPanelFilterRect(MercenaryPanelKind kind, int panelWidth, int panelHeight)
{
    return horizontal(kind, panelWidth) && panelHeight >= 410 ?
        MercenaryPanelRect {22, 39, 154, 24} : MercenaryPanelRect {};
}

MercenaryPanelRect MercenaryPanelPreviousRect(MercenaryPanelKind kind, int panelWidth, int panelHeight)
{
    return horizontal(kind, panelWidth) && panelHeight >= 410 ?
        MercenaryPanelRect {panelWidth - 268, 39, 76, 24} : MercenaryPanelRect {};
}

MercenaryPanelRect MercenaryPanelNextRect(MercenaryPanelKind kind, int panelWidth, int panelHeight)
{
    return horizontal(kind, panelWidth) && panelHeight >= 410 ?
        MercenaryPanelRect {panelWidth - 110, 39, 76, 24} : MercenaryPanelRect {};
}

void DrawMercenaryPanel(WindowInstance& window, const MercenaryPanelKind kind,
    const std::wstring_view title, const std::span<const std::wstring_view> rows,
    const MercenaryPanelInteraction& interaction, const MercenaryCatalogueLayout* catalogue,
    const MercenaryDialogLayout* workbench)
{
    if (kind == MercenaryPanelKind::workbench && workbench) {
        drawWorkbench(window, title, rows, interaction, *workbench);
        return;
    }
    if (catalogue && catalogue->dashboard &&
        (kind == MercenaryPanelKind::roster || kind == MercenaryPanelKind::management)) {
        drawDashboard(window, kind, title, rows, interaction, *catalogue);
        return;
    }
    if (catalogue && horizontal(kind, window.width)) {
        drawCatalogue(window, kind, title, interaction, *catalogue);
        return;
    }
    if (kind == MercenaryPanelKind::none || rows.empty()) return;
    render::ClearTextQueueTail_456D50(4);
    nativeMenuSkin::DrawIvoryFrame(window);
    const auto box = layout(window.width, window.height);
    const bool roster = kind == MercenaryPanelKind::roster;
    const int selected = std::clamp(interaction.selectedRow, 0, static_cast<int>(rows.size()) - 1);
    nativeMenuSkin::DrawPanelTitle(window, trim(title));
    text(window.x + kListX, window.y + 38, box.leftWidth,
        roster ? L"佣兵名单" : L"佣兵指令", kText, kBodyFont);
    text(window.x + box.detailX, window.y + 38, box.detailWidth,
        roster ? L"状态与生命" : L"指令说明", kText, kBodyFont);
    rule(window.x + kListX, window.y + 54, box.leftWidth);
    rule(window.x + box.detailX, window.y + 54, box.detailWidth);
    nativeMenuSkin::DrawSpine(window.x + box.detailX - 14, window.y + 39, window.height - 67);
    const int rowHeight = roster ? 49 : 29;
    outline(window.x + kListX, window.y + kListY, box.leftWidth,
        static_cast<int>(rows.size()) * rowHeight + 1, kListBorder);
    for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
        const auto rect = MercenaryPanelRowRect(kind, window.width, window.height, row, static_cast<int>(rows.size()));
        if (rect.width <= 0 || rect.height <= 0) continue;
        drawRow(window, rect, kind, rows[row], row, row == selected, row == interaction.hoveredRow);
    }
    drawDetail(window, box, kind, rows[selected]);
    std::wstring summary;
    if (roster) {
        int occupied = 0, inParty = 0;
        for (const auto row : rows) {
            const auto entry = parseEntry(row);
            occupied += entry.valid && !entry.vacant;
            inParty += entry.valid && !entry.vacant && entry.inParty;
        }
        summary = L"已招募 " + std::to_wstring(occupied) + L"/" + std::to_wstring(rows.size()) +
            L"  ·  在队 " + std::to_wstring(inParty);
    } else {
        summary = L"共 " + std::to_wstring(rows.size()) + L" 项指令";
    }
    text(window.x + kListX, window.y + window.height - 82, box.leftWidth, summary, kText, kBodyFont);
    const auto primary = MercenaryPanelPrimaryRect(kind, window.width, window.height);
    const auto back = MercenaryPanelBackRect(kind, window.width, window.height);
    const auto primaryLabel = roster ? (parseEntry(rows[selected]).vacant ? L"招募" : L"管理") : L"确定";
    panelButton(window, primary, primaryLabel, interaction.primaryHovered, interaction.primaryPressed);
    panelButton(window, back, roster ? L"关闭" : L"返回", interaction.backHovered, interaction.backPressed);
    if (interaction.gamepad) {
        centered(window.x + kListX, window.y + window.height - 30, window.width - 56,
            roster ? L"↑ / ↓ 选择    A 确定    B 关闭" : L"↑ / ↓ 选择    A 确定    B 返回", kText, kBodyFont);
    }
    nativeMenuSkin::DrawClose(window, 2, 225);
    render::ClearTextQueueTail_456D50(4);
}

} // namespace cg::ui::detail
