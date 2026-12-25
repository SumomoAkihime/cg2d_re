#include "cg/render/SurfaceState.hpp"
#include "cg/session/ClientSession.hpp"

#include "cg/platform/MainLoop.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/render/Palette.hpp"
#include "cg/render/RendererResources.hpp"
#include "cg/render/SdlPresenter.hpp"

#include "BackTextDrawing.hpp"
#include "GraphicDxCacheState.hpp"
#include "LegacyTextureDrawing.hpp"
#include "../world/WorldMapState.hpp"

#include <SDL3/SDL_surface.h>

#include <algorithm>
#include <bit>
#include <memory>
#include <new>
#include <utility>

namespace cg::render {

TextureSurface* gCpuTempSurface = nullptr; // 原Temp面的非拥有指针；创建／释放仍归本模块。

struct CpuBackStorage {
    // CPU 视图与 GDI DIB 共用此映射；逻辑容量仍为可见帧加一个额外像素。
    HANDLE mapping = nullptr;
    std::uint32_t* pixels = nullptr;
    HBITMAP textBitmap = nullptr;
    HDC textDc = nullptr;
    HGDIOBJ previousBitmap = nullptr;
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> blitSurface {
        nullptr, SDL_DestroySurface
    };

    void ReleaseTextDc() noexcept
    {
        if (textDc == nullptr) {
            return;
        }
        static_cast<void>(::GdiFlush());
        static_cast<void>(::SelectObject(textDc, previousBitmap));
        static_cast<void>(::DeleteDC(textDc));
        textDc = nullptr;
        previousBitmap = nullptr;
        SDL_UnlockSurface(blitSurface.get());
    }

