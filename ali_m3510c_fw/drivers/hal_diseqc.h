/* DiSEqC 1.0 (4-port) and 1.1 (16-port) transmitter, Eutelsat framing.
 *
 * The modulation is a 22 kHz tone gated on/off: a "1" is 1 ms on / 1 ms off, a
 * "0" is 0.5 ms on / 0.5 ms off, with an even-parity ninth bit. Timing is the
 * whole protocol, so the delay primitives must be accurate to ~50 us.
 */
#ifndef HAL_DISEQC_H
#define HAL_DISEQC_H

#include <stdint.h>

#define DISEQC_CMD_10_SWITCH   0x38u   /* write N0: committed switch, 4 ports */
#define DISEQC_CMD_11_SWITCH   0x39u   /* write N1: committed switch, cascaded */
#define DISEQC_CMD_HIGH_LO     0x44u   /* write N2: LNB high band */
#define DISEQC_CMD_POSITIONER  0x6Eu   /* drive motor (GotoX) */

int  diseqc_init(void);
int  diseqc_set_port10(uint8_t port, int tone_off_first);   /* 0..3 */
int  diseqc_set_port11(uint8_t user_band, uint8_t port, int tone_off_first);
int  diseqc_set_tone(uint8_t on);                            /* 22 kHz continuous */
int  diseqc_send_raw(const uint8_t *bytes, uint32_t len);
void diseqc_test_pattern(void);                              /* scope hook */

#endif /* HAL_DISEQC_H */
