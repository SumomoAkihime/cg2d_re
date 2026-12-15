#include "SpatialRenderer.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>

#include "SpatialVertexShader.h"
#include "SpatialPixelShader.h"
#include "SpatialAdditiveShader.h"
#include "SpatialMultiplyShader.h"

namespace cg::render {
namespace {
using Microsoft::WRL::ComPtr;
constexpr UINT kMaxVertices = 65535;
void Check(HRESULT result) { if (FAILED(result)) throw result; }
struct ImageApartment {
    HRESULT result = CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    ~ImageApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};
struct ViewConstants {
    float width, height, x, y, zoom, side, sceneTexture, padding;
};
static_assert(sizeof(ViewConstants) == 32);
static_assert(sizeof(SpatialVertex) == 56);
}

struct SpatialRenderer::Impl {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> deferred;
    ComPtr<ID3D11DeviceContext> immediate;
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11PixelShader> pixelShader, additiveShader, multiplyShader;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> vertices, constants;
    std::array<ComPtr<ID3D11RasterizerState>,3> rasterizers;
    std::array<ComPtr<ID3D11SamplerState>,2> samplers;
    std::array<ComPtr<ID3D11BlendState>, 3> blends;
    std::array<ComPtr<ID3D11DepthStencilState>,4> depths;
    ComPtr<ID3D11Texture2D> depthTexture;
    ComPtr<ID3D11DepthStencilView> depthView;
    ComPtr<ID3D11Texture2D> targetTexture;
    ComPtr<ID3D11RenderTargetView> targetView;
    ComPtr<ID3D11Texture2D> sceneTexture;
    ComPtr<ID3D11ShaderResourceView> sceneView;
    DXGI_FORMAT sceneFormat = DXGI_FORMAT_UNKNOWN;
    std::map<std::wstring, ComPtr<ID3D11ShaderResourceView>> textures;
    UINT width = 0, height = 0;
    std::uint32_t sceneFrame = 0, depthFrame = 0;
    std::uint64_t depthGroup = 0, sceneGroup = 0;
    int depthSide = 0, sceneSide = 0;
    bool sceneCaptured = false;
    bool ready = false;