    ~CpuBackStorage()
    {
        ReleaseTextDc();
        blitSurface.reset();
        if (textBitmap != nullptr) {
            static_cast<void>(::DeleteObject(textBitmap));
        }
        if (pixels != nullptr) {
            static_cast<void>(::UnmapViewOfFile(pixels));
        }
        if (mapping != nullptr) {
            static_cast<void>(::CloseHandle(mapping));
        }
    }
};

// 原 556300..556302，仅描边模式为 256 号色读取；后续地址为独立字符串。
static constexpr std::uint8_t kOutlineExtraColors[1][3] {{0xA2, 0xE8, 0xFF}};

static std::unique_ptr<CpuBackStorage> gCpuBackSurface;
static TextureSurface* gCpuAutoMapSurface = nullptr;


// GRT01：Temp／表面复制直接进入 GPU Back，保留无色键、无混合语义。
static bool CopyTextureToGpuBack(TextureSurface* surface, const SDL_Rect& source, const SDL_Rect& destination) noexcept
{
    SDL_Surface* const input = GetTextureSdlSurface(surface);
    SDL_Surface* const back = GetCpuBackSdlSurface();
    if (((input->flags | back->flags) & SDL_SURFACE_LOCKED) != 0) { return false; }
    return DrawGpuTexture(surface,
        {static_cast<float>(source.x), static_cast<float>(source.y),
         static_cast<float>(source.x + source.w), static_cast<float>(source.y + source.h)},
        {static_cast<float>(destination.x), static_cast<float>(destination.y),
         static_cast<float>(destination.x + destination.w), static_cast<float>(destination.y + destination.h)},
        0xFFFFFFFFu, LegacyTextureBlend::One, LegacyTextureBlend::Zero);
}

// 原等待型 BltFast 不启用源色键；只在同步复制范围内改变 SDL 包装标志。
static bool BlitWithoutSourceColorKey(
    SDL_Surface* source, const SDL_Rect& sourceRect,
    SDL_Surface* destination, const SDL_Rect& destinationRect) noexcept
{
    if (((source->flags | destination->flags) & SDL_SURFACE_LOCKED) != 0) {
        return false;
    }
    const bool hadColorKey = SDL_SurfaceHasColorKey(source);
    std::uint32_t colorKey = 0;
    if (hadColorKey) {
        if (!SDL_GetSurfaceColorKey(source, &colorKey)
            || !SDL_SetSurfaceColorKey(source, false, colorKey)) {
            return false;
        }
    }
    const bool copied = SDL_BlitSurfaceUnchecked(source, &sourceRect, destination, &destinationRect);
    if (hadColorKey && !SDL_SetSurfaceColorKey(source, true, colorKey)) {
        return false;
    }
    return copied;
}

// 原 44F330/44FC20 的公共投影顺序；取色类型及两组闪烁槽由各入口提供。
template <typename Pixel, typename ReadColor>
static std::int32_t DrawAutoMap32(
    const std::int32_t x, const std::int32_t y, const Pixel* source,
    const std::int32_t width, const std::int32_t height,
    std::uint16_t& blink, std::uint64_t& tick, const ReadColor readColor)
{
    constexpr auto failure = std::bit_cast<std::int32_t>(0x80004005u);
    constexpr auto surfaceBusy = std::bit_cast<std::int32_t>(0x887601AEu);
    TextureRectangle rectangle {0, 0, 2 * (width + height) + 2, width + height + 2};
    SDL_Surface* const surface = GetTextureSdlSurface(gCpuAutoMapSurface);
    if (surface == nullptr) {
        return failure;
    }
    const SDL_Rect fillRect {0, 0, rectangle[2], rectangle[3]};
    if ((surface->flags & SDL_SURFACE_LOCKED) == 0) {
        static_cast<void>(SDL_FillSurfaceRect(surface, &fillRect, 0));
    }
    if ((surface->flags & SDL_SURFACE_LOCKED) != 0) {
        return surfaceBusy;
    }
    if (!SDL_LockSurface(surface)) {
        return failure;
    }

    const std::int32_t pitch = surface->pitch >> 2;
    auto* const pixels = static_cast<std::uint32_t*>(surface->pixels);
    // R09／GRT02：保留投影与四点顺序，旧黑色色键在生产端直接编码为零 Alpha。
    const auto writePixel = [surface, pitch, pixels](
        const std::int32_t px, const std::int32_t py, const std::uint32_t color) {
        if (px >= 0 && px < surface->w && py >= 0 && py < surface->h) {
            const std::uint32_t rgb = color & 0x00FFFFFFu;
            pixels[py * pitch + px] = rgb == 0 ? 0u : rgb | 0xFF000000u;
        }
    };
    for (std::int32_t row = 0; row < height; ++row) {
        const std::int32_t baseX = 1 + row * 2;
        const std::int32_t baseY = width + 1 + row;
        for (std::int32_t column = 0; column < width; ++column) {
            const std::uint32_t color = readColor(source[column]);
            const std::int32_t px = baseX + column * 2;
            const std::int32_t py = baseY - column;
            writePixel(px - 1, py, color);
            writePixel(px, py, color);
            writePixel(px + 1, py, color);
            writePixel(px, py - 1, color);
        }
        source += width;
    }

    const std::uint32_t centerColor = blink != 0 ? 0xFFFFFFu : 1u;
    if (tick + 1000u <= platform::ReadTickCount64()) {
        tick = platform::ReadTickCount64();
        blink = static_cast<std::uint16_t>((static_cast<std::uint8_t>(blink) - 1) & 1);
    }
    const std::int32_t center = pitch * (width + 1) + 1
        + height * (pitch + 2) / 2 - width * (pitch - 2) / 2;
    const auto writeCursor = [pitch, centerColor, &writePixel](const std::int32_t index) {
        writePixel(index % pitch, index / pitch, centerColor);
    };
    writeCursor(center - 1);
    writeCursor(center);
    writeCursor(center + 1);
    writeCursor(center - pitch);
    SDL_UnlockSurface(surface);
    MarkTextureSurfaceModified(gCpuAutoMapSurface,
        {0, 0, std::min(fillRect.w, surface->w), std::min(fillRect.h, surface->h)});

    std::int32_t destinationX = x + 17;
    std::int32_t destinationY = 117 - width + y;
    if (destinationX < 0) {
        rectangle[0] -= destinationX;
        destinationX = 0;
    }
    if (destinationX + rectangle[2] - rectangle[0] > GetCpuSurfaceWidth()) {
        rectangle[2] = rectangle[0] - destinationX + GetCpuSurfaceWidth();
    }
    if (destinationY < 0) {
        rectangle[1] -= destinationY;
        destinationY = 0;
    }
    if (destinationY + rectangle[3] - rectangle[1] > GetCpuSurfaceHeight()) {
        rectangle[3] = rectangle[1] - destinationY + GetCpuSurfaceHeight();
    }
    // 小尺寸窗口的作业面同样已被裁剪，复制只消费实际存在的源像素。
    rectangle[2] = std::min(rectangle[2], surface->w);
    rectangle[3] = std::min(rectangle[3], surface->h);
    if (rectangle[2] <= rectangle[0] || rectangle[3] <= rectangle[1]) {
        return 0;
    }
    const TextureRectangle destination {
        destinationX, destinationY,
        destinationX + rectangle[2] - rectangle[0],
        destinationY + rectangle[3] - rectangle[1]
    };
    return BlitTextureToBack(gCpuAutoMapSurface, rectangle, destination, true);
}


std::int32_t GetCpuSurfaceWidth() noexcept { return platform::gWindowWidth; }
std::int32_t GetCpuSurfaceHeight() noexcept { return platform::gWindowHeight; }
std::size_t GetCpuSurfacePitchPixels() noexcept
{
    return static_cast<std::size_t>(GetCpuSurfaceWidth());
}
std::size_t GetCpuSurfacePitchBytes() noexcept
{
    return GetCpuSurfacePitchPixels() * sizeof(std::uint32_t);
}
std::size_t GetCpuSurfacePixelCount() noexcept
{
    return GetCpuSurfacePitchPixels() * static_cast<std::size_t>(GetCpuSurfaceHeight());
}

static std::unique_ptr<CpuBackStorage> CreateBackStorage(const int width, const int height) noexcept
{
    std::unique_ptr<CpuBackStorage> pending(new (std::nothrow) CpuBackStorage {});
    if (!pending) return nullptr;
    const auto pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    const std::size_t storageBytes =
        (pixelCount + 1) * sizeof(std::uint32_t);
    pending->mapping = ::CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
        static_cast<DWORD>(storageBytes), nullptr);
    if (pending->mapping == nullptr) {
        return nullptr;
    }
    pending->pixels = static_cast<std::uint32_t*>(::MapViewOfFile(
        pending->mapping, FILE_MAP_ALL_ACCESS, 0, 0, storageBytes));
    if (pending->pixels == nullptr) {
        return nullptr;
    }
    std::uninitialized_value_construct_n(pending->pixels, pixelCount + 1);
    pending->blitSurface.reset(SDL_CreateSurfaceFrom(
        width, height, SDL_PIXELFORMAT_XRGB8888,
        pending->pixels, width * static_cast<int>(sizeof(std::uint32_t))));
    if (pending->blitSurface == nullptr) {
        return nullptr;
    }
    return pending;
}

