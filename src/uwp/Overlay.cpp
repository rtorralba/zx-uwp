#include "pch.h"
#include "Overlay.h"
#include "MinimalRom.h"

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

        uint32_t DimPixel(uint32_t px) noexcept
        {
            const uint8_t r = static_cast<uint8_t>((px & 0xFF) >> 1);
            const uint8_t g = static_cast<uint8_t>(((px >> 8) & 0xFF) >> 1);
            const uint8_t b = static_cast<uint8_t>(((px >> 16) & 0xFF) >> 1);
            return Rgba(r, g, b, 255);
        }
    }

    Overlay::Overlay()
        : m_fontRom(BuildMinimalRom())
    {
    }

    OverlayCommand Overlay::HandleNav(const MenuNavEvents& nav)
    {
        if (nav.toggleOverlay || nav.cancel)
        {
            Close();
            return OverlayCommand::Resume;
        }
        const int count = ItemCount();
        if (nav.up)
        {
            m_selected = (m_selected + count - 1) % count;
        }
        if (nav.down)
        {
            m_selected = (m_selected + 1) % count;
        }
        if (nav.confirm)
        {
            switch (m_selected)
            {
            case 0:
                Close();
                return OverlayCommand::Resume;
            case 1:
                Close();
                return OverlayCommand::Restart;
            case 2:
                return OverlayCommand::ToggleScanlines;
            case 3:
                return OverlayCommand::ToggleBezel;
            default:
                break;
            }
        }
        return OverlayCommand::None;
    }

    void Overlay::DrawRect(int x, int y, int w, int h, uint32_t rgba)
    {
        const int x0 = std::max(0, x);
        const int y0 = std::max(0, y);
        const int x1 = std::min(m_width, x + w);
        const int y1 = std::min(m_height, y + h);
        for (int py = y0; py < y1; ++py)
        {
            uint32_t* row = m_composite.data() + static_cast<size_t>(py) * m_width;
            for (int px = x0; px < x1; ++px)
            {
                row[px] = rgba;
            }
        }
    }

    void Overlay::DrawText(int x, int y, const char* text, uint32_t rgba)
    {
        if (!text)
        {
            return;
        }
        int cx = x;
        for (const char* p = text; *p != '\0'; ++p)
        {
            const char ch = *p;
            if (ch == '>')
            {
                // Crisp 5x7 arrow marker
                for (int r = 0; r < 7; ++r)
                {
                    const int span = (r <= 3) ? (r + 1) : (7 - r);
                    for (int c = 0; c < span; ++c)
                    {
                        const int px = cx + 1 + c;
                        const int py = y + r;
                        if (px >= 0 && px < m_width && py >= 0 && py < m_height)
                        {
                            m_composite[static_cast<size_t>(py) * m_width + px] = rgba;
                        }
                    }
                }
                cx += 8;
                continue;
            }

            const int idx = static_cast<unsigned char>(ch) - 0x20;
            if (idx >= 0 && idx < 96)
            {
                const size_t base = 0x3D00 + static_cast<size_t>(idx) * 8;
                for (int r = 0; r < 8; ++r)
                {
                    const uint8_t bits = m_fontRom[base + r];
                    const int py = y + r;
                    if (py < 0 || py >= m_height)
                    {
                        continue;
                    }
                    uint32_t* row = m_composite.data() + static_cast<size_t>(py) * m_width;
                    for (int c = 0; c < 8; ++c)
                    {
                        if (bits & (0x80u >> c))
                        {
                            const int px = cx + c;
                            if (px >= 0 && px < m_width)
                            {
                                row[px] = rgba;
                            }
                        }
                    }
                }
            }
            cx += 8;
        }
    }

    const uint32_t* Overlay::Render(
        const uint32_t* srcFramebuffer,
        int width,
        int height,
        bool scanlinesEnabled,
        bool bezelEnabled)
    {
        m_width = width;
        m_height = height;
        const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
        m_composite.resize(count);

        for (size_t i = 0; i < count; ++i)
        {
            m_composite[i] = DimPixel(srcFramebuffer[i]);
        }

        const int itemCount = ItemCount();
        const int boxW = 184;
        const int boxH = 48 + itemCount * 16;
        const int bx = (width - boxW) / 2;
        const int by = (height - boxH) / 2;

        const uint32_t cBorder = Rgba(0xD7, 0xD7, 0xD7);
        const uint32_t cBg     = Rgba(0x10, 0x10, 0x18);
        const uint32_t cTitle  = Rgba(0xFF, 0xFF, 0xFF);
        const uint32_t cSel    = Rgba(0xFF, 0xFF, 0x00);
        const uint32_t cNormal = Rgba(0xC0, 0xC0, 0xC0);
        const uint32_t cHint   = Rgba(0x80, 0x80, 0x90);

        DrawRect(bx - 2, by - 2, boxW + 4, boxH + 4, cBorder);
        DrawRect(bx, by, boxW, boxH, cBg);

        // Classic 4-color ZX accent bar across top of panel
        const int segW = boxW / 4;
        DrawRect(bx, by, segW, 3, Rgba(0xD7, 0x00, 0x00));
        DrawRect(bx + segW, by, segW, 3, Rgba(0xD7, 0xD7, 0x00));
        DrawRect(bx + segW * 2, by, segW, 3, Rgba(0x00, 0xD7, 0x00));
        DrawRect(bx + segW * 3, by, boxW - segW * 3, 3, Rgba(0x00, 0xD7, 0xD7));

        DrawText(bx + 72, by + 11, "PAUSA", cTitle);

        const char* items[4] = {
            "CONTINUAR",
            "REINICIAR",
            scanlinesEnabled ? "SCANLINES: ON" : "SCANLINES: OFF",
            bezelEnabled ? "MARCO: ON" : "MARCO: OFF"
        };

        for (int i = 0; i < itemCount; ++i)
        {
            const int iy = by + 30 + i * 16;
            const bool isSel = (i == m_selected);
            if (isSel)
            {
                DrawText(bx + 14, iy, ">", cSel);
            }
            DrawText(bx + 26, iy, items[i], isSel ? cSel : cNormal);
        }

        DrawText(bx + 32, by + boxH - 14, "A:OK  B:VOLVER", cHint);

        return m_composite.data();
    }
}
