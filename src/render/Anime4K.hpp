#pragma once

#include <SDL3/SDL.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <memory>
#include <type_traits>

namespace cg::render {

// 借用同一呈现器的 D3D11 设备、逻辑 Back 和透明贴图层。
class Anime4K final {
    template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    // 每组从 8x8 原图重建 16x16，另读一圈插值和两圈高斯差邻域。
    static constexpr char shaderSource[] = R"hlsl(
Texture2D<float4> frame : register(t0);
RWTexture2D<unorm float4> expanded : register(u0);
groupshared float4 tile[196];
groupshared float opacity[196];
groupshared float3 limitsAndDetail[100];
static const float weights[5] = {0.06136, 0.24477, 0.38774, 0.24477, 0.06136};

float3 interpolateDetail(uint p, float2 f)
{
    return lerp(lerp(limitsAndDetail[p], limitsAndDetail[p+1], f.x),
                lerp(limitsAndDetail[p+10], limitsAndDetail[p+11], f.x), f.y);
}

[numthreads(16,16,1)]
void main(uint3 groupID : SV_GroupID, uint3 localID : SV_GroupThreadID,
          uint indexInGroup : SV_GroupIndex, uint3 dest : SV_DispatchThreadID)
{
    uint width, height;
    frame.GetDimensions(width, height);
    int2 last = int2(width, height) - 1;
    int2 origin = int2(groupID.xy) * 8;
    if (indexInGroup < 196) {
        int2 xy = origin + int2(indexInGroup % 14, indexInGroup / 14) - 3;
        float4 pixel = frame.Load(int3(clamp(xy, int2(0,0), last), 0));
        tile[indexInGroup] = float4(pixel.rgb, dot(pixel.rgb, float3(0.299, 0.587, 0.114)));
        if (UI_LAYER) opacity[indexInGroup] = pixel.a;
    }
    GroupMemoryBarrierWithGroupSync();
    if (indexInGroup < 100) {
        int2 xy = origin + int2(indexInGroup % 10, indexInGroup / 10) - 1;
        int2 center = clamp(xy, int2(0,0), last) - origin + 3;
        int p = center.y * 14 + center.x;
        float lo = 1.0, hi = 0.0, blurred = 0.0, blurredAlpha = 0.0;
        [unroll] for (int j = -2; j <= 2; ++j) {
            float row = 0.0, rowAlpha = 0.0;
            [unroll] for (int i = -2; i <= 2; ++i) {
                int q = p + j*14 + i;
                float y = tile[q].w;
                row += weights[i+2] * y;
                if (UI_LAYER) rowAlpha += weights[i+2] * opacity[q];
                if (abs(i) <= 1 && abs(j) <= 1) {
                    lo = min(lo, y);
                    hi = max(hi, y);
                }
            }
            blurred += weights[j+2] * row;
            if (UI_LAYER) blurredAlpha += weights[j+2] * rowAlpha;
        }
        if (UI_LAYER) blurred *= opacity[p] / max(blurredAlpha, 1e-6);
        limitsAndDetail[indexInGroup] = float3(lo, hi, tile[p].w - blurred);
    }
    GroupMemoryBarrierWithGroupSync();
    if (dest.x >= width*2 || dest.y >= height*2) return;
    uint2 base = (localID.xy + 1) / 2;
    float2 f = 0.75 - 0.5 * float2(localID.xy & 1);
    uint start = (base.y + 2)*14 + base.x + 2;
    float4 color = lerp(lerp(tile[start], tile[start+1], f.x),
                        lerp(tile[start+14], tile[start+15], f.x), f.y);
    float3 info = interpolateDetail(base.y*10 + base.x, f);
    float luma = clamp(color.w + 0.8 * info.z, info.x, info.y);
    float alpha = 1.0;
    if (UI_LAYER) {
        alpha = lerp(lerp(opacity[start], opacity[start+1], f.x),
                     lerp(opacity[start+14], opacity[start+15], f.x), f.y);
    }
    expanded[dest.xy] = float4(clamp(color.rgb + (luma - color.w), 0.0, alpha), alpha);
}
)hlsl";

    struct Layer {
        ComPtr<ID3D11ComputeShader> shader;
        ComPtr<ID3D11ShaderResourceView> input;
    };
    Layer scene_, ui_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11UnorderedAccessView> output_;
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> image_ {nullptr, SDL_DestroyTexture};
    UINT groupsX_ = 0, groupsY_ = 0;