bool CreateCpuBackSurface() noexcept
{
    gCpuBackSurface = CreateBackStorage(GetCpuSurfaceWidth(), GetCpuSurfaceHeight());
    return gCpuBackSurface != nullptr;
}

// 首帧呈现前仍由此处持有旧画布，失败回退不再次分配。
static std::unique_ptr<CpuBackStorage> gPreviousBack;
static TextureSurface* gPreviousAutoMap = nullptr;
static TextureSurface* gPreviousTemp = nullptr;

bool CanResizeRenderer() noexcept
{
    return gRenderer && gCpuBackSurface && !gPreviousBack && !gCpuBackSurface->textDc
        && (gCpuBackSurface->blitSurface->flags & SDL_SURFACE_LOCKED) == 0;
}

bool ResizeRendererFrameResources(const int width, const int height) noexcept
{
    if (!CanResizeRenderer()) return false;
    if (width == GetRendererLogicalWidth() && height == GetRendererLogicalHeight()) {
        return ResizeRendererPresenter(width, height);
    }
    auto back = CreateBackStorage(width, height);
    if (!back) return false;
    using SurfaceOwner = std::unique_ptr<TextureSurface, decltype(&ReleaseTextureSurface)>;
    SurfaceOwner autoMap(CreatePlainTextureSurface_44C8B0(
        static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), 0, 0x800), ReleaseTextureSurface);
    SurfaceOwner temp(CreatePlainTextureSurface_44C8B0(
        static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), 0, 0x4000), ReleaseTextureSurface);
    if (!autoMap || !temp || !ResizeRendererPresenter(width, height)) return false;

    // 原设备保留，先重定向借用再交换所有权。
    RebindLegacyTextureBack(GetRendererTextureDevice(), back->blitSurface.get());
    gCpuBackSurface.swap(back);
    gPreviousBack = std::move(back);
    gPreviousAutoMap = std::exchange(gCpuAutoMapSurface, autoMap.release());
    gPreviousTemp = std::exchange(gCpuTempSurface, temp.release());
    SetRendererLogicalSize(width, height);
    return true;
}

void FinishRendererResize(const bool commit) noexcept
{
    FinishPresenterResize(commit);
    if (!gPreviousBack) return;
    if (!commit) {
        gCpuBackSurface.swap(gPreviousBack);
        std::swap(gCpuAutoMapSurface, gPreviousAutoMap);
        std::swap(gCpuTempSurface, gPreviousTemp);
        auto* const back = gCpuBackSurface->blitSurface.get();
        RebindLegacyTextureBack(GetRendererTextureDevice(), back);
        SetRendererLogicalSize(back->w, back->h);
    }
    gPreviousBack.reset();
    ReleaseTextureSurface(std::exchange(gPreviousAutoMap, nullptr));
    ReleaseTextureSurface(std::exchange(gPreviousTemp, nullptr));
}

