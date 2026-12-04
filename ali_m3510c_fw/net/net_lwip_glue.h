/* Glue between this firmware and a TCP/IP stack (lwIP in the reference build).
 *
 * The stack itself is NOT vendored here: it is a separate, large, third-party
 * project with its own porting layer per SoC. What this file fixes is the
 * contract — the exact handful of calls the rest of the firmware needs — plus a
 * a mock backend so the protocol code above it can be tested on a PC.
 *
 * A port supplies net_lwip_ops_t and calls net_lwip_bind(); nothing else in the
 * tree includes an lwIP header, so swapping stacks does not ripple outward.
 */
#ifndef NET_LWIP_GLUE_H
#define NET_LWIP_GLUE_H

#include <stdint.h>

typedef enum {
    NET_STATE_DOWN = 0,
    NET_STATE_WIFI_CONNECTING,
    NET_STATE_DHCP,
    NET_STATE_UP,
    NET_STATE_ERROR,
} net_state_t;

typedef struct {
    char     ssid[33];
    uint8_t  rssi_dbm;              /* negative dBm magnitude, 0 = unknown */
    uint8_t  secure;                /* 1 = WPA/WPA2 */
    uint8_t  channel;
} net_ap_t;

typedef struct {
    int      (*init)(void);
    int      (*wifi_scan)(net_ap_t *out, int max);
    int      (*wifi_connect)(const char *ssid, const char *pass);
    int      (*link_up)(void);
    uint32_t (*local_ip)(void);                    /* host order */
    int      (*udp_open)(uint16_t port);
    int      (*udp_send)(int sock, uint32_t ip, uint16_t port, const void *buf, uint32_t len);
    int      (*udp_recv)(int sock, void *buf, uint32_t cap, uint32_t *from_ip, uint16_t *from_port);
    int      (*tcp_listen)(uint16_t port);
    int      (*tcp_accept)(int listener, uint32_t *peer_ip, uint16_t *peer_port);
    int      (*tcp_recv)(int sock, void *buf, uint32_t cap);
    int      (*tcp_send)(int sock, const void *buf, uint32_t len);
    int      (*close)(int sock);
    void     (*poll)(void);
} net_lwip_ops_t;

void net_lwip_bind(const net_lwip_ops_t *ops);
const net_lwip_ops_t *net_lwip_ops(void);
int  net_lwip_ready(void);

/* Convenience wrappers: identical names the firmware calls, so a missing stack
 * degrades to a clean error instead of a link failure. */
int  net_init(void);
int  net_wifi_scan(net_ap_t *out, int max);
int  net_wifi_connect(const char *ssid, const char *pass);
int  net_link_up(void);
uint32_t net_local_ip(void);
const char *net_state_name(void);
void net_set_state(net_state_t st);
net_state_t net_state(void);
void net_poll(void);

#endif /* NET_LWIP_GLUE_H */
