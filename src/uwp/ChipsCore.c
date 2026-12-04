#define CHIPS_IMPL

#include "../third_party/chips/chips/chips_common.h"
#include "../third_party/chips/chips/z80.h"
#include "../third_party/chips/chips/beeper.h"
#include "../third_party/chips/chips/ay38910.h"
#include "../third_party/chips/chips/kbd.h"
#include "../third_party/chips/chips/mem.h"
#include "../third_party/chips/chips/clk.h"
#include "../third_party/chips/systems/zx.h"

// Inspects a .z80 snapshot header to determine if it targets ZX Spectrum 128K.
bool zx_uwp_z80_is_128k(const uint8_t* data, size_t size)
{
    if (!data || size < sizeof(_zx_z80_header))
    {
        return false;
    }
    const _zx_z80_header* hdr = (const _zx_z80_header*)data;
    uint16_t pc = (uint16_t)((hdr->PC_h << 8) | hdr->PC_l);
    if (pc != 0)
    {
        // Version 1 snapshots are always 48K.
        return false;
    }
    if (size < sizeof(_zx_z80_header) + 5)
    {
        return false;
    }
    const _zx_z80_ext_header* ext = (const _zx_z80_ext_header*)(data + sizeof(_zx_z80_header));
    uint16_t ext_len = (uint16_t)((ext->len_h << 8) | ext->len_l);
    // In v2 (ext_len == 23): hw_mode 3 or 4 is 128K.
    // In v3 (ext_len >= 54): hw_mode 4, 5, 6, 7, 9, 12, 13 are 128K/+2/+2A/+3.
    if (ext_len == 23)
    {
        return (ext->hw_mode == 3) || (ext->hw_mode == 4);
    }
    return (ext->hw_mode >= 4);
}

static size_t _zx_uwp_decompress_rle(const uint8_t* src, size_t src_len, uint8_t* dst, size_t dst_cap, bool stop_on_v1_marker)
{
    size_t sp = 0;
    size_t dp = 0;
    while (sp < src_len && dp < dst_cap)
    {
        if (stop_on_v1_marker && (sp + 3 < src_len)
            && src[sp] == 0x00 && src[sp + 1] == 0xED && src[sp + 2] == 0xED && src[sp + 3] == 0x00)
        {
            break;
        }
        if ((sp + 3 < src_len) && src[sp] == 0xED && src[sp + 1] == 0xED)
        {
            uint8_t count = src[sp + 2];
            uint8_t value = src[sp + 3];
            sp += 4;
            for (uint8_t i = 0; i < count && dp < dst_cap; ++i)
            {
                dst[dp++] = value;
            }
        }
        else
        {
            dst[dp++] = src[sp++];
        }
    }
    return dp;
}