// 原函数：0x00452840。
std::int32_t DrawMapEffects32_452840(session::ClientSession& session)
{
    constexpr auto failure = std::bit_cast<std::int32_t>(0x80004005u);
    constexpr auto surfaceBusy = std::bit_cast<std::int32_t>(0x887601AEu);
    SDL_Surface* const back = GetCpuBackSdlSurface();
    if (back == nullptr) {
        return failure;
    }
    if ((back->flags & SDL_SURFACE_LOCKED) != 0) {
        return surfaceBusy;
    }
    if (session.WorldScene().mapEffects.active == nullptr) { return 0; }
    if (!SynchronizeBackToCpu()) { return failure; }
    if (!SDL_LockSurface(back)) {
        return failure;
    }

    const std::int32_t pitch = back->pitch >> 2;
    auto* const pixels = static_cast<std::uint32_t*>(back->pixels);
    const world::MapEffectRecord* record = session.WorldScene().mapEffects.active;
    while (record != nullptr) {
        const std::int32_t x = record->x;
        if (x >= 0 && x < back->w - 4) {
            const std::int32_t y = record->y;
            if (y >= 0 && y < back->h - 12) {
                std::uint32_t* const point = pixels + y * pitch + x;
                const std::uint16_t kind = record->kind;
                switch (kind) {
                case 1:
                    point[0] = gPaletteAutoMap[143];
                    point[pitch] = gPaletteAutoMap[143];
                    point[2 * pitch + 1] = gPaletteAutoMap[143];
                    point[3 * pitch + 1] = gPaletteAutoMap[143];
                    break;
                case 2: {
                    const std::uint16_t variant = record->variant;
                    if (variant == 0) {
                        point[0] = gPaletteAutoMap[161];
                        point[1] = gPaletteAutoMap[159];
                        point[2] = gPaletteAutoMap[161];
                        point[pitch] = gPaletteAutoMap[159];
                        point[pitch + 1] = gPaletteAutoMap[159];
                        point[pitch + 2] = gPaletteAutoMap[159];
                        point[2 * pitch] = gPaletteAutoMap[161];
                        point[2 * pitch + 1] = gPaletteAutoMap[159];
                        point[2 * pitch + 2] = gPaletteAutoMap[161];
                    } else if (variant == 1) {
                        point[0] = gPaletteAutoMap[162];
                        point[1] = gPaletteAutoMap[159];
                        point[2] = gPaletteAutoMap[159];
                        point[3] = gPaletteAutoMap[162];
                        point[pitch] = gPaletteAutoMap[159];
                        point[pitch + 1] = gPaletteAutoMap[159];
                        point[pitch + 2] = gPaletteAutoMap[159];
                        point[pitch + 3] = gPaletteAutoMap[159];
                        point[2 * pitch] = gPaletteAutoMap[159];
                        point[2 * pitch + 1] = gPaletteAutoMap[159];
                        point[2 * pitch + 2] = gPaletteAutoMap[159];
                        point[2 * pitch + 3] = gPaletteAutoMap[159];
                        point[3 * pitch] = gPaletteAutoMap[162];
                        point[3 * pitch + 1] = gPaletteAutoMap[159];
                        point[3 * pitch + 2] = gPaletteAutoMap[159];
                        point[3 * pitch + 3] = gPaletteAutoMap[162];
                    }
                    break;
                }
                case 3:
                    if (record->variant <= 1 && (x == 0 || y == 0)) {
                        break; // 两种中心图案还会向左、向上写一像素。
                    }
                    switch (record->variant) {
                    case 0:
                        point[-pitch - 1] = gPaletteAutoMap[8];
                        point[-pitch] = gPaletteAutoMap[255];
                        point[-pitch + 1] = gPaletteAutoMap[8];
                        point[-1] = gPaletteAutoMap[255];
                        point[0] = gPaletteAutoMap[255];
                        point[1] = gPaletteAutoMap[255];
                        point[pitch - 1] = gPaletteAutoMap[8];
                        point[pitch] = gPaletteAutoMap[255];
                        point[pitch + 1] = gPaletteAutoMap[8];
                        break;
                    case 1:
                        point[-pitch] = gPaletteAutoMap[251];
                        point[-1] = gPaletteAutoMap[251];
                        point[0] = gPaletteAutoMap[251];
                        point[1] = gPaletteAutoMap[251];
                        point[pitch] = gPaletteAutoMap[251];
                        break;
                    case 2:
                        point[0] = gPaletteAutoMap[251];
                        point[1] = gPaletteAutoMap[255];
                        point[pitch] = gPaletteAutoMap[255];
                        point[pitch + 1] = gPaletteAutoMap[251];
                        break;
                    case 3:
                        point[0] = gPaletteAutoMap[255];
                        point[1] = gPaletteAutoMap[251];
                        point[pitch] = gPaletteAutoMap[251];
                        point[pitch + 1] = gPaletteAutoMap[255];
                        break;
                    case 4:
                        point[0] = gPaletteAutoMap[251];
                        point[1] = gPaletteAutoMap[193];
                        point[pitch] = gPaletteAutoMap[193];
                        point[pitch + 1] = gPaletteAutoMap[193];
                        break;
                    case 5:
                        point[0] = gPaletteAutoMap[198];
                        break;
                    case 6:
                        point[0] = gPaletteAutoMap[193];
                        break;
                    case 7:
                        point[0] = gPaletteAutoMap[208];
                        break;
                    case 8:
                        point[0] = gPaletteAutoMap[251];
                        break;
                    }
                    break;
                case 4: {
                    const std::uint16_t variant = record->variant;
                    const std::uint16_t phase = record->phase;
                    std::uint32_t color;
                    if (variant == 0) {
                        color = gPaletteAutoMap[phase == 0 ? 223 : phase == 1 ? 217 : 159];
                    } else if (variant == 1) {
                        color = gPaletteAutoMap[phase == 0 ? 212 : phase == 1 ? 208 : 159];
                    } else if (variant == 2) {
                        color = gPaletteAutoMap[phase == 0 ? 130 : phase == 1 ? 147 : 159];
                    } else if (phase == 0) {
                        color = gPaletteAutoMap[116];
                    } else {
                        color = gPaletteAutoMap[99];
                        if (phase != 1) {
                            color = gPaletteAutoMap[159];
                        }
                    }
                    std::int32_t height = record->value2C;
                    std::int32_t row = 0;
                    if (height > 0) {
                        do {
                            std::int32_t width = record->value28;
                            std::int32_t column = 0;
                            if (width > 0) {
                                do {
                                    const std::int32_t localX = record->value20 + column;
                                    if (localX >= 0 && localX < back->w - x) {
                                        const std::int32_t localY = record->value24 + row;
                                        if (localY >= 0 && localY < back->h - y) {
                                            // point 已含记录原点，按原点右下方的剩余尺寸裁剪。
                                            point[localY * pitch + localX] = color;
                                        }
                                    }
                                    width = record->value28;
                                    ++column;
                                } while (column < width);
                            }
                            height = record->value2C;
                            ++row;
                        } while (row < height);
                    }
                    break;
                }
                }
            }
        }
        record = record->next;
    }
    SDL_UnlockSurface(back);
    MarkCpuBackModified();
    return 0;
}

