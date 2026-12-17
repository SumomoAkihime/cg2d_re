#pragma once

namespace cg::session { class ClientSession; }

namespace cg::ui {

// Reflow per-session native and script-owned windows after the shared client
// area changes size. Existing window instances remain alive.
void RelayoutAfterResolutionChange(session::ClientSession& session, int oldWidth, int oldHeight);

} // namespace cg::ui
