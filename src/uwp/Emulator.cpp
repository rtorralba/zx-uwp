#include "pch.h"
#include "Emulator.h"
#include "MinimalRom.h"

#pragma warning(push)
#pragma warning(disable: 4201 4324)
#include "../third_party/chips/chips/chips_common.h"
#include "../third_party/chips/chips/z80.h"
#include "../third_party/chips/chips/beeper.h"
#include "../third_party/chips/chips/ay38910.h"
#include "../third_party/chips/chips/kbd.h"
#include "../third_party/chips/chips/mem.h"
#include "../third_party/chips/chips/clk.h"
#include "../third_party/chips/systems/zx.h"
#pragma warning(pop)

extern "C"
{
    bool zx_uwp_z80_is_128k(const uint8_t* data, size_t size);
    bool zx_uwp_load_z80(zx_t* sys, const uint8_t* data, size_t size);
    uint32_t zx_uwp_exec(zx_t* sys, uint32_t micro_seconds, bool minimal_rom_traps);
    void zx_uwp_reset_traps(void);
}

namespace zx
{
    namespace
    {
        constexpr uint32_t Rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept
        {
            return static_cast<uint32_t>(r)
                | (static_cast<uint32_t>(g) << 8)
                | (static_cast<uint32_t>(b) << 16)
                | (static_cast<uint32_t>(a) << 24);
        }

        constexpr std::array<uint32_t, 16> kZxPalette = {
            Rgba(0x00, 0x00, 0x00), // 0: Black
            Rgba(0x00, 0x00, 0xD7), // 1: Blue
            Rgba(0xD7, 0x00, 0x00), // 2: Red
            Rgba(0xD7, 0x00, 0xD7), // 3: Magenta
            Rgba(0x00, 0xD7, 0x00), // 4: Green
            Rgba(0x00, 0xD7, 0xD7), // 5: Cyan
            Rgba(0xD7, 0xD7, 0x00), // 6: Yellow
            Rgba(0xD7, 0xD7, 0xD7), // 7: White
            Rgba(0x00, 0x00, 0x00), // 8: Bright Black
            Rgba(0x00, 0x00, 0xFF), // 9: Bright Blue
            Rgba(0xFF, 0x00, 0x00), // 10: Bright Red
            Rgba(0xFF, 0x00, 0xFF), // 11: Bright Magenta
            Rgba(0x00, 0xFF, 0x00), // 12: Bright Green
            Rgba(0x00, 0xFF, 0xFF), // 13: Bright Cyan
            Rgba(0xFF, 0xFF, 0x00), // 14: Bright Yellow
            Rgba(0xFF, 0xFF, 0xFF)  // 15: Bright White
        };
    }

    struct Emulator::Impl
    {
        zx_t sys{};
        bool initialized = false;
        std::vector<float>* audioTarget = nullptr;

        static void AudioCallback(const float* samples, int numSamples, void* userData)
        {
            auto* self = static_cast<Impl*>(userData);
            if (self && self->audioTarget && samples && numSamples > 0)
            {
                self->audioTarget->insert(self->audioTarget->end(), samples, samples + numSamples);
            }
        }
    };

    Emulator::Emulator()
        : m_framebuffer(static_cast<size_t>(kFrameWidth) * static_cast<size_t>(kFrameHeight), kZxPalette[0])
        , m_impl(std::make_unique<Impl>())
    {
        m_rom48 = BuildMinimalRom();
        m_rom128_0 = m_rom48;
        m_rom128_1 = m_rom48;
        m_audioBuffer.reserve(2048);
    }

    Emulator::~Emulator()
    {
        if (m_impl && m_impl->initialized)
        {
            zx_discard(&m_impl->sys);
            m_impl->initialized = false;
        }
    }