// 原函数：0x00453580。
std::int32_t DrawMapEffects_453580(session::ClientSession& session)
{
    return DrawMapEffects32_452840(session);
}

// 原函数：0x0044F330。
std::int32_t DrawIndexedAutoMap32_44F330(
    const std::int32_t x, const std::int32_t y, const std::uint8_t* const source,
    const std::int32_t width, const std::int32_t height)
{
    // 本入口独立保存闪烁状态；renderer重建不重置。
    static std::uint16_t blinkPhase = 0; // 原全局：0x0062B07C。
    static std::uint64_t lastBlinkTick = 0; // 原全局：0x0062B080。
    return DrawAutoMap32(x, y, source, width, height,
        blinkPhase, lastBlinkTick,
        [](const std::uint8_t index) {
            const std::uint32_t color = GetAutoMapPaletteRgb(index);
            return color == 0 ? 1u : color;
        });
}

// 原函数：0x0044FC20。
std::int32_t DrawColorAutoMap32_44FC20(
    const std::int32_t x, const std::int32_t y, const std::uint32_t* const source,
    const std::int32_t width, const std::int32_t height)
{
    // 本入口独立保存闪烁状态；renderer重建不重置。
    static std::uint16_t blinkPhase = 0; // 原全局：0x0062B094。
    static std::uint64_t lastBlinkTick = 0; // 原全局：0x0062B098。
    return DrawAutoMap32(x, y, source, width, height,
        blinkPhase, lastBlinkTick,
        [](const std::uint32_t color) {
            const std::uint32_t rgb = color & 0x00FFFFFFu;
            return rgb == 0 ? 1u : rgb;
        });
}

// 原函数：0x0044F5C0。
std::int32_t DrawIndexedAutoMap_44F5C0(
    const std::int32_t x, const std::int32_t y, const std::uint8_t* const source,
    const std::int32_t width, const std::int32_t height)
{
    return DrawIndexedAutoMap32_44F330(x, y, source, width, height);
}

