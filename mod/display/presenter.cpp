#include "presenter.h"
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <cstring>
#include "shader_vs.h"
#include "shader_ps.h"

using Microsoft::WRL::ComPtr;

namespace display {

namespace {
struct Params { float sourceW, sourceH, scaleX, scaleY, sharp, unused[3]; };
static_assert(sizeof(Params) == 32);

struct Texture {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> view;
    int w = 0, h = 0;
};
} // namespace

struct Presenter::Impl {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain> chain;
    ComPtr<ID3D11Texture2D> back;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Buffer> params;
    Texture game, panel[2];
    unsigned panelVersion[2] = {0, 0};
    int clientW = 0, clientH = 0;

    HRESULT Fill(Texture& t, const void* pixels, int pitch, int w, int h) {
        if (!pixels || w <= 0 || h <= 0 || w > 8192 || h > 8192) return E_INVALIDARG;
        if (!t.tex || t.w != w || t.h != h) {
            t = {};
            D3D11_TEXTURE2D_DESC d{};
            d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1;
            d.Format = DXGI_FORMAT_B8G8R8X8_UNORM; d.SampleDesc.Count = 1;
            d.Usage = D3D11_USAGE_DYNAMIC; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            HRESULT hr = device->CreateTexture2D(&d, nullptr, &t.tex);
            if (FAILED(hr)) return hr;
            hr = device->CreateShaderResourceView(t.tex.Get(), nullptr, &t.view);
            if (FAILED(hr)) { t = {}; return hr; }
            t.w = w; t.h = h;
        }
        D3D11_MAPPED_SUBRESOURCE m{};
        const HRESULT hr = ctx->Map(t.tex.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
        if (FAILED(hr)) return hr;
        for (int y = 0; y < h; ++y)
            memcpy(static_cast<char*>(m.pData) + static_cast<size_t>(y) * m.RowPitch,
                   static_cast<const char*>(pixels) + static_cast<ptrdiff_t>(y) * pitch, static_cast<size_t>(w) * 4);
        ctx->Unmap(t.tex.Get(), 0);
        return S_OK;
    }

    HRESULT Quad(const Texture& t, const Box& b, bool sharp) {
        if (!t.view || b.w <= 0 || b.h <= 0) return S_OK;
        D3D11_MAPPED_SUBRESOURCE m{};
        const HRESULT hr = ctx->Map(params.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
        if (FAILED(hr)) return hr;
        Params p{};
        p.sourceW = static_cast<float>(t.w); p.sourceH = static_cast<float>(t.h);
        p.scaleX = static_cast<float>(b.w) / t.w; p.scaleY = static_cast<float>(b.h) / t.h;
        p.sharp = sharp ? 1.0f : 0.0f;
        memcpy(m.pData, &p, sizeof(p));
        ctx->Unmap(params.Get(), 0);
        const D3D11_VIEWPORT v{static_cast<float>(b.x), static_cast<float>(b.y),
                               static_cast<float>(b.w), static_cast<float>(b.h), 0, 1};
        ctx->RSSetViewports(1, &v);
        ctx->PSSetShaderResources(0, 1, t.view.GetAddressOf());
        ctx->Draw(4, 0);
        return S_OK;
    }
};

Presenter::Presenter() = default;
Presenter::~Presenter() { Close(); }
bool Presenter::IsOpen() const { return d_ != nullptr; }

void Presenter::Close() {
    if (d_ && d_->ctx) { d_->ctx->ClearState(); d_->ctx->Flush(); }
    d_.reset();
}

HRESULT Presenter::Open(HWND window, int clientW, int clientH) {
    Close();
    // Loaded at run time so a PC without Direct3D 11 still gets the fallback.
    const HMODULE lib = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto create = lib ? reinterpret_cast<PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN>(
        reinterpret_cast<void*>(GetProcAddress(lib, "D3D11CreateDeviceAndSwapChain"))) : nullptr;
    if (!create) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);

    auto d = std::make_unique<Impl>();
    d->clientW = clientW;
    d->clientH = clientH;
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferDesc.Width = clientW;
    sd.BufferDesc.Height = clientH;
    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 1;
    sd.OutputWindow = window;
    sd.Windowed = TRUE;
    // The old copy model, on purpose: after a flip-model swap chain the game's
    // own DirectDraw could no longer draw to this window when F11 is pressed.
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_SINGLETHREADED, levels, 3,
                        D3D11_SDK_VERSION, &sd, &d->chain, &d->device, nullptr, &d->ctx);
    if (FAILED(hr)) return hr;

