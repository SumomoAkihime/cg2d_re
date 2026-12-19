#include "cg/session/ClientSession.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/text/Encoding.hpp"

#include "cg/input/Input.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicCacheState.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace cg::render {

// 原函数：0x004568A0。
void DrawInputText_4568A0(session::ClientSession& session, input::InputContext* const context)
{
    DrawInputText_4568A0(session, context, nullptr);
}

void DrawInputText_4568A0(session::ClientSession& session, input::InputContext* const context,
    const std::array<std::int32_t, 4>* const clipRectangle)
{
    const std::uint32_t initialCountBits = cg::render::gTextQueue.count;
    if (std::bit_cast<std::int32_t>(initialCountBits) >= MAX_QUEUE_SIZE) {
        return;
    }
    const std::wstring contents = input::ContextText(*context);
    const std::size_t caret = input::ContextUtf16Offset(*context, context->caretByteOffset);
    std::size_t caretLineStart = 0;
    std::int32_t caretLineYOffset = 0;
    if (context->maxLine >= 2) {
        const auto lines = input::SplitLines(*context);
        std::int32_t yOffset = 0;
        for (std::size_t index = 0; index < lines.size(); ++index) {
            const input::TextLine& line = lines[index];
            const std::wstring displayed = contents.substr(line.start, line.end - line.start);
            const bool ownsCaret = index + 1 == lines.size() ? caret >= line.start : caret >= line.start && caret < line.nextStart;
            if (ownsCaret) {
                caretLineStart = line.start;
                caretLineYOffset = yOffset;
            }
            // 原0x004569E9..0x00456A19：按当前颜色／字体／模式／Y／X取样。
            const std::int32_t color = context->color;
            const std::int32_t fontType = ResolveFontId(context->fontType);
            const std::int8_t renderMode = static_cast<std::int8_t>(context->renderMode);
            const std::int32_t y = context->textY;
            const std::int32_t x = context->textX;
            static_cast<void>(DrawText2_456670(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y + yOffset), renderMode,
                static_cast<std::int8_t>(fontType), static_cast<std::int8_t>(color), displayed.c_str(), 0, clipRectangle));
            yOffset = yOffset + context->lineHeight;
        }
    } else {
        TextPendingRecord& entry = cg::render::gTextQueue.records[static_cast<std::size_t>(initialCountBits)];
        entry.x = static_cast<std::int16_t>(context->textX);
        entry.y = static_cast<std::int16_t>(context->textY);
        entry.renderMode = static_cast<std::uint8_t>(context->renderMode);
        entry.color = static_cast<std::uint8_t>(context->color);
        entry.fontType = static_cast<std::uint8_t>(ResolveFontId(context->fontType));
        entry.value7 = 0;
        entry.clipRectangle.reset(); // 单行输入直接复用队列槽，不沿用UI文本框裁剪。
        if (clipRectangle) entry.clipRectangle = *clipRectangle;
        const std::size_t visibleStart = input::ContextUtf16Offset(*context, context->visibleStartOffset);
        const std::wstring_view visible(contents.data() + visibleStart, contents.size() - visibleStart);
        if (context->encrypt >= 1) {
            entry.text.assign(text::Count(visible), L'*');
        } else {
            entry.text = visible;
        }
        // 原0x00456B46..0x00456B50的含NUL复制由拥有型字符串承接。
        if (context->visibleWidth != 0) {
            while (!entry.text.empty() && Font::measure(entry.text.c_str(), context->fontType,
                    static_cast<std::int32_t>(entry.text.size())) > context->visibleWidth) {
                entry.text.resize(text::Previous(entry.text, entry.text.size()));
            }
        }
        entry.nextToken = 0;
        // 原456BED/456C0B/456C2F分别读取完整W32模式，不能共用入口快照。
        const std::size_t modeIndex = static_cast<std::size_t>(context->renderMode);
        const std::uint32_t tailToken = cg::render::gTextQueue.tails[modeIndex];
        const std::uint32_t currentToken = initialCountBits + 1U;
        if (tailToken == 0) {
            cg::render::gTextQueue.tails[modeIndex] = currentToken;
            const std::size_t layerModeIndex = static_cast<std::size_t>(context->renderMode);
            static_cast<void>(QueueText_521A30(currentToken, gTextFontLayerRecords[layerModeIndex].layer));
        } else {
            cg::render::gTextQueue.records[static_cast<std::size_t>(tailToken - 1U)].nextToken = currentToken;
            const std::size_t tailModeIndex = static_cast<std::size_t>(context->renderMode);
            cg::render::gTextQueue.tails[tailModeIndex] = cg::render::gTextQueue.count + 1U;
        }
        ++cg::render::gTextQueue.count;
    }
    if (session.UiFrame().inputState.currentContext != context) {
        return;
    }
    if (context->maxCharPerLine > 0 && context->maxLine >= 2) {
        context->x = context->textX + Font::measure(contents.c_str() + caretLineStart,
            context->fontType, static_cast<std::int32_t>(caret - caretLineStart));
        context->y = context->textY + caretLineYOffset;
        return;
    }
    std::size_t visibleStart = input::ContextUtf16Offset(*context, context->visibleStartOffset);
    if (caret < visibleStart) {
        visibleStart = caret;
        input::SetVisibleUtf16Offset(*context, visibleStart);
    }
    const std::wstring_view visible(contents.data() + visibleStart, caret - visibleStart);
    const std::wstring displayed = context->encrypt >= 1 ? std::wstring(text::Count(visible), '*') : std::wstring(visible);
    context->x = context->textX + Font::measure(displayed.c_str(), context->fontType, static_cast<std::int32_t>(displayed.size()));
    context->y = context->textY;
}

} // namespace cg::render