// 原函数：0x0044FEB0。
std::int32_t DrawColorAutoMap_44FEB0(
    const std::int32_t x, const std::int32_t y, const std::uint32_t* const source,
    const std::int32_t width, const std::int32_t height)
{
    return DrawColorAutoMap32_44FC20(x, y, source, width, height);
}

bool CreateCpuAutoMapSurface() noexcept
{
    gCpuAutoMapSurface = CreatePlainTextureSurface_44C8B0(
        static_cast<std::int16_t>(GetCpuSurfaceWidth()), static_cast<std::int16_t>(GetCpuSurfaceHeight()), 0, 0x800);
    if (gCpuAutoMapSurface == nullptr) {
        return false;
    }
    // GRT02：DrawAutoMap32 已将零色色键编码为 Alpha，上传无需再转换整图。
    return true;
}

bool CreateCpuTempSurface() noexcept
{
    gCpuTempSurface = CreatePlainTextureSurface_44C8B0(
        static_cast<std::int16_t>(GetCpuSurfaceWidth()), static_cast<std::int16_t>(GetCpuSurfaceHeight()), 0, 0x4000);
    return gCpuTempSurface != nullptr;
}

bool CreateCpuTempSurfaceFallback() noexcept
{
    gCpuTempSurface = CreateTextureSurface_44C6D0(
        static_cast<std::int16_t>(GetCpuSurfaceWidth()), static_cast<std::int16_t>(GetCpuSurfaceHeight()), 0, 0x800);
    return gCpuTempSurface != nullptr;
}

bool BuildCpuSurfaceBuffers() noexcept
{
    if (!CreateCpuAutoMapSurface()) {
        return false;
    }
    return CreateCpuTempSurface();
}

void DestroyCpuCacheSurfaces() noexcept
{
    ReleaseTextureSurface(gCpuTempSurface);
    gCpuTempSurface = nullptr;
    ReleaseTextureSurface(gCpuAutoMapSurface);
    gCpuAutoMapSurface = nullptr;
}

void DestroyCpuBackSurface() noexcept
{
    gCpuBackSurface.reset();
}

std::span<const std::uint32_t> ReadCpuBackPixels() noexcept
{
    if (gCpuBackSurface == nullptr) {
        return {};
    }
    return {gCpuBackSurface->pixels, GetCpuSurfacePixelCount()};
}

SDL_Surface* GetCpuBackSdlSurface() noexcept
{
    return gCpuBackSurface == nullptr ? nullptr : gCpuBackSurface->blitSurface.get();
}

HDC AcquireCpuBackTextDc() noexcept
{
    CpuBackStorage* const back = gCpuBackSurface.get();
    if (back == nullptr) {
        return nullptr;
    }
    if (!SynchronizeBackToCpu()) { return nullptr; }
    SDL_Surface* const surface = back->blitSurface.get();
    if ((surface->flags & SDL_SURFACE_LOCKED) != 0 || !SDL_LockSurface(surface)) {
        return nullptr;
    }
    if (back->textBitmap == nullptr) {
        BITMAPINFO description {};
        description.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        description.bmiHeader.biWidth = GetCpuSurfaceWidth();
        description.bmiHeader.biHeight = -GetCpuSurfaceHeight();
        description.bmiHeader.biPlanes = 1;
        description.bmiHeader.biBitCount = 32;
        description.bmiHeader.biCompression = BI_RGB;
        void* bitmapPixels = nullptr;
        back->textBitmap = ::CreateDIBSection(
            nullptr, &description, DIB_RGB_COLORS, &bitmapPixels, back->mapping, 0);
        if (back->textBitmap == nullptr) {
            SDL_UnlockSurface(surface);
            return nullptr;
        }
    }
    const HDC dc = ::CreateCompatibleDC(nullptr);
    if (dc == nullptr) {
        SDL_UnlockSurface(surface);
        return nullptr;
    }
    const HGDIOBJ previousBitmap = ::SelectObject(dc, back->textBitmap);
    if (previousBitmap == nullptr || previousBitmap == HGDI_ERROR) {
        static_cast<void>(::DeleteDC(dc));
        SDL_UnlockSurface(surface);
        return nullptr;
    }
    back->previousBitmap = previousBitmap;
    back->textDc = dc;
    return dc;
}

void ReleaseCpuBackTextDc(const HDC dc) noexcept
{
    if (gCpuBackSurface != nullptr && dc != nullptr && gCpuBackSurface->textDc == dc) {
        gCpuBackSurface->ReleaseTextDc();
        MarkCpuBackModified();
    }
}

// 原函数：0x004512C0。
std::int32_t ClearSurface_4512C0(const std::uint32_t backgroundColor) noexcept
{
    if (gCpuBackSurface == nullptr) {
        return -1;
    }
    return ClearGpuBack(backgroundColor) ? 0 : -1;
}