    ID3D11ShaderResourceView* Texture(const std::wstring& path)
    {
        const auto found = textures.find(path);
        if (found != textures.end()) return found->second.Get();
        if (textures.size() >= 128) throw E_OUTOFMEMORY;
        ImageApartment apartment;
        if (apartment.result != RPC_E_CHANGED_MODE) Check(apartment.result);
        ComPtr<IWICImagingFactory> factory;
        Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(factory.GetAddressOf())));
        ComPtr<IWICBitmapDecoder> decoder;
        Check(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnLoad, &decoder));
        ComPtr<IWICBitmapFrameDecode> frame;
        Check(decoder->GetFrame(0, &frame));
        UINT textureWidth = 0, textureHeight = 0;
        Check(frame->GetSize(&textureWidth, &textureHeight));
        if (!textureWidth || !textureHeight || textureWidth > 2048 || textureHeight > 2048) throw E_INVALIDARG;
        ComPtr<IWICFormatConverter> converter;
        Check(factory->CreateFormatConverter(&converter));
        Check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(textureWidth) * textureHeight * 4);
        Check(converter->CopyPixels(nullptr, textureWidth * 4, static_cast<UINT>(pixels.size()), pixels.data()));
        D3D11_TEXTURE2D_DESC description {};
        description.Width = textureWidth;
        description.Height = textureHeight;
        description.MipLevels = description.ArraySize = 1;
        description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_IMMUTABLE;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA initial {pixels.data(), textureWidth * 4, 0};
        ComPtr<ID3D11Texture2D> texture;
        Check(device->CreateTexture2D(&description, &initial, &texture));
        ComPtr<ID3D11ShaderResourceView> view;
        Check(device->CreateShaderResourceView(texture.Get(), nullptr, &view));
        return textures.emplace(path, std::move(view)).first->second.Get();
    }

    void Target(ID3D11Texture2D* target)
    {
        if (targetTexture.Get() == target) return;
        D3D11_TEXTURE2D_DESC description {};
        target->GetDesc(&description);
        if (!description.Width || !description.Height || description.Width > 8192
            || description.Height > 8192 || description.SampleDesc.Count != 1) throw E_INVALIDARG;
        ComPtr<ID3D11RenderTargetView> view;
        Check(device->CreateRenderTargetView(target, nullptr, &view));
        if (width != description.Width || height != description.Height) {
            description.MipLevels = description.ArraySize = 1;
            description.Format = DXGI_FORMAT_D32_FLOAT;
            description.Usage = D3D11_USAGE_DEFAULT;
            description.BindFlags = D3D11_BIND_DEPTH_STENCIL;
            description.CPUAccessFlags = description.MiscFlags = 0;
            ComPtr<ID3D11Texture2D> depth;
            ComPtr<ID3D11DepthStencilView> depthTarget;
            Check(device->CreateTexture2D(&description, nullptr, &depth));
            Check(device->CreateDepthStencilView(depth.Get(), nullptr, &depthTarget));
            depthTexture = std::move(depth);
            depthView = std::move(depthTarget);
            width = description.Width;
            height = description.Height;
        }
        targetTexture = target;
        targetView = std::move(view);
        sceneCaptured = false;
        depthGroup = 0;
    }
    ID3D11ShaderResourceView* SceneTexture()
    {
        D3D11_TEXTURE2D_DESC description {};
        targetTexture->GetDesc(&description);
        D3D11_TEXTURE2D_DESC existing {};
        if (sceneTexture) sceneTexture->GetDesc(&existing);
        if (!sceneTexture || existing.Width!=width || existing.Height!=height || sceneFormat!=description.Format) {
            description.MipLevels = description.ArraySize = 1;
            description.Usage = D3D11_USAGE_DEFAULT;
            description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            description.CPUAccessFlags = description.MiscFlags = 0;
            ComPtr<ID3D11Texture2D> texture;
            ComPtr<ID3D11ShaderResourceView> view;
            Check(device->CreateTexture2D(&description,nullptr,&texture));
            Check(device->CreateShaderResourceView(texture.Get(),nullptr,&view));
            sceneTexture = std::move(texture);
            sceneView = std::move(view);
            sceneFormat = description.Format;
            sceneCaptured = false;
        }
        return sceneView.Get();
    }
};

SpatialRenderer::SpatialRenderer() = default;
SpatialRenderer::~SpatialRenderer() = default;
bool SpatialRenderer::Available() const noexcept { return impl_ && impl_->ready; }
long SpatialRenderer::LastResult() const noexcept { return result_; }
void SpatialRenderer::Destroy() noexcept { impl_.reset(); }

