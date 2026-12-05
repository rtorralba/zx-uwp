#include "pch.h"
#include "Renderer.h"

namespace zx
{
    namespace
    {
        struct alignas(16) ShaderParams
        {
            float scanlines;
            float frameHeight;
            float pad0;
            float pad1;
        };

        constexpr const char* kVertexShaderSrc = R"(
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut main(uint id : SV_VertexID) {
    VSOut o;
    o.uv  = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}
)";

        constexpr const char* kPixelShaderSrc = R"(
Texture2D    tex0 : register(t0);
SamplerState smp0 : register(s0);

cbuffer Params : register(b0) {
    float scanlines;
    float frameHeight;
    float2 _pad;
};

float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float4 col = tex0.Sample(smp0, uv);
    if (scanlines > 0.5) {
        float linePos = frac(uv.y * frameHeight);
        float mask = (linePos < 0.5) ? 1.0 : 0.78;
        col.rgb *= mask;
    }
    return col;
}
)";

        constexpr const char* kBezelPixelShaderSrc = R"(
Texture2D    tex0 : register(t0);
SamplerState smp0 : register(s0);

float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    return tex0.Sample(smp0, uv);
}
)";
    }

    bool Renderer::Initialize(
        const winrt::Windows::UI::Core::CoreWindow& window,
        uint32_t backbufferWidth,
        uint32_t backbufferHeight,
        uint32_t frameWidth,
        uint32_t frameHeight)
    {
        m_backbufferWidth = std::max(backbufferWidth, 1u);
        m_backbufferHeight = std::max(backbufferHeight, 1u);
        m_frameWidth = std::max(frameWidth, 1u);
        m_frameHeight = std::max(frameHeight, 1u);

        if (!CreateDeviceAndSwapChain(window, m_backbufferWidth, m_backbufferHeight))
        {
            return false;
        }
        if (!CreateBackbufferTarget())
        {
            return false;
        }
        if (!CreatePipeline())
        {
            return false;
        }
        if (!CreateFrameTexture(m_frameWidth, m_frameHeight))
        {
            return false;
        }

        UpdateViewport();
        return true;
    }

    bool Renderer::CreateDeviceAndSwapChain(
        const winrt::Windows::UI::Core::CoreWindow& window,
        uint32_t width,
        uint32_t height)
    {
        UINT creationFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if defined(_DEBUG)
        creationFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

        const D3D_FEATURE_LEVEL featureLevels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0
        };

        HRESULT hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            creationFlags,
            featureLevels,
            static_cast<UINT>(std::size(featureLevels)),
            D3D11_SDK_VERSION,
            m_device.put(),
            nullptr,
            m_context.put());

        if (FAILED(hr))
        {
            hr = D3D11CreateDevice(
                nullptr,
                D3D_DRIVER_TYPE_WARP,
                nullptr,
                creationFlags,
                featureLevels,
                static_cast<UINT>(std::size(featureLevels)),
                D3D11_SDK_VERSION,
                m_device.put(),
                nullptr,
                m_context.put());
        }

        if (FAILED(hr))
        {
            return false;
        }

        winrt::com_ptr<IDXGIDevice3> dxgiDevice;
        hr = m_device->QueryInterface(IID_PPV_ARGS(dxgiDevice.put()));
        if (FAILED(hr))
        {
            return false;
        }

        winrt::com_ptr<IDXGIAdapter> dxgiAdapter;
        hr = dxgiDevice->GetAdapter(dxgiAdapter.put());
        if (FAILED(hr))
        {
            return false;
        }

        winrt::com_ptr<IDXGIFactory2> dxgiFactory;
        hr = dxgiAdapter->GetParent(IID_PPV_ARGS(dxgiFactory.put()));
        if (FAILED(hr))
        {
            return false;
        }

        DXGI_SWAP_CHAIN_DESC1 scDesc{};
        scDesc.Width = width;
        scDesc.Height = height;
        scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scDesc.Stereo = FALSE;
        scDesc.SampleDesc.Count = 1;
        scDesc.SampleDesc.Quality = 0;
        scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scDesc.BufferCount = 2;
        scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        scDesc.Scaling = DXGI_SCALING_STRETCH;
        scDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

        hr = dxgiFactory->CreateSwapChainForCoreWindow(
            m_device.get(),
            winrt::get_unknown(window),
            &scDesc,
            nullptr,
            m_swapChain.put());

        return SUCCEEDED(hr);
    }

    bool Renderer::CreateBackbufferTarget()
    {
        m_rtv = nullptr;

        winrt::com_ptr<ID3D11Texture2D> backbuffer;
        HRESULT hr = m_swapChain->GetBuffer(0, IID_PPV_ARGS(backbuffer.put()));
        if (FAILED(hr))
        {
            return false;
        }

        hr = m_device->CreateRenderTargetView(backbuffer.get(), nullptr, m_rtv.put());
        return SUCCEEDED(hr);
    }

    bool Renderer::CreatePipeline()
    {
        winrt::com_ptr<ID3DBlob> vsBlob;
        winrt::com_ptr<ID3DBlob> psBlob;
        winrt::com_ptr<ID3DBlob> errBlob;

        HRESULT hr = D3DCompile(
            kVertexShaderSrc,
            std::strlen(kVertexShaderSrc),
            "ZxVS",
            nullptr,
            nullptr,
            "main",
            "vs_4_0",
            0,
            0,
            vsBlob.put(),
            errBlob.put());
        if (FAILED(hr))
        {
            return false;
        }

        hr = m_device->CreateVertexShader(
            vsBlob->GetBufferPointer(),
            vsBlob->GetBufferSize(),
            nullptr,
            m_vs.put());
        if (FAILED(hr))
        {
            return false;
        }

        errBlob = nullptr;
        hr = D3DCompile(
            kPixelShaderSrc,
            std::strlen(kPixelShaderSrc),
            "ZxPS",
            nullptr,
            nullptr,
            "main",
            "ps_4_0",
            0,
            0,
            psBlob.put(),
            errBlob.put());
        if (FAILED(hr))
        {
            return false;
        }

        hr = m_device->CreatePixelShader(
            psBlob->GetBufferPointer(),
            psBlob->GetBufferSize(),
            nullptr,
            m_ps.put());
        if (FAILED(hr))
        {
            return false;
        }

        winrt::com_ptr<ID3DBlob> bezelPsBlob;
        errBlob = nullptr;
        hr = D3DCompile(
            kBezelPixelShaderSrc,
            std::strlen(kBezelPixelShaderSrc),
            "ZxBezelPS",
            nullptr,
            nullptr,
            "main",
            "ps_4_0",
            0,
            0,
            bezelPsBlob.put(),
            errBlob.put());
        if (FAILED(hr))
        {
            return false;
        }

        hr = m_device->CreatePixelShader(
            bezelPsBlob->GetBufferPointer(),
            bezelPsBlob->GetBufferSize(),
            nullptr,
            m_bezelPs.put());
        if (FAILED(hr))
        {
            return false;
        }

        D3D11_SAMPLER_DESC sampDesc{};
        sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sampDesc.MinLOD = 0.0f;
        sampDesc.MaxLOD = D3D11_FLOAT32_MAX;

        hr = m_device->CreateSamplerState(&sampDesc, m_pointSampler.put());
        if (FAILED(hr))
        {
            return false;
        }

        sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        hr = m_device->CreateSamplerState(&sampDesc, m_linearSampler.put());
        if (FAILED(hr))
        {
            return false;
        }

        D3D11_BLEND_DESC blendDesc{};
        blendDesc.RenderTarget[0].BlendEnable = TRUE;
        blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

        hr = m_device->CreateBlendState(&blendDesc, m_alphaBlendState.put());
        if (FAILED(hr))
        {
            return false;
        }

        D3D11_BUFFER_DESC cbDesc{};
        cbDesc.ByteWidth = sizeof(ShaderParams);
        cbDesc.Usage = D3D11_USAGE_DYNAMIC;
        cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

        hr = m_device->CreateBuffer(&cbDesc, nullptr, m_paramsBuffer.put());
        return SUCCEEDED(hr);
    }

    bool Renderer::CreateFrameTexture(uint32_t width, uint32_t height)
    {
        D3D11_TEXTURE2D_DESC texDesc{};
        texDesc.Width = width;
        texDesc.Height = height;
        texDesc.MipLevels = 1;
        texDesc.ArraySize = 1;
        texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        texDesc.SampleDesc.Count = 1;
        texDesc.Usage = D3D11_USAGE_DYNAMIC;
        texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        texDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

        HRESULT hr = m_device->CreateTexture2D(&texDesc, nullptr, m_frameTexture.put());
        if (FAILED(hr))
        {
            return false;
        }

        hr = m_device->CreateShaderResourceView(m_frameTexture.get(), nullptr, m_frameSrv.put());
        return SUCCEEDED(hr);
    }

    bool Renderer::LoadBezel(const std::filesystem::path& pngPath)
    {
        m_bezelSrv = nullptr;
        m_bezelTexture = nullptr;

        if (!m_device || !std::filesystem::is_regular_file(pngPath))
        {
            return false;
        }

        winrt::com_ptr<IWICImagingFactory> factory;
        HRESULT hr = CoCreateInstance(
            CLSID_WICImagingFactory2,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(factory.put()));
        if (FAILED(hr))
        {
            return false;
        }

        winrt::com_ptr<IWICBitmapDecoder> decoder;
        hr = factory->CreateDecoderFromFilename(
            pngPath.c_str(),
            nullptr,
            GENERIC_READ,
            WICDecodeMetadataCacheOnDemand,
            decoder.put());
        if (FAILED(hr))
        {
            return false;
        }

        winrt::com_ptr<IWICBitmapFrameDecode> frame;
        hr = decoder->GetFrame(0, frame.put());
        if (FAILED(hr))
        {
            return false;
        }

        UINT w = 0;
        UINT h = 0;
        hr = frame->GetSize(&w, &h);
        if (FAILED(hr) || w == 0 || h == 0)
        {
            return false;
        }

        winrt::com_ptr<IWICFormatConverter> converter;
        hr = factory->CreateFormatConverter(converter.put());
        if (FAILED(hr))
        {
            return false;
        }

        hr = converter->Initialize(
            frame.get(),
            GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom);
        if (FAILED(hr))
        {
            return false;
        }

        const UINT stride = w * 4;
        std::vector<uint8_t> pixels(static_cast<size_t>(stride) * static_cast<size_t>(h));
        hr = converter->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()), pixels.data());
        if (FAILED(hr))
        {
            return false;
        }

        // If the center pixel is transparent, draw bezel OVER the 4:3 screen (true CRT/overlay frame);
        // if opaque, draw bezel BEHIND the 4:3 screen (16:9 side-art wallpaper).
        const size_t centerOffset = (static_cast<size_t>(h / 2) * w + (w / 2)) * 4 + 3;
        m_bezelOverlay = (pixels[centerOffset] < 250);

        D3D11_TEXTURE2D_DESC texDesc{};
        texDesc.Width = w;
        texDesc.Height = h;
        texDesc.MipLevels = 1;
        texDesc.ArraySize = 1;
        texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        texDesc.SampleDesc.Count = 1;
        texDesc.Usage = D3D11_USAGE_IMMUTABLE;
        texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA initData{};
        initData.pSysMem = pixels.data();
        initData.SysMemPitch = stride;

        hr = m_device->CreateTexture2D(&texDesc, &initData, m_bezelTexture.put());
        if (FAILED(hr))
        {
            return false;
        }

        hr = m_device->CreateShaderResourceView(m_bezelTexture.get(), nullptr, m_bezelSrv.put());
        return SUCCEEDED(hr);
    }

    void Renderer::DrawBezelPass()
    {
        D3D11_VIEWPORT fullVp{};
        fullVp.TopLeftX = 0.0f;
        fullVp.TopLeftY = 0.0f;
        fullVp.Width = static_cast<float>(m_backbufferWidth);
        fullVp.Height = static_cast<float>(m_backbufferHeight);
        fullVp.MinDepth = 0.0f;
        fullVp.MaxDepth = 1.0f;

        m_context->RSSetViewports(1, &fullVp);
        m_context->IASetInputLayout(nullptr);
        m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_context->VSSetShader(m_vs.get(), nullptr, 0);
        m_context->PSSetShader(m_bezelPs.get(), nullptr, 0);

        ID3D11ShaderResourceView* srv = m_bezelSrv.get();
        ID3D11SamplerState* sampler = m_linearSampler.get();
        m_context->PSSetShaderResources(0, 1, &srv);
        m_context->PSSetSamplers(0, 1, &sampler);

        if (m_bezelOverlay)
        {
            const float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            m_context->OMSetBlendState(m_alphaBlendState.get(), blendFactor, 0xFFFFFFFF);
        }
        else
        {
            m_context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        }

        m_context->Draw(3, 0);

        m_context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        ID3D11ShaderResourceView* nullSrv = nullptr;
        m_context->PSSetShaderResources(0, 1, &nullSrv);
    }

    void Renderer::UpdateViewport()
    {
        const float targetW = static_cast<float>(m_backbufferWidth);
        const float targetH = static_cast<float>(m_backbufferHeight);
        const float srcAspect = static_cast<float>(m_frameWidth) / static_cast<float>(m_frameHeight);
        const float dstAspect = targetW / targetH;

        float vpW = targetW;
        float vpH = targetH;
        if (dstAspect > srcAspect)
        {
            vpW = std::floor(targetH * srcAspect);
        }
        else
        {
            vpH = std::floor(targetW / srcAspect);
        }

        m_viewport.TopLeftX = std::floor((targetW - vpW) * 0.5f);
        m_viewport.TopLeftY = std::floor((targetH - vpH) * 0.5f);
        m_viewport.Width = std::max(vpW, 1.0f);
        m_viewport.Height = std::max(vpH, 1.0f);
        m_viewport.MinDepth = 0.0f;
        m_viewport.MaxDepth = 1.0f;
    }

    void Renderer::Resize(uint32_t backbufferWidth, uint32_t backbufferHeight)
    {
        if (!m_swapChain)
        {
            return;
        }

        m_backbufferWidth = std::max(backbufferWidth, 1u);
        m_backbufferHeight = std::max(backbufferHeight, 1u);

        m_context->OMSetRenderTargets(0, nullptr, nullptr);
        m_rtv = nullptr;

        HRESULT hr = m_swapChain->ResizeBuffers(
            0,
            m_backbufferWidth,
            m_backbufferHeight,
            DXGI_FORMAT_UNKNOWN,
            0);

        if (SUCCEEDED(hr) && CreateBackbufferTarget())
        {
            UpdateViewport();
        }
    }

    void Renderer::RenderFrame(const uint32_t* rgbaPixels)
    {
        if (!m_context || !m_rtv || !m_frameTexture || !rgbaPixels)
        {
            return;
        }

        // Upload 320x240 RGBA8888 framebuffer
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(m_context->Map(m_frameTexture.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            const uint8_t* src = reinterpret_cast<const uint8_t*>(rgbaPixels);
            uint8_t* dst = reinterpret_cast<uint8_t*>(mapped.pData);
            const size_t rowBytes = static_cast<size_t>(m_frameWidth) * sizeof(uint32_t);
            for (uint32_t y = 0; y < m_frameHeight; ++y)
            {
                std::memcpy(dst + static_cast<size_t>(y) * mapped.RowPitch, src + static_cast<size_t>(y) * rowBytes, rowBytes);
            }
            m_context->Unmap(m_frameTexture.get(), 0);
        }

        // Update shader parameters
        D3D11_MAPPED_SUBRESOURCE cbMapped{};
        if (SUCCEEDED(m_context->Map(m_paramsBuffer.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &cbMapped)))
        {
            auto* params = reinterpret_cast<ShaderParams*>(cbMapped.pData);
            params->scanlines = m_scanlines ? 1.0f : 0.0f;
            params->frameHeight = static_cast<float>(m_frameHeight);
            params->pad0 = 0.0f;
            params->pad1 = 0.0f;
            m_context->Unmap(m_paramsBuffer.get(), 0);
        }

        const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        ID3D11RenderTargetView* rtv = m_rtv.get();
        m_context->OMSetRenderTargets(1, &rtv, nullptr);
        m_context->ClearRenderTargetView(rtv, clearColor);

        // Background bezel pass (if opaque 16:9 side-art)
        if (m_bezelEnabled && m_bezelSrv && !m_bezelOverlay)
        {
            DrawBezelPass();
        }

        m_context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        m_context->RSSetViewports(1, &m_viewport);

        m_context->IASetInputLayout(nullptr);
        m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_context->VSSetShader(m_vs.get(), nullptr, 0);
        m_context->PSSetShader(m_ps.get(), nullptr, 0);

        ID3D11ShaderResourceView* srv = m_frameSrv.get();
        ID3D11SamplerState* sampler = m_pointSampler.get();
        ID3D11Buffer* cb = m_paramsBuffer.get();
        m_context->PSSetShaderResources(0, 1, &srv);
        m_context->PSSetSamplers(0, 1, &sampler);
        m_context->PSSetConstantBuffers(0, 1, &cb);

        m_context->Draw(3, 0);

        ID3D11ShaderResourceView* nullSrv = nullptr;
        m_context->PSSetShaderResources(0, 1, &nullSrv);

        // Foreground bezel pass (if transparent CRT/overlay frame)
        if (m_bezelEnabled && m_bezelSrv && m_bezelOverlay)
        {
            DrawBezelPass();
        }

        m_swapChain->Present(1, 0);
    }
}