// 原函数：0x00451350。
void DrawPaletteRectPrimitive_451350(RECT* rect, const std::uint16_t colorIndex, const std::int32_t mode)
{
    if (rect->left >= GetRendererLogicalWidth() || rect->right < 0
        || rect->top >= GetRendererLogicalHeight() || rect->bottom < 0) {
        return;
    }
    if (rect->left < 0) {
        rect->left = 0;
    }
    const std::int32_t logicalWidth = GetRendererLogicalWidth();
    if (rect->right >= logicalWidth) {
        rect->right = logicalWidth;
    }
    if (rect->top < 0) {
        rect->top = 0;
    }
    const std::int32_t logicalHeight = GetRendererLogicalHeight();
    if (rect->bottom >= logicalHeight) {
        rect->bottom = logicalHeight;
    }
    const std::int32_t width = rect->right - rect->left;
    const std::int32_t height = rect->bottom - rect->top;
    if (mode == 2) {
        if (width == 0) {
            return;
        }
    } else if (width <= 2 || height <= 2) {
        return;
    }
    if (gCpuBackSurface == nullptr) {
        return;
    }

    // GRT01：这些分支只写纯色，不读取 Back，直接提交矩形避免整屏回读。
    std::uint32_t color;
    switch (mode) {
    case 0:
        if (colorIndex >= 256) {
            const std::uint8_t* const rgb = kOutlineExtraColors[colorIndex - 256];
            color = (static_cast<std::uint32_t>(rgb[0]) << 16)
                | (static_cast<std::uint32_t>(rgb[1]) << 8) | rgb[2];
            break;
        }
        [[fallthrough]];
    case 1:
    case 2:
        color = gPaletteAutoMap[colorIndex];
        break;
    default:
        return;
    }
    const auto fill = [color](const int x, const int y, const int w, const int h) {
        static_cast<void>(DrawGpuTexture(nullptr, {},
            {static_cast<float>(x), static_cast<float>(y), static_cast<float>(x + w), static_cast<float>(y + h)},
            color | 0xFF000000u, LegacyTextureBlend::One, LegacyTextureBlend::Zero));
    };
    switch (mode) {
    case 0:
        fill(rect->left + 1, rect->top, width - 2, 2);
        fill(rect->left + 1, rect->bottom - 2, width - 2, 2);
        fill(rect->left + 2, rect->top + 2, 1, 1);
        fill(rect->right - 3, rect->top + 2, 1, 1);
        fill(rect->left + 2, rect->bottom - 3, 1, 1);
        fill(rect->right - 3, rect->bottom - 3, 1, 1);
        fill(rect->left, rect->top + 1, 2, height - 2);
        fill(rect->right - 2, rect->top + 1, 2, height - 2);
        break;
    case 1:
        fill(rect->left + 1, rect->top, width - 2, 1);
        fill(rect->left, rect->top + 1, width, height - 2);
        fill(rect->left + 1, rect->bottom - 1, width - 2, 1);
        break;
    case 2:
        // 原单行分支仍从 left+1 起笔，写 width 个像素。
        if (width > 0) { fill(rect->left + 1, rect->top, width, 1); }
        break;
    }
}

bool CopyBackToTemp() noexcept
{
    if (gCpuBackSurface == nullptr || gCpuTempSurface == nullptr) {
        return false;
    }
    SDL_Surface* const source = gCpuBackSurface->blitSurface.get();
    SDL_Surface* const destination = GetTextureSdlSurface(gCpuTempSurface);
    // 原空源 RECT 复制完整 Back；BltFast 不裁剪，目标无法容纳时失败。
    if (source == nullptr || destination == nullptr
        || source->w > destination->w || source->h > destination->h) {
        return false;
    }
    const SDL_Rect rectangle {0, 0, source->w, source->h};
    if (!SynchronizeBackToCpu()) { return false; }
    const bool copied = BlitWithoutSourceColorKey(source, rectangle, destination, rectangle);
    if (copied) {
        MarkTextureSurfaceModified(gCpuTempSurface);
        CaptureGpuDisplayTemp();
    }
    return copied;
}

