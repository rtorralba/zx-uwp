#pragma once

#include "Config.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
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

        // 8 half-rows of the ZX Spectrum keyboard matrix (Phase 3).
        std::array<uint8_t, 8> keyboard{};
    };

    // Decoupled emulator interface so the underlying core (chips/zx.h)
    // stays isolated from DirectX 11, XAudio2, and Windows.Gaming.Input.
    class Emulator
    {
    public:
        static constexpr int kFrameWidth = 320;
        static constexpr int kFrameHeight = 240;
        static constexpr int kInnerWidth = 256;
        static constexpr int kInnerHeight = 192;
        static constexpr int kSampleRate = 48000;
        static constexpr double kTargetFps = 50.0;

        Emulator();
        ~Emulator();

        bool Initialize(Model model);
        void Reset();

        // Optional external ROM overrides (16 KB each). If not set, uses built-in clean MinimalRom.
        void SetCustomRoms(const uint8_t* rom48, size_t rom48Size, const uint8_t* rom128_0 = nullptr, size_t rom128_0Size = 0, const uint8_t* rom128_1 = nullptr, size_t rom128_1Size = 0);

        // Loads a .z80 snapshot (v1/v2/v3, 48K or 128K, compressed or uncompressed).
        // Automatically switches the emulated model to match the snapshot.
        bool LoadZ80(const uint8_t* data, size_t size);
        bool LoadTap(const uint8_t* data, size_t size);

        bool HasLoadedProgram() const noexcept { return m_hasLoadedProgram; }

        void SetJoystickMode(JoystickMode mode);
        void SetInput(const InputState& input);
        void KeyDown(int keyCode);
        void KeyUp(int keyCode);

        void StepFrame();

        void SetShowBorder(bool showBorder);
        bool ShowBorder() const noexcept { return m_showBorder; }

        // Returns RGBA8888 framebuffer (320x240 with border, or 256x192 without border).
        const uint32_t* Framebuffer() const noexcept { return m_framebuffer.data(); }
        int FrameWidth() const noexcept { return m_showBorder ? kFrameWidth : kInnerWidth; }
        int FrameHeight() const noexcept { return m_showBorder ? kFrameHeight : kInnerHeight; }

        // Drains mono float audio samples generated since the last call into outSamples.
        void DrainAudioSamples(std::vector<float>& outSamples);

        Model CurrentModel() const noexcept { return m_model; }

    private:
        struct Impl;
        void RenderFallbackPattern();
        void ConvertChipsFramebuffer();

        Model m_model = Model::Spectrum128K;
        InputState m_input{};
        uint64_t m_frameCount = 0;
        bool m_hasLoadedProgram = false;
        bool m_showBorder = true;
        bool m_usingCustomRoms = false;

        std::array<uint8_t, 0x4000> m_rom48{};
        std::array<uint8_t, 0x4000> m_rom128_0{};
        std::array<uint8_t, 0x4000> m_rom128_1{};

        std::vector<uint32_t> m_framebuffer;
        std::vector<float> m_audioBuffer;
        std::unique_ptr<Impl> m_impl;
    };
}
