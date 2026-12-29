#include "MercenaryDialogLayout.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstdint>
#include <limits>

namespace cg::ui::detail {
namespace {

std::wstring_view TakeField(std::wstring_view& value, wchar_t delimiter) noexcept
{
    const auto end = value.find(delimiter);
    const auto field = value.substr(0, end);
    value = end == value.npos ? std::wstring_view{} : value.substr(end + 1);
    return field;
}

bool ReadNumber(std::wstring_view field, int& output) noexcept
{
    if (field.empty()) return false;
    const bool negative = field.front() == L'-';
    if (negative) field.remove_prefix(1);
    if (field.empty()) return false;
    const auto limit = static_cast<std::uint32_t>(std::numeric_limits<int>::max()) + negative;
    std::uint32_t value = 0;
    for (const auto ch : field) {
        if (ch < L'0' || ch > L'9') return false;
        const auto digit = static_cast<std::uint32_t>(ch - L'0');
        if (value > (limit - digit) / 10) return false;
        value = value * 10 + digit;
    }
    output = negative ? (value == limit ? std::numeric_limits<int>::min() : -static_cast<int>(value)) :
        static_cast<int>(value);
    return true;
}

bool ReadEntry(std::wstring_view field, MercenaryVisualEntry& entry, bool dashboard) noexcept
{
    for (auto* number : {&entry.graphic, &entry.level, &entry.jobId, &entry.grade, &entry.state, &entry.hp, &entry.maxHp}) {
        if (!ReadNumber(TakeField(field, L','), *number) || *number < 0) return false;
    }
    entry.name = TakeField(field, L',');
    entry.jobName = TakeField(field, L',');
    if (dashboard) {
        for (auto* number : {&entry.mp, &entry.maxMp, &entry.bp}) {
            if (!ReadNumber(TakeField(field, L','), *number)) return false;
        }
    }
    return field.empty() && entry.grade <= 3 && entry.state <= 4 &&
        !entry.name.empty() && entry.name.size() <= 40 && entry.jobName.size() <= 40 &&
        (entry.graphic == 0 ? entry.grade == 0 : entry.grade > 0 && !entry.jobName.empty());
}

bool ReadWorkbenchEntry(std::wstring_view field, MercenaryWorkbenchEntry& entry) noexcept
{
    if (std::count(field.begin(), field.end(), L'~') != 3) return false;
    const auto icon = TakeField(field, L'~');
    if (!icon.empty() && !ReadNumber(icon, entry.icon)) return false;
    entry.name = TakeField(field, L'~');
    entry.value = TakeField(field, L'~');
    entry.detail = field;
    return true;
}

MercenaryDialogLayout ReadWorkbench(std::wstring_view metadata, int choiceCount, bool nativePanel) noexcept
{
    MercenaryDialogLayout result;
    result.nativePanel = nativePanel;
    const auto page = TakeField(metadata, L'|');
    const std::wstring_view kinds = nativePanel ? L"STIEOMDP" : L"SIAPGX";
    if (page.size() != 1 || kinds.find(page.front()) == std::wstring_view::npos)
        return {};
    result.workbenchPage = page.front();
    result.subject = TakeField(metadata, L'|');
    for (auto* number : {&result.graphic, &result.level, &result.points, &result.backRow,
            &result.previousRow, &result.nextRow, &result.focusRow}) {
        if (!ReadNumber(TakeField(metadata, L'|'), *number)) return {};
    }
    for (const int row : {result.backRow, result.previousRow, result.nextRow, result.focusRow})
        if (row < -1 || row >= choiceCount) return {};
    if (std::count(metadata.begin(), metadata.end(), L'|') != choiceCount + 1) return {};
    result.summary = TakeField(metadata, L'|');
    result.notice = TakeField(metadata, L'|');
    if (nativePanel) {
        if (result.backRow < 0 || result.focusRow < 0 || result.points < 0) return {};
        if (result.IsStatPanel()) {
            if (choiceCount != 9 || result.backRow != 7 || result.focusRow >= 5) return {};
        } else if (result.IsListPanel()) {
            if (choiceCount > 8 || result.backRow != choiceCount - 1) return {};
        } else {
            const int firstNav = result.SlotCount() + (page == L"M" ? 0 : 3);
            const int navigation = 1 + int(result.previousRow >= 0) + int(result.nextRow >= 0);
            if (choiceCount != firstNav + navigation || result.backRow != choiceCount - 1 ||
                result.focusRow >= result.SlotCount()) return {};
            if (result.previousRow >= 0 && result.previousRow != firstNav) return {};
            if (result.nextRow >= 0 && result.nextRow != choiceCount - 2) return {};
        }
        if (page != L"M") {
            auto values = result.summary;
            const auto commas = std::count(values.begin(), values.end(), L',');
            if (commas != 5 && !(result.IsStatPanel() && (commas == 21 || commas == 34))) return {};
            for (int& amount : result.resources)
                if (!ReadNumber(TakeField(values, L','), amount)) return {};
            if (commas >= 21) {
                auto& stats = result.statValues;
                for (auto* attribute : {&stats.attack, &stats.defense, &stats.agility, &stats.spirit,
                        &stats.recovery, &stats.loyalty, &stats.injury, &stats.charisma, &stats.critical,
                        &stats.counter, &stats.accuracy, &stats.dodge, &stats.magicAttack, &stats.magicDefense,
                        &stats.movement, &stats.range}) {
                    const auto field = TakeField(values, L',');
                    if (field.empty()) continue;
                    int amount;
                    if (!ReadNumber(field, amount)) return {};
                    *attribute = amount;
                }
                if (commas == 34) {
                    for (auto* attribute : {&stats.endurance, &stats.dexterity, &stats.intelligence}) {
                        const auto field = TakeField(values, L',');
                        if (field.empty()) continue;
                        int amount;
                        if (!ReadNumber(field, amount)) return {};
                        *attribute = amount;
                    }
                    for (auto& resistance : stats.resistances) {
                        const auto field = TakeField(values, L',');
                        if (field.empty()) continue;
                        int amount;
                        if (!ReadNumber(field, amount)) return {};
                        resistance = amount;
                    }
                }
            }
        }
    }
    for (int row = 0; row < choiceCount; ++row) {
        if (!ReadWorkbenchEntry(TakeField(metadata, L'|'), result.workbenchEntries[row])) return {};
        if (result.IsStatPanel() && row < 5 &&
            !ReadNumber(result.workbenchEntries[row].detail, result.pointLimits[row])) return {};
    }
    result.kind = MercenaryPanelKind::workbench;
    result.structured = true;
    result.count = result.choiceCount = choiceCount;
    return result;
}

} // namespace

namespace {
constexpr int statRowTop(int row) { return 122 + 33 * row; }
constexpr int statActionTop = 431;
}

MercenaryPanelRect MercenaryNativeAdjust(int row, int change)
{
    return {change < 0 ? 443 : 528, statRowTop(row) + 5, 26, 21};
}

MercenaryPanelRect MercenaryNativePrimary(const MercenaryDialogLayout& panel)
{
    if (panel.IsListPanel()) return {};
    return panel.IsStatPanel() ? MercenaryPanelRect{630, statActionTop, 102, 23} :
        MercenaryPanelRect{459, 345, 107, 23};
}

MercenaryPanelRect MercenaryNativeControl(const MercenaryDialogLayout& panel, int row)
{
    if (row < 0 || row >= panel.count) return {};
    if (panel.IsListPanel()) return {31, 48 + row * 32, 264, 27};
    if (row == panel.backRow) return {22, panel.IsStatPanel() ? statActionTop : 345, 85, 23};
    if (panel.IsStatPanel()) {
        if (row < 5) return {265, statRowTop(row), 293, 30};
        if (row == 5) return {24, 39, 148, 22};
        if (row == 6) return {182, 39, 107, 22};
        return {299, 39, 107, 22};
    }
    if (row == panel.previousRow) return {440, 68, 60, 21};
    if (row == panel.nextRow) return {505, 68, 60, 21};
    if (row < 20) return {306 + row % 5 * 52, 96 + row / 5 * 52, 48, 48};
    if (row < panel.SlotCount()) {
        // Physical player and pet equipment indices have different meanings.
        constexpr std::array<int, 8> roleCells{1, 6, 3, 5, 8, 0, 2, 11};
        constexpr std::array<int, 5> petCells{3, 6, 5, 0, 2};
        const int cell = panel.workbenchPage == L'E' ? petCells[row - 20] : roleCells[row - 20];
        return {34 + cell % 3 * 87, 96 + cell / 3 * 52, 48, 48};
    }
    if (row == panel.SlotCount()) return {24, 39, 126, 22};
    if (row == panel.SlotCount() + 1) return {160, 39, 142, 22};
    return {312, 39, 107, 22};
}

bool MercenaryNativeEnabled(const MercenaryDialogLayout& panel, int row)
{
    if (row < 0 || row >= panel.count) return false;
    if (panel.IsStatPanel() || panel.IsListPanel() || row >= panel.SlotCount()) return true;
    const auto& entry = panel.workbenchEntries[row];
    if (entry.name == L"未开放") return false;
    return panel.workbenchPage == L'M' ? entry.name == L"空位" : entry.name != L"空位";
}

int MercenaryNativeStep(const MercenaryDialogLayout& panel, int row, int horizontal, int vertical)
{
    if (panel.IsStatPanel() || panel.IsListPanel()) {
        const int count = panel.IsStatPanel() ? 5 : panel.count;
        return (row + count + vertical) % count;
    }
    if (row < 0) return 0;
    if (panel.workbenchPage != L'M') {
        if (row >= panel.SlotCount()) {
            if (vertical > 0) return 0;
            return panel.SlotCount() + (row - panel.SlotCount() + horizontal + 3) % 3;
        }
        if (vertical < 0 && MercenaryNativeControl(panel, row).y == 96)
            return panel.SlotCount() + (row < 20 ? 2 : 1);
    }
    const auto start = MercenaryNativeControl(panel, row);
    int best = row;
    int bestDistance = std::numeric_limits<int>::max();
    for (int candidate = 0; candidate < panel.SlotCount(); ++candidate) {
        const auto target = MercenaryNativeControl(panel, candidate);
        const int dx = target.x - start.x, dy = target.y - start.y;
        const int forward = horizontal ? dx * horizontal : dy * vertical;
        if (forward <= 0) continue;
        const int distance = forward + 3 * std::abs(horizontal ? dy : dx);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = candidate;
        }
    }
    return best;
}

