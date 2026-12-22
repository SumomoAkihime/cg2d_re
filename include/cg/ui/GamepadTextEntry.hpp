#pragma once

namespace cg::session { class ClientSession; }

namespace cg::ui {

bool GamepadTextEntryActive() noexcept;
bool BeginGamepadTextEntry(session::ClientSession& session) noexcept;
void CloseGamepadTextEntry() noexcept;
void UpdateGamepadTextEntry(session::ClientSession& session,
    int horizontal, int vertical, bool confirm, bool cancel,
    bool backspace, bool space, bool shift, bool submit);
void DrawGamepadTextEntry(session::ClientSession& session);

} // namespace cg::ui
