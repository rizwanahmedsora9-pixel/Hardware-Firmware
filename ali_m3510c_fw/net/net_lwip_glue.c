#include "net/net_lwip_glue.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

static const net_lwip_ops_t *s_ops;
static net_state_t s_state = NET_STATE_DOWN;

void net_lwip_bind(const net_lwip_ops_t *ops)
{
    s_ops = ops;
    s_state = NET_STATE_DOWN;
}

const net_lwip_ops_t *net_lwip_ops(void) { return s_ops; }
int net_lwip_ready(void) { return s_ops ? 1 : 0; }

void net_set_state(net_state_t st) { s_state = st; }
net_state_t net_state(void) { return s_state; }

const char *net_state_name(void)
{
    switch (s_state) {
    case NET_STATE_DOWN: return "down";
    case NET_STATE_WIFI_CONNECTING: return "connecting";
    case NET_STATE_DHCP: return "dhcp";
    case NET_STATE_UP: return "up";
    case NET_STATE_ERROR: return "error";
    default: return "?";
    }
}

int net_init(void)
{
    if (!s_ops || !s_ops->init) { s_state = NET_STATE_ERROR; return -1; }
    if (s_ops->init() != 0) { s_state = NET_STATE_ERROR; return -2; }
    hal_printf("[net] stack bound, link %s\n", s_ops->link_up && s_ops->link_up() ? "up" : "down");
    return 0;
}

int net_wifi_scan(net_ap_t *out, int max)
{
    if (!s_ops || !s_ops->wifi_scan) return -1;
    if (!out || max <= 0) return -2;
    int n = s_ops->wifi_scan(out, max);
    if (n < 0) return -3;
    if (n > max) n = max;
    /* SSIDs come from the air and are not trusted to be NUL-terminated. */
    for (int i = 0; i < n; i++) {
        out[i].ssid[32] = '\0';
        for (int c = 0; c < 32; c++)
            if ((unsigned char)out[i].ssid[c] < 0x20) out[i].ssid[c] = '?';
    }
    return n;
}

int net_wifi_connect(const char *ssid, const char *pass)
{
    if (!s_ops || !s_ops->wifi_connect) return -1;
    if (!ssid || !ssid[0]) return -2;
    net_set_state(NET_STATE_WIFI_CONNECTING);
    int r = s_ops->wifi_connect(ssid, pass ? pass : "");
    if (r != 0) { net_set_state(NET_STATE_ERROR); return -3; }
    net_set_state(NET_STATE_DHCP);
    return 0;
}

int net_link_up(void)
{
    if (!s_ops || !s_ops->link_up) return 0;
    int up = s_ops->link_up();
    if (up) s_state = NET_STATE_UP;
    return up;
}

uint32_t net_local_ip(void)
{
    return (s_ops && s_ops->local_ip) ? s_ops->local_ip() : 0;
}

void net_poll(void)
{
    if (s_ops && s_ops->poll) s_ops->poll();
    if (s_state == NET_STATE_DHCP && net_local_ip() != 0) s_state = NET_STATE_UP;
}
