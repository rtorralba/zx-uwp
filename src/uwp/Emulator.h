#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace zx
{
    enum class Model
    {
        Spectrum48K,
        Spectrum128K
    };

    struct InputState
    {
        // Kempston Joystick bits (port 0x1F):
        // bit 0: Right, bit 1: Left, bit 2: Down, bit 3: Up, bit 4: Fire
        uint8_t kempston = 0;

        // 8 half-rows of the ZX Spectrum keyboard matrix (active-high here;
        // the emulator core translates to active-low when reading port 0xFE).
        std::array<uint8_t, 8> keyboard{};
    };

    // Decoupled emulator interface so the underlying core (chips/zx.h)
    // stays isolated from DirectX 11, XAudio2, and Windows.Gaming.Input.
    class Emulator
    {
    public:
        static constexpr int kFrameWidth = 320;
        static constexpr int kFrameHeight = 240;
        static constexpr int kSampleRate = 48000;
        static constexpr double kTargetFps = 50.0;

        Emulator();
        ~Emulator();

        bool Initialize(Model model);
        void Reset();

        bool LoadTap(const uint8_t* data, size_t size);
        bool LoadZ80(const uint8_t* data, size_t size);

        void SetInput(const InputState& input);
        void StepFrame();

        // Returns a 320x240 RGBA8888 (R in low byte, A in high byte) framebuffer.
        const uint32_t* Framebuffer() const noexcept { return m_framebuffer.data(); }
        int FrameWidth() const noexcept { return kFrameWidth; }
        int FrameHeight() const noexcept { return kFrameHeight; }

        Model CurrentModel() const noexcept { return m_model; }

    private:
        Model m_model = Model::Spectrum128K;
        InputState m_input{};
        uint64_t m_frameCount = 0;
        std::vector<uint32_t> m_framebuffer;
    };
}
