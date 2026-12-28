#pragma once

#include <span>
#include <string_view>

namespace cg::ui {
struct WindowInstance;

namespace detail {

enum class MercenaryPanelKind { none, roster, management, catalogue };

inline constexpr int kMercenaryPanelWidth = 550;
inline constexpr int kMercenaryRosterHeight = 360;
inline constexpr int kMercenaryManagementHeight = 360;
inline constexpr int kMercenaryCatalogueWidth = 760;
inline constexpr int kMercenaryCatalogueHeight = 430;

struct MercenaryPanelRect {
    int x, y, width, height;
};

MercenaryPanelKind ClassifyMercenaryPanel(
    std::wstring_view title, std::span<const std::wstring_view> rows);

// Coordinates are relative to the dialog; indices retain the server option order.
MercenaryPanelRect MercenaryPanelRowRect(
    MercenaryPanelKind kind, int panelWidth, int panelHeight, int row, int rowCount);

MercenaryPanelRect MercenaryPanelPrimaryRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);
MercenaryPanelRect MercenaryPanelBackRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);
MercenaryPanelRect MercenaryPanelArchiveRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);
MercenaryPanelRect MercenaryPanelCloseRect(int panelWidth);
MercenaryPanelRect MercenaryPanelFilterRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);
MercenaryPanelRect MercenaryPanelPreviousRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);
MercenaryPanelRect MercenaryPanelNextRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);

struct MercenaryVisualEntry {
    int graphic = 0, level = 0, jobId = 0, grade = 0, state = 0, hp = 0, maxHp = 0;
    std::wstring_view name, jobName;
};

struct MercenaryCatalogueLayout {
    std::span<const MercenaryVisualEntry> entries;
    int grade = 0, page = 1, pages = 1;
    bool previous = false, next = false, filter = false, back = false;
    bool archive = false;
};

struct MercenaryPanelInteraction {
    int selectedRow = 0;
    int hoveredRow = -1;
    bool primaryHovered = false;
    bool primaryPressed = false;
    bool backHovered = false;
    bool backPressed = false;
    bool gamepad = false;
    bool filterHovered = false, filterPressed = false;
    bool previousHovered = false, previousPressed = false;
    bool nextHovered = false, nextPressed = false;
    bool archiveHovered = false, archivePressed = false;
};

void DrawMercenaryPanel(
    WindowInstance& window, MercenaryPanelKind kind, std::wstring_view title,
    std::span<const std::wstring_view> rows, const MercenaryPanelInteraction& interaction,
    const MercenaryCatalogueLayout* catalogue = nullptr);

} // namespace detail
} // namespace cg::ui
