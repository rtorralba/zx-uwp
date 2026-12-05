#include "pch.h"
#include "Audio.h"
#include "Config.h"
#include "Emulator.h"
#include "Input.h"
#include "Overlay.h"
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

        // Prevent Xbox 'B' button (BackRequested) from exiting/suspending the game.
        SystemNavigationManager::GetForCurrentView().BackRequested(
            [](IInspectable const&, BackRequestedEventArgs const& args)
            {
                args.Handled(true);
            });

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
        m_renderer.SetScanlines(m_config.scanlines);

        const std::filesystem::path pkgRoot(Package::Current().InstalledLocation().Path().c_str());
        if (m_renderer.LoadBezel(pkgRoot / L"Assets" / L"bezel.png"))
        {
            m_renderer.SetBezelEnabled(m_config.bezel);
            m_overlay.SetHasBezel(true);
        }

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

        window.KeyDown([this](CoreWindow const&, KeyEventArgs const& args)
        {
            m_input.OnVirtualKeyDown(args.VirtualKey(), m_overlay.IsOpen());
        });

        window.KeyUp([this](CoreWindow const&, KeyEventArgs const& args)
        {
            m_input.OnVirtualKeyUp(args.VirtualKey());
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
                    const zx::MenuNavEvents nav = m_input.Poll(m_emulator, m_overlay.IsOpen());

                    if (m_overlay.IsOpen())
                    {
                        const zx::OverlayCommand cmd = m_overlay.HandleNav(nav);
                        if (cmd == zx::OverlayCommand::Restart)
                        {
                            RestartGame();
                        }
                        else if (cmd == zx::OverlayCommand::ToggleScanlines)
                        {
                            m_renderer.SetScanlines(!m_renderer.Scanlines());
                        }
                        else if (cmd == zx::OverlayCommand::ToggleBezel)
                        {
                            m_renderer.SetBezelEnabled(!m_renderer.BezelEnabled());
                        }

                        const uint32_t* frame = m_overlay.Render(
                            m_emulator.Framebuffer(),
                            m_emulator.FrameWidth(),
                            m_emulator.FrameHeight(),
                            m_renderer.Scanlines(),
                            m_renderer.BezelEnabled());
                        m_renderer.RenderFrame(frame);
                    }
                    else
                    {
                        if (nav.toggleOverlay)
                        {
                            m_overlay.Open();
                        }
                        else
                        {
                            m_emulator.StepFrame();
                            m_emulator.DrainAudioSamples(frameAudio);
                            if (!frameAudio.empty())
                            {
                                m_audio.SubmitSamples(frameAudio.data(), frameAudio.size());
                            }
                        }
                        m_renderer.RenderFrame(m_emulator.Framebuffer());
                    }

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

        // Load Assets/game.json (falls back to ZX Game Maker defaults if absent)
        m_config = zx::LoadGameConfig(assetsDir / L"game.json");
        m_input.Configure(m_config);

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

        m_emulator.SetShowBorder(m_config.border);
        m_emulator.Initialize(m_config.model128k ? zx::Model::Spectrum128K : zx::Model::Spectrum48K);
        m_emulator.SetJoystickMode(m_config.controls.mode);

        // Load configured snapshot (defaults to Assets/game.z80)
        const std::filesystem::path gamePath = pkgRoot / std::filesystem::path(m_config.file);
        if (ReadBinaryFile(gamePath, m_z80Bytes) || ReadBinaryFile(assetsDir / L"game.z80", m_z80Bytes))
        {
            if (m_emulator.LoadZ80(m_z80Bytes.data(), m_z80Bytes.size()))
            {
                m_emulator.SetJoystickMode(m_config.controls.mode);
            }
        }
    }

    void RestartGame()
    {
        if (!m_z80Bytes.empty())
        {
            if (m_emulator.LoadZ80(m_z80Bytes.data(), m_z80Bytes.size()))
            {
                m_emulator.SetJoystickMode(m_config.controls.mode);
            }
        }
        else
        {
            m_emulator.Reset();
        }
        m_input.ResetAutoStart();
    }

    void OnActivated(CoreApplicationView const&, IActivatedEventArgs const&)
    {
        CoreWindow::GetForCurrentThread().Activate();
    }

    CoreWindow m_window{ nullptr };
    zx::GameConfig m_config{};
    std::vector<uint8_t> m_z80Bytes;
    zx::Emulator m_emulator;
    zx::Input m_input;
    zx::Overlay m_overlay;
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