    // UI 层为预乘颜色，高斯均值按覆盖率归一，避免透明黑影响边缘。底图忽略 Alpha。
    static bool CreateLayer(ID3D11Device* device, decltype(&D3DCompile) compile,
        Layer& layer, SDL_Texture* source, const bool ui) noexcept
    {
        auto* texture = static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(SDL_GetTextureProperties(source),
            SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
        if (!texture || FAILED(device->CreateShaderResourceView(texture, nullptr, layer.input.GetAddressOf()))) {
            return SDL_SetError("CreateShaderResourceView failed");
        }
        const D3D_SHADER_MACRO defines[] {{"UI_LAYER", ui ? "true" : "false"}, {nullptr, nullptr}};
        ComPtr<ID3DBlob> code, diagnostic;
        const HRESULT hr = compile(shaderSource, sizeof(shaderSource) - 1, "Anime4K", defines, nullptr,
            "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code.GetAddressOf(), diagnostic.GetAddressOf());
        if (FAILED(hr)) {
            return SDL_SetError("Anime4K shader: %s", diagnostic
                ? static_cast<const char*>(diagnostic->GetBufferPointer()) : "compilation failed");
        }
        if (FAILED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                layer.shader.GetAddressOf()))) return SDL_SetError("CreateComputeShader failed");
        return true;
    }

public:
    bool Initialize(SDL_Renderer* renderer, SDL_Texture* back, SDL_Texture* ui) noexcept
    {
        auto* device = static_cast<ID3D11Device*>(SDL_GetPointerProperty(SDL_GetRendererProperties(renderer),
            SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, nullptr));
        if (!device || device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) {
            return SDL_SetError("D3D11 feature level 11.0 required");
        }
        // 字节码和诊断对象必须在卸载系统编译器之前释放。
        const std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> compiler {
            LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), FreeLibrary};
        if (!compiler) return SDL_SetError("D3DCompiler 47 unavailable");
        const auto compile = reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(compiler.get(), "D3DCompile"));
        if (!compile) return SDL_SetError("D3DCompile unavailable");
        if (!CreateLayer(device, compile, scene_, back, false)
            || !CreateLayer(device, compile, ui_, ui, true)) return false;
        device->GetImmediateContext(context_.GetAddressOf());
        groupsX_ = (back->w + 7) / 8;
        groupsY_ = (back->h + 7) / 8;

        // 同一张 RGBA8 纹理作为计算输出与 SDL 采样源，不经过 CPU 或额外复制。
        D3D11_TEXTURE2D_DESC desc {};
        desc.Width = back->w * 2;
        desc.Height = back->h * 2;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> expanded;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, expanded.GetAddressOf()))
            || FAILED(device->CreateUnorderedAccessView(expanded.Get(), nullptr, output_.GetAddressOf()))) {
            return SDL_SetError("Create Anime4K output texture failed");
        }
        const SDL_PropertiesID props = SDL_CreateProperties();
        if (!props) return false;
        if (SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_ABGR8888)
            && SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, desc.Width)
            && SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, desc.Height)
            && SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_D3D11_TEXTURE_POINTER, expanded.Get())) {
            image_.reset(SDL_CreateTextureWithProperties(renderer, props));
        }
        SDL_DestroyProperties(props);
        return image_ && SDL_SetTextureScaleMode(image_.get(), SDL_SCALEMODE_LINEAR);
    }

    SDL_Texture* Dispatch(const bool ui) noexcept
    {
        const auto& layer = ui ? ui_ : scene_;
        // 调用方已 Flush，SDL 下次绘制会重新绑定目标与采样源。先解除输入面的写绑定
        // 和上一轮结果的读绑定；执行后再解除计算槽，供 SDL 继续使用这两张纹理。
        ID3D11ShaderResourceView* noInput = nullptr;
        ID3D11UnorderedAccessView* noOutput = nullptr;
        context_->OMSetRenderTargets(0, nullptr, nullptr);
        // SDL 刷新后把 NONE 的缓存重置为空，实际混合状态也须与之匹配。
        context_->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
        context_->PSSetShaderResources(0, 1, &noInput);
        context_->CSSetShader(layer.shader.Get(), nullptr, 0);
        context_->CSSetShaderResources(0, 1, layer.input.GetAddressOf());
        context_->CSSetUnorderedAccessViews(0, 1, output_.GetAddressOf(), nullptr);
        context_->Dispatch(groupsX_, groupsY_, 1);
        context_->CSSetUnorderedAccessViews(0, 1, &noOutput, nullptr);
        context_->CSSetShaderResources(0, 1, &noInput);
        context_->CSSetShader(nullptr, nullptr, 0);
        return image_.get();
    }
};

} // namespace cg::render
