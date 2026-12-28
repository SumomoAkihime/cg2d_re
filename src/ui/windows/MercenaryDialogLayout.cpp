#include "MercenaryDialogLayout.hpp"

#include <algorithm>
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
    if (field == L"-1") {
        output = -1;
        return true;
    }
    if (field.empty()) return false;
    int value = 0;
    for (const auto ch : field) {
        if (ch < L'0' || ch > L'9') return false;
        const int digit = ch - L'0';
        if (value > (std::numeric_limits<int>::max() - digit) / 10) return false;
        value = value * 10 + digit;
    }
    output = value;
    return true;
}

bool ReadEntry(std::wstring_view field, MercenaryVisualEntry& entry) noexcept
{
    for (auto* number : {&entry.graphic, &entry.level, &entry.jobId, &entry.grade, &entry.state, &entry.hp, &entry.maxHp}) {
        if (!ReadNumber(TakeField(field, L','), *number) || *number < 0) return false;
    }
    entry.name = TakeField(field, L',');
    entry.jobName = TakeField(field, L',');
    return field.empty() && entry.grade <= 3 && entry.state <= 4 &&
        !entry.name.empty() && entry.name.size() <= 40 && entry.jobName.size() <= 40 &&
        (entry.graphic == 0 ? entry.grade == 0 : entry.grade > 0 && !entry.jobName.empty());
}

} // namespace

MercenaryDialogLayout ParseMercenaryCatalogue(std::wstring_view metadata, int choiceCount) noexcept
{
    if (choiceCount < 1 || choiceCount > 8 || TakeField(metadata, L'|') != L"MRC1") return {};
    MercenaryDialogLayout result;
    const auto kind = TakeField(metadata, L'|');
    if (kind == L"R") result.kind = MercenaryPanelKind::roster;
    else if (kind == L"C") result.kind = MercenaryPanelKind::catalogue;
    else if (kind == L"M") result.kind = MercenaryPanelKind::management;
    else return {};

    for (auto* number : {&result.grade, &result.page, &result.pages,
            &result.previousRow, &result.nextRow, &result.filterRow, &result.backRow}) {
        if (!ReadNumber(TakeField(metadata, L'|'), *number)) return {};
    }
    if (result.grade < 0 || result.grade > 3 || result.page < 1 || result.pages < result.page) return {};
    result.structured = true;
    result.choiceCount = choiceCount;

    if (result.kind == MercenaryPanelKind::management) {
        if (!metadata.empty() || (choiceCount != 6 && choiceCount != 7)) return {};
        result.count = choiceCount;
    } else {
        while (!metadata.empty()) {
            if (result.count >= static_cast<int>(result.entries.size()) ||
                !ReadEntry(TakeField(metadata, L'|'), result.entries[result.count])) return {};
            ++result.count;
        }
        if (!result.count || result.count > choiceCount) return {};
    }
    const std::array controls{result.previousRow, result.nextRow, result.filterRow, result.backRow};
    if (result.kind == MercenaryPanelKind::roster && result.count == 2) {
        if (choiceCount != 3 || result.backRow != 2 || result.grade != 0 || result.page != 1 || result.pages != 1 ||
            result.previousRow != -1 || result.nextRow != -1 || result.filterRow != -1) return {};
    } else if (result.kind != MercenaryPanelKind::catalogue) {
        if ((result.kind == MercenaryPanelKind::roster && result.count != 4) ||
            choiceCount != result.count || result.grade != 0 || result.page != 1 || result.pages != 1 ||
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