    void Emulator::SetCustomRoms(
        const uint8_t* rom48, size_t rom48Size,
        const uint8_t* rom128_0, size_t rom128_0Size,
        const uint8_t* rom128_1, size_t rom128_1Size)
    {
        if (rom48 && rom48Size == 0x4000)
        {
            std::memcpy(m_rom48.data(), rom48, 0x4000);
            m_usingCustomRoms = true;
        }
        if (rom128_0 && rom128_0Size == 0x4000)
        {
            std::memcpy(m_rom128_0.data(), rom128_0, 0x4000);
            m_usingCustomRoms = true;
        }
        if (rom128_1 && rom128_1Size == 0x4000)
        {
            std::memcpy(m_rom128_1.data(), rom128_1, 0x4000);
            m_usingCustomRoms = true;
        }
    }

    bool Emulator::Initialize(Model model)
    {
        m_model = model;
        m_frameCount = 0;
        m_audioBuffer.clear();

        if (m_impl->initialized)
        {
            zx_discard(&m_impl->sys);
            m_impl->initialized = false;
        }

        m_impl->audioTarget = &m_audioBuffer;

        zx_desc_t desc{};
        desc.type = (model == Model::Spectrum128K) ? ZX_TYPE_128 : ZX_TYPE_48K;
        desc.joystick_type = ZX_JOYSTICKTYPE_KEMPSTON;
        desc.audio.callback.func = &Impl::AudioCallback;
        desc.audio.callback.user_data = m_impl.get();
        desc.audio.num_samples = ZX_DEFAULT_AUDIO_SAMPLES;
        desc.audio.sample_rate = kSampleRate;
        desc.audio.beeper_volume = 0.35f;
        desc.audio.ay_volume = 0.55f;

        desc.roms.zx48k.ptr = m_rom48.data();
        desc.roms.zx48k.size = m_rom48.size();
        desc.roms.zx128_0.ptr = m_rom128_0.data();
        desc.roms.zx128_0.size = m_rom128_0.size();
        desc.roms.zx128_1.ptr = m_rom128_1.data();
        desc.roms.zx128_1.size = m_rom128_1.size();

        zx_init(&m_impl->sys, &desc);
        m_impl->initialized = true;
        return true;
    }

    void Emulator::Reset()
    {
        m_frameCount = 0;
        m_audioBuffer.clear();
        if (m_impl && m_impl->initialized)
        {
            zx_reset(&m_impl->sys);
        }
    }

    bool Emulator::LoadZ80(const uint8_t* data, size_t size)
    {
        if (!data || size < 30)
        {
            return false;
        }

        const Model targetModel = zx_uwp_z80_is_128k(data, size)
            ? Model::Spectrum128K
            : Model::Spectrum48K;

        if (!m_impl->initialized || m_model != targetModel)
        {
            Initialize(targetModel);
        }

        zx_uwp_reset_traps();
        const bool ok = zx_uwp_load_z80(&m_impl->sys, data, size);
        m_hasLoadedProgram = ok;
        return ok;
    }

    bool Emulator::LoadTap(const uint8_t* /*data*/, size_t /*size*/)
    {
        // Optional future extension if .tap loading is needed alongside .z80 snapshots.
        return false;
    }

    void Emulator::SetShowBorder(bool showBorder)
    {
        if (m_showBorder != showBorder)
        {
            m_showBorder = showBorder;
            m_framebuffer.assign(
                static_cast<size_t>(FrameWidth()) * static_cast<size_t>(FrameHeight()),
                kZxPalette[0]);
        }
    }

    void Emulator::SetJoystickMode(JoystickMode mode)
    {
        if (!m_impl || !m_impl->initialized)
        {
            return;
        }
        zx_joystick_type_t jt = ZX_JOYSTICKTYPE_KEMPSTON;
        switch (mode)
        {
        case JoystickMode::Kempston:  jt = ZX_JOYSTICKTYPE_KEMPSTON;   break;
        case JoystickMode::Sinclair1: jt = ZX_JOYSTICKTYPE_SINCLAIR_1; break;
        case JoystickMode::Sinclair2: jt = ZX_JOYSTICKTYPE_SINCLAIR_2; break;
        case JoystickMode::None:      jt = ZX_JOYSTICKTYPE_NONE;       break;
        }
        zx_set_joystick_type(&m_impl->sys, jt);
    }

