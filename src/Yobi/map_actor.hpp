#pragma once

#include "base.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <string>

namespace cg::yobi {

// 43DD00附件报文的低BYTE标志，不是角色协议状态。
enum MapAttachmentInputFlag : std::uint32_t {
    MapAttachmentInputFlag_RidingActor = 0x00000002u,
    MapAttachmentInputFlag_AttachedActor = 0x00000004u,
    MapAttachmentInputFlag_AuxiliaryGearEntries = 0x00000010u,
};

// 只证1／8任一位控制装备列表，不拆分未证业务身份。
enum MapAttachmentInputMask : std::uint32_t {
    MapAttachmentInputMask_GearList = 0x00000009u,
};

// 地图flags42／玩家18A的显示位；未知业务名按图号或消费命名。
enum MapActorDisplayFlag : std::uint32_t {
    MapActorDisplayFlag_OverheadMarker = 0x00000100u,
    MapActorDisplayFlag_SharedMovementAndBars = 0x00000200u,
    MapActorDisplayFlag_StatusImage1AF41 = 0x00000400u,
    MapActorDisplayFlag_ChatBubbleText = 0x00002000u,
    MapActorDisplayFlag_StatusImage1AF43 = 0x00004000u,
    MapActorDisplayFlag_StatusImage1AF42 = 0x00008000u,
};

// 地图显示位的原完整组合及清除掩码。
enum MapActorDisplayMask : std::uint32_t {
    MapActorDisplayMask_FollowPetStatusImages = 0x00008400u,
    MapActorDisplayMask_PrimaryStatusImages = 0x0000C400u,
    MapActorDisplayMask_WithoutChatBubbleText = 0x0000DFFFu,
};

// flags42第二字节的200h位；与完整掩码及其他同值标志分域。
enum MapActorDisplayByte1Flag : std::uint32_t {
    MapActorDisplayByte1Flag_SharedMovementAndBars = 0x00000002u,
};

// 地图flags120／玩家动作位；随宠投影前后的位分别保留。
enum MapActorActionFlag : std::uint32_t {
    MapActorActionFlag_StatusImage1AF4E = 0x00000001u,
    MapActorActionFlag_DynamicStatusImage = 0x00000002u,
    MapActorActionFlag_StatusImage1AF4D = 0x00000004u,
    MapActorActionFlag_FollowPetStatusImage1AF4E = 0x00000008u,
    MapActorActionFlag_FollowPetStatusImage1AF4D = 0x00000010u,
    MapActorActionFlag_StatusImage1AF4DSound = 0x00000020u,
    MapActorActionFlag_FollowPetStatusImage1AF4DSound = 0x00000040u,
    MapActorActionFlag_SuspendUpdate = 0x00000080u,
    MapActorActionFlag_StatusImage1824F = 0x00001000u,
};

// 4417E0按category选择表情动画循环集合的位，具体对象身份未证。
enum MapActorCategoryFlag : std::uint32_t {
    MapActorCategoryFlag_LoopEmoteAnimations = 0x00000100u,
};

// 地图flags114用于静态翻转判断的类别位，具体对象身份未证。
enum MapObjectRenderFlag : std::uint32_t {
    MapObjectRenderFlag_NameOnlyCategory = 0x00001000u,
};

// flags114中使原静态翻转门禁不通过的完整掩码，不猜各组成位业务名。
enum MapObjectRenderMask : std::uint32_t {
    MapObjectRenderMask_StaticFlipExempt = 0x00400380u,
};


// 地图挂件kind；6生成相邻图号双挂件，与战斗辅助挂件类型独立。
enum MapGearKind : std::int32_t {
    MapGearKind_MainGear = 0,
    MapGearKind_StandOrDown = 1,
    MapGearKind_StandLoop = 2,
    MapGearKind_DirectionalBatch10 = 3,
    MapGearKind_DirectionalBatch11 = 4,
    MapGearKind_DirectionalBatch12 = 5,
    MapGearKind_AdjacentImagePair = 6,
};

// YMN03：441DB0地图角色的phase，由43E490分派；与MapChara观察对象phase独立。
// phase字段仍为S32；未知值沿原默认分支回0，不额外增加校验或初始化。
enum MapActorPhase : std::int32_t {
    MapActorPhase_Normal = 0, // 继续4417E0普通移动／绘制，可以行走，不等于Idle。
    MapActorPhase_Mounting = 1, // 上骑过渡，结束后恢复骑乘姿态并回Normal。
    MapActorPhase_Dismounting = 2, // 下骑过渡，清骑乘对象／恢复原图后回Normal。
    MapActorPhase_Spiral = 3, // 按方向和进度作螺旋位移，收步动画结束后回Normal；业务招式名未证。
};

namespace detail {

// 原 441DB0 的 0x50 载荷，与上方观察链载荷不同；未消费区不猜业务类型。
struct MapActorPayload {
    std::int32_t index; // 原成员偏移：+0x00。
    YobiAction* overheadMarker04; // 原+04；442F70创建／跟随的头顶标记，非拥有引用。
    YobiAction* transitionEffect08; // 原+08；43E490阶段1／2的1AE10／1AE11过渡特效，非拥有引用。
    YobiAction* statusIcon1AF4D_0C; // 原+0C；状态位4驱动的0x1AF4D图标，具体业务未核，非拥有引用。
    YobiAction* statusIcon1AF4E_10; // 原+10；状态位1驱动的0x1AF4E图标，具体业务未核，非拥有引用。
    std::uint64_t chatDeadline14; // 原成员偏移：+0x14。
    std::int32_t itemCount18; // 原+18；445D20发布地面物品数量，悬停绘制名称后的数量。
    std::array<std::wstring, 2>* text1C; // 原+0x1C；UTL02拥有两行动态UTF-16正文，载荷仍为指针。
    std::int32_t color20; // 原+20生产完整S32，绘制消费低S8。
    std::int32_t textLength24; // 原成员偏移：+0x24。
    std::int32_t font28; // 原成员偏移：+0x28。
    YobiAction* attachedActor2C; // 原+2C；43DD00解析的附属地图实体，非拥有引用，不猜具体宠物类别。
    YobiAction* mainGear30; // 原+30；主挂件，当前4.06接线由DrawMapMainGear406绘制，非拥有引用。
    // cg2g +34/+38、+3C/+40。每路独立借用主图和类型6的相邻图。
    std::array<std::array<YobiAction*, 2>, 2> auxiliaryGear;
    std::array<std::int32_t, 2> auxiliaryGearKinds; // cg2g +44/+48。
    YobiAction* rideActor44; // 原+44；骑乘对象，复用地图实体运动／绘制，非拥有引用。
    std::int32_t transitionProgress48; // 原+48；43E490各过渡阶段的有符号进度，阶段2可同次回调多次递增；46A700清零。
    YobiAction* statusIcon4C; // 原+4C；按地图状态选图的动态图标，具体业务未核，非拥有引用。
};

static_assert(std::is_standard_layout_v<MapActorPayload>);

static_assert(std::is_trivially_copyable_v<MapActorPayload>);

static_assert(offsetof(MapActorPayload, overheadMarker04) == 0x08);

static_assert(offsetof(MapActorPayload, transitionEffect08) == 0x10);

static_assert(offsetof(MapActorPayload, statusIcon1AF4D_0C) == 0x18);

static_assert(offsetof(MapActorPayload, statusIcon1AF4E_10) == 0x20);

static_assert(offsetof(MapActorPayload, chatDeadline14) == 0x28);

// CTM01：载荷按sizeof分配，64位时间槽之后采用本地布局。
static_assert(sizeof(MapActorPayload::chatDeadline14) == 8);

// 原函数：0x004424B0。
void UpdateMapActorPathMovement_4424B0(YobiAction* action); // 完整逐帧推进与当前位置 CryptInt 更新。
// 原43E490：完整阶段0..3及默认分支；非零阻断4417E0后续处理。
std::int32_t UpdateMapActorTransitionPhase_43E490(YobiAction* action);
// 原43DD00：按字段消费EF挂件、骑乘及附属实体，返回下一字段序号。
std::int32_t ParseMapActorAttachments_43DD00(
    session::ClientSession& session, YobiAction* action, const char* payload, std::int32_t field);
void UpdateMapAppearanceGear(YobiAction* action, std::int32_t image, std::int32_t kind, bool playerReply);

} // namespace detail

} // namespace cg::yobi
