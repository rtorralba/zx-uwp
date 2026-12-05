#define CHIPS_IMPL

#include <math.h>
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

// ============================================================================
// Original, royalty-free C trap for ZX Spectrum 48K ROM FP-CALC routines
// (0x2AB6 STK-STORE, 0x2BF1 STK-FETCH, 0x0028 RST 0x28) used by Boriel ZX
// Basic 2.0 when running with MinimalRom.h (zero Sinclair ROM bytes).
// ============================================================================

typedef struct {
    uint8_t b[5]; // [0]=A(exp), [1]=E, [2]=D, [3]=C, [4]=B
} _zx_fp5_t;

static _zx_fp5_t _g_fp_stack[32];
static int _g_fp_sp = 0;

static void _zx_fp_reset(void)
{
    _g_fp_sp = 0;
}

static void _zx_fp_push(_zx_fp5_t v)
{
    if (_g_fp_sp < 32)
    {
        _g_fp_stack[_g_fp_sp++] = v;
    }
}

static _zx_fp5_t _zx_fp_pop(void)
{
    if (_g_fp_sp > 0)
    {
        return _g_fp_stack[--_g_fp_sp];
    }
    _zx_fp5_t zero = { { 0, 0, 0, 0, 0 } };
    return zero;
}

static double _zx_fp_to_double(_zx_fp5_t v)
{
    if (v.b[0] == 0)
    {
        // Small integer form: E = 0x00 (pos) or 0xFF (neg), D = low, C = high
        uint16_t raw = (uint16_t)(v.b[2] | ((uint16_t)v.b[3] << 8));
        if (v.b[1] == 0xFF)
        {
            return (double)((int32_t)raw - 65536);
        }
        return (double)raw;
    }
    bool neg = (v.b[1] & 0x80) != 0;
    uint32_t mant = ((uint32_t)(v.b[1] | 0x80) << 24)
                  | ((uint32_t)v.b[2] << 16)
                  | ((uint32_t)v.b[3] << 8)
                  | (uint32_t)v.b[4];
    int exp = (int)v.b[0] - 128;
    double val = ldexp((double)mant / 4294967296.0, exp);
    return neg ? -val : val;
}

static _zx_fp5_t _zx_double_to_fp(double val)
{
    _zx_fp5_t r = { { 0, 0, 0, 0, 0 } };
    if (val == 0.0 || isnan(val) || isinf(val))
    {
        return r;
    }
    // Use ZX small-integer form for exact integers in [-65535, 65535]
    if (val >= -65535.0 && val <= 65535.0 && floor(val) == val)
    {
        int32_t iv = (int32_t)val;
        if (iv >= 0)
        {
            r.b[0] = 0x00;
            r.b[1] = 0x00;
            r.b[2] = (uint8_t)(iv & 0xFF);
            r.b[3] = (uint8_t)((iv >> 8) & 0xFF);
            r.b[4] = 0x00;
        }
        else
        {
            uint16_t raw = (uint16_t)(iv + 65536);
            r.b[0] = 0x00;
            r.b[1] = 0xFF;
            r.b[2] = (uint8_t)(raw & 0xFF);
            r.b[3] = (uint8_t)((raw >> 8) & 0xFF);
            r.b[4] = 0x00;
        }
        return r;
    }
    bool neg = val < 0.0;
    double av = neg ? -val : val;
    int exp = 0;
    double frac = frexp(av, &exp); // frac in [0.5, 1.0)
    int zexp = exp + 128;
    if (zexp <= 0)
    {
        return r;
    }
    if (zexp > 255)
    {
        zexp = 255;
    }
    uint32_t mant = (uint32_t)(frac * 4294967296.0 + 0.5);
    r.b[0] = (uint8_t)zexp;
    r.b[1] = (uint8_t)(((mant >> 24) & 0x7F) | (neg ? 0x80 : 0x00));
    r.b[2] = (uint8_t)((mant >> 16) & 0xFF);
    r.b[3] = (uint8_t)((mant >> 8) & 0xFF);
    r.b[4] = (uint8_t)(mant & 0xFF);
    return r;
}

static uint16_t _zx_uwp_pop16(zx_t* sys)
{
    uint8_t lo = mem_rd(&sys->mem, sys->cpu.sp);
    uint8_t hi = mem_rd(&sys->mem, (uint16_t)(sys->cpu.sp + 1));
    sys->cpu.sp = (uint16_t)(sys->cpu.sp + 2);
    return (uint16_t)(lo | ((uint16_t)hi << 8));
}

