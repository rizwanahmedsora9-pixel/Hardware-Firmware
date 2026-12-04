/* CH455 video encoder / display output stage: CVBS + component + HDMI timing,
 * OSD alpha-blend weight, and the PAL/NTSC raster.
 *
 * TRUTH LEVEL: the CH455 part and its I2C-ish 2-wire control are from the project
 * specification; no CH455 datasheet register table was available here, so the
 * register addresses are derived from the block layout and are UNVERIFIED. The
 * init sequence is written as an explicit table so it can be corrected in one
 * place after a logic-analyser capture of a working board. */
#ifndef DRIVER_CH455_H
#define DRIVER_CH455_H

#include <stdint.h>

#define CH455_I2C_ADDR      0x76u
#define CH455_DEV           ((void *)0)     /* placeholder for the bus handle */

#define CH455_MODE_PAL      0u
#define CH455_MODE_NTSC     1u

#define CH455_OUT_CVBS      0x01u
#define CH455_OUT_YPBPR     0x02u
#define CH455_OUT_HDMI      0x04u

typedef struct {
    const uint8_t *seq;
    uint8_t        len;
} ch455_step_t;

int  ch455_init(uint8_t mode);
int  ch455_set_osd_alpha(uint8_t alpha_0_255);
int  ch455_set_brightness(int8_t delta);
int  ch455_set_output(uint8_t mask);
int  ch455_powerdown(void);
int  ch455_probe(void);            /* 0 = device answered */
const char *ch455_mode_name(uint8_t mode);

#endif /* DRIVER_CH455_H */
