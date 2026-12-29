#pragma once

#include <array>
#include <span>
#include <string_view>

namespace cg::ui {
struct WindowInstance;

namespace detail {

struct MercenaryDialogLayout;
enum class MercenaryPanelKind { none, roster, management, catalogue, workbench };

inline constexpr int kMercenaryPanelWidth = 550;
inline constexpr int kMercenaryRosterHeight = 360;
inline constexpr int kMercenaryManagementHeight = 360;
inline constexpr int kMercenaryCatalogueWidth = 760;
inline constexpr int kMercenaryCatalogueHeight = 430;
inline constexpr int kMercenaryDashboardWidth = 720;
inline constexpr int kMercenaryDashboardHeight = 426;

struct MercenaryPanelRect {
    int x, y, width, height;
};

MercenaryPanelKind ClassifyMercenaryPanel(
    std::wstring_view title, std::span<const std::wstring_view> rows);

// Coordinates are relative to the dialog; indices retain the server option order.
MercenaryPanelRect MercenaryPanelRowRect(
    MercenaryPanelKind kind, int panelWidth, int panelHeight, int row, int rowCount, bool dashboard = false);

MercenaryPanelRect MercenaryPanelPrimaryRect(MercenaryPanelKind kind, int panelWidth, int panelHeight, bool dashboard = false);
MercenaryPanelRect MercenaryPanelBackRect(MercenaryPanelKind kind, int panelWidth, int panelHeight, bool dashboard = false);
MercenaryPanelRect MercenaryPanelArchiveRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);
MercenaryPanelRect MercenaryPanelRecallAllRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);
MercenaryPanelRect MercenaryPanelCloseRect(int panelWidth);
MercenaryPanelRect MercenaryPanelFilterRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);
MercenaryPanelRect MercenaryPanelPreviousRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);
MercenaryPanelRect MercenaryPanelNextRect(MercenaryPanelKind kind, int panelWidth, int panelHeight);

struct MercenaryVisualEntry {
    int graphic = 0, level = 0, jobId = 0, grade = 0, state = 0, hp = 0, maxHp = 0;
    std::wstring_view name, jobName;
    int mp = -1, maxMp = -1, bp = -1;
};

struct MercenaryCatalogueLayout {
    std::span<const MercenaryVisualEntry> entries;
    int grade = 0, page = 1, pages = 1;
    bool previous = false, next = false, filter = false, back = false;
    bool dashboard = false, recallAll = false, archive = false;
};

struct MercenaryPanelInteraction {
    int selectedRow = 0;
    int hoveredRow = -1;
    bool primaryHovered = false;
    bool primaryPressed = false;
    bool backHovered = false;
    bool backPressed = false;
    bool gamepad = false;
    bool held = false;
    int pointerX = 0, pointerY = 0;
    std::array<int, 5> draft{};
    bool filterHovered = false, filterPressed = false;
    bool previousHovered = false, previousPressed = false;
    bool nextHovered = false, nextPressed = false;
    bool recallHovered = false, recallPressed = false;
    bool archiveHovered = false, archivePressed = false;
};

void DrawMercenaryPanel(
    WindowInstance& window, MercenaryPanelKind kind, std::wstring_view title,
    std::span<const std::wstring_view> rows, const MercenaryPanelInteraction& interaction,
    const MercenaryCatalogueLayout* catalogue = nullptr,
    const MercenaryDialogLayout* workbench = nullptr);

} // namespace detail
} // namespace cg::ui