bool BlitSurfaceRectangleToBack(
    const std::int32_t destinationX, const std::int32_t destinationY,
    const std::array<std::int32_t, 4>& rectangle, TextureSurface* const source) noexcept
{
    SDL_Surface* const sourceSurface = GetTextureSdlSurface(source);
    if (sourceSurface == nullptr || gCpuBackSurface == nullptr
        || gCpuBackSurface->blitSurface == nullptr) {
        return false;
    }
    SDL_Surface* const destination = gCpuBackSurface->blitSurface.get();
    // 原直接BltFast不裁剪；先完成资源层范围判定，避免Unchecked越界访问。
    if (rectangle[0] < 0 || rectangle[1] < 0
        || rectangle[2] <= rectangle[0] || rectangle[3] <= rectangle[1]
        || rectangle[2] > sourceSurface->w || rectangle[3] > sourceSurface->h) {
        return false;
    }
    const std::int32_t width = rectangle[2] - rectangle[0];
    const std::int32_t height = rectangle[3] - rectangle[1];
    if (destinationX < 0 || destinationY < 0
        || width > destination->w || height > destination->h
        || destinationX > destination->w - width
        || destinationY > destination->h - height) {
        return false;
    }
    const SDL_Rect sourceRect {
        rectangle[0], rectangle[1],
        width, height
    };
    const SDL_Rect destinationRect {
        destinationX, destinationY, sourceRect.w, sourceRect.h
    };
    return CopyTextureToGpuBack(source, sourceRect, destinationRect);
}

// 原函数：0x004535B0。
std::int32_t BlitSurfaceToBack_4535B0(
    const std::int16_t x, const std::int16_t y,
    std::array<std::int32_t, 4>& rectangle, TextureSurface* const source) noexcept
{
    const std::int32_t top = rectangle[1];
    const std::int32_t right = rectangle[2];
    const std::int32_t left = rectangle[0];
    const std::int32_t bottom = rectangle[3];
    const std::int32_t copyHeight = bottom - top;
    const std::int32_t copyWidth = right - left;
    if (x >= GetRendererLogicalWidth() || x + copyWidth <= 0
        || y >= GetRendererLogicalHeight() || y + copyHeight <= 0) {
        return 0;
    }

    std::int32_t destinationX = x;
    if (x < 0) {
        destinationX = 0;
        rectangle[0] = left - x;
    }
    const std::int32_t width = GetRendererLogicalWidth();
    if (x + copyWidth > width) {
        rectangle[2] = width - x - copyWidth + right;
    }
    std::int32_t destinationY = y;
    if (y < 0) {
        destinationY = 0;
        rectangle[1] = top - y;
    }
    const std::int32_t height = GetRendererLogicalHeight();
    if (y + copyHeight > height) {
        rectangle[3] = height - y - copyHeight + bottom;
    }

    SDL_Surface* const sourceSurface = GetTextureSdlSurface(source);
    if (sourceSurface == nullptr || gCpuBackSurface == nullptr
        || gCpuBackSurface->blitSurface == nullptr) {
        return -1;
    }
    const SDL_Rect sourceRect {
        rectangle[0], rectangle[1],
        rectangle[2] - rectangle[0], rectangle[3] - rectangle[1]
    };
    const SDL_Rect destinationRect {
        destinationX, destinationY, sourceRect.w, sourceRect.h
    };
    return CopyTextureToGpuBack(source, sourceRect, destinationRect) ? 0 : -1;
}

bool BlitTempToBack(
    const std::int32_t destinationX,
    const std::int32_t destinationY,
    const std::int32_t sourceLeft,
    const std::int32_t sourceTop,
    const std::int32_t sourceRight,
    const std::int32_t sourceBottom) noexcept
{
    if (gCpuTempSurface == nullptr
        || gCpuBackSurface == nullptr
        || destinationX < 0
        || destinationY < 0
        || sourceLeft < 0
        || sourceTop < 0
        || sourceRight > GetCpuSurfaceWidth()
        || sourceBottom > GetCpuSurfaceHeight()
        || sourceLeft >= sourceRight
        || sourceTop >= sourceBottom) {
        return false;
    }

    const std::int32_t copyWidth = sourceRight - sourceLeft;
    const std::int32_t copyHeight = sourceBottom - sourceTop;
    if (destinationX > GetCpuSurfaceWidth() - copyWidth
        || destinationY > GetCpuSurfaceHeight() - copyHeight) {
        return false;
    }

    return BlitTempRectangleToBack(
        destinationX, destinationY, {sourceLeft, sourceTop, sourceRight, sourceBottom});
}

bool BlitTempRectangleToBack(
    const std::int32_t destinationX, const std::int32_t destinationY,
    const TextureRectangle& source) noexcept
{
    if (gCpuTempSurface == nullptr || gCpuBackSurface == nullptr) {
        return false;
    }
    const SDL_Rect sourceRect {source[0], source[1], source[2] - source[0], source[3] - source[1]};
    const SDL_Rect destinationRect {destinationX, destinationY, sourceRect.w, sourceRect.h};
    return CopyTextureToGpuBack(gCpuTempSurface, sourceRect, destinationRect);
}

} // namespace cg::render
