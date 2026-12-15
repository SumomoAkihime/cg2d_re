#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace cg::resource::animation::detail {
struct MainSlot;
struct ActionEntry;
struct CoordinateEntry;
struct CacheActionEntry;
} // namespace cg::resource::animation::detail

namespace cg::resource::animation {

// AF406：20字节动作头+0x0E属性；与AnimeInfo格式位、帧音效flag分别存储。
enum AnimeActionFlag : std::uint16_t {
    AnimeActionFlag_RevLeft = 0x0001,
    AnimeActionFlag_RevTop = 0x0002,
    AnimeActionFlag_LockPal = 0x0004,
    AnimeActionFlag_Light = 0x0008,
    AnimeActionFlag_Field = 0x0010,
    AnimeActionFlag_Shield = 0x0020,
    AnimeActionFlag_Title = 0x0040, // AT01自定义：底部中心贴人物顶部中心，本人物挂件组置顶。
    AnimeActionFlag_LockPos = 0x0080, // 不叠加人物Coordinate，仍可叠加坐骑Coordinate。
    AnimeActionFlag_ChPal = 0x0100, // 仅保留资源位值；图档前两字节指定调色板的消费未证。
    AnimeActionFlag_Wing = 0x0200, // 主挂件方向遮挡、动作及部分帧跟随。
};

// 原 gAnimate 记录为 0x24 字节；三个原 W32 指针在 x64 承载为原生指针。
struct AnimateRecord {
    std::uint32_t animeNo;                   // 原 +00，查询与排序键。
    std::uint16_t count;                     // 原 +04，action 数量。
    std::uint16_t coordinateCount;           // 原 +06。
    std::int16_t fileIndex;                  // 原 +08。
    std::uint16_t value0A;                   // 原 +0A，意义未证。
    std::uint32_t offset;                    // 原 +0C。
    detail::MainSlot* listNode;              // 原 +10，指向主索引链的实际槽。
    std::uint32_t coordinateOffset;          // 原 +14。
    detail::ActionEntry* actionList;         // 原 +18，45B760生产的动作子表。
    detail::CoordinateEntry* coordinates;   // 原 +1C，45C150生产的8B坐标表。
    std::uint16_t flag;                      // 原 +20。
    std::array<std::uint8_t, 2> value22;    // 原 +22/+23，意义未证。
};

// 原 9A4A5C 独立的 0x24 字节缓存记录；+18/+1C 是可释放引用。
struct AnimeCacheRecord {
    std::array<std::uint32_t, 6> values;  // 原 +00..+17，字段暂不拆分。
    detail::CacheActionEntry* actionList; // 原 +18，仅已证24B前缀/可释放帧引用。
    void* buffer;                         // 原 +1C，可释放缓冲。
    std::array<std::uint8_t, 4> tail;     // 原 +20..+23，意义未证。
};

static_assert(std::is_standard_layout_v<AnimateRecord>);
static_assert(std::is_trivially_copyable_v<AnimateRecord>);
static_assert(sizeof(AnimateRecord) == 0x38);
static_assert(offsetof(AnimateRecord, animeNo) == 0);
static_assert(offsetof(AnimateRecord, listNode) == 0x10);
static_assert(offsetof(AnimateRecord, coordinateOffset) == 0x18);
static_assert(offsetof(AnimateRecord, actionList) == 0x20);
static_assert(offsetof(AnimateRecord, coordinates) == 0x28);
static_assert(offsetof(AnimateRecord, flag) == 0x30);
static_assert(std::is_standard_layout_v<AnimeCacheRecord>);
static_assert(std::is_trivially_copyable_v<AnimeCacheRecord>);
static_assert(sizeof(AnimeCacheRecord) == 0x30);
static_assert(offsetof(AnimeCacheRecord, actionList) == 0x18);
static_assert(offsetof(AnimeCacheRecord, buffer) == 0x20);

// 原9A4A58/9A4A60/9A4A4C；RAC01按唯一AnimeNo分配，额外保留原查找包含上界的空槽。
extern AnimateRecord* gAnimateRecords9A4A58; // 原全局：0x009A4A58。
extern AnimeCacheRecord* gAnimateCache9A4A5C; // 原全局：0x009A4A5C。
extern std::int32_t gAnimateCount9A4A60; // 原全局：0x009A4A60。
extern std::int32_t gMaxAnimateCount9A4A4C; // 原全局：0x009A4A4C。

// 原 45B420：qsort 的无符号首 W32 升序比较。
std::int32_t __cdecl Compare_45B420(const void* left, const void* right);

// 原 45B390/45B400：包含上界，跨度不足 10 时顺扫。
std::int32_t __cdecl BinarySearch_45B390(
    std::uint32_t animeNo, std::int32_t min, std::int32_t max);
// 原函数：0x0045B400。
std::int32_t __cdecl GetIndex_45B400(std::uint32_t animeNo);

// 原[45BB20,45BEE1)；BLM01按配置组去重／覆盖与排序，空／缺文件组跳过。
// 数据、Info路径顺序保持；0成功、3读取／分配失败、5动作数量异常。
std::int32_t AnimeInit_45BB20(
    wchar_t* const* dataPaths, wchar_t* const* infoPaths);

// RAC01：只扫描最终动画的帧／共享坐标依赖，不发布播放缓存或图形元数据。
bool RetainAnimationGraphicReferences();

// 原[45C040,45C146)；BLM01每个成功坐标文件替换全部配置组的共享来源。包内指定坐标加载失败返回 false。
bool CoordLoadInit_45C040(wchar_t* const* dataPaths, wchar_t* const* infoPaths);

// BLM01：关闭唯一共享坐标句柄并清空全部别名，供来源替换和退出共同调用。
void CloseCoordinateFiles();

// 原 [45B760,45BB1F)：复用或领取主索引槽，读 action/帧，再加载坐标并发布计数。
// 定位失败或短读时不发布缺损的动作与坐标，已占用的缓存槽可继续复用。
std::int32_t AnimeLoadAction_45B760(std::int32_t index);

// 读取失败返回 false，未命中时返回 true 且 selected 为空。重复动作按原序取首条。
bool ResolveAnimationAction(std::int32_t index, std::int32_t direction, std::int32_t action,
    const detail::ActionEntry*& selected);

// 在已装入的动画段中查任意全局图号，允许坐骑引用其他动画的图。未命中返回空。
// 返回值和动作指针都只在当前动画缓存槽有效期内可用。
const detail::CoordinateEntry* FindAnimationCoordinate(std::int32_t index, std::uint32_t graphicIndex);

// 原退出链；BLM01动画文件扩为32槽，同时关闭坐标共享句柄，再清理活动槽。
// 原函数：0x0045BEF0。
std::int32_t AnimeUnload_45BEF0(); // 32槽文件关闭后256主槽清理，真实末返回。
// 原函数：0x0045BF20。
std::int32_t CloseFlaggedAnimationFilesAndClearCache_45BF20(); // 32槽flag关闭后256P4槽清理，已批FILE引用清空保。
// NSM01：进程退出兼容启动前缀；文件按实际owner关闭，未分配的表不遍历槽。
void ShutdownAnimationResources();

} // namespace cg::resource::animation