MercenaryDialogLayout ParseMercenaryCatalogue(std::wstring_view metadata, int choiceCount) noexcept
{
    if (choiceCount < 1 || choiceCount > MercenaryDialogLayout::maxChoices) return {};
    MercenaryDialogLayout result;
    const auto version = TakeField(metadata, L'|');
    if (version == L"MW2") return ReadWorkbench(metadata, choiceCount, true);
    if (choiceCount > 8) return {};
    if (version == L"MW1") return ReadWorkbench(metadata, choiceCount, false);
    if (version != L"MRC1" && version != L"MRC2") return {};
    result.dashboard = version == L"MRC2";
    const auto kind = TakeField(metadata, L'|');
    if (kind == L"R") result.kind = MercenaryPanelKind::roster;
    else if (kind == L"C") result.kind = MercenaryPanelKind::catalogue;
    else if (kind == L"M") result.kind = MercenaryPanelKind::management;
    else return {};
    if (result.dashboard && result.kind == MercenaryPanelKind::catalogue) return {};

    for (auto* number : {&result.grade, &result.page, &result.pages,
            &result.previousRow, &result.nextRow, &result.filterRow, &result.backRow}) {
        if (!ReadNumber(TakeField(metadata, L'|'), *number)) return {};
    }
    if (result.dashboard && !ReadNumber(TakeField(metadata, L'|'), result.recallRow)) return {};
    if (result.grade < 0 || result.grade > 3 || result.page < 1 || result.pages < result.page) return {};
    result.structured = true;
    result.choiceCount = choiceCount;

    while (!metadata.empty()) {
        if (result.entryCount >= static_cast<int>(result.entries.size()) ||
            !ReadEntry(TakeField(metadata, L'|'), result.entries[result.entryCount], result.dashboard)) return {};
        ++result.entryCount;
    }
    if (result.kind == MercenaryPanelKind::management) {
        if (result.entryCount != (result.dashboard ? 1 : 0) || (choiceCount != 6 && choiceCount != 7 && !(result.dashboard && choiceCount == 8))) return {};
        result.count = choiceCount;
    } else {
        result.count = result.entryCount;
        if (!result.count || result.count > choiceCount) return {};
    }
    const std::array controls{result.previousRow, result.nextRow, result.filterRow, result.backRow};
    if (!result.dashboard && result.kind == MercenaryPanelKind::roster && result.count == 2) {
        if (choiceCount != 3 || result.backRow != 2 || result.grade != 0 || result.page != 1 || result.pages != 1 ||
            result.previousRow != -1 || result.nextRow != -1 || result.filterRow != -1) return {};
    } else if (result.kind != MercenaryPanelKind::catalogue) {
        const bool teamRecall = result.dashboard && result.kind == MercenaryPanelKind::roster;
        if ((result.kind == MercenaryPanelKind::roster && result.count != 2 && result.count != 4) ||
            result.recallRow != (teamRecall ? result.count : -1) ||
            choiceCount != result.count + static_cast<int>(teamRecall) ||
            result.grade != 0 || result.page != 1 || result.pages != 1 ||
            !std::ranges::all_of(controls, [](int row) { return row == -1; })) return {};
    } else {
        if (result.filterRow < 0 || result.backRow < 0 ||
            ((result.previousRow >= 0) != (result.page > 1)) ||
            ((result.nextRow >= 0) != (result.page < result.pages))) return {};
        unsigned seen = 0;
        for (const int row : controls) {
            if (row == -1) continue;
            if (row < result.count || row >= choiceCount || (seen & (1u << row))) return {};
            seen |= 1u << row;
        }
        const unsigned required = ((1u << choiceCount) - 1u) ^ ((1u << result.count) - 1u);
        if (seen != required) return {};
    }
    return result;
}

} // namespace cg::ui::detail