bool SpatialRenderer::Create(ID3D11Device* device) noexcept
{
    try {
        if (!device || device->GetFeatureLevel() < D3D_FEATURE_LEVEL_10_0) throw E_NOINTERFACE;
        auto state = std::make_unique<Impl>();
        state->device = device;
        device->GetImmediateContext(&state->immediate);
        Check(device->CreateDeferredContext(0, &state->deferred));
        Check(device->CreateVertexShader(gSpatialVS, sizeof(gSpatialVS), nullptr, &state->vertexShader));
        Check(device->CreatePixelShader(gSpatialPS, sizeof(gSpatialPS), nullptr, &state->pixelShader));
        Check(device->CreatePixelShader(gSpatialAddPS, sizeof(gSpatialAddPS), nullptr, &state->additiveShader));
        Check(device->CreatePixelShader(gSpatialMulPS, sizeof(gSpatialMulPS), nullptr, &state->multiplyShader));
        const D3D11_INPUT_ELEMENT_DESC elements[] {
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,20,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32_FLOAT,0,36,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,40,D3D11_INPUT_PER_VERTEX_DATA,0}};
        Check(device->CreateInputLayout(elements,5,gSpatialVS,sizeof(gSpatialVS),&state->layout));
        D3D11_BUFFER_DESC buffer {};
        buffer.Usage = D3D11_USAGE_DYNAMIC;
        buffer.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        buffer.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        buffer.ByteWidth = kMaxVertices * sizeof(SpatialVertex);
        Check(device->CreateBuffer(&buffer, nullptr, &state->vertices));
        buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        buffer.ByteWidth = sizeof(ViewConstants);
        Check(device->CreateBuffer(&buffer, nullptr, &state->constants));
        D3D11_RASTERIZER_DESC raster {};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.ScissorEnable = raster.DepthClipEnable = TRUE;
        for (std::size_t index=0; index<state->rasterizers.size(); ++index) {
            raster.CullMode = index ? D3D11_CULL_BACK : D3D11_CULL_NONE;
            raster.FrontCounterClockwise = index==1 ? TRUE : FALSE;
            Check(device->CreateRasterizerState(&raster,&state->rasterizers[index]));
        }
        D3D11_SAMPLER_DESC sampling {};
        sampling.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampling.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sampling.MaxLOD = D3D11_FLOAT32_MAX;
        Check(device->CreateSamplerState(&sampling, &state->samplers[0]));
        sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        Check(device->CreateSamplerState(&sampling, &state->samplers[1]));
        for (std::size_t index = 0; index < state->blends.size(); ++index) {
            D3D11_BLEND_DESC blend {};
            auto& output = blend.RenderTarget[0];
            output.BlendEnable = TRUE;
            output.SrcBlend = index == 0 ? D3D11_BLEND_SRC_ALPHA
                : index == 1 ? D3D11_BLEND_ONE : D3D11_BLEND_DEST_COLOR;
            output.DestBlend = index == 0 ? D3D11_BLEND_INV_SRC_ALPHA
                : index == 1 ? D3D11_BLEND_ONE : D3D11_BLEND_ZERO;
            output.BlendOp = output.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            output.SrcBlendAlpha = D3D11_BLEND_ZERO;
            output.DestBlendAlpha = D3D11_BLEND_ONE;
            output.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            Check(device->CreateBlendState(&blend, &state->blends[index]));
        }
        for (std::size_t index = 0; index < state->depths.size(); ++index) {
            D3D11_DEPTH_STENCIL_DESC depth {};
            depth.DepthEnable = (index&2) ? TRUE : FALSE;
            depth.DepthWriteMask = (index&1) ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
            depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
            Check(device->CreateDepthStencilState(&depth, &state->depths[index]));
        }
        state->ready = true;
        impl_ = std::move(state);
        result_ = S_OK;
        return true;
    } catch (HRESULT result) { result_ = result; }
      catch (...) { result_ = E_OUTOFMEMORY; }
    impl_.reset();
    return false;
}

