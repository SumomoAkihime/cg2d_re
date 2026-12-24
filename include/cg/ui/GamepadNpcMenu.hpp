#pragma once

#include <string_view>

namespace cg::session { class ClientSession; }

namespace cg::ui {

bool GamepadNpcMenuActive() noexcept;
bool OpenGamepadNpcMenu(session::ClientSession& session);
void ReceiveGamepadNpcChoices(session::ClientSession& session, std::string_view payload);
void CloseGamepadNpcMenu() noexcept;
void UpdateGamepadNpcMenu(session::ClientSession& session, int step, bool confirm, bool cancel);
void DrawGamepadNpcMenu(session::ClientSession& session);

} // namespace cg::ui
