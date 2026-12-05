#pragma once

#include "Input.h"
#include <array>
#include <cstdint>
#include <vector>

namespace zx
{
    enum class OverlayCommand
    {
        None,
        Resume,
        Restart,
        ToggleScanlines,
        ToggleBezel
    };

    class Overlay
    {
    public:
        Overlay();

        bool IsOpen() const noexcept { return m_open; }
        void Open() noexcept { m_open = true; m_selected = 0; }
        void Close() noexcept { m_open = false; }

        void SetHasBezel(bool hasBezel) noexcept { m_hasBezel = hasBezel; }

        OverlayCommand HandleNav(const MenuNavEvents& nav);

        // Composites the pause overlay on top of srcFramebuffer (width x height RGBA8888).
        const uint32_t* Render(
            const uint32_t* srcFramebuffer,
            int width,
            int height,
            bool scanlinesEnabled,
            bool bezelEnabled);

    private:
        int ItemCount() const noexcept { return m_hasBezel ? 4 : 3; }
        void DrawRect(int x, int y, int w, int h, uint32_t rgba);
        void DrawText(int x, int y, const char* text, uint32_t rgba);

        bool m_open = false;
        bool m_hasBezel = false;
        int m_selected = 0;

        int m_width = 0;
        int m_height = 0;
        std::array<uint8_t, 0x4000> m_fontRom{};
        std::vector<uint32_t> m_composite;
    };
}
