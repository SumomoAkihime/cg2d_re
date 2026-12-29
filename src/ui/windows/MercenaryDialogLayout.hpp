#pragma once

#include "MercenaryPanel.hpp"

#include <array>
#include <optional>
#include <span>
#include <string_view>

namespace cg::ui::detail {

enum class MercenaryCareDialog { none, menu, quote };

constexpr MercenaryPanelRect MercenaryCareChoice(int width, int row)
{
    return {31, 121 + row * 44, width - 75, 34};
}
void DrawMercenaryCarePanel(WindowInstance& window, MercenaryCareDialog care);

struct MercenaryWorkbenchEntry {
    int icon = -1;
    std::wstring_view name, value, detail;
};

struct MercenaryStatValues {
    // MW2 S/T summary tail after the six resource values. Empty fields are unavailable.
    std::optional<int> attack, defense, agility, spirit, recovery;
    std::optional<int> loyalty, injury, charisma, critical, counter, accuracy, dodge;
    std::optional<int> magicAttack, magicDefense, movement, range;
    std::optional<int> endurance, dexterity, intelligence;
    // Native row order: poison, sleep, petrify, confusion, freeze, stun,
    // craft seal, magic seal, instant death, attribute down.
    std::array<std::optional<int>, 10> resistances{};
};

struct MercenaryDialogLayout {
    static constexpr int maxChoices = 36;
    MercenaryPanelKind kind = MercenaryPanelKind::none;
    std::wstring_view title;
    std::array<std::wstring_view, maxChoices> labels{};
    std::array<MercenaryVisualEntry, 4> entries{};
    std::array<MercenaryWorkbenchEntry, maxChoices> workbenchEntries{};
    std::wstring_view subject, summary, notice;
    wchar_t workbenchPage = 0;
    int graphic = -1, level = -1, points = -1, focusRow = -1;
    int count = 0;
    int choiceCount = 0;
    int entryCount = 0;
    int grade = 0, page = 1, pages = 1;
    int previousRow = -1, nextRow = -1, filterRow = -1, backRow = -1;
    int recallRow = -1;
    bool structured = false;
    bool dashboard = false;
    bool nativePanel = false;
    std::array<int, 6> resources{}; // Current and maximum HP, MP and experience.
    std::array<int, 5> pointLimits{};
    MercenaryStatValues statValues;

    bool IsStatPanel() const { return nativePanel && (workbenchPage == L'S' || workbenchPage == L'T'); }
    bool IsListPanel() const { return nativePanel && (workbenchPage == L'D' || workbenchPage == L'P'); }
    int EquipmentCount() const { return workbenchPage == L'I' ? 8 : workbenchPage == L'E' ? 5 : 0; }
    int SlotCount() const { return 20 + EquipmentCount(); }

    std::span<const std::wstring_view> Rows() const
    {
        return {labels.data(), static_cast<std::size_t>(count)};
    }

    MercenaryCatalogueLayout Catalogue() const
    {
        return {{entries.data(), static_cast<std::size_t>(entryCount)}, grade, page, pages,
            previousRow >= 0, nextRow >= 0, filterRow >= 0, backRow >= 0 && kind != MercenaryPanelKind::roster, dashboard, recallRow >= 0,
            kind == MercenaryPanelKind::roster && !dashboard && backRow >= 0};
    }
};

MercenaryDialogLayout ParseMercenaryCatalogue(std::wstring_view metadata, int choiceCount) noexcept;
MercenaryPanelRect MercenaryNativeControl(const MercenaryDialogLayout& panel, int row);
MercenaryPanelRect MercenaryNativePrimary(const MercenaryDialogLayout& panel);
MercenaryPanelRect MercenaryNativeAdjust(int row, int change);
int MercenaryNativeStep(const MercenaryDialogLayout& panel, int row, int horizontal, int vertical);
bool MercenaryNativeEnabled(const MercenaryDialogLayout& panel, int row);
MercenaryDialogLayout ReadMercenaryDialogLayout(const WindowInstance& window) noexcept;
MercenaryCareDialog ReadMercenaryCareDialog(const WindowInstance& window) noexcept;
bool RouteMercenaryDialogGamepad(WindowInstance& window, int horizontal, int vertical,
    int pageStep, bool filter, bool confirm, bool back, bool recallAll);

} // namespace cg::ui::detail
