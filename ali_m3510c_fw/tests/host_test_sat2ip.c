/* Hosted tests for the SAT>IP server: SSDP answering, the RTSP handshake, and
 * RTP packetisation. The socket layer is a mock that captures what the server
 * would put on the wire, so the protocol can be checked byte by byte. */
#include "net/sat2ip_server.h"
#include "net/net_lwip_glue.h"
#include "drivers/hal_ali3510c.h"
#include "os/libc_min.h"

/* libc_min has no strstr on purpose; tests get their own. */
static int strstr_local(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    for (const char *p = hay; *p; p++)
        if (!strncmp(p, needle, n)) return 1;
    return 0;
}

static int g_fail;
#define CHECK(c) do { if (!(c)) { hal_printf("FAIL %d %s\n", __LINE__, #c); g_fail++; } } while (0)

static uint8_t  g_udp_out[2048];
static uint32_t g_udp_len;
static uint32_t g_udp_dst_ip;
static uint16_t g_udp_dst_port;
static int      g_sent;

static int m_init(void) { return 0; }
static int m_scan(net_ap_t *o, int m) { (void)o; (void)m; return 0; }
static int m_conn(const char *s, const char *p) { (void)s; (void)p; return 0; }
static int m_link(void) { return 1; }
static uint32_t m_ip(void) { return 0xC0A80132u; }        /* 192.168.1.50 */
static int m_udp_open(uint16_t port) { (void)port; return 10; }
static int m_udp_send(int sock, uint32_t ip, uint16_t port, const void *buf, uint32_t len)
{
    (void)sock;
    if (len > sizeof g_udp_out) return -1;
    memcpy(g_udp_out, buf, len);
    g_udp_len = len;
    g_udp_dst_ip = ip;
    g_udp_dst_port = port;
    g_sent++;
    return (int)len;
}
static int m_udp_recv(int s, void *b, uint32_t c, uint32_t *ip, uint16_t *p)
{ (void)s; (void)b; (void)c; (void)ip; (void)p; return 0; }
static int m_listen(uint16_t port) { (void)port; return 20; }
static int m_accept(int l, uint32_t *ip, uint16_t *p) { (void)l; (void)ip; (void)p; return -1; }
static int m_recv(int s, void *b, uint32_t c) { (void)s; (void)b; (void)c; return -1; }
static int m_send(int s, const void *b, uint32_t l) { (void)s; (void)b; (void)l; return 0; }
static int m_close(int s) { (void)s; return 0; }
static void m_poll(void) { }

static const net_lwip_ops_t g_mock = {
    m_init, m_scan, m_conn, m_link, m_ip,
    m_udp_open, m_udp_send, m_udp_recv,
    m_listen, m_accept, m_recv, m_send, m_close, m_poll
};

static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

