#include "MercenaryPanel.hpp"

#include "../WindowRuntimeState.hpp"
#include "../NativeMenuSkin.hpp"
#include "../ArcaneButtonSkin.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicCacheState.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/render/Palette.hpp"
#include "cg/text/Encoding.hpp"
#include "cg/resource/AnimationRuntime.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicRead.hpp"
#include "../../resource/AnimationRuntimeState.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string>

namespace cg::ui::detail {
namespace {

constexpr std::array<std::wstring_view, 7> kCommands {
    L"让佣兵归队", L"整备佣兵", L"查看行装", L"出战宠物",
    L"培养角色与宠物", L"佣兵星盘", L"遣返佣兵"
};
constexpr std::uint32_t kListBorder = 0xFF9A7E50u;
constexpr std::uint32_t kRowDivider = 0xFFAD936Au;
constexpr std::uint32_t kDetailBackground = 0xFF85735Au;
constexpr std::int8_t kText = static_cast<std::int8_t>(0x80 | 12);
constexpr std::int8_t kRowText = static_cast<std::int8_t>(0x80 | 123);
constexpr std::int8_t kMutedText = static_cast<std::int8_t>(0x80 | 124);
constexpr std::int8_t kLightText = static_cast<std::int8_t>(0x80);
constexpr int kBodyFont = 10, kSmallFont = 12, kListX = 22, kListY = 62;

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
    if (font == kBodyFont && render::TextMeasure(value, font) > width) font = kSmallFont;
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
        const int stateWidth = render::TextMeasure(state, kSmallFont);
        const int stateX = x + rect.width - 9 - stateWidth;
        fittedText(x + 9, y + 7, stateX - x - 19, entry.name, kRowText);
        text(stateX, y + 9, stateWidth + 1, state, kMutedText, kSmallFont);
        const auto health = entry.vacant ? std::wstring(L"等待招募") :
            L"生命 " + std::to_wstring(entry.hp) + L"/" + std::to_wstring(entry.maxHp);
        fittedText(x + 9, y + 29, rect.width - 18, health, kMutedText, kSmallFont);
    } else {
        text(x + 10, y + 9, 20, std::to_wstring(row + 1), kMutedText, kSmallFont);
        fittedText(x + 30, y + 7, rect.width - 39, trim(value), kRowText);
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
    if (command == kCommands[0]) return L"让这名离队佣兵重新归队。";
    if (command == kCommands[1]) return L"打开佣兵整备，调整装备与战斗准备。";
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
        text(left, bottom - 16, width, L"按确定执行所选指令。", kLightText, kSmallFont);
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

// Borrow only one standing frame from the native animation cache. No Yobi
// action, world entity, sound event, or pointer survives this draw call.
bool drawPlayerPreview(const MercenaryVisualEntry& entry, int x, int y, int width, int height)
{
    if (entry.graphic < 100000) return false;
    const auto index = resource::animation::GetIndex_45B400(static_cast<std::uint32_t>(entry.graphic - 100000));
    if (index < 0) return false;
    const resource::animation::detail::ActionEntry* action = nullptr;
    if (!resource::animation::ResolveAnimationAction(index, 4, 0, action) || !action ||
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
    outline(x, y, width, card.height, selected ? 0xFF000000u | render::gPaletteAutoMap[254] : kListBorder, 223);
    rectangle(x + 1, y + 1, width - 2, card.height - 2,
        selected ? 0xFFF0E1C4u : hovered ? 0xFFE3C99Cu : 0xFFEBD9B9u);
    const bool vacant = entry.graphic <= 0;
    if (!vacant) {
        rectangle(x + 10, y + 224, width - 20, 19, gradeColor(entry.grade), 223);
        centered(x + 10, y + 227, width - 20, gradeName(entry.grade), kLightText, kSmallFont);
        if (!drawPlayerPreview(entry, x + 10, y + 14, width - 20, 125))
            centered(x + 8, y + 83, width - 16, L"外观待载入", kMutedText, kSmallFont);
    } else {
        centered(x + 8, y + 77, width - 16, L"空闲席位", kMutedText);
    }
    rule(x + 10, y + 146, width - 20, 223);
    fittedText(x + 8, y + 155, width - 16, entry.name.empty() ? L"空闲席位" : entry.name,
        kRowText, kBodyFont, true);
    if (vacant) {
        centered(x + 8, y + 185, width - 16, L"选择招募伙伴", kMutedText, kSmallFont);
        return;
    }
    const auto level = L"Lv." + std::to_wstring(std::max(0, entry.level));
    const auto job = entry.jobName.empty() ? L"职业 " + std::to_wstring(entry.jobId) : std::wstring(entry.jobName);
    fittedText(x + 8, y + 200, width - 16, job, kRowText, kBodyFont, true);
    std::wstring_view state;
    if (kind == MercenaryPanelKind::roster) {
        state = entry.state == 1 ? L"在队" : entry.state == 2 ? L"离队" :
            entry.state == 3 ? L"可召回" : entry.state == 4 ? L"待遣返" : L"已招募";
        const int stateWidth = render::TextMeasure(state, kSmallFont);
        const int stateX = x + width - 10 - stateWidth;
        fittedText(x + 10, y + 180, stateX - x - 20, level, kText, kSmallFont);
        text(stateX, y + 180, stateWidth + 1, state, kMutedText, kSmallFont);
    } else fittedText(x + 8, y + 180, width - 16, level, kText, kSmallFont, true);
    if (hovered)
        window.ownerSession->UiFrame().hoverText = std::wstring(entry.name) + L" · " + level + L" · " + job +
            (state.empty() ? std::wstring{} : L" · " + std::wstring(state));
}

void drawCatalogue(WindowInstance& window, MercenaryPanelKind kind, std::wstring_view title,
    const MercenaryPanelInteraction& input, const MercenaryCatalogueLayout& catalogue)
{
    render::ClearTextQueueTail_456D50(4);
    nativeMenuSkin::DrawIvoryFrame(window);
    centered(window.x + 22, window.y + 11, window.width - 44, title, kText, 1);
    const auto filter = MercenaryPanelFilterRect(kind, window.width, window.height);
    const auto previous = MercenaryPanelPreviousRect(kind, window.width, window.height);
    const auto next = MercenaryPanelNextRect(kind, window.width, window.height);
    if (catalogue.filter) {
        const auto label = L"品级 · " + std::wstring(gradeName(catalogue.grade));
        arcaneButtonSkin::DrawTextButton(window.x + filter.x, window.y + filter.y, filter.width, filter.height,
            label, input.filterHovered, false, input.filterPressed);
    }
    if (kind == MercenaryPanelKind::catalogue) {
        arcaneButtonSkin::DrawTextButton(window.x + previous.x, window.y + previous.y, previous.width, previous.height,
            L"上一页", input.previousHovered, false, input.previousPressed, catalogue.previous);
        arcaneButtonSkin::DrawTextButton(window.x + next.x, window.y + next.y, next.width, next.height,
            L"下一页", input.nextHovered, false, input.nextPressed, catalogue.next);
        centered(window.x + previous.x + previous.width, window.y + 45, next.x - previous.x - previous.width,
            std::to_wstring(std::clamp(catalogue.page, 1, std::max(1, catalogue.pages))) + L" / " +
            std::to_wstring(std::max(1, catalogue.pages)), kText, kSmallFont);
    } else {
        const auto occupied = std::ranges::count_if(catalogue.entries, [](const auto& entry) { return entry.graphic > 0; });
        text(window.x + 22, window.y + 44, window.width - 56,
            L"已招募 " + std::to_wstring(occupied) + L"/" + std::to_wstring(catalogue.entries.size()), kText, kSmallFont);
    }
    const int count = std::min(4, static_cast<int>(catalogue.entries.size()));
    const int selected = std::clamp(input.selectedRow, 0, std::max(0, count - 1));
    for (int index = 0; index < count; ++index) {
        const auto card = MercenaryPanelRowRect(kind, window.width, window.height, index, count);
        drawVisualCard(window, kind, card, catalogue.entries[index], index == selected, index == input.hoveredRow);
    }
    if (count == 0) centered(window.x + 22, window.y + 160, window.width - 56, L"暂无符合品级的佣兵", kMutedText);
    const auto primary = MercenaryPanelPrimaryRect(kind, window.width, window.height);
    const auto back = MercenaryPanelBackRect(kind, window.width, window.height);
    const bool owned = kind == MercenaryPanelKind::roster && count > 0 && catalogue.entries[selected].graphic > 0;
    const bool retiring = owned && catalogue.entries[selected].state == 4;
    const bool stored = owned && catalogue.entries[selected].state == 3;
    arcaneButtonSkin::DrawTextButton(window.x + primary.x, window.y + primary.y, primary.width, primary.height,
        stored ? L"召回" : owned ? L"管理" : L"招募", input.primaryHovered, false, input.primaryPressed, count > 0 && !retiring);
    arcaneButtonSkin::DrawTextButton(window.x + back.x, window.y + back.y, back.width, back.height,
        catalogue.back ? L"返回" : L"关闭", input.backHovered, false, input.backPressed);
    if (catalogue.archive) {
        const auto archive = MercenaryPanelArchiveRect(kind, window.width, window.height);
        arcaneButtonSkin::DrawTextButton(window.x + archive.x, window.y + archive.y, archive.width, archive.height,
            L"佣兵档案", input.archiveHovered, false, input.archivePressed);
    }
    if (owned && catalogue.entries[selected].maxHp > 0) {
        const auto& entry = catalogue.entries[selected];
        const auto health = L"生命 " + std::to_wstring(std::max(0, entry.hp)) + L"/" + std::to_wstring(std::max(0, entry.maxHp));
        text(window.x + 22, window.y + window.height - 86, 250, health, kText, kSmallFont);
        const RosterEntry healthEntry {true, false, entry.state == 1, entry.name,
            static_cast<std::uint64_t>(std::max(0, entry.hp)), static_cast<std::uint64_t>(std::max(0, entry.maxHp))};
        drawHealth(window.x + 280, window.y + window.height - 84, 132, healthEntry);
    } else if (stored) {
        text(window.x + 22, window.y + window.height - 86, window.width - 56, L"档案已保存", kText, kSmallFont);
    } else if (!owned) {
        text(window.x + 22, window.y + window.height - 86, window.width - 56,
            L"选择佣兵，确认招募。", kText, kSmallFont);
    }
    if (input.gamepad) centered(window.x + 22, window.y + window.height - 23, window.width - 56,
        kind == MercenaryPanelKind::roster ? (catalogue.archive ? L"← → 选择   A 确定   Y 档案   B 关闭" :
            L"← → 选择   A 确定   B 关闭") :
        catalogue.pages > 1 ? L"← → 选择   LB/RB 翻页   Y 品级   A 确定   B 返回" :
        L"← → 选择   Y 品级   A 确定   B 返回", kText, kSmallFont);
    nativeMenuSkin::DrawClose(window, 2, 225);
    render::ClearTextQueueTail_456D50(4);
}

} // namespace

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
    const int panelWidth, const int panelHeight, const int row, const int rowCount)
{
    if (row < 0 || row >= rowCount || panelWidth < 480 || panelHeight < 320) return {};
    if (horizontal(kind, panelWidth)) {
        if (rowCount > 4 || panelHeight < 410) return {};
        const int cards = kind == MercenaryPanelKind::roster && rowCount == 2 ? 2 : 4;
        const int width = (panelWidth - 56 - (cards - 1) * 10) / cards;
        return {22 + row * (width + 10), 80, width, panelHeight - 178};
    }
    const bool roster = kind == MercenaryPanelKind::roster && (rowCount == 2 || rowCount == 4);
    const bool management = kind == MercenaryPanelKind::management && (rowCount == 6 || rowCount == 7);
    if (!roster && !management) return {};
    const int height = roster ? 49 : 29;
    const MercenaryPanelRect result {kListX, kListY + row * height, layout(panelWidth, panelHeight).leftWidth, height};
    return result.y + result.height <= panelHeight - 84 ? result : MercenaryPanelRect {};
}

MercenaryPanelRect MercenaryPanelPrimaryRect(MercenaryPanelKind kind, int panelWidth, int panelHeight)
{
    if (kind == MercenaryPanelKind::none || panelWidth < 480 || panelHeight < 320) return {};
    if (horizontal(kind, panelWidth)) return {panelWidth - 238, panelHeight - 62, 204, 28};
    const auto box = layout(panelWidth, panelHeight);
    return {box.detailX, panelHeight - 62, box.detailWidth, 28};
}

MercenaryPanelRect MercenaryPanelBackRect(MercenaryPanelKind kind, int panelWidth, int panelHeight)
{
    if (kind == MercenaryPanelKind::none || panelWidth < 480 || panelHeight < 320) return {};
    return {kListX, panelHeight - 62, 110, 28};
}

MercenaryPanelRect MercenaryPanelArchiveRect(MercenaryPanelKind kind, int panelWidth, int panelHeight)
{
    if (kind != MercenaryPanelKind::roster || panelWidth < 600 || panelHeight < 410) return {};
    return {146, panelHeight - 62, 132, 28};
}

MercenaryPanelRect MercenaryPanelCloseRect(int panelWidth)
{
    return panelWidth >= 44 ? MercenaryPanelRect {panelWidth - 44, 6, 17, 17} : MercenaryPanelRect {};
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
    const MercenaryPanelInteraction& interaction, const MercenaryCatalogueLayout* catalogue)
{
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
    centered(window.x + 22, window.y + 11, window.width - 44, trim(title), kText, 1);
    text(window.x + kListX, window.y + 38, box.leftWidth,
        roster ? L"佣兵名单" : L"佣兵指令", kText, kSmallFont);
    text(window.x + box.detailX, window.y + 38, box.detailWidth,
        roster ? L"状态与生命" : L"指令说明", kText, kSmallFont);
    rule(window.x + kListX, window.y + 54, box.leftWidth);
    rule(window.x + box.detailX, window.y + 54, box.detailWidth);
    for (int offset = 0; offset < window.height - 60; offset += 550) {
        const int span = std::min(550, window.height - 60 - offset);
        const render::PngRectangle source {0, 4, 7, 4 + span};
        render::DrawPngImage(L"effects/arcane-ui/astrolabe-rules.png", &source,
            window.x + box.detailX - 17, window.y + 32 + offset, 7, span, 0xFFC0A873u, 222);
    }
    const int rowHeight = roster ? (rows.size() == 2 ? 90 : 49) : 29;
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
    text(window.x + kListX, window.y + window.height - 82, box.leftWidth, summary, kMutedText, kSmallFont);
    const auto primary = MercenaryPanelPrimaryRect(kind, window.width, window.height);
    const auto back = MercenaryPanelBackRect(kind, window.width, window.height);
    const auto primaryLabel = roster ? (parseEntry(rows[selected]).vacant ? L"招募" : L"管理") : L"确定";
    arcaneButtonSkin::DrawTextButton(window.x + primary.x, window.y + primary.y, primary.width, primary.height,
        primaryLabel, interaction.primaryHovered, false, interaction.primaryPressed);
    arcaneButtonSkin::DrawTextButton(window.x + back.x, window.y + back.y, back.width, back.height,
        roster ? L"关闭" : L"返回", interaction.backHovered, false, interaction.backPressed);
    if (interaction.gamepad) {
        centered(window.x + kListX, window.y + window.height - 23, window.width - 56,
            roster ? L"↑ / ↓ 选择    A 确定    B 关闭" : L"↑ / ↓ 选择    A 确定    B 返回", kText, kSmallFont);
    }
    nativeMenuSkin::DrawClose(window, 2, 225);
    render::ClearTextQueueTail_456D50(4);
}

} // namespace cg::ui::detail
