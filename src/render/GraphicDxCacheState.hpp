#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>

struct SDL_Surface;
struct SDL_Texture;
struct SDL_Renderer;

namespace cg::session { class ClientSession; }
namespace cg::resource { struct CachedRuntimeGraphic; }
namespace cg::render {

struct TextureSurface;
struct PaletteCacheItem;
struct GraphicCacheItem32;

inline constexpr std::size_t kTextureNodeCapacity = 4096;

// 原 44C6D0：请求取低 S16；按 3D 接口/能力调整实际尺寸，再创建 CPU 面。
// 非拥有返回值由现有 TextureSurfaceOwner 管理；CPU 后端不区分 memory caps。
TextureSurface* CreateTextureSurface_44C6D0(
    std::int16_t width, std::int16_t height, std::uint32_t colorKey,
    std::uint32_t unusedMemoryCaps);

// 原 44C8B0：两种接口状态都保持请求尺寸，不经过纹理 +2/能力位调整。
TextureSurface* CreatePlainTextureSurface_44C8B0(
    std::int16_t width, std::int16_t height, std::uint32_t colorKey,
    std::uint32_t unusedMemoryCaps);
// render 内部引用；Retain 返回同一地址，Release 在最后引用消失时释放登记项。
// 创建引用由既有缓存生命周期消费；SDL getter 仅借用，不增加引用。
TextureSurface* RetainTextureSurface(TextureSurface* surface) noexcept;
void ReleaseTextureSurface(TextureSurface* surface) noexcept;
SDL_Surface* GetTextureSdlSurface(TextureSurface* surface) noexcept;
// GRT01：CPU 内容变化才重传；GPU 纹理归同一表面所有，renderer 销毁前统一释放。
void MarkTextureSurfaceModified(TextureSurface* surface) noexcept;
// 已修改的半开区域；多次写入合并，首次 GPU 上传仍覆盖整张表面。
void MarkTextureSurfaceModified(TextureSurface* surface, const std::array<std::int32_t, 4>& rectangle) noexcept;
// 预乘仅用于线性Alpha过滤；模式切换重传GPU像素，不改CPU原图。
SDL_Texture* GetTextureGpuTexture(
    TextureSurface* surface, SDL_Renderer* renderer, bool premultiplyAlpha = false) noexcept;
SDL_Texture* GetHdSurfaceTexture(TextureSurface* surface, std::array<float, 4>& source) noexcept;
void RefreshHdSurfaceBindings() noexcept;
void ReleaseRendererGpuTextures(SDL_Renderer* renderer) noexcept;
void AccountAtlasPage(std::uint64_t bytes, bool created) noexcept;
void RecordGraphicTransfer(std::uint64_t bytes) noexcept;

// 预上传面独占创建引用，计入图档字节预算，正式绘制前不挂入图号表。
TextureSurface* CreateSceneTexture(const resource::CachedRuntimeGraphic& graphic,
    const std::uint32_t* colors) noexcept;
bool TransferSceneTexture(TextureSurface& destination, TextureSurface& prepared,
    SDL_Renderer* renderer, bool premultiplyAlpha) noexcept;
void PrepareSceneTextureUploads(SDL_Renderer* renderer, double remainingMs) noexcept;
void DiscardPreparedTextures() noexcept;
void ClaimPreparedIndices(std::uint32_t pixel) noexcept;
void TryUseSceneTexture(std::int32_t imageNo, TextureSurface& destination,
    SDL_Renderer* renderer, bool premultiplyAlpha) noexcept;

// 设备绑定的一份独立持有；缓存中的原生 T* 仍不拥有资源。
class TextureSurfaceBinding final {
public:
    TextureSurfaceBinding() noexcept = default;
    ~TextureSurfaceBinding();
    TextureSurfaceBinding(const TextureSurfaceBinding&) = delete;
    TextureSurfaceBinding& operator=(const TextureSurfaceBinding&) = delete;
    TextureSurfaceBinding(TextureSurfaceBinding&&) = delete;
    TextureSurfaceBinding& operator=(TextureSurfaceBinding&&) = delete;

