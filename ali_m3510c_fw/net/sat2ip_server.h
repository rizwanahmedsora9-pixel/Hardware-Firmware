/* SAT>IP server: SSDP discovery, RTSP session control, RTP/TS streaming.
 *
 * Implements the parts of the SAT>IP spec a receiver actually needs to be usable
 * from a phone or a VLC box: M-SEARCH answering, DESCRIBE/SETUP/PLAY/TEARDOWN,
 * and RTP packetisation of the tuned transport stream. It does not implement
 * multi-frontend tuning arbitration beyond a fixed session table.
 *
 * TRUTH LEVEL: the protocol side is real and unit-tested against a mock socket
 * layer; the Wi-Fi side depends on the RT5370 USB driver, which this tree does
 * not contain (see docs/BRINGUP.md §6). Without a stack the server stays idle and
 * says so.
 */
#ifndef SAT2IP_SERVER_H
#define SAT2IP_SERVER_H

#include <stdint.h>
#include <stddef.h>
#include "net/net_lwip_glue.h"

#define SAT2IP_MAX_SESSIONS     4
#define SAT2IP_RTP_PT           33          /* MP2T */
#define SAT2IP_TS_PER_PACKET    7           /* 7 x 188 = 1316 bytes   */
#define SAT2IP_RTP_PAYLOAD      (SAT2IP_TS_PER_PACKET * 188)
#define SAT2IP_SSDP_PORT        1900
#define SAT2IP_RTSP_PORT        554

typedef struct {
    uint8_t  used;
    uint16_t session_id;
    uint32_t peer_ip;
    uint16_t peer_rtp_port;
    uint16_t peer_rtsp_port;
    uint16_t rtp_seq;
    uint32_t ssrc;
    uint32_t timestamp;
    uint32_t packets_sent;
    int      rtsp_sock;
} sat2ip_session_t;

typedef struct {
    int      running;
    uint16_t frontend;
    uint16_t ts_errors;
    uint32_t ssdp_queries;
    uint32_t rtsp_requests;
    uint32_t unsupported;
    sat2ip_session_t sessions[SAT2IP_MAX_SESSIONS];
} sat2ip_ctx_t;

extern sat2ip_ctx_t g_sat2ip;

int  sat2ip_init(uint16_t frontend, const char *device_name);
int  sat2ip_start(void);              /* open SSDP + RTSP sockets */
int  sat2ip_stop(void);
void sat2ip_poll(void);               /* answer discovery / RTSP traffic */
int  sat2ip_feed_ts(const uint8_t *pkts, uint32_t count);   /* push TS to clients */
int  sat2ip_client_count(void);

/* Exposed for tests: build the two protocol messages without a socket. */
int  sat2ip_rtsp_handle(sat2ip_session_t *sess, const char *request,
                        char *reply, size_t reply_cap);
int  sat2ip_ssdp_handle(const char *request, char *reply, size_t reply_cap,
                        uint32_t local_ip, const char *device_name);

#endif /* SAT2IP_SERVER_H */