    void Emulator::SetInput(const InputState& input)
    {
        m_input = input;
        if (m_impl && m_impl->initialized)
        {
            zx_joystick(&m_impl->sys, m_input.kempston);
        }
    }

    void Emulator::KeyDown(int keyCode)
    {
        if (m_impl && m_impl->initialized)
        {
            zx_key_down(&m_impl->sys, keyCode);
        }
    }

    void Emulator::KeyUp(int keyCode)
    {
        if (m_impl && m_impl->initialized)
        {
            zx_key_up(&m_impl->sys, keyCode);
        }
    }

    void Emulator::StepFrame()
    {
        if (!m_hasLoadedProgram)
        {
            RenderFallbackPattern();
            ++m_frameCount;
            return;
        }

        if (m_impl && m_impl->initialized)
        {
            // Execute 1 PAL frame (20,000 us = 50 Hz)
            zx_uwp_exec(&m_impl->sys, 20000, !m_usingCustomRoms);
            ConvertChipsFramebuffer();
        }
        ++m_frameCount;
    }

    void Emulator::DrainAudioSamples(std::vector<float>& outSamples)
    {
        outSamples.clear();
        if (!m_audioBuffer.empty())
        {
            outSamples.swap(m_audioBuffer);
        }
    }

    void Emulator::ConvertChipsFramebuffer()
    {
        // chips/zx.h produces 320x256 indexed pixels inside a 512-stride buffer
        // (32px left/right border, 32px top/bottom border around the 256x192 screen).
        const int dstW = FrameWidth();
        const int dstH = FrameHeight();
        const int cropX = m_showBorder ? 0 : 32;
        const int cropY = m_showBorder ? ((ZX_DISPLAY_HEIGHT - kFrameHeight) / 2) : 32;

        const uint8_t* srcFb = m_impl->sys.fb;
        for (int y = 0; y < dstH; ++y)
        {
            const uint8_t* srcRow = srcFb + static_cast<size_t>(y + cropY) * ZX_FRAMEBUFFER_WIDTH + cropX;
            uint32_t* dstRow = m_framebuffer.data() + static_cast<size_t>(y) * dstW;
            for (int x = 0; x < dstW; ++x)
            {
                dstRow[x] = kZxPalette[srcRow[x] & 0x0F];
            }
        }
    }

    void Emulator::RenderFallbackPattern()
    {
        const int dstW = FrameWidth();
        const int dstH = FrameHeight();
        const int borderX = m_showBorder ? 32 : 0;
        const int borderY = m_showBorder ? 24 : 0;
        constexpr int kScreenW = 256;
        constexpr int kScreenH = 192;

        const uint64_t phase = m_frameCount;

        for (int y = 0; y < dstH; ++y)
        {
            uint32_t* row = m_framebuffer.data() + static_cast<size_t>(y) * static_cast<size_t>(dstW);
            const bool inVerticalScreen = (y >= borderY) && (y < borderY + kScreenH);

            const uint32_t borderColor = (((y + static_cast<int>(phase * 2)) / 8) & 1)
                ? kZxPalette[5]
                : kZxPalette[6];

            for (int x = 0; x < dstW; ++x)
            {
                const bool inHorizontalScreen = (x >= borderX) && (x < borderX + kScreenW);
                if (!inVerticalScreen || !inHorizontalScreen)
                {
                    row[x] = borderColor;
                    continue;
                }

                const int sx = x - borderX;
                const int sy = y - borderY;

                const int barIndex = (sx / 32) & 7;
                const int brightOffset = (sy >= (kScreenH / 2)) ? 8 : 0;

                const int scanX = static_cast<int>((phase * 2) % kScreenW);
                if (sy >= 88 && sy < 104 && sx >= scanX && sx < scanX + 16)
                {
                    row[x] = kZxPalette[15];
                }
                else
                {
                    row[x] = kZxPalette[static_cast<size_t>(barIndex + brightOffset)];
                }
            }
        }
    }
}