static uint16_t _zx_uwp_run_fp_calc(zx_t* sys, uint16_t pc)
{
    for (int guard = 0; guard < 256; ++guard)
    {
        uint8_t op = mem_rd(&sys->mem, pc++);
        if (op == 0x38) // end-calc
        {
            break;
        }
        switch (op)
        {
        case 0x01: // exchange
            if (_g_fp_sp >= 2)
            {
                _zx_fp5_t t = _g_fp_stack[_g_fp_sp - 1];
                _g_fp_stack[_g_fp_sp - 1] = _g_fp_stack[_g_fp_sp - 2];
                _g_fp_stack[_g_fp_sp - 2] = t;
            }
            break;
        case 0x02: // delete
            (void)_zx_fp_pop();
            break;
        case 0x03: // subtract
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp(a - b));
            break;
        }
        case 0x04: // multiply
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp(a * b));
            break;
        }
        case 0x05: // division
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp((b != 0.0) ? (a / b) : 0.0));
            break;
        }
        case 0x06: // power
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp(pow(a, b)));
            break;
        }
        case 0x07: // or
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp((b != 0.0) ? 1.0 : a));
            break;
        }
        case 0x08: // and
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp((b != 0.0) ? a : 0.0));
            break;
        }
        case 0x09: // <=
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp((a <= b) ? 1.0 : 0.0));
            break;
        }
        case 0x0A: // >=
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp((a >= b) ? 1.0 : 0.0));
            break;
        }
        case 0x0B: // !=
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp((a != b) ? 1.0 : 0.0));
            break;
        }
        case 0x0C: // >
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp((a > b) ? 1.0 : 0.0));
            break;
        }
        case 0x0D: // <
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp((a < b) ? 1.0 : 0.0));
            break;
        }
        case 0x0E: // ==
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp((a == b) ? 1.0 : 0.0));
            break;
        }
        case 0x0F: // add
        {
            double b = _zx_fp_to_double(_zx_fp_pop());
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp(a + b));
            break;
        }
        case 0x1B: // negate
            _zx_fp_push(_zx_double_to_fp(-_zx_fp_to_double(_zx_fp_pop())));
            break;
        case 0x27: // int (floor)
            _zx_fp_push(_zx_double_to_fp(floor(_zx_fp_to_double(_zx_fp_pop()))));
            break;
        case 0x28: // sqrt
        {
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp(a > 0.0 ? sqrt(a) : 0.0));
            break;
        }
        case 0x29: // sgn
        {
            double a = _zx_fp_to_double(_zx_fp_pop());
            _zx_fp_push(_zx_double_to_fp((a > 0.0) ? 1.0 : ((a < 0.0) ? -1.0 : 0.0)));
            break;
        }
        case 0x2A: // abs
            _zx_fp_push(_zx_double_to_fp(fabs(_zx_fp_to_double(_zx_fp_pop()))));
            break;
        case 0x30: // not
            _zx_fp_push(_zx_double_to_fp((_zx_fp_to_double(_zx_fp_pop()) == 0.0) ? 1.0 : 0.0));
            break;
        case 0x31: // duplicate
            if (_g_fp_sp > 0)
            {
                _zx_fp_push(_g_fp_stack[_g_fp_sp - 1]);
            }
            break;
        case 0x32: // mod (n-mod-m -> rem, quot)
        {
            double m = _zx_fp_to_double(_zx_fp_pop());
            double n = _zx_fp_to_double(_zx_fp_pop());
            if (m != 0.0)
            {
                double q = floor(n / m);
                double rem = n - q * m;
                _zx_fp_push(_zx_double_to_fp(rem));
                _zx_fp_push(_zx_double_to_fp(q));
            }
            else
            {
                _zx_fp_push(_zx_double_to_fp(0.0));
                _zx_fp_push(_zx_double_to_fp(0.0));
            }
            break;
        }
        case 0xA0: _zx_fp_push(_zx_double_to_fp(0.0)); break;
        case 0xA1: _zx_fp_push(_zx_double_to_fp(1.0)); break;
        case 0xA2: _zx_fp_push(_zx_double_to_fp(0.5)); break;
        case 0xA3: _zx_fp_push(_zx_double_to_fp(1.5707963267948966)); break;
        case 0xA4: _zx_fp_push(_zx_double_to_fp(10.0)); break;
        default:
            break;
        }
    }
    return pc;
}

uint32_t zx_uwp_exec(zx_t* sys, uint32_t micro_seconds, bool minimal_rom_traps)
{
    if (!minimal_rom_traps)
    {
        return zx_exec(sys, micro_seconds);
    }

    const uint32_t num_ticks = clk_us_to_ticks(sys->freq_hz, micro_seconds);
    uint64_t pins = sys->pins;

    for (uint32_t tick = 0; tick < num_ticks; ++tick)
    {
        pins = _zx_tick(sys, pins);
        if (((pins & (Z80_M1 | Z80_MREQ | Z80_RD)) == (Z80_M1 | Z80_MREQ | Z80_RD))
            && !sys->cpu.prefix_active)
        {
            const uint16_t addr = Z80_GET_ADDR(pins);
            if (addr < 0x4000)
            {
                if (addr == 0x2AB6) // STK-STORE: push (A, E, D, C, B)
                {
                    _zx_fp5_t v = { { sys->cpu.a, sys->cpu.e, sys->cpu.d, sys->cpu.c, sys->cpu.b } };
                    _zx_fp_push(v);
                    const uint16_t ret = _zx_uwp_pop16(sys);
                    pins = z80_prefetch(&sys->cpu, ret);
                }
                else if (addr == 0x2BF1) // STK-FETCH: pop into (A, E, D, C, B)
                {
                    _zx_fp5_t v = _zx_fp_pop();
                    sys->cpu.a = v.b[0];
                    sys->cpu.e = v.b[1];
                    sys->cpu.d = v.b[2];
                    sys->cpu.c = v.b[3];
                    sys->cpu.b = v.b[4];
                    const uint16_t ret = _zx_uwp_pop16(sys);
                    pins = z80_prefetch(&sys->cpu, ret);
                }
                else if (addr == 0x0028) // RST 0x28: FP-CALC
                {
                    const uint16_t calc_pc = _zx_uwp_pop16(sys);
                    const uint16_t next_pc = _zx_uwp_run_fp_calc(sys, calc_pc);
                    pins = z80_prefetch(&sys->cpu, next_pc);
                }
            }
        }
    }

    sys->pins = pins;
    kbd_update(&sys->kbd, micro_seconds);
    return num_ticks;
}

void zx_uwp_reset_traps(void)
{
    _zx_fp_reset();
}
