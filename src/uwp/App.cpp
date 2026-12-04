#include "pch.h"
#include "Emulator.h"
#include "Renderer.h"

using namespace winrt;
using namespace winrt::Windows::ApplicationModel;
using namespace winrt::Windows::ApplicationModel::Activation;
using namespace winrt::Windows::ApplicationModel::Core;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Graphics::Display;
using namespace winrt::Windows::UI::Core;
using namespace winrt::Windows::UI::ViewManagement;

namespace
{
    uint32_t DipsToPixels(float dips, float dpi) noexcept
    {
        return static_cast<uint32_t>(std::max(1.0f, std::floor(dips * dpi / 96.0f + 0.5f)));
    }
}

struct ZxAppView : implements<ZxAppView, IFrameworkViewSource, IFrameworkView>
{
    IFrameworkView CreateView()
    {
        return *this;
    }

    void Initialize(CoreApplicationView const& applicationView)
    {
        applicationView.Activated({ this, &ZxAppView::OnActivated });
    }

    void SetWindow(CoreWindow const& window)
    {
        m_window = window;

        // Disable Xbox TV safe-area overscan margins so the app fills 100% of the screen.
        ApplicationView::GetForCurrentView().SetDesiredBoundsMode(ApplicationViewBoundsMode::UseCoreWindow);

        m_dpi = DisplayInformation::GetForCurrentView().LogicalDpi();
        const Rect bounds = window.Bounds();
        const uint32_t width = DipsToPixels(bounds.Width, m_dpi);
        const uint32_t height = DipsToPixels(bounds.Height, m_dpi);

        m_emulator.Initialize(zx::Model::Spectrum128K);
        m_renderer.Initialize(
            window,
            width,
            height,
            static_cast<uint32_t>(m_emulator.FrameWidth()),
            static_cast<uint32_t>(m_emulator.FrameHeight()));

        window.SizeChanged([this](CoreWindow const&, WindowSizeChangedEventArgs const& args)
        {
            const Size sz = args.Size();
            m_renderer.Resize(DipsToPixels(sz.Width, m_dpi), DipsToPixels(sz.Height, m_dpi));
        });

        window.Closed([this](CoreWindow const&, CoreWindowEventArgs const&)
        {
            m_closed = true;
        });

        window.VisibilityChanged([this](CoreWindow const&, VisibilityChangedEventArgs const& args)
        {
            m_visible = args.Visible();
        });

        DisplayInformation::GetForCurrentView().DpiChanged([this](DisplayInformation const& sender, IInspectable const&)
        {
            m_dpi = sender.LogicalDpi();
            const Rect currentBounds = m_window.Bounds();
            m_renderer.Resize(
                DipsToPixels(currentBounds.Width, m_dpi),
                DipsToPixels(currentBounds.Height, m_dpi));
        });
    }

    void Load(hstring const&)
    {
    }

    void Run()
    {
        using Clock = std::chrono::steady_clock;
        constexpr auto kFrameDuration = std::chrono::microseconds(20000); // 50 Hz PAL

        auto nextFrameTime = Clock::now();

        while (!m_closed)
        {
            if (m_visible)
            {
                m_window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);

                const auto now = Clock::now();
                if (now >= nextFrameTime)
                {
                    m_emulator.StepFrame();
                    m_renderer.RenderFrame(m_emulator.Framebuffer());

                    nextFrameTime += kFrameDuration;
                    // Avoid spiral of death if suspended or lagging
                    if (now - nextFrameTime > std::chrono::milliseconds(100))
                    {
                        nextFrameTime = now + kFrameDuration;
                    }
                }
                else
                {
                    // Yield briefly while waiting for the next 50 Hz tick
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
            else
            {
                m_window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessOneAndAllPending);
                nextFrameTime = Clock::now();
            }
        }
    }

    void Uninitialize()
    {
    }

private:
    void OnActivated(CoreApplicationView const&, IActivatedEventArgs const&)
    {
        CoreWindow::GetForCurrentThread().Activate();
    }

    CoreWindow m_window{ nullptr };
    zx::Emulator m_emulator;
    zx::Renderer m_renderer;
    float m_dpi = 96.0f;
    bool m_closed = false;
    bool m_visible = true;
};

int __stdcall wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    init_apartment();
    CoreApplication::Run(make<ZxAppView>());
    return 0;
}