    ComPtr<IDXGIDevice1> dxgi;
    if (SUCCEEDED(d->device.As(&dxgi))) dxgi->SetMaximumFrameLatency(1);
    ComPtr<IDXGIFactory> factory;
    if (SUCCEEDED(d->chain->GetParent(IID_PPV_ARGS(&factory))))
        factory->MakeWindowAssociation(window, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);

    if (FAILED(hr = d->chain->GetBuffer(0, IID_PPV_ARGS(&d->back)))) return hr;
    if (FAILED(hr = d->device->CreateRenderTargetView(d->back.Get(), nullptr, &d->target))) return hr;
    if (FAILED(hr = d->device->CreateVertexShader(g_VsMain, sizeof(g_VsMain), nullptr, &d->vs))) return hr;
    if (FAILED(hr = d->device->CreatePixelShader(g_PsMain, sizeof(g_PsMain), nullptr, &d->ps))) return hr;
    D3D11_SAMPLER_DESC s{};
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    s.ComparisonFunc = D3D11_COMPARISON_NEVER;
    s.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(hr = d->device->CreateSamplerState(&s, &d->sampler))) return hr;
    D3D11_RASTERIZER_DESC r{};
    r.FillMode = D3D11_FILL_SOLID;
    r.CullMode = D3D11_CULL_NONE;
    r.DepthClipEnable = TRUE;
    if (FAILED(hr = d->device->CreateRasterizerState(&r, &d->raster))) return hr;
    D3D11_BUFFER_DESC b{};
    b.ByteWidth = sizeof(Params);
    b.Usage = D3D11_USAGE_DYNAMIC;
    b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(hr = d->device->CreateBuffer(&b, nullptr, &d->params))) return hr;
    d_ = std::move(d);
    return S_OK;
}

HRESULT Presenter::Upload(const void* pixels, int pitch, int w, int h) {
    return d_ ? d_->Fill(d_->game, pixels, pitch, w, h) : E_FAIL;
}

HRESULT Presenter::SetPanel(int side, const Panel& p) {
    if (!d_ || side < 0 || side > 1) return E_FAIL;
    if (d_->panelVersion[side] == p.version) return S_OK;
    HRESULT hr = S_OK;
    if (p.pixels.empty()) d_->panel[side] = {};
    else hr = d_->Fill(d_->panel[side], p.pixels.data(), p.w * 4, p.w, p.h);
    if (SUCCEEDED(hr)) d_->panelVersion[side] = p.version;
    return hr;
}

HRESULT Presenter::Draw(const Box& game, bool sharp) {
    if (!d_) return E_FAIL;
    auto& c = *d_->ctx.Get();
    const float black[4] = {0, 0, 0, 1};
    c.OMSetRenderTargets(1, d_->target.GetAddressOf(), nullptr);
    c.ClearRenderTargetView(d_->target.Get(), black);
    c.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    c.IASetInputLayout(nullptr);
    c.VSSetShader(d_->vs.Get(), nullptr, 0);
    c.PSSetShader(d_->ps.Get(), nullptr, 0);
    c.PSSetConstantBuffers(0, 1, d_->params.GetAddressOf());
    c.PSSetSamplers(0, 1, d_->sampler.GetAddressOf());
    c.RSSetState(d_->raster.Get());
    HRESULT hr = d_->Quad(d_->game, game, sharp);
    for (int side = 0; side < 2 && SUCCEEDED(hr); ++side) {
        const Texture& t = d_->panel[side];
        hr = d_->Quad(t, PanelBox(SideBar(d_->clientW, d_->clientH, game, side), t.w, t.h), false);
    }
    return hr;
}

HRESULT Presenter::Show() { return d_ ? d_->chain->Present(0, 0) : E_FAIL; }

HRESULT Presenter::Capture(std::vector<uint32_t>& out) {
    if (!d_) return E_FAIL;
    D3D11_TEXTURE2D_DESC td{};
    d_->back->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> copy;
    HRESULT hr = d_->device->CreateTexture2D(&td, nullptr, &copy);
    if (FAILED(hr)) return hr;
    d_->ctx->CopyResource(copy.Get(), d_->back.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(hr = d_->ctx->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) return hr;
    out.resize(static_cast<size_t>(td.Width) * td.Height);
    for (UINT y = 0; y < td.Height; ++y)
        memcpy(&out[static_cast<size_t>(y) * td.Width], static_cast<char*>(m.pData) + static_cast<size_t>(y) * m.RowPitch,
               static_cast<size_t>(td.Width) * 4);
    d_->ctx->Unmap(copy.Get(), 0);
    return S_OK;
}

} // namespace display
