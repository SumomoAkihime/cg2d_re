#include "cg/ui/GamepadTextEntry.hpp"

#include "cg/input/Input.hpp"
#include "cg/platform/GamepadInput.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicCacheState.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/session/ClientSession.hpp"
#include "WindowRuntimeState.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <string_view>

namespace cg::ui {
namespace {

constexpr std::array<std::wstring_view, 4> Letters{
    L"1234567890", L"qwertyuiop", L"asdfghjkl;", L"zxcvbnm,./"
};
constexpr std::array<std::wstring_view, 4> Symbols{
    L"!123456789", L"@#$%^&*()-", L"_+=[]{}\\|:", L";'\",.<>?`~"
};
constexpr std::array<std::wstring_view, 10> TextActions{
    L" ", L"!", L"@", L"-", L"_", L"+", L":", L"空格", L"删除", L"完成"
};
constexpr std::array<std::wstring_view, 5> NumberActions{
    L"减一", L"加一", L"删除", L"完成", L"关闭"
};

struct Keyboard {
    std::uint64_t sessionId = 0;
    const input::InputContext* context = nullptr;
    int column = 0;
    int row = 0;
    int layout = 0;
    bool numeric = false;

    int Columns() const noexcept { return numeric ? 5 : 10; }
    int Rows() const noexcept { return numeric ? 3 : 5; }
};

Keyboard gKeyboard;

bool IsCurrent(const session::ClientSession& session) noexcept
{
    return gKeyboard.context && gKeyboard.sessionId == session::GetClientHost().CurrentId()
        && gKeyboard.context == session.UiFrame().inputState.currentContext;
}

std::wstring_view KeyLabel(int row, int column, wchar_t& value) noexcept
{
    if (row == gKeyboard.Rows() - 1)
        return gKeyboard.numeric ? NumberActions[column] : TextActions[column];
    if (gKeyboard.numeric) {
        constexpr std::wstring_view digits = L"1234567890";
        value = digits[row * 5 + column];
    } else if (gKeyboard.layout == 2) {
        value = Symbols[row][column];
    } else {
        value = Letters[row][column];
        if (gKeyboard.layout == 1 && value >= L'a' && value <= L'z')
            value = static_cast<wchar_t>(value - L'a' + L'A');
    }
    return {&value, 1};
}

void SendKey(std::uint8_t key) noexcept
{
    platform::SetGamepadKey(gKeyboard.sessionId, key, true);
    platform::SetGamepadKey(gKeyboard.sessionId, key, false);
}

void StepNumber(session::ClientSession& session, int step)
{
    auto& frame = session.UiFrame();
    const int limit = gKeyboard.context == &frame.native.inputs.quantity
        ? std::max(0, std::bit_cast<int>(detail::WindowRuntime_States(session)[WindowId_Quantity].value10))
        : 999999999;
    int amount = 0;
    for (const wchar_t digit : frame.inputState.currentContext->text) {
        if (digit < L'0' || digit > L'9') return;
        amount = static_cast<int>(std::min<std::int64_t>(limit, 10LL * amount + digit - L'0'));
    }
    const int changed = static_cast<int>(std::clamp<std::int64_t>(static_cast<std::int64_t>(amount) + step, 0, limit));
    input::LoadInitialText_44A160(session, std::to_wstring(changed));
}

void Label(int x, int y, int width, std::wstring_view label, bool selected = false)
{
    const int left = x + (width - render::TextMeasure(label, 12)) / 2;
    render::DrawText2_456670(static_cast<std::int16_t>(left), static_cast<std::int16_t>(y), 5, 12,
        static_cast<std::int8_t>(selected ? 0x80 : 0xFB), label, 0);
}

void Box(int x, int y, int w, int h, std::uint8_t layer, std::uint32_t color)
{
    render::DrawRectangle(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        static_cast<std::int16_t>(w), static_cast<std::int16_t>(h), layer, color);
}

} // namespace

bool GamepadTextEntryActive() noexcept
{
    return gKeyboard.context != nullptr;
}

bool BeginGamepadTextEntry(session::ClientSession& session) noexcept
{
    const auto& frame = session.UiFrame();
    const auto* context = frame.inputState.currentContext;
    if (!context) return false;
    gKeyboard = {session::GetClientHost().CurrentId(), context};
    gKeyboard.numeric = context == &frame.native.inputs.quantity || context == &frame.native.inputs.storageAmount;
    return true;
}

void CloseGamepadTextEntry() noexcept
{
    gKeyboard = {};
}

void UpdateGamepadTextEntry(session::ClientSession& session, int horizontal, int vertical,
    bool confirm, bool cancel, bool backspace, bool space, bool shift, bool submit)
{
    if (!IsCurrent(session) || cancel) {
        CloseGamepadTextEntry();
        return;
    }
    if (submit) {
        SendKey(0x0D);
        CloseGamepadTextEntry();
        return;
    }
    gKeyboard.column = (gKeyboard.column + horizontal + gKeyboard.Columns()) % gKeyboard.Columns();
    gKeyboard.row = (gKeyboard.row + vertical + gKeyboard.Rows()) % gKeyboard.Rows();
    if (shift && !gKeyboard.numeric) gKeyboard.layout = (gKeyboard.layout + 1) % 3;

    if (backspace) SendKey(0x08);
    if (space && !gKeyboard.numeric) input::AppendText(session, L" ");
    if (!confirm) return;
    wchar_t value{};
    const auto label = KeyLabel(gKeyboard.row, gKeyboard.column, value);
    if (label == L"空格") input::AppendText(session, L" ");
    else if (label == L"删除") SendKey(0x08);
    else if (label == L"加一") StepNumber(session, 1);
    else if (label == L"减一") StepNumber(session, -1);
    else if (label == L"关闭" || label == L"完成") CloseGamepadTextEntry();
    else input::AppendText(session, label);
}

void DrawGamepadTextEntry(session::ClientSession& session)
{
    if (!IsCurrent(session)) {
        CloseGamepadTextEntry();
        return;
    }
    constexpr int frame = 9, header = 27, footer = 25, fontHeight = 12;
    const int cellWidth = std::min(55, (platform::gWindowWidth - 4 * frame) / gKeyboard.Columns());
    const int cellHeight = 30;
    const int width = cellWidth * gKeyboard.Columns() + 2 * frame;
    const int height = header + cellHeight * gKeyboard.Rows() + footer;
    const int x = (platform::gWindowWidth - width) / 2;
    const int y = std::max(0, platform::gWindowHeight - height - 58);
    render::ClearTextQueueTail_456D50(5);
    const auto first = render::gGraphicQueue.count;
    Box(x, y, width, height, 224, 0xFF8C6945u);
    Box(x + 2, y + 2, width - 4, height - 4, 225, 0xFFF4E4BEu);
    Box(x + frame, y + header - 3, width - 2 * frame, 1, 226, 0xFFB6935Cu);
    for (int row = 0; row < gKeyboard.Rows(); ++row) {
        for (int column = 0; column < gKeyboard.Columns(); ++column) {
            const int left = x + frame + column * cellWidth;
            const int top = y + header + row * cellHeight;
            const bool selected = row == gKeyboard.row && column == gKeyboard.column;
            Box(left, top, cellWidth - 3, cellHeight - 3, 227, selected ? 0xFF18545Au : 0xFFC19C65u);
            Box(left + 1, top + 1, cellWidth - 5, cellHeight - 5, 228, selected ? 0xFF32727Bu : 0xFFFFF5D9u);
            wchar_t value{};
            Label(left, top + (cellHeight - fontHeight - 3) / 2, cellWidth - 3,
                KeyLabel(row, column, value), selected);
        }
    }
    Label(x, y + 6, width, gKeyboard.numeric ? L"输入数量" : L"手柄键盘");
    Label(x, y + height - 20, width, gKeyboard.numeric
        ? L"A 输入　X 删除　B 关闭　菜单键确认"
        : L"A 输入　X 删除　Y 空格　LB 切换键盘　B 关闭　菜单键确认");
    render::ClearTextQueueTail_456D50(5);
    render::QueueWindowStackRange(first, render::gGraphicQueue.count, 0x0FFF);
}

} // namespace cg::ui
