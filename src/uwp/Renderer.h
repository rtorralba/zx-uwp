#pragma once

#include "pch.h"

namespace zx
{
    class Renderer
    {
    public:
        Renderer() = default;
        ~Renderer() = default;

        bool Initialize(
            const winrt::Windows::UI::Core::CoreWindow& window,
            uint32_t backbufferWidth,
            uint32_t backbufferHeight,
            uint32_t frameWidth,
            uint32_t frameHeight);

        void Resize(uint32_t backbufferWidth, uint32_t backbufferHeight);
        void SetScanlines(bool enabled) noexcept { m_scanlines = enabled; }
        bool Scanlines() const noexcept { return m_scanlines; }

        bool LoadBezel(const std::filesystem::path& pngPath);
        bool HasBezel() const noexcept { return m_bezelSrv != nullptr; }
        void SetBezelEnabled(bool enabled) noexcept { m_bezelEnabled = enabled; }
        bool BezelEnabled() const noexcept { return m_bezelEnabled && HasBezel(); }

        void RenderFrame(const uint32_t* rgbaPixels);

    private:
        bool CreateDeviceAndSwapChain(
            const winrt::Windows::UI::Core::CoreWindow& window,
            uint32_t width,
            uint32_t height);
        bool CreateBackbufferTarget();
        bool CreatePipeline();
        bool CreateFrameTexture(uint32_t width, uint32_t height);
        void DrawBezelPass();
        void UpdateViewport();

        winrt::com_ptr<ID3D11Device> m_device;
        winrt::com_ptr<ID3D11DeviceContext> m_context;
        winrt::com_ptr<IDXGISwapChain1> m_swapChain;
        winrt::com_ptr<ID3D11RenderTargetView> m_rtv;

        winrt::com_ptr<ID3D11VertexShader> m_vs;
        winrt::com_ptr<ID3D11PixelShader> m_ps;
        winrt::com_ptr<ID3D11PixelShader> m_bezelPs;
        winrt::com_ptr<ID3D11SamplerState> m_pointSampler;
        winrt::com_ptr<ID3D11SamplerState> m_linearSampler;
        winrt::com_ptr<ID3D11BlendState> m_alphaBlendState;
        winrt::com_ptr<ID3D11Buffer> m_paramsBuffer;

        winrt::com_ptr<ID3D11Texture2D> m_frameTexture;
        winrt::com_ptr<ID3D11ShaderResourceView> m_frameSrv;

        winrt::com_ptr<ID3D11Texture2D> m_bezelTexture;
        winrt::com_ptr<ID3D11ShaderResourceView> m_bezelSrv;

        uint32_t m_backbufferWidth = 1;
        uint32_t m_backbufferHeight = 1;
        uint32_t m_frameWidth = 320;
        uint32_t m_frameHeight = 240;
        bool m_scanlines = false;
        bool m_bezelEnabled = true;
        bool m_bezelOverlay = true;
        D3D11_VIEWPORT m_viewport{};
    };
}
