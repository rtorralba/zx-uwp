#include "pch.h"
#include "Audio.h"
#include "Emulator.h"
#include "Renderer.h"

using namespace winrt;
using namespace winrt::Windows::ApplicationModel;
using namespace winrt::Windows::ApplicationModel::Activation;
using namespace winrt::Windows::ApplicationModel::Core;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Graphics::Display;
using namespace winrt::Windows::Storage;
using namespace winrt::Windows::UI::Core;
using namespace winrt::Windows::UI::ViewManagement;

namespace
{
    uint32_t DipsToPixels(float dips, float dpi) noexcept
    {
        return static_cast<uint32_t>(std::max(1.0f, std::floor(dips * dpi / 96.0f + 0.5f)));
    }

    bool ReadBinaryFile(const std::filesystem::path& path, std::vector<uint8_t>& outData)
    {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file)
        {
            return false;
        }
        const std::streamsize size = file.tellg();
        if (size <= 0)
        {
            return false;
        }
        file.seekg(0, std::ios::beg);
        outData.resize(static_cast<size_t>(size));
        return static_cast<bool>(file.read(reinterpret_cast<char*>(outData.data()), size));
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

        LoadAssetsAndInitEmulator();
        m_audio.Initialize(static_cast<uint32_t>(zx::Emulator::kSampleRate));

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
        std::vector<float> frameAudio;
        frameAudio.reserve(2048);

        while (!m_closed)
        {
            if (m_visible)
            {
                m_window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);

                const auto now = Clock::now();
                if (now >= nextFrameTime)
                {
                    m_emulator.StepFrame();
                    m_emulator.DrainAudioSamples(frameAudio);
                    if (!frameAudio.empty())
                    {
                        m_audio.SubmitSamples(frameAudio.data(), frameAudio.size());
                    }
                    m_renderer.RenderFrame(m_emulator.Framebuffer());

                    nextFrameTime += kFrameDuration;
                    if (now - nextFrameTime > std::chrono::milliseconds(100))
                    {
                        nextFrameTime = now + kFrameDuration;
                    }
                }
                else
                {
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
        m_audio.Shutdown();
    }

private:
    void LoadAssetsAndInitEmulator()
    {
        const std::filesystem::path pkgRoot(Package::Current().InstalledLocation().Path().c_str());
        const std::filesystem::path assetsDir = pkgRoot / L"Assets";

        // Optional external ROM overrides if placed in Assets/
        std::vector<uint8_t> rom48;
        std::vector<uint8_t> rom128_0;
        std::vector<uint8_t> rom128_1;
        ReadBinaryFile(assetsDir / L"rom48.rom", rom48);
        ReadBinaryFile(assetsDir / L"rom128_0.rom", rom128_0);
        ReadBinaryFile(assetsDir / L"rom128_1.rom", rom128_1);
        m_emulator.SetCustomRoms(
            rom48.empty() ? nullptr : rom48.data(), rom48.size(),
            rom128_0.empty() ? nullptr : rom128_0.data(), rom128_0.size(),
            rom128_1.empty() ? nullptr : rom128_1.data(), rom128_1.size());

        m_emulator.Initialize(zx::Model::Spectrum128K);

        // Auto-boot Assets/game.z80 if bundled with the package
        std::vector<uint8_t> z80Data;
        if (ReadBinaryFile(assetsDir / L"game.z80", z80Data))
        {
            m_emulator.LoadZ80(z80Data.data(), z80Data.size());
        }
    }

    void OnActivated(CoreApplicationView const&, IActivatedEventArgs const&)
    {
        CoreWindow::GetForCurrentThread().Activate();
    }

    CoreWindow m_window{ nullptr };
    zx::Emulator m_emulator;
    zx::Audio m_audio;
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
