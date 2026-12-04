#include "drivers/driver_ch455.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

/* Encoder sits behind the SoC's auxiliary I2C; the SoC-side control register is
 * the specification's unverified block. Every transaction is length-checked. */
#define CH455_CTRL          (ALI_SOC_BASE + 0x2E098UL)
#define CH455_CTRL_START    0x00000001u
#define CH455_CTRL_ACK      0x00000002u
#define CH455_TIMEOUT_LOOPS 100000u

/* Register/image write sequences. Byte 0 is the sub-address; the rest is data.
 * These values are the usual CH70xx-family power-up pattern (input mode, YUV
 * input, BT.656, 8-bit) and must be replaced by a captured sequence from a real
 * board before any of this is trusted. */
static const uint8_t k_init_pal[]  = { 0x01, 0x00, 0x38, 0x00, 0x90, 0x0C, 0x22, 0x08 };
static const uint8_t k_init_ntsc[] = { 0x01, 0x00, 0x3A, 0x00, 0x90, 0x0C, 0x22, 0x08 };

static int ch455_write(const uint8_t *buf, uint32_t len)
{
    if (!buf || len == 0 || len > 8) return -1;

    uint32_t word = ((uint32_t)CH455_I2C_ADDR << 1) << 24;
    for (uint32_t i = 0; i < len; i++) word |= (uint32_t)buf[i] << (16u - 8u * i);
    REG32(CH455_CTRL) = word;
    REG32(CH455_CTRL) = word | CH455_CTRL_START;

    for (uint32_t spin = 0; spin < CH455_TIMEOUT_LOOPS; spin++) {
        uint32_t s = REG32(CH455_CTRL);
        if (!(s & CH455_CTRL_START)) return (s & CH455_CTRL_ACK) ? 0 : -2;
    }
    return -3;
}

int ch455_probe(void)
{
    uint8_t id = 0x01;
    return ch455_write(&id, 1);
}

int ch455_init(uint8_t mode)
{
    const uint8_t *seq = (mode == CH455_MODE_NTSC) ? k_init_ntsc : k_init_pal;
    if (mode != CH455_MODE_PAL && mode != CH455_MODE_NTSC) return -1;
    return ch455_write(seq, sizeof k_init_pal);
}

int ch455_set_osd_alpha(uint8_t alpha_0_255)
{
    uint8_t pkt[2] = { 0x2B, alpha_0_255 };
    return ch455_write(pkt, sizeof pkt);
}

int ch455_set_brightness(int8_t delta)
{
    if (delta < -32) delta = -32;
    if (delta > 32) delta = 32;
    uint8_t pkt[2] = { 0x0E, (uint8_t)(0x80 + delta) };
    return ch455_write(pkt, sizeof pkt);
}

int ch455_set_output(uint8_t mask)
{
    uint8_t pkt[2] = { 0x02, (uint8_t)(mask & 0x07u) };
    return ch455_write(pkt, sizeof pkt);
}

int ch455_powerdown(void)
{
    uint8_t pkt[2] = { 0x00, 0x00 };
    return ch455_write(pkt, sizeof pkt);
}

const char *ch455_mode_name(uint8_t mode)
{
    return (mode == CH455_MODE_NTSC) ? "NTSC 480i" : "PAL 576i";
}
