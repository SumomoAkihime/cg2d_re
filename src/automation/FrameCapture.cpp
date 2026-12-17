#include "cg/automation/FrameCapture.hpp"

#include "cg/automation/ClientAutomation.hpp"
#include "cg/render/SdlPresenter.hpp"

#include <Windows.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_rect.h>
#include "../platform/SessionWindow.hpp"
#include <cg/platform/LegacyWindow.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace cg::automation {
namespace {

using Microsoft::WRL::ComPtr;
using SurfaceOwner = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;

// 留出 JSON 键值、请求身份和行分隔符所需空间。
constexpr std::size_t MaxPngBytes = ((MaxResponseBytes - 1024) / 4) * 3;

class ComApartment final {
public:
    ComApartment() = default;
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

    ~ComApartment()
    {
        if (SUCCEEDED(result_)) CoUninitialize();
    }

    [[nodiscard]] bool Available() const noexcept
    {
        return SUCCEEDED(result_) || result_ == RPC_E_CHANGED_MODE;
    }

private:
    const HRESULT result_ = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
};

std::string EncodeBase64(std::span<const std::uint8_t> bytes)
{
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded(((bytes.size() + 2) / 3) * 4, '=');
    for (std::size_t i = 0, out = 0; i < bytes.size(); i += 3, out += 4) {
        const bool hasSecond = i + 1 < bytes.size();
        const bool hasThird = i + 2 < bytes.size();
        const auto packed = (std::uint32_t{bytes[i]} << 16)
            | (hasSecond ? std::uint32_t{bytes[i + 1]} << 8 : 0u)
            | (hasThird ? std::uint32_t{bytes[i + 2]} : 0u);
        encoded[out] = alphabet[(packed >> 18) & 63u];
        encoded[out + 1] = alphabet[(packed >> 12) & 63u];
        if (hasSecond) encoded[out + 2] = alphabet[(packed >> 6) & 63u];
        if (hasThird) encoded[out + 3] = alphabet[packed & 63u];
    }
    return encoded;
}

FrameCaptureStatus EncodePng(const SDL_Surface& pixels, std::string& imageBase64)
{
    const auto imageBytes = std::uint64_t{static_cast<UINT>(pixels.pitch)} * static_cast<UINT>(pixels.h);
    if (pixels.pitch <= 0 || imageBytes > (std::numeric_limits<UINT>::max)()) {
        return FrameCaptureStatus::encodingFailed;
    }

    const ComApartment apartment;
    if (!apartment.Available()) return FrameCaptureStatus::encodingFailed;

    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(factory.GetAddressOf())))) return FrameCaptureStatus::encodingFailed;

    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(nullptr, 0));
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (!stream || FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf()))
        || FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))
        || FAILED(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr))
        || FAILED(frame->Initialize(nullptr))
        || FAILED(frame->SetSize(static_cast<UINT>(pixels.w), static_cast<UINT>(pixels.h)))) {
        return FrameCaptureStatus::encodingFailed;
    }

    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(frame->SetPixelFormat(&format)) || !IsEqualGUID(format, GUID_WICPixelFormat24bppBGR)
        || FAILED(frame->WritePixels(static_cast<UINT>(pixels.h), static_cast<UINT>(pixels.pitch),
            static_cast<UINT>(imageBytes), static_cast<BYTE*>(pixels.pixels)))
        || FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return FrameCaptureStatus::encodingFailed;
    }

    STATSTG stats {};
    if (FAILED(stream->Stat(&stats, STATFLAG_NONAME)) || stats.cbSize.QuadPart == 0) {
        return FrameCaptureStatus::encodingFailed;
    }
    if (stats.cbSize.QuadPart > MaxPngBytes) return FrameCaptureStatus::tooLarge;

    const auto size = static_cast<ULONG>(stats.cbSize.QuadPart);
    std::vector<std::uint8_t> png(size);
    ULONG read = 0;
    if (FAILED(stream->Seek(LARGE_INTEGER{}, STREAM_SEEK_SET, nullptr))
        || FAILED(stream->Read(png.data(), size, &read)) || read != size) {
        return FrameCaptureStatus::encodingFailed;
    }

    imageBase64 = EncodeBase64(png);
    return FrameCaptureStatus::captured;
}

} // namespace

FrameCaptureResult CaptureGameFrame(const FrameCaptureOptions& options)
{
    const SurfaceOwner snapshot{options.scope == FrameCaptureScope::window
        ? render::ReadClientWindowComposition() : render::ReadCompletedGameFrame(), SDL_DestroySurface};
    if (!snapshot) return {};

    FrameCaptureResult result{};
    result.sourceWidth = snapshot->w;
    result.sourceHeight = snapshot->h;
    if (options.scope == FrameCaptureScope::window) {
        const RECT game = platform::SessionGameRect(reinterpret_cast<HWND>(platform::gLegacyWindow));
        result.gameViewport = {game.left, game.top, game.right-game.left, game.bottom-game.top};
    } else {
        result.gameViewport = {0, 0, snapshot->w, snapshot->h};
    }

    SDL_Rect crop{0, 0, snapshot->w, snapshot->h};
    if (options.region) {
        const auto& requested = *options.region;
        if (requested.x < 0 || requested.y < 0 || requested.width <= 0 || requested.height <= 0
            || requested.x > snapshot->w || requested.y > snapshot->h
            || requested.width > snapshot->w - requested.x || requested.height > snapshot->h - requested.y) {
            result.status = FrameCaptureStatus::invalidRegion;
            return result;
        }
        crop = {requested.x, requested.y, requested.width, requested.height};
    }

    // 游戏纹理的 alpha 不影响窗口合成，PNG 按实际显示的 RGB 输出。
    SurfaceOwner pixels{nullptr, SDL_DestroySurface};
    if (!options.region) {
        pixels.reset(SDL_ConvertSurface(snapshot.get(), SDL_PIXELFORMAT_BGR24));
    } else {
        const SurfaceOwner source{SDL_ConvertSurface(snapshot.get(), SDL_PIXELFORMAT_BGR24), SDL_DestroySurface};
        pixels.reset(SDL_CreateSurface(crop.w, crop.h, SDL_PIXELFORMAT_BGR24));
        if (!source || !pixels || !SDL_SetSurfaceBlendMode(source.get(), SDL_BLENDMODE_NONE)
            || !SDL_BlitSurface(source.get(), &crop, pixels.get(), nullptr)) {
            result.status = FrameCaptureStatus::encodingFailed;
            return result;
        }
    }
    result.status = FrameCaptureStatus::encodingFailed;
    result.width = crop.w;
    result.height = crop.h;
    if (pixels) result.status = EncodePng(*pixels, result.imageBase64);
    return result;
}

} // namespace cg::automation
