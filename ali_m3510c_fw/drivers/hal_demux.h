/* Transport-stream demultiplexer: PID slots, a 64 KiB DMA ring, and PSI section
 * reassembly (PAT/PMT/SDT/EIT all arrive as sections inside TS packets).
 *
 * TRUTH LEVEL: the slot model, the ring, section reassembly and CRC checking are
 * real protocol code and are unit-tested on the host. The FIFO registers at
 * 0xB8004000 are the specification's and are NOT measured; demux_poll() drains
 * whatever is there and never blocks, so a wrong mapping shows up at bring-up as
 * "no packets" instead of a hang. */
#ifndef HAL_DEMUX_H
#define HAL_DEMUX_H

#include <stdint.h>

#define DEMUX_BASE          0xB8004000UL
#define DEMUX_FIFO_LEVEL    (DEMUX_BASE + 0x00UL)
#define DEMUX_FIFO_DATA     (DEMUX_BASE + 0x04UL)
#define DEMUX_CTRL          (DEMUX_BASE + 0x08UL)
#define DEMUX_SLOT_PID(n)   (DEMUX_BASE + 0x40UL + 4UL * (n))
#define DEMUX_SLOT_EN(n)    (DEMUX_BASE + 0xC0UL + 4UL * (n))

#define DEMUX_PID_SLOTS     16
#define TS_PACKET_SIZE      188
#define TS_SYNC_BYTE        0x47u
#define PSI_SECTION_MAX     4096

typedef void (*demux_pkt_cb)(uint16_t pid, const uint8_t *pkt, void *ctx);
typedef void (*demux_sec_cb)(uint16_t pid, uint8_t table_id,
                             const uint8_t *section, uint16_t len, void *ctx);

typedef struct {
    uint16_t    pid;
    uint8_t     used;
    uint8_t     is_psi;             /* reassemble sections for this slot   */
    uint8_t     cc_expected;        /* continuity counter                  */
    uint8_t     cc_valid;
    uint16_t    sec_len;            /* bytes accumulated                   */
    uint16_t    sec_need;
    uint8_t     sect_buf[PSI_SECTION_MAX];
    demux_pkt_cb pkt_cb;
    demux_sec_cb sec_cb;
    void       *ctx;
} demux_slot_t;

int      demux_init(void);
int      demux_open(uint16_t pid, demux_pkt_cb pkt_cb, demux_sec_cb sec_cb, void *ctx);
int      demux_close(uint16_t pid);
void     demux_close_all(void);
void     demux_poll(void);                       /* drain hardware FIFO  */
int      demux_push(const uint8_t *data, uint32_t len);   /* software feed */
uint32_t demux_packets_seen(void);
uint32_t demux_packets_dropped(void);
const demux_slot_t *demux_slot(int idx);

#endif /* HAL_DEMUX_H */