bool SpatialRenderer::Draw(ID3D11Texture2D* target, const SpatialBatch& batch) noexcept
{
    if (!Available()) return false;
    try {
        if (!target || batch.vertices.size() > kMaxVertices || batch.draws.size() > 1024
            || !std::isfinite(batch.x) || !std::isfinite(batch.y) || !std::isfinite(batch.zoom)
            || batch.zoom <= 0 || (batch.side != -1 && batch.side != 1)) throw E_INVALIDARG;
        if (batch.vertices.empty()) return true;
        auto& state = *impl_;
        state.Target(target);
        // 全部可失败的资源创建先于 deferred 记录，失败时不会留下半次提交。
        std::vector<ID3D11ShaderResourceView*> textures;
        textures.reserve(batch.draws.size());
        for (const auto& draw : batch.draws) {
            if (draw.first > batch.vertices.size() || draw.count > batch.vertices.size() - draw.first
                || draw.count % 3 || static_cast<unsigned>(draw.blend) > 2
                || static_cast<unsigned>(draw.cull)>2) throw E_INVALIDARG;
            textures.push_back(draw.sceneTexture ? state.SceneTexture() : state.Texture(draw.texture));
        }
        auto* context = state.deferred.Get();
        const auto frame = batch.frame;
        const bool sceneNeeded = std::ranges::any_of(batch.draws,&SpatialDraw::sceneTexture);
        const bool captureScene = sceneNeeded && (!state.sceneCaptured || state.sceneFrame!=frame
            || state.sceneGroup!=batch.depthGroup || state.sceneSide!=batch.side);
        if (captureScene) {
            ID3D11ShaderResourceView* empty = nullptr;
            context->OMSetRenderTargets(0,nullptr,nullptr);
            context->PSSetShaderResources(0,1,&empty);
            context->CopyResource(state.sceneTexture.Get(),state.targetTexture.Get());
        }
        D3D11_MAPPED_SUBRESOURCE mapped {};
        Check(context->Map(state.vertices.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped));
        std::memcpy(mapped.pData,batch.vertices.data(),batch.vertices.size()*sizeof(SpatialVertex));
        context->Unmap(state.vertices.Get(),0);
        ViewConstants view {static_cast<float>(state.width),static_cast<float>(state.height),
            batch.x,batch.y,batch.zoom,static_cast<float>(batch.side),0,0};
        Check(context->Map(state.constants.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped));
        std::memcpy(mapped.pData,&view,sizeof(view));
        context->Unmap(state.constants.Get(),0);
        auto* targetView = state.targetView.Get();
        context->OMSetRenderTargets(1,&targetView,state.depthView.Get());
        if (!batch.depthGroup || state.depthGroup!=batch.depthGroup || state.depthFrame!=frame || state.depthSide!=batch.side)
            context->ClearDepthStencilView(state.depthView.Get(),D3D11_CLEAR_DEPTH,1,0);
        const D3D11_VIEWPORT viewport {0,0,static_cast<float>(state.width),static_cast<float>(state.height),0,1};
        const D3D11_RECT scissor {std::max(0,batch.clip[0]),std::max(0,batch.clip[1]),
            std::min(static_cast<int>(state.width),batch.clip[2]),std::min(static_cast<int>(state.height),batch.clip[3])};
        context->RSSetViewports(1,&viewport);
        context->RSSetScissorRects(1,&scissor);
        context->IASetInputLayout(state.layout.Get());
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        auto* vertexBuffer = state.vertices.Get();
        const UINT stride = sizeof(SpatialVertex), offset = 0;
        context->IASetVertexBuffers(0,1,&vertexBuffer,&stride,&offset);
        context->VSSetShader(state.vertexShader.Get(),nullptr,0);
        context->GSSetShader(nullptr,nullptr,0);
        auto* constants = state.constants.Get();
        context->VSSetConstantBuffers(0,1,&constants);
        context->PSSetConstantBuffers(0,1,&constants);

        for (std::size_t index = 0; index < batch.draws.size(); ++index) {
            const auto& draw = batch.draws[index];
            if (view.sceneTexture!=static_cast<float>(draw.sceneTexture)) {
                view.sceneTexture = static_cast<float>(draw.sceneTexture);
                Check(context->Map(state.constants.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped));
                std::memcpy(mapped.pData,&view,sizeof(view));
                context->Unmap(state.constants.Get(),0);
            }
            context->RSSetState(state.rasterizers[static_cast<std::size_t>(draw.cull)].Get());
            auto* sampler = state.samplers[draw.repeat ? 1 : 0].Get();
            context->PSSetSamplers(0,1,&sampler);
            context->PSSetShader(draw.blend == SpatialBlend::Additive ? state.additiveShader.Get()
                : draw.blend == SpatialBlend::Multiply ? state.multiplyShader.Get() : state.pixelShader.Get(),nullptr,0);
            context->PSSetShaderResources(0,1,&textures[index]);
            context->OMSetBlendState(state.blends[static_cast<std::size_t>(draw.blend)].Get(),nullptr,0xffffffffu);
            const auto depth = static_cast<std::size_t>((draw.depthTest ? 2 : 0)|(draw.solid ? 1 : 0));
            context->OMSetDepthStencilState(state.depths[depth].Get(),0);
            context->Draw(draw.count,draw.first);
        }
        ComPtr<ID3D11CommandList> commands;
        Check(context->FinishCommandList(FALSE,&commands));
        state.immediate->ExecuteCommandList(commands.Get(),TRUE);
        Check(state.device->GetDeviceRemovedReason());
        state.depthFrame = frame; state.depthGroup = batch.depthGroup; state.depthSide = batch.side;
        if (captureScene) {
            state.sceneFrame = frame; state.sceneGroup = batch.depthGroup; state.sceneSide = batch.side;
            state.sceneCaptured = true;
        }
        result_ = S_OK;
        return true;
    } catch (HRESULT result) { result_ = result; }
      catch (...) { result_ = E_OUTOFMEMORY; }
    impl_->ready = false;
    return false;
}

} // namespace cg::render