int main(void)
{
    net_lwip_bind(&g_mock);
    net_init();
    sat2ip_init(1, "Test box");
    CHECK(sat2ip_start() == 0);
    CHECK(g_sat2ip.running == 1);

    /* --- SSDP ----------------------------------------------------------- */
    char reply[768];
    const char *msearch =
        "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
        "MAN: \"ssdp:discover\"\r\nMX: 2\r\n"
        "ST: urn:schemas-upnp-org:device:MediaServer:1\r\n\r\n";
    CHECK(sat2ip_ssdp_handle(msearch, reply, sizeof reply, 0xC0A80132u, "Test box") == 1);
    CHECK(strncmp(reply, "HTTP/1.1 200 OK", 15) == 0);
    CHECK(strncmp(reply, "HTTP/1.1 200 OK", 15) == 0);
    /* LOCATION must carry the box's own address, not a placeholder */
    {
        const char *loc = reply;
        int found = 0;
        while (*loc) {
            if (!strncmp(loc, "LOCATION: http://192.168.1.50", 28)) { found = 1; break; }
            loc++;
        }
        CHECK(found);
    }
    /* A search that is not for us must be ignored silently. */
    CHECK(sat2ip_ssdp_handle("NOTIFY * HTTP/1.1\r\n\r\n", reply, sizeof reply, 1, "x") == 0);

    /* --- RTSP ----------------------------------------------------------- */
    sat2ip_session_t sess;
    memset(&sess, 0, sizeof sess);
    sess.used = 1;
    sess.session_id = 7;
    sess.rtsp_sock = 20;
    sess.peer_ip = 0xC0A80164u;
    sess.ssrc = 0x35100000u | 7u;      /* what session_alloc() would have assigned */

    CHECK(sat2ip_rtsp_handle(&sess, "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n", reply, sizeof reply) == 0);
    CHECK(strncmp(reply, "RTSP/1.0 200 OK", 15) == 0);
    CHECK(strstr_local(reply, "CSeq: 1"));
    CHECK(strstr_local(reply, "DESCRIBE"));

    CHECK(sat2ip_rtsp_handle(&sess, "DESCRIBE rtsp://192.168.1.50/ RTSP/1.0\r\nCSeq: 2\r\n\r\n",
                             reply, sizeof reply) == 0);
    CHECK(strstr_local(reply, "m=video 0 RTP/AVP 33"));
    CHECK(strstr_local(reply, "a=control:stream=1"));
    CHECK(strstr_local(reply, "Content-Type: application/sdp"));

    CHECK(sat2ip_rtsp_handle(&sess,
          "SETUP rtsp://192.168.1.50/?src=1&freq=12345&pol=h&sr=27500&msys=dvbs2"
          " RTSP/1.0\r\nCSeq: 3\r\nTransport: RTP/AVP;unicast;client_port=41000-41001\r\n\r\n",
          reply, sizeof reply) == 0);
    CHECK(sess.peer_rtp_port == 41000);
    CHECK(strstr_local(reply, "Session: 7"));
    CHECK(strstr_local(reply, "client_port=41000-41001"));

    CHECK(sat2ip_rtsp_handle(&sess, "PLAY rtsp://192.168.1.50/stream=1 RTSP/1.0\r\nCSeq: 4\r\n\r\n",
                             reply, sizeof reply) == 0);
    CHECK(strstr_local(reply, "Range: npt=0.000-"));

    uint32_t unsupported_before = g_sat2ip.unsupported;
    CHECK(sat2ip_rtsp_handle(&sess, "ANNOUNCE rtsp://x/ RTSP/1.0\r\nCSeq: 5\r\n\r\n",
                             reply, sizeof reply) == -2);
    CHECK(g_sat2ip.unsupported == unsupported_before + 1);
    CHECK(strstr_local(reply, "501"));

    /* --- RTP ------------------------------------------------------------ */
    static uint8_t ts[7 * 188];
    for (uint32_t i = 0; i < sizeof ts; i++) ts[i] = (uint8_t)(i & 0xFF);
    ts[0] = 0x47;
    g_sat2ip.sessions[0] = sess;
    int before = g_sent;
    CHECK(sat2ip_feed_ts(ts, SAT2IP_TS_PER_PACKET) == 1);
    CHECK(g_sent == before + 1);
    CHECK(g_udp_len == 12 + SAT2IP_RTP_PAYLOAD);
    CHECK(g_udp_dst_port == 41000);
    CHECK((g_udp_out[0] & 0xC0u) == 0x80u);          /* RTP v2 */
    CHECK(g_udp_out[1] == SAT2IP_RTP_PT);
    CHECK(be16(g_udp_out + 2) == 0);                  /* first sequence number */
    CHECK(be32(g_udp_out + 8) == (0x35100000u | 7u)); /* SSRC */
    CHECK(memcmp(g_udp_out + 12, ts, SAT2IP_RTP_PAYLOAD) == 0);

    CHECK(sat2ip_feed_ts(ts, SAT2IP_TS_PER_PACKET) == 1);
    CHECK(be16(g_udp_out + 2) == 1);                  /* sequence increments */
    CHECK(be32(g_udp_out + 4) == SAT2IP_TS_PER_PACKET * 188u);

    /* TEARDOWN frees the session */
    CHECK(sat2ip_rtsp_handle(&g_sat2ip.sessions[0], "TEARDOWN rtsp://x/ RTSP/1.0\r\nCSeq: 6\r\n\r\n",
                             reply, sizeof reply) == 0);
    CHECK(g_sat2ip.sessions[0].used == 0);
    CHECK(sat2ip_client_count() == 0);

    sat2ip_stop();
    hal_printf("%s: %d failure(s)\n", g_fail ? "FAILED" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