    // 先保留新面再释放旧面，允许同面重绑；nullptr 表示解绑定。
    void Bind(TextureSurface* surface) noexcept;
    // 同步借用；需要独立持有的查询调用 RetainTextureSurface(Get())。
    TextureSurface* Get() const noexcept { return surface_; }

private:
    TextureSurface* surface_ = nullptr;
};

// 原 0x1C 节点的 x64 字段承载；GRT01 每图一个节点，blockX/Y 为零、next 为空。
// surface 和 next 仅为非拥有引用，表面仍由统一 owner 管理。
struct TextureNode {
    TextureSurface* surface;       // 原 +00：底层 surface 引用，reset 不写。
    std::int32_t imageNo;          // 原 +04：-1 表示解绑。
    std::uint32_t reuseState;      // 原 +08：复用时序，不是上传成功标志。
    std::int16_t blockX;           // 原 +0C：图内块坐标。
    std::int16_t blockY;           // 原 +0E。
    TextureNode* next;             // 原 +10：同图链的下一节点。
    std::int16_t paletteChoice;    // 原 +14：有符号比较用快照。
    std::int16_t paletteVersion;   // 原 +16：有符号比较用快照。
    std::int16_t paletteIndex;     // 原 +18：原 W16 位模式。
    std::uint8_t unknownTail[2];   // 原 +1A/+1B：意义与运行写者未证。
};

static_assert(std::is_standard_layout_v<TextureNode>);
static_assert(std::is_trivially_copyable_v<TextureNode>);
static_assert(sizeof(TextureNode) == 0x28);
static_assert(offsetof(TextureNode, surface) == 0x00);
static_assert(offsetof(TextureNode, imageNo) == 0x08);
static_assert(offsetof(TextureNode, reuseState) == 0x0C);
static_assert(offsetof(TextureNode, blockX) == 0x10);
static_assert(offsetof(TextureNode, blockY) == 0x12);
static_assert(offsetof(TextureNode, next) == 0x18);
static_assert(offsetof(TextureNode, paletteChoice) == 0x20);
static_assert(offsetof(TextureNode, paletteVersion) == 0x22);
static_assert(offsetof(TextureNode, paletteIndex) == 0x24);
static_assert(offsetof(TextureNode, unknownTail) == 0x26);

// 原0x10字节DX条目的x64承载，追加AF406动作/Coordinate元数据；引用均非拥有。
struct DxGraphicEntry {
    TextureNode* head;          // 原 +00 的非拥有节点引用。
    std::uint16_t width;       // 原 +04 的 W16 位模式。
    std::uint16_t height;      // 原 +06 的 W16 位模式。
    PaletteCacheItem* palette; // 原 +08 的非拥有调色板引用。
    std::uint8_t value0C;     // 原 +0C，意义未证。
    std::uint8_t value0D;     // 原 +0D，意义未证。
    std::uint8_t flag;        // 原 +0E。
    std::uint8_t value0F;     // 原 +0F，意义未证。
    std::uint16_t animeActionFlags; // AF406：4.06图形缓存+24，20B动作头+0E完整属性。
    std::int16_t coordinateX; // AF406：4.06图形表+18，Coordinate独立坐标，不含动画帧偏移。
    std::int16_t coordinateY; // AF406：4.06图形表+1A。
};

static_assert(std::is_standard_layout_v<DxGraphicEntry>);
static_assert(std::is_trivially_copyable_v<DxGraphicEntry>);
static_assert(sizeof(DxGraphicEntry) == 0x28);
static_assert(offsetof(DxGraphicEntry, head) == 0);
static_assert(offsetof(DxGraphicEntry, width) == 0x08);
static_assert(offsetof(DxGraphicEntry, height) == 0x0A);
static_assert(offsetof(DxGraphicEntry, palette) == 0x10);
static_assert(offsetof(DxGraphicEntry, value0C) == 0x18);
static_assert(offsetof(DxGraphicEntry, animeActionFlags) == 0x1C);
static_assert(offsetof(DxGraphicEntry, coordinateX) == 0x1E);
static_assert(offsetof(DxGraphicEntry, coordinateY) == 0x20);

// 普通图沿用原图号的色表引用规则。CPU 可传入随像素读出的 BGR，图集只在缺表时从包读取。
const std::uint32_t* ResolveGraphicColors(DxGraphicEntry& entry, std::int32_t imageNo,
    bool original, const std::uint8_t* embeddedBgr, bool loadEmbedded = false);

// RMO01：每页256项，页内地址在资源表寿命内稳定；只读空页不分配。
class GraphicDxCache final {
public:
    explicit GraphicDxCache(std::int32_t capacity) noexcept;
    ~GraphicDxCache();
    bool IsAllocated() const noexcept { return pages_ != nullptr; }
    const DxGraphicEntry& Read(std::uint32_t imageNo) const noexcept;
    DxGraphicEntry* Find(std::uint32_t imageNo) noexcept;
    // 首次写入清零整页；失败返回空，由资源加载入口传递。
    DxGraphicEntry* Ensure(std::uint32_t imageNo) noexcept;
    void InvalidateReferences(std::int32_t count) noexcept;

private:
    static constexpr std::size_t kEntriesPerPage = 256;
    std::size_t pageCount_ = 0;
    std::unique_ptr<std::unique_ptr<DxGraphicEntry[]>[]> pages_;
};

// 原103CFA4的唯一拥有入口仍为GraphicAlloc/FreePrimaryGraphicResourceTables。
extern GraphicDxCache* gGraphicDxCache103CFA4;

// 原 [1020F08,103CF08) 的节点池与 103CF24/103CF20 两个独立 W32 槽。
extern std::array<TextureNode, kTextureNodeCapacity> gTextureNodes; // 原全局：0x01020F08。
extern std::int32_t gTextureNodeCount; // 原全局：0x0103CF24。
extern std::int32_t gTextureScanIndex; // 原全局：0x0103CF20。
extern std::int32_t gTexturePreferredCount; // 原 103CF9C。
extern std::int32_t gTextureFallbackCount;  // 原 103CF98。
extern std::int32_t gTextureSizeW;          // 原 103CF2C，BuildSurfaceCache 取低 S16。
extern std::int32_t gTextureSizeH;          // 原 103CF28，BuildSurfaceCache 取低 S16。

// 原 523310：清扫描下标，按实际节点数仅解绑图号、复用状态和 next。
void ResetTextureNodes_523310() noexcept;

// 原 523350：按动态容量失效 DX 表的 head/palette；返回原 16B 步长偏移。
std::int32_t InvalidateGraphicRefs_523350() noexcept;

// 同一套图档的设备重建期间，保留节点和 CPU 像素，仅丢弃旧设备的纹理。
void BeginGraphicTextureRebuild() noexcept;
void EndGraphicTextureRebuild() noexcept;
void InvalidateIndependentGraphicTextures() noexcept;

// 原 5231A0：构建共享 AutoMap/Temp 与 4096 个节点槽，按需分配表面。
std::int32_t BuildSurfaceCache_5231A0();

// 原 5222D0：恒空参数路径，按共享宽高领取节点，新节点从当前帧开始保护。
void TakeGraphicDxCache_5222D0(std::int32_t imageNo, void* /*unusedSource*/);

// 原 520B10：版本/限流检查后上传真实索引像素；读图失败返回 0，其余路径返回 1。
std::int32_t LoadGraphicTexture_520B10(const GraphicCacheItem32* graphic, TextureNode* texture);

// 原 451310：将整张节点面填为零；唯一已见 caller 弃 DX7 返回值。
void FillTextureBlack_451310(TextureSurface* surface) noexcept;

// 原 450400 的 32 位写入段：source 指向共享索引像素区，palette 为空时用 AutoMap。
// x/y 按原源行计算，源行倒退、目标行按节点面宽度前进；调用者提供有效像素范围。
void LoadTextureFromBuffer32_450400(
    TextureSurface* surface, std::int32_t x, std::int32_t y,
    std::int32_t width, std::int32_t height,
    const std::uint8_t* source, std::int32_t sourceWidth,
    const std::uint32_t* palette) noexcept;

// 原 Destroy@44C408–44C435：按动态实际 count 释放并清非空节点面。
void ReleaseTextureNodeSurfaces_44C408() noexcept;
void ClearBinTextureCaches() noexcept;

// 原 44CD80：按完整 surface 地址、图号、S16 调色板和键矩形复用/生成变换面。
// 两种矩形均为四项 S32；原函数直接把 sourceRectangle 的 right/bottom 当循环宽高。
TextureSurface* TransformTextureSurface_44CD80(
    session::ClientSession& session,
    TextureSurface* source, std::int32_t imageNo, std::int16_t paletteIndex,
    std::uint8_t flipX, std::uint8_t flipY,
    const std::int32_t* sourceRectangle, const std::int32_t* keyRectangle);

} // namespace cg::render