// Loads a .z80 snapshot (v1, v2, or v3; compressed or uncompressed 0xFFFF pages)
// into an already initialized zx_t matching the snapshot's model (48K or 128K).
bool zx_uwp_load_z80(zx_t* sys, const uint8_t* data, size_t size)
{
    if (!sys || !data || size < sizeof(_zx_z80_header))
    {
        return false;
    }

    const uint8_t* ptr = data;
    const uint8_t* end_ptr = data + size;
    const _zx_z80_header* hdr = (const _zx_z80_header*)ptr;
    ptr += sizeof(_zx_z80_header);

    const _zx_z80_ext_header* ext_hdr = NULL;
    uint16_t pc = (uint16_t)((hdr->PC_h << 8) | hdr->PC_l);
    const bool is_v1 = (pc != 0);

    if (is_v1)
    {
        if (sys->type != ZX_TYPE_48K)
        {
            return false;
        }
        // v1 holds 48 KB: 0x4000..0xFFFF -> chips 48K uses ram[0], ram[1], ram[2]
        uint8_t ram48[0xC000];
        memset(ram48, 0, sizeof(ram48));
        const bool compressed = (hdr->flags0 & (1 << 5)) != 0;
        const size_t rem = (size_t)(end_ptr - ptr);
        if (compressed)
        {
            _zx_uwp_decompress_rle(ptr, rem, ram48, sizeof(ram48), true);
        }
        else
        {
            size_t copy_len = (rem < sizeof(ram48)) ? rem : sizeof(ram48);
            memcpy(ram48, ptr, copy_len);
        }
        memcpy(sys->ram[0], ram48 + 0x0000, 0x4000);
        memcpy(sys->ram[1], ram48 + 0x4000, 0x4000);
        memcpy(sys->ram[2], ram48 + 0x8000, 0x4000);
    }
    else
    {
        if ((size_t)(end_ptr - ptr) < 2)
        {
            return false;
        }
        ext_hdr = (const _zx_z80_ext_header*)ptr;
        uint16_t ext_len = (uint16_t)((ext_hdr->len_h << 8) | ext_hdr->len_l);
        if ((size_t)(end_ptr - ptr) < (size_t)(2 + ext_len))
        {
            return false;
        }
        pc = (uint16_t)((ext_hdr->PC_h << 8) | ext_hdr->PC_l);
        ptr += 2 + ext_len;

        while (ptr < end_ptr)
        {
            if ((size_t)(end_ptr - ptr) < sizeof(_zx_z80_page_header))
            {
                break;
            }
            const _zx_z80_page_header* phdr = (const _zx_z80_page_header*)ptr;
            ptr += sizeof(_zx_z80_page_header);

            uint16_t block_len = (uint16_t)((phdr->len_h << 8) | phdr->len_l);
            int page_index = -1;
            if (sys->type == ZX_TYPE_48K)
            {
                // 48K page mapping in .z80 v2/v3:
                // page 8 -> 0x4000 (ram[0]), page 4 -> 0x8000 (ram[1]), page 5 -> 0xC000 (ram[2])
                if (phdr->page_nr == 8)      page_index = 0;
                else if (phdr->page_nr == 4) page_index = 1;
                else if (phdr->page_nr == 5) page_index = 2;
            }
            else
            {
                // 128K page mapping: page_nr 3..10 -> RAM banks 0..7
                if (phdr->page_nr >= 3 && phdr->page_nr <= 10)
                {
                    page_index = phdr->page_nr - 3;
                }
            }

            uint8_t* dst = (page_index >= 0 && page_index <= 7) ? sys->ram[page_index] : sys->junk;
            if (block_len == 0xFFFF)
            {
                if ((size_t)(end_ptr - ptr) < 0x4000)
                {
                    return false;
                }
                memcpy(dst, ptr, 0x4000);
                ptr += 0x4000;
            }
            else
            {
                if ((size_t)(end_ptr - ptr) < block_len)
                {
                    return false;
                }
                _zx_uwp_decompress_rle(ptr, block_len, dst, 0x4000, false);
                ptr += block_len;
            }
        }
    }

    // Restore CPU state
    z80_reset(&sys->cpu);
    sys->cpu.a = hdr->A;
    sys->cpu.f = hdr->F;
    sys->cpu.b = hdr->B;
    sys->cpu.c = hdr->C;
    sys->cpu.d = hdr->D;
    sys->cpu.e = hdr->E;
    sys->cpu.h = hdr->H;
    sys->cpu.l = hdr->L;
    sys->cpu.ix = (uint16_t)((hdr->IX_h << 8) | hdr->IX_l);
    sys->cpu.iy = (uint16_t)((hdr->IY_h << 8) | hdr->IY_l);
    sys->cpu.af2 = (uint16_t)((hdr->A_ << 8) | hdr->F_);
    sys->cpu.bc2 = (uint16_t)((hdr->B_ << 8) | hdr->C_);
    sys->cpu.de2 = (uint16_t)((hdr->D_ << 8) | hdr->E_);
    sys->cpu.hl2 = (uint16_t)((hdr->H_ << 8) | hdr->L_);
    sys->cpu.sp = (uint16_t)((hdr->SP_h << 8) | hdr->SP_l);
    sys->cpu.i = hdr->I;
    sys->cpu.r = (uint8_t)((hdr->R & 0x7F) | ((hdr->flags0 & 1) << 7));
    sys->cpu.iff2 = (hdr->IFF2 != 0);
    sys->cpu.iff1 = (hdr->EI != 0);
    sys->cpu.im = (hdr->flags1 != 0xFF) ? (hdr->flags1 & 3) : 1;

    sys->pins = z80_prefetch(&sys->cpu, pc);
    sys->border_color = (hdr->flags0 >> 1) & 7;

    if (ext_hdr && sys->type == ZX_TYPE_128)
    {
        ay38910_reset(&sys->ay);
        for (uint8_t i = 0; i < AY38910_NUM_REGISTERS; ++i)
        {
            ay38910_set_register(&sys->ay, i, ext_hdr->audio[i]);
        }
        ay38910_set_addr_latch(&sys->ay, ext_hdr->out_fffd);
        _zx_update_memory_map_zx128(sys, ext_hdr->out_7ffd);
    }

    return true;
}
