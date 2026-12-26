#pragma once

namespace cg::network { class CgConnection; }
namespace cg::session { class ClientSession; }

#include "../login/LoginSavedState.hpp"

#include "../login/LoginMessageDependencies.hpp"
#include "../../ui/UiControlRecord.hpp"
#include "../../world/MailState.hpp"

#include "cg/audio/LegacyAudio.hpp"
#include "cg/scene/login/LoginRequest.hpp"
#include "cg/network/NetworkRuntime.hpp"
#include "cg/render/TextPendingQueue.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <cstdio>

namespace cg::character_select::detail {

// 与登录按钮共用七W32强类型记录，不复制结构定义或实例。
using CharacterSelectUiRecord = cg::ui::UiControlRecord;

// sub_462090 的六个定宽坐标字段和一个原生文本指针。
struct CharacterModalUiRecord {
    std::int32_t textX; // 原成员偏移：+0x00。
    std::int32_t textY; // 原成员偏移：+0x04。
    std::int32_t left; // 原成员偏移：+0x08。
    std::int32_t top; // 原成员偏移：+0x0C。
    std::int32_t width; // 原成员偏移：+0x10。
    std::int32_t height; // 原成员偏移：+0x14。
    const wchar_t* text; // 原成员偏移：+0x18；只借用UTF-16静态正文。
};

static_assert(offsetof(CharacterModalUiRecord, textX) == 0x00);
static_assert(offsetof(CharacterModalUiRecord, textY) == 0x04);
static_assert(offsetof(CharacterModalUiRecord, left) == 0x08);
static_assert(offsetof(CharacterModalUiRecord, top) == 0x0C);
static_assert(offsetof(CharacterModalUiRecord, width) == 0x10);
static_assert(offsetof(CharacterModalUiRecord, height) == 0x14);
static_assert(offsetof(CharacterModalUiRecord, text) == 0x18);
static_assert(sizeof(CharacterModalUiRecord) == 0x20);

// sub_503990@0x503990 与 sub_503A20@0x503A20 的还原入口。
std::int32_t ReadCharacterModalButtonMouseState_503990(session::ClientSession& session, const CharacterModalUiRecord* uiRecord);
// 原函数：0x00503A20。
std::int32_t DrawCharacterModalButton_503A20(
    session::ClientSession& session,
    const CharacterModalUiRecord* uiRecord,
    std::uint8_t renderMode,
    std::int8_t color,
    std::int32_t hoverMode,
    std::uint32_t hoverImageSequence,
    std::uint8_t layer);


// 原函数：0x0045E7B0。
void ResetCharacterCreationRequest_45E7B0(network::CgConnection& connection); // 创建请求前局部重置当前资料并保存。
// 原函数：0x0045E7D0。
std::int32_t UpdateCharacterCreationRequest_45E7D0(network::CgConnection& connection); // 创建请求消息父入口；0等待、1成功、2失败。

// 原4626A0完整本体；WorldUpdate按D01显式传入口gate=1，不使用默认参数。
void ProcessCreationScene_4626A0(network::CgConnection& connection, std::int32_t entryGate);

// 原 [0x464290,0x4642B4)：四项 left/top/width/height 转换为鼠标命中矩形。
std::int32_t HitTestCharacterCreationControl_464290(session::ClientSession& session, const cg::ui::UiControlBounds* rectangle);

// 原 [0x462870,0x46287C)：清理 Yobi 后递增共享场景状态。
void AdvanceCharacterCreationScene_462870(network::CgConnection& connection);

// 原 [0x462880,0x462926)：创建两枚角色创建界面 action，写共享五槽并清输入上下文。
void InitializeCharacterAppearanceSelection_462880(network::CgConnection& connection, std::uint8_t resetSelection);

// 原函数：0x00462930。
std::int32_t UpdateCharacterAppearanceSelection_462930(network::CgConnection& connection); // 创建角色选择页，完整命中/版本/变体/双预览与绘制。
// 原函数：0x00463100。
void InitializeCharacterCreationAttributes_463100(network::CgConnection& connection); // 标死两预览对象但不清槽，初始化创建输入与字段。
// 原函数：0x004631D0。
std::int32_t UpdateCharacterCreationAttributes_4631D0(network::CgConnection& connection); // 创建页完整交互/确认/绘制，返回0继续、1确认、2返回。
// 原函数：0x004642C0。
void SaveCharacterCreationDraftSnapshot_4642C0(network::CgConnection& connection); // 保存14个W32及完整15CH输入上下文。
// 原函数：0x00464380。
void RestoreCharacterCreationDraftSnapshot_464380(network::CgConnection& connection); // 从备份低字节恢复创建字段，整块恢复输入。

// 原 [0x50E770,0x50E77A)：忽略 socket，取第二个 S32 的低字节写 Puk 版本 W8。
void HandlePukVersionReply_50E770(cg::network::CgConnection& networkConnection, std::int32_t pukVersion);

// 原 [0x51BA10,0x51BAB5)：按原区间顺序返回图号类别 0..5。
std::int32_t ClassifyCharacterGraphicFamily_51BA10(std::int32_t imageNo);
// 原 [0x51BF00,0x51BFEF)：三段早退后按 signed 商索引 14 项局部图号表。
std::int32_t ConvertModernCharacterGraphicToEarlier_51BF00(std::int32_t imageNo);
// 原 [0x51BAC0,0x51BB76)：旧图号逆变换，仅在有效区间分解。
std::int32_t ConvertCompactCharacterGraphicToClassic_51BAC0(std::int32_t imageNo);
// 原 [0x51BD00,0x51BDA8)：按图号区间映射 33100/33101 或 -1。
std::int32_t ResolveFallbackCharacterGraphic_51BD00(std::int32_t imageNo);
// 原 [0x51BFF0,0x51C0CA)：14 项类别查找及特殊区间转换。
std::int32_t ConvertEarlierCharacterGraphicToModern_51BFF0(std::int32_t imageNo);
// 原 [0x51BB80,0x51BC4E)：旧图号的分段换算，类别 3/4 交换。
std::int32_t ConvertClassicCharacterGraphicToCompact_51BB80(std::int32_t imageNo);
// 原 [0x51BC50,0x51BCFF)：按覆盖/Puk允许类别回退，独立于51B740。
std::int32_t ResolveCompatibleCharacterGraphic_51BC50(
    session::ClientSession& session, std::int32_t imageNo);
// 原 [0x51B7D0,0x51B90F)：图号的有序区间类别判定，供 51B740 消费。
std::int32_t ClassifyCharacterAnimationFamily_51B7D0(std::int32_t imageNo);
// 原 [0x51B910,0x51BA08)：图号映射至 100900/100901/100902/110598 或 -1。
std::int32_t ResolveFallbackCharacterAnimation_51B910(std::int32_t imageNo);
// 原 [0x4C56E0,0x4C5789)：依序写类别、余数及三层分解，返回首个输出指针。
std::int32_t* DecomposeCharacterAppearanceGraphic_4C56E0(
    std::int32_t imageNo,
    std::int32_t* outBase,
    std::int32_t* outClass,
    std::int32_t* outQuarter,
    std::int32_t* outFifth,
    std::int32_t* outOnes);
// 原 [0x4C5650,0x4C56DA)：按类别组合五项图号分量，其他类别透传首参。
std::int32_t ComposeCharacterAppearanceGraphic_4C5650(
    std::int32_t base,
    std::int32_t imageClass,
    std::int32_t quarter,
    std::int32_t fifth,
    std::int32_t ones);

// BRT01：原9A5C10正常只读首NUL；新端1B owner静态存活，由创建/升级共享。
// 1B是已证读足迹对应容量，不冒称原未使用预留尾部长度。
extern const wchar_t gVersionPayload9A5C10[1];

} // namespace cg::character_select::detail
