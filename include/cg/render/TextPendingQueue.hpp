#pragma once

#include "cg/render/QueueCapacity.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cg::session { class ClientSession; }

namespace cg::input {

class InputContext;

} // namespace cg::input

namespace cg::render {

// 原 GraphicCache4@[0x62ECB8,0x73ECB8) 的 4096 项文本链记录。
struct TextPendingRecord {
    std::int16_t x; // 原成员偏移：+0x00。
    std::int16_t y; // 原成员偏移：+0x02。
    std::uint8_t color; // 原成员偏移：+0x04。
    std::uint8_t fontType; // 原成员偏移：+0x05。
    std::uint8_t renderMode; // 原成员偏移：+0x06。
    std::uint8_t value7; // 原成员偏移：+0x07。
    std::uint8_t marker; // 原成员偏移：+0x08。
    std::uint8_t alpha = 0xFF; // 扩展：整条文字的不透明度（0~255），默认完全不透明。
    std::wstring text; // 原+0x09的255B文本域；UTL02动态UTF-16，不保留旧字节容量。
    std::int32_t field108; // 原成员偏移：+0x108。
    std::uint32_t nextToken; // 原成员偏移：+0x10C。
    std::optional<std::array<std::int32_t, 4>> clipRectangle; // LEL01：按值保存屏幕裁剪left/top/right/bottom。
};

// 原 fontLayer@0x558F50 的六项四字节记录；本目标只读取低字节 layer。
struct TextFontLayerRecord {
    std::uint8_t layer; // 原成员偏移：+0x00。
    std::array<std::uint8_t, 3> initialZeroTail; // 原成员偏移：+0x01。
};

static_assert(sizeof(TextFontLayerRecord) == 0x04);
static_assert(offsetof(TextFontLayerRecord, layer) == 0x00);

// 进程唯一文字帧工作区；图形记录只在同一会话帧内借用一基令牌。
struct TextQueueRuntimeState final {
    std::array<TextPendingRecord, MAX_QUEUE_SIZE> records {}; // 原62ECB8。
    std::array<std::uint32_t, 6> tails {}; // 原62ECA0；0为空，i+1指第i项。
    std::uint32_t count = 0; // 原73ECB8。

    static_assert(sizeof(tails) == 0x18);
};

extern TextQueueRuntimeState gTextQueue;

extern std::array<TextFontLayerRecord, 6> gTextFontLayerRecords; // 原全局：0x00558F50。

// 原 456D70：R06按文本链顺序绘制缓存字形及阴影，headToken为一基令牌。
// 使用Font的同一字体度量与唯一CPU Back，不改变队列令牌和文本所有权。
void RenderTextToSurface_456D70(std::uint32_t headToken);

// 与DrawColoredText共用色码分段，度量实际可见文字；供Lua文本框水平对齐。
std::int32_t MeasureColoredText(std::wstring_view text, std::int8_t fontType);

// R06：仅显式调用方解析美元颜色标记和转义，分段沿原DrawText队列提交。
// 可选裁剪矩形按值复制到每个分段，调用者无需延长矩形寿命。
void DrawColoredText(
    std::int16_t x, std::int16_t y, std::uint8_t renderMode,
    std::int8_t fontType, std::int8_t color, std::wstring_view text,
    std::int8_t value7, std::int8_t marker,
    const std::array<std::int32_t, 4>* clipRectangle = nullptr,
    std::uint8_t alpha = 0xFFU);

// 道具名专用路径：只解析$0～$9，保留原基色、字体、marker及逐段裁剪。
// 返回最后一段的队列索引；没有可见文字时返回-1。
std::int32_t DrawItemName(
    std::int16_t x, std::int16_t y, std::uint8_t renderMode,
    std::int8_t fontType, std::int8_t color, std::wstring_view text,
    std::int8_t value7, std::int8_t marker,
    const std::array<std::int32_t, 4>* clipRectangle = nullptr);

// 与DrawItemName使用相同的可见分段，供物品名布局及对齐。
std::int32_t MeasureItemName(std::wstring_view text, std::int8_t fontType);

// 原 sub_45D7A0@[0x45D7A0,0x45D7CF)。
// 左键按下时返回 values 中首个等于当前悬停文本索引的元素下标，否则返回 -1。
std::int32_t FindClickedTextIndex_45D7A0(
    session::ClientSession& session,
    const std::int32_t* values,
    std::int32_t count);

// Renderer::QueueText@[0x521A30,0x521A98)。headToken 为文本记录的一基令牌。
std::int32_t QueueText_521A30(std::uint32_t headToken, std::uint8_t layer);

// Renderer::DrawText3@[0x456560,0x456668)。
std::int32_t DrawText3_456560(
    std::int16_t x,
    std::int16_t y,
    std::int8_t renderMode,
    std::int8_t color,
    std::wstring_view text,
    std::int8_t value7);

// Renderer::DrawText2@[0x456670,0x45677B)。
std::int32_t DrawText2_456670(
    std::int16_t x,
    std::int16_t y,
    std::int8_t renderMode,
    std::int8_t fontType,
    std::int8_t color,
    std::wstring_view text,
    std::int8_t value7,
    const std::array<std::int32_t, 4>* clipRectangle = nullptr, // 可选纹理裁剪，入队时复制。
    std::uint8_t alpha = 0xFFU); // 扩展：整条文字不透明度，默认完全不透明。

// Renderer::DrawText@[0x456780,0x456891)。
std::int32_t DrawText_456780(
    std::int16_t x,
    std::int16_t y,
    std::uint8_t renderMode,
    std::int8_t fontType,
    std::int8_t color,
    std::wstring_view text,
    std::int8_t value7,
    std::int8_t marker,
    std::uint8_t alpha = 0xFFU);

// 原 Renderer::DrawInputText@[0x4568A0,0x456D27)。
void DrawInputText_4568A0(session::ClientSession& session, input::InputContext* context);
void DrawInputText_4568A0(session::ClientSession& session, input::InputContext* context,
    const std::array<std::int32_t, 4>* clipRectangle);

} // namespace cg::render
