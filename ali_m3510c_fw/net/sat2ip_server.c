#include "net/sat2ip_server.h"
#include "drivers/hal_demux.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

#include <stdarg.h>

sat2ip_ctx_t g_sat2ip;

static const char *s_device_name = "ALi M3510C SAT>IP";
static uint32_t s_local_ip;
static int s_ssdp_sock = -1;
static int s_rtsp_sock = -1;
static uint16_t s_next_session = 1;

/* --- helpers ------------------------------------------------------------- */

static int append(char *buf, size_t cap, size_t *used, const char *fmt, ...)
{
    if (*used >= cap) return -1;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *used, cap - *used, fmt, ap);
    va_end(ap);
    if (n < 0) return -2;
    if ((size_t)n >= cap - *used) { *used = cap - 1; return -1; }
    *used += (size_t)n;
    return 0;
}

/* Substring search: libc_min deliberately has no strstr, and this file should
 * not grow the freestanding string set for one call site. */
static int has(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    if (n == 0) return 1;
    for (const char *p = hay; *p; p++)
        if (!strncmp(p, needle, n)) return 1;
    return 0;
}

static const char *find_header(const char *req, const char *name)
{
    size_t nlen = strlen(name);
    const char *p = req;
    while (*p) {
        if ((p == req || p[-1] == '\n') &&
            !((p[0] ^ name[0]) & 0xDFu) &&        /* ASCII case-insensitive */
            !((p[1] ^ name[1]) & 0xDFu)) {        /* good enough for CSeq/Transport */
            size_t i = 0;
            while (i < nlen && p[i] && (p[i] == name[i] ||
                   ((p[i] ^ name[i]) == 0x20))) i++;
            if (i == nlen && p[i] == ':') {
                const char *v = p + i + 1;
                while (*v == ' ') v++;
                return v;
            }
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return 0;
}

/* --- RTP ---------------------------------------------------------------- */

static int rtp_send(sat2ip_session_t *s, const uint8_t *payload, uint32_t len)
{
    const net_lwip_ops_t *ops = net_lwip_ops();
    if (!ops || !ops->udp_send || s->rtsp_sock < 0) return -1;

    uint8_t pkt[12 + SAT2IP_RTP_PAYLOAD];
    if (len > SAT2IP_RTP_PAYLOAD) len = SAT2IP_RTP_PAYLOAD;

    pkt[0] = 0x80;                       /* RTP v2 */
    pkt[1] = SAT2IP_RTP_PT;
    pkt[2] = (uint8_t)(s->rtp_seq >> 8);
    pkt[3] = (uint8_t)(s->rtp_seq & 0xFF);
    pkt[4] = (uint8_t)(s->timestamp >> 24);
    pkt[5] = (uint8_t)(s->timestamp >> 16);
    pkt[6] = (uint8_t)(s->timestamp >> 8);
    pkt[7] = (uint8_t)(s->timestamp);
    pkt[8] = (uint8_t)(s->ssrc >> 24);
    pkt[9] = (uint8_t)(s->ssrc >> 16);
    pkt[10] = (uint8_t)(s->ssrc >> 8);
    pkt[11] = (uint8_t)(s->ssrc);
    memcpy(pkt + 12, payload, len);

    if (ops->udp_send(s->rtsp_sock, s->peer_ip, s->peer_rtp_port, pkt, 12 + len) < 0) return -2;
    s->rtp_seq++;
    s->timestamp += SAT2IP_TS_PER_PACKET * 188u;     /* 90 kHz clock */
    s->packets_sent++;
    return 0;
}

int sat2ip_feed_ts(const uint8_t *pkts, uint32_t count)
{
    if (!pkts) return -1;
    uint32_t sent = 0;
    for (int i = 0; i < SAT2IP_MAX_SESSIONS; i++) {
        sat2ip_session_t *s = &g_sat2ip.sessions[i];
        if (!s->used) continue;
        for (uint32_t base = 0; base + SAT2IP_TS_PER_PACKET <= count; base += SAT2IP_TS_PER_PACKET) {
            if (rtp_send(s, pkts + base * 188u, SAT2IP_RTP_PAYLOAD) != 0) {
                g_sat2ip.ts_errors++;
                break;
            }
            sent++;
        }
    }
    return (int)sent;
}

/* --- RTSP --------------------------------------------------------------- */

static sat2ip_session_t *session_for_sock(int sock)
{
    for (int i = 0; i < SAT2IP_MAX_SESSIONS; i++)
        if (g_sat2ip.sessions[i].used && g_sat2ip.sessions[i].rtsp_sock == sock)
            return &g_sat2ip.sessions[i];
    return 0;
}

static sat2ip_session_t *session_alloc(int sock, uint32_t peer_ip)
{
    for (int i = 0; i < SAT2IP_MAX_SESSIONS; i++) {
        if (g_sat2ip.sessions[i].used) continue;
        sat2ip_session_t *s = &g_sat2ip.sessions[i];
        memset(s, 0, sizeof *s);
        s->used = 1;
        s->rtsp_sock = sock;
        s->peer_ip = peer_ip;
        s->session_id = s_next_session++;
        if (s_next_session == 0) s_next_session = 1;
        s->ssrc = 0x35100000u | s->session_id;
        return s;
    }
    return 0;
}

static void session_free(sat2ip_session_t *s)
{
    if (!s) return;
    const net_lwip_ops_t *ops = net_lwip_ops();
    if (ops && ops->close && s->rtsp_sock >= 0) ops->close(s->rtsp_sock);
    memset(s, 0, sizeof *s);
    s->rtsp_sock = -1;
}

static void sdp_body(char *out, size_t cap, uint16_t frontend)
{
    snprintf(out, cap,
             "v=0\r\n"
             "o=- 3510 1 IN IP4 %u.%u.%u.%u\r\n"
             "s=%s\r\n"
             "i=SAT>IP frontend %u\r\n"
             "c=IN IP4 0.0.0.0\r\n"
             "t=0 0\r\n"
             "a=control:*\r\n"
             "m=video 0 RTP/AVP 33\r\n"
             "a=fmtp:33 ver=1.1;src=1;tuner=1,%u,0,0,0,27500,0,0,0,2,2,0,0\r\n"
             "a=control:stream=1\r\n",
             (unsigned)(s_local_ip >> 24) & 0xFFu, (unsigned)(s_local_ip >> 16) & 0xFFu,
             (unsigned)(s_local_ip >> 8) & 0xFFu, (unsigned)s_local_ip & 0xFFu,
             "ALi M3510C SAT>IP", (unsigned)frontend, (unsigned)frontend);
}

int sat2ip_rtsp_handle(sat2ip_session_t *sess, const char *request,
                       char *reply, size_t reply_cap)
{
    if (!request || !reply || reply_cap < 64) return -1;
    g_sat2ip.rtsp_requests++;

    const char *cseq = find_header(request, "CSeq");
    char cseq_buf[16] = "0";
    if (cseq) {
        size_t i = 0;
        while (cseq[i] && cseq[i] != '\r' && cseq[i] != '\n' && i < sizeof cseq_buf - 1) {
            cseq_buf[i] = cseq[i];
            i++;
        }
        cseq_buf[i] = '\0';
    }

    size_t used = 0;
    if (!strncmp(request, "OPTIONS", 7)) {
        append(reply, reply_cap, &used,
               "RTSP/1.0 200 OK\r\nCSeq: %s\r\n"
               "Public: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN\r\n\r\n", cseq_buf);
        return 0;
    }
    if (!strncmp(request, "DESCRIBE", 8)) {
        char sdp[512];
        sdp_body(sdp, sizeof sdp, g_sat2ip.frontend);
        append(reply, reply_cap, &used,
               "RTSP/1.0 200 OK\r\nCSeq: %s\r\nContent-Type: application/sdp\r\n"
               "Content-Base: rtsp://%u.%u.%u.%u/\r\nContent-Length: %u\r\n\r\n%s",
               cseq_buf,
               (unsigned)(s_local_ip >> 24) & 0xFFu, (unsigned)(s_local_ip >> 16) & 0xFFu,
               (unsigned)(s_local_ip >> 8) & 0xFFu, (unsigned)s_local_ip & 0xFFu,
               (unsigned)strlen(sdp), sdp);
        return 0;
    }
    if (!strncmp(request, "SETUP", 5)) {
        if (!sess) { append(reply, reply_cap, &used, "RTSP/1.0 500 Internal\r\nCSeq: %s\r\n\r\n", cseq_buf); return -1; }
        const char *tr = find_header(request, "Transport");
        uint16_t client_port = 5004;
        if (tr) {
            const char *cp = tr;
            while (*cp && *cp != '\r' && *cp != '\n') {
                if (!strncmp(cp, "client_port=", 12)) { client_port = 0;
                    for (const char *d = cp + 12; *d >= '0' && *d <= '9'; d++)
                        client_port = (uint16_t)(client_port * 10 + (uint16_t)(*d - '0'));
                    break; }
                cp++;
            }
        }
        sess->peer_rtp_port = client_port;
        sess->peer_rtsp_port = 0;
        append(reply, reply_cap, &used,
               "RTSP/1.0 200 OK\r\nCSeq: %s\r\nSession: %u;timeout=60\r\n"
               "Transport: RTP/AVP;unicast;client_port=%u-%u;server_port=6000-6001\r\n\r\n",
               cseq_buf, (unsigned)sess->session_id,
               (unsigned)client_port, (unsigned)(client_port + 1u));
        return 0;
    }
    if (!strncmp(request, "PLAY", 4)) {
        if (!sess) { append(reply, reply_cap, &used, "RTSP/1.0 454 Session Not Found\r\nCSeq: %s\r\n\r\n", cseq_buf); return -1; }
        append(reply, reply_cap, &used,
               "RTSP/1.0 200 OK\r\nCSeq: %s\r\nSession: %u\r\nRange: npt=0.000-\r\n\r\n",
               cseq_buf, (unsigned)sess->session_id);
        return 0;
    }
    if (!strncmp(request, "TEARDOWN", 8)) {
        if (sess) {
            append(reply, reply_cap, &used,
                   "RTSP/1.0 200 OK\r\nCSeq: %s\r\nSession: %u\r\n\r\n",
                   cseq_buf, (unsigned)sess->session_id);
            session_free(sess);
            return 0;
        }
        append(reply, reply_cap, &used, "RTSP/1.0 454 Session Not Found\r\nCSeq: %s\r\n\r\n", cseq_buf);
        return -1;
    }

    g_sat2ip.unsupported++;
    append(reply, reply_cap, &used, "RTSP/1.0 501 Not Implemented\r\nCSeq: %s\r\n\r\n", cseq_buf);
    return -2;
}

/* --- SSDP --------------------------------------------------------------- */

int sat2ip_ssdp_handle(const char *request, char *reply, size_t reply_cap,
                       uint32_t local_ip, const char *device_name)
{
    if (!request || !reply) return -1;
    if (strncmp(request, "M-SEARCH", 8) != 0) return 0;
    /* Search targets we answer: the SAT>IP device and the generic MediaServer. */
    if (!has(request, "MediaServer") && !has(request, "satip") &&
        !has(request, "ssdp:all")) return 0;

    g_sat2ip.ssdp_queries++;
    char host[16];
    snprintf(host, sizeof host, "%u.%u.%u.%u",
             (unsigned)(local_ip >> 24) & 0xFFu, (unsigned)(local_ip >> 16) & 0xFFu,
             (unsigned)(local_ip >> 8) & 0xFFu, (unsigned)local_ip & 0xFFu);

    size_t used = 0;
    append(reply, reply_cap, &used,
           "HTTP/1.1 200 OK\r\n"
           "CACHE-CONTROL: max-age=1800\r\n"
           "ST: urn:ses-com:device:SatIPServer:1\r\n"
           "USN: uuid:35100000-0000-0000-0000-00%02X%02X%02X%02X::urn:ses-com:device:SatIPServer:1\r\n"
           "EXT:\r\n"
           "SERVER: Linux/4.9 UPnP/1.0 %s/1.0\r\n"
           "LOCATION: http://%s/description.xml\r\n\r\n",
           (unsigned)(local_ip >> 24) & 0xFFu, (unsigned)(local_ip >> 16) & 0xFFu,
           (unsigned)(local_ip >> 8) & 0xFFu, (unsigned)local_ip & 0xFFu,
           device_name ? device_name : "SAT>IP", host);
    return 1;
}

/* --- lifecycle ---------------------------------------------------------- */

int sat2ip_init(uint16_t frontend, const char *device_name)
{
    memset(&g_sat2ip, 0, sizeof g_sat2ip);
    g_sat2ip.frontend = frontend;
    for (int i = 0; i < SAT2IP_MAX_SESSIONS; i++) g_sat2ip.sessions[i].rtsp_sock = -1;
    if (device_name) s_device_name = device_name;
    return 0;
}

int sat2ip_start(void)
{
    const net_lwip_ops_t *ops = net_lwip_ops();
    if (!ops) return -1;

    s_local_ip = net_local_ip();
    if (s_local_ip == 0) return -2;

    if (ops->udp_open) s_ssdp_sock = ops->udp_open(SAT2IP_SSDP_PORT);
    if (ops->tcp_listen) s_rtsp_sock = ops->tcp_listen(SAT2IP_RTSP_PORT);
    if (s_rtsp_sock < 0) {
        hal_printf("[sat2ip] RTSP listen failed — server idle\n");
        return -3;
    }

    g_sat2ip.running = 1;
    hal_printf("[sat2ip] serving frontend %u on %u.%u.%u.%u (SSDP %d, RTSP %d)\n",
               (unsigned)g_sat2ip.frontend,
               (unsigned)(s_local_ip >> 24) & 0xFFu, (unsigned)(s_local_ip >> 16) & 0xFFu,
               (unsigned)(s_local_ip >> 8) & 0xFFu, (unsigned)s_local_ip & 0xFFu,
               s_ssdp_sock, s_rtsp_sock);
    return 0;
}

int sat2ip_stop(void)
{
    const net_lwip_ops_t *ops = net_lwip_ops();
    for (int i = 0; i < SAT2IP_MAX_SESSIONS; i++)
        if (g_sat2ip.sessions[i].used) session_free(&g_sat2ip.sessions[i]);
    if (ops && ops->close) {
        if (s_ssdp_sock >= 0) ops->close(s_ssdp_sock);
        if (s_rtsp_sock >= 0) ops->close(s_rtsp_sock);
    }
    s_ssdp_sock = s_rtsp_sock = -1;
    g_sat2ip.running = 0;
    return 0;
}

int sat2ip_client_count(void)
{
    int n = 0;
    for (int i = 0; i < SAT2IP_MAX_SESSIONS; i++) if (g_sat2ip.sessions[i].used) n++;
    return n;
}

void sat2ip_poll(void)
{
    const net_lwip_ops_t *ops = net_lwip_ops();
    if (!ops || !g_sat2ip.running) return;

    char buf[512];
    char reply[768];

    if (s_ssdp_sock >= 0 && ops->udp_recv) {
        uint32_t from_ip = 0;
        uint16_t from_port = 0;
        int n = ops->udp_recv(s_ssdp_sock, buf, sizeof buf - 1, &from_ip, &from_port);
        if (n > 0) {
            buf[n] = '\0';
            if (sat2ip_ssdp_handle(buf, reply, sizeof reply, s_local_ip, s_device_name) == 1) {
                if (ops->udp_send) ops->udp_send(s_ssdp_sock, from_ip, from_port, reply, (uint32_t)strlen(reply));
            }
        }
    }

    if (s_rtsp_sock >= 0 && ops->tcp_accept && ops->tcp_recv) {
        uint32_t peer = 0;
        uint16_t pport = 0;
        int sock = ops->tcp_accept(s_rtsp_sock, &peer, &pport);
        if (sock >= 0) {
            sat2ip_session_t *s = session_for_sock(sock);
            if (!s) s = session_alloc(sock, peer);
            int n = ops->tcp_recv(sock, buf, sizeof buf - 1);
            if (n > 0) {
                buf[n] = '\0';
                if (sat2ip_rtsp_handle(s, buf, reply, sizeof reply) == 0 && ops->tcp_send)
                    ops->tcp_send(sock, reply, (uint32_t)strlen(reply));
            } else if (n < 0 && s) {
                session_free(s);
            }
        }
    }
}
