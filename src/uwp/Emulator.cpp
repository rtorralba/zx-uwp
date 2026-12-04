#include "pch.h"
#include "Emulator.h"

namespace zx
{
    namespace
    {
        // Pack RGBA8888 (DXGI_FORMAT_R8G8B8A8_UNORM on little-endian x64)
        constexpr uint32_t Rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept
        {
            return static_cast<uint32_t>(r)
                | (static_cast<uint32_t>(g) << 8)
                | (static_cast<uint32_t>(b) << 16)
                | (static_cast<uint32_t>(a) << 24);
        }

        // Authentic ZX Spectrum 16-color palette (8 normal + 8 bright)
        constexpr std::array<uint32_t, 16> kZxPalette = {
            // Normal
            Rgba(0x00, 0x00, 0x00), // 0: Black
            Rgba(0x00, 0x00, 0xD7), // 1: Blue
            Rgba(0xD7, 0x00, 0x00), // 2: Red
            Rgba(0xD7, 0x00, 0xD7), // 3: Magenta
            Rgba(0x00, 0xD7, 0x00), // 4: Green
            Rgba(0x00, 0xD7, 0xD7), // 5: Cyan
            Rgba(0xD7, 0xD7, 0x00), // 6: Yellow
            Rgba(0xD7, 0xD7, 0xD7), // 7: White
            // Bright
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

    Emulator::Emulator()
        : m_framebuffer(static_cast<size_t>(kFrameWidth) * static_cast<size_t>(kFrameHeight), kZxPalette[0])
    {
    }

    Emulator::~Emulator() = default;

    bool Emulator::Initialize(Model model)
    {
        m_model = model;
        Reset();
        return true;
    }

    void Emulator::Reset()
    {
        m_frameCount = 0;
        std::fill(m_framebuffer.begin(), m_framebuffer.end(), kZxPalette[0]);
    }

    bool Emulator::LoadTap(const uint8_t* /*data*/, size_t /*size*/)
    {
        // Phase 2: integrate chips/zx.h + LD-BYTES ($0556) fast tape loader.
        return false;
    }

    bool Emulator::LoadZ80(const uint8_t* /*data*/, size_t /*size*/)
    {
        // Phase 2: integrate chips/zx.h snapshot loader.
        return false;
    }

    void Emulator::SetInput(const InputState& input)
    {
        m_input = input;
    }

    void Emulator::StepFrame()
    {
        // Phase 1 visual bring-up pattern:
        // 320x240 frame with classic ZX tape-loading border stripes and 256x192 inner palette bars.
        constexpr int kBorderX = 32;
        constexpr int kBorderY = 24;
        constexpr int kScreenW = 256;
        constexpr int kScreenH = 192;

        const uint64_t phase = m_frameCount;

        for (int y = 0; y < kFrameHeight; ++y)
        {
            uint32_t* row = m_framebuffer.data() + static_cast<size_t>(y) * static_cast<size_t>(kFrameWidth);
            const bool inVerticalScreen = (y >= kBorderY) && (y < kBorderY + kScreenH);

            // Classic cyan/yellow tape-loading stripes in the border
            const uint32_t borderColor = (((y + static_cast<int>(phase * 2)) / 8) & 1)
                ? kZxPalette[5]  // Cyan
                : kZxPalette[6]; // Yellow

            for (int x = 0; x < kFrameWidth; ++x)
            {
                const bool inHorizontalScreen = (x >= kBorderX) && (x < kBorderX + kScreenW);
                if (!inVerticalScreen || !inHorizontalScreen)
                {
                    row[x] = borderColor;
                    continue;
                }

                const int sx = x - kBorderX;
                const int sy = y - kBorderY;

                // Top half: 8 normal ZX colors; bottom half: 8 bright ZX colors
                const int barIndex = (sx / 32) & 7;
                const int brightOffset = (sy >= (kScreenH / 2)) ? 8 : 0;

                // Moving 4-pixel indicator bar to confirm 50 Hz animation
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

        ++m_frameCount;
    }
}
