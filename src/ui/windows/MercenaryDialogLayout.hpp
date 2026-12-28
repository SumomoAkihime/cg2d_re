#pragma once

#include "MercenaryPanel.hpp"

#include <array>
#include <span>
#include <string_view>

namespace cg::ui::detail {

struct MercenaryDialogLayout {
    MercenaryPanelKind kind = MercenaryPanelKind::none;
    std::wstring_view title;
    std::array<std::wstring_view, 8> labels{};
    std::array<MercenaryVisualEntry, 4> entries{};
    int count = 0;
    int choiceCount = 0;
    int grade = 0, page = 1, pages = 1;
    int previousRow = -1, nextRow = -1, filterRow = -1, backRow = -1;
    bool structured = false;

    std::span<const std::wstring_view> Rows() const
    {
        return {labels.data(), static_cast<std::size_t>(count)};
    }

    MercenaryCatalogueLayout Catalogue() const
    {
        return {{entries.data(), static_cast<std::size_t>(count)}, grade, page, pages,
            previousRow >= 0, nextRow >= 0, filterRow >= 0, backRow >= 0 && kind != MercenaryPanelKind::roster,
            kind == MercenaryPanelKind::roster && backRow >= 0};
    }
};

MercenaryDialogLayout ParseMercenaryCatalogue(std::wstring_view metadata, int choiceCount) noexcept;
MercenaryDialogLayout ReadMercenaryDialogLayout(const WindowInstance& window) noexcept;
bool RouteMercenaryDialogGamepad(WindowInstance& window, int horizontal, int vertical,
    int pageStep, bool filter, bool confirm, bool back);

} // namespace cg::ui::detail
