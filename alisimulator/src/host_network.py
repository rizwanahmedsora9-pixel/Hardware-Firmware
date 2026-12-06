"""Unprivileged IPv4 user-mode gateway for the simulator's virtual RNDIS NIC.

This is a small, opt-in socket NAT, not a layer-2 bridge and not a Wi-Fi radio.
The emulator advertises a private DHCP subnet to the guest; outbound IPv4 TCP
and UDP are proxied through ordinary host sockets, so the host OS chooses its
active Wi-Fi or Ethernet route. No TAP/TUN adapter, administrator rights, or
raw-packet permission is required. The guest cannot accept unsolicited inbound
connections. Multicast/broadcast forwarding, IP fragmentation, IPv6 and raw
ICMP to remote hosts are deliberately out of scope.
"""
from __future__ import annotations

import errno
import ipaddress
import select
import socket
import struct
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field


ETH_IPV4 = 0x0800
ETH_ARP = 0x0806
IP_TCP = 6
IP_UDP = 17
IP_ICMP = 1
TCP_FIN, TCP_SYN, TCP_RST, TCP_PSH, TCP_ACK = 0x01, 0x02, 0x04, 0x08, 0x10


@dataclass
class _TcpFlow:
    key: tuple
    sock: socket.socket
    client_mac: bytes
    client_ip: bytes
    client_port: int
    remote_ip: bytes
    remote_port: int
    client_next: int
    server_next: int
    mss: int
    peer_window: int
    connected: bool = False
    connecting: bool = False
    connect_error: int = 0
    handshake_acked: bool = False
    to_host: bytearray = field(default_factory=bytearray)
    to_guest: bytearray = field(default_factory=bytearray)
    remote_fin: bool = False
    guest_fin: bool = False
    write_shutdown: bool = False
    local_fin_sent: bool = False
    local_fin_acked: bool = False
    unacked: tuple | None = None       # (seq, end_seq, flags, payload, sent_at, retries)
    last_activity: float = field(default_factory=time.monotonic)


@dataclass
class _UdpFlow:
    key: tuple
    sock: socket.socket
    client_mac: bytes
    client_ip: bytes
    client_port: int
    remote_ip: bytes
    remote_port: int
    last_activity: float = field(default_factory=time.monotonic)


class HostNetworkGateway:
    """NAT-like gateway backed by normal TCP/UDP sockets.

    All traffic is guest-initiated. TCP is terminated on the host and forwarded
    as a byte stream; UDP datagrams are relayed with a temporary host socket.
    DNS queries addressed to the virtual router use the host resolver. The
    default security policy blocks loopback and link-local destinations; LAN
    and Internet IPv4 unicast destinations reachable by the host are allowed.
    """

    DHCP_IP = bytes((192, 168, 225, 100))
    ROUTER_IP = bytes((192, 168, 225, 1))
    NETMASK = bytes((255, 255, 255, 0))
    SUBNET_BROADCAST = bytes((192, 168, 225, 255))
    ROUTER_MAC = bytes.fromhex("02 41 4c 49 53 01")
    DNS_TTL = 60
    MAX_TCP_FLOWS = 128
    MAX_UDP_FLOWS = 128
    MAX_DNS_TASKS = 32
    TCP_BUFFER_LIMIT = 256 * 1024
    TCP_IDLE_S = 300.0
    UDP_IDLE_S = 60.0
    DNS_IDLE_S = 15.0
    TCP_RETRANSMIT_S = 2.0
    TCP_MAX_RETRIES = 5

    def __init__(self, allow_loopback=False):
        self.allow_loopback = bool(allow_loopback)
        self.client_mac = None
        self._tcp = {}
        self._udp = {}
        self._dns_tasks = []
        self._executor = ThreadPoolExecutor(max_workers=2, thread_name_prefix="alisim-dns")
        self._frames = []
        self._lock = threading.RLock()
        self._closed = False
        self._ip_id = 1
        self.errors = []                 # recent host socket errors for diagnostics
        self.stats = {"dhcp": 0, "dns": 0, "tcp_open": 0, "udp": 0, "frames_in": 0, "frames_out": 0}

    @property
    def guest_ip(self):
        return self.DHCP_IP

    @property
    def router_ip(self):
        return self.ROUTER_IP

    def _note_error(self, exc):
        text = str(exc) or type(exc).__name__
        self.errors.append(text[:180])
        del self.errors[:-20]

    def _next_id(self):
        value = self._ip_id & 0xFFFF
        self._ip_id = (self._ip_id + 1) & 0xFFFF
        return value

    @staticmethod
    def _checksum(data):
        if len(data) & 1:
            data += b"\x00"
        total = sum(int.from_bytes(data[i:i + 2], "big") for i in range(0, len(data), 2))
        while total >> 16:
            total = (total & 0xFFFF) + (total >> 16)
        return (~total) & 0xFFFF

    def _ipv4(self, src, dst, protocol, payload, ident=None):
        if ident is None:
            ident = self._next_id()
        header = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(payload), ident,
                             0x4000, 64, protocol, 0, bytes(src), bytes(dst))
        checksum = self._checksum(header)
        header = header[:10] + checksum.to_bytes(2, "big") + header[12:]
        return header + payload

    def _ether(self, dst_mac, src_mac, ethertype, payload):
        return bytes(dst_mac) + bytes(src_mac) + struct.pack(">H", ethertype) + bytes(payload)

    def _udp_frame(self, dst_mac, src_ip, dst_ip, src_port, dst_port, payload):
        payload = bytes(payload)
        udp_len = 8 + len(payload)
        udp = struct.pack(">HHHH", src_port, dst_port, udp_len, 0) + payload
        pseudo = bytes(src_ip) + bytes(dst_ip) + b"\x00\x11" + udp_len.to_bytes(2, "big")
        check = self._checksum(pseudo + udp)
        if check == 0:
            check = 0xFFFF
        udp = udp[:6] + check.to_bytes(2, "big") + udp[8:]
        ip = self._ipv4(src_ip, dst_ip, IP_UDP, udp)
        return self._ether(dst_mac, self.ROUTER_MAC, ETH_IPV4, ip)

    def _tcp_frame(self, flow, seq, ack, flags, payload=b"", window=65535):
        payload = bytes(payload)
        seq &= 0xFFFFFFFF
        ack &= 0xFFFFFFFF
        tcp = struct.pack(">HHLLBBHHH", flow.remote_port, flow.client_port, seq, ack,
                          0x50, flags, max(0, min(65535, int(window))), 0, 0) + payload
        pseudo = flow.remote_ip + flow.client_ip + b"\x00\x06" + len(tcp).to_bytes(2, "big")
        check = self._checksum(pseudo + tcp)
        tcp = tcp[:16] + check.to_bytes(2, "big") + tcp[18:]
        ip = self._ipv4(flow.remote_ip, flow.client_ip, IP_TCP, tcp)
        return self._ether(flow.client_mac, self.ROUTER_MAC, ETH_IPV4, ip)

    def _tcp_reply_without_flow(self, client_mac, client_ip, client_port, remote_ip, remote_port,
                                seq, ack, flags, payload_len=0):
        """Send the RFC reset appropriate for an unknown/refused guest flow."""
        if flags & TCP_ACK:
            rseq, rack, rflags = ack, 0, TCP_RST
        else:
            rack = (seq + payload_len + (1 if flags & TCP_SYN else 0) + (1 if flags & TCP_FIN else 0)) & 0xFFFFFFFF
            rseq, rflags = 0, TCP_RST | TCP_ACK
        tcp = struct.pack(">HHLLBBHHH", remote_port, client_port, rseq, rack, 0x50, rflags, 0, 0, 0)
        pseudo = remote_ip + client_ip + b"\x00\x06" + len(tcp).to_bytes(2, "big")
        check = self._checksum(pseudo + tcp)
        tcp = tcp[:16] + check.to_bytes(2, "big") + tcp[18:]
        ip = self._ipv4(remote_ip, client_ip, IP_TCP, tcp)
        self._frames.append(self._ether(client_mac, self.ROUTER_MAC, ETH_IPV4, ip))

    def _parse_ipv4(self, raw):
        if len(raw) < 20 or raw[0] >> 4 != 4:
            return None
        ihl = (raw[0] & 0x0F) * 4
        if ihl < 20 or len(raw) < ihl:
            return None
        total = int.from_bytes(raw[2:4], "big")
        if total < ihl or len(raw) < total:
            return None
        frag = int.from_bytes(raw[6:8], "big")
        if frag & 0x3FFF:                 # no fragmented datagrams/reassembly in this user-mode NIC
            return None
        return raw[:total], ihl, raw[9], raw[12:16], raw[16:20]

    def handle_frame(self, frame):
        """Accept one Ethernet frame from the guest and return immediate replies."""
        with self._lock:
            if self._closed or len(frame) < 14:
                return []
            frame = bytes(frame)
            self.stats["frames_in"] += 1
            _dst_mac, src_mac = frame[:6], frame[6:12]
            self.client_mac = src_mac
            kind = int.from_bytes(frame[12:14], "big")
            if kind == ETH_ARP:
                self._handle_arp(frame, src_mac)
            elif kind == ETH_IPV4:
                parsed = self._parse_ipv4(frame[14:])
                if parsed:
                    packet, ihl, proto, src_ip, dst_ip = parsed
                    self._handle_ipv4(packet, ihl, proto, src_ip, dst_ip, src_mac)
            self._poll()
            return self._drain()

    def poll(self):
        """Collect asynchronous host socket/DNS replies for the guest's next IN."""
        with self._lock:
            if self._closed:
                return []
            self._poll()
            return self._drain()

    def _drain(self):
        frames, self._frames = self._frames, []
        if frames:
            self.stats["frames_out"] += len(frames)
        return frames

    def _handle_arp(self, frame, src_mac):
        if len(frame) < 42:
            return
        arp = frame[14:42]
        if (arp[0:2] != b"\x00\x01" or arp[2:4] != b"\x08\x00" or arp[4:6] != b"\x06\x04"
                or arp[6:8] != b"\x00\x01"):
            return
        target_ip = arp[24:28]
        if target_ip in (self.DHCP_IP, self.SUBNET_BROADCAST, bytes(4)):
            return
        # The virtual router owns the private subnet from the guest's view. For
        # a same-subnet target, answering with the router MAC lets user-mode NAT
        # reach that IPv4 address through the host's normal routing table.
        if ipaddress.IPv4Address(target_ip) not in ipaddress.IPv4Network("192.168.225.0/24"):
            return
        sender_ip = arp[14:18]
        reply = struct.pack(">HHBBH6s4s6s4s", 1, ETH_IPV4, 6, 4, 2,
                            self.ROUTER_MAC, target_ip, src_mac, sender_ip)
        self._frames.append(self._ether(src_mac, self.ROUTER_MAC, ETH_ARP, reply))

    def _handle_ipv4(self, packet, ihl, proto, src_ip, dst_ip, src_mac):
        if proto == IP_UDP:
            if len(packet) < ihl + 8:
                return
            src_port, dst_port, udp_len = struct.unpack_from(">HHH", packet, ihl)
            if udp_len < 8 or ihl + udp_len > len(packet):
                return
            data = packet[ihl + 8:ihl + udp_len]
            if src_port == 68 and dst_port == 67:
                self._handle_dhcp(data, src_mac)
                return
            if src_ip != self.DHCP_IP:
                return
            if dst_ip == self.ROUTER_IP and dst_port == 53:
                self._handle_dns(data, src_mac, src_ip, src_port)
                return
            if dst_ip == self.ROUTER_IP or not self._target_allowed(dst_ip):
                return
            self._handle_udp(src_mac, src_ip, src_port, dst_ip, dst_port, data)
            return
        if src_ip != self.DHCP_IP:
            return
        if proto == IP_TCP:
            self._handle_tcp(packet[ihl:], src_mac, src_ip, dst_ip)
        elif proto == IP_ICMP:
            self._handle_icmp(packet, ihl, src_ip, dst_ip)

    def _handle_dhcp(self, bootp, src_mac):
        if len(bootp) < 240 or bootp[236:240] != b"\x63\x82\x53\x63":
            return
        opts, at, message = bootp[240:], 0, None
        while at < len(opts):
            tag = opts[at]
            at += 1
            if tag == 255:
                break
            if tag == 0:
                continue
            if at >= len(opts):
                break
            size = opts[at]
            at += 1
            if at + size > len(opts):
                break
            if tag == 53 and size == 1:
                message = opts[at]
            at += size
        if message not in (1, 3, 8):     # DISCOVER, REQUEST, INFORM
            return
        mac = bootp[28:34] if bootp[28:34] != bytes(6) else src_mac
        response = bytearray(240)
        response[0:4] = b"\x02\x01\x06\x00"
        response[4:8] = bootp[4:8]                       # transaction ID
        response[12:16] = bootp[12:16]                   # client's ciaddr
        response[16:20] = self.DHCP_IP                   # yiaddr
        response[20:24] = self.ROUTER_IP                 # siaddr / server
        response[24:28] = bootp[24:28]                   # relay address
        response[28:34] = mac
        response[236:240] = b"\x63\x82\x53\x63"
        msg_type = 5 if message in (3, 8) else 2
        options = (bytes((53, 1, msg_type, 54, 4)) + self.ROUTER_IP
                   + bytes((1, 4)) + self.NETMASK
                   + bytes((3, 4)) + self.ROUTER_IP
                   + bytes((6, 4)) + self.ROUTER_IP
                   + bytes((51, 4)) + (3600).to_bytes(4, "big")
                   + bytes((58, 4)) + (1800).to_bytes(4, "big")
                   + bytes((59, 4)) + (3150).to_bytes(4, "big")
                   + b"\xff")
        response.extend(options)
        udp_len = 8 + len(response)
        udp = struct.pack(">HHHH", 67, 68, udp_len, 0) + response
        ip = self._ipv4(self.ROUTER_IP, b"\xff\xff\xff\xff", IP_UDP, udp)
        self._frames.append(self._ether(b"\xff" * 6, self.ROUTER_MAC, ETH_IPV4, ip))
        self.stats["dhcp"] += 1

    def _handle_dns(self, query, client_mac, client_ip, client_port):
        if len(self._dns_tasks) >= self.MAX_DNS_TASKS:
            return
        try:
            future = self._executor.submit(self._answer_dns, bytes(query))
        except RuntimeError:
            return
        context = (bytes(client_mac), bytes(client_ip), int(client_port))
        self._dns_tasks.append((future, context, time.monotonic()))
        self.stats["dns"] += 1

    @staticmethod
    def _answer_dns(query):
        """Resolve A queries with the host resolver; AAAA returns NODATA (IPv4 gateway only)."""
        if len(query) < 12:
            return b""
        ident = query[:2]
        flags = int.from_bytes(query[2:4], "big")
        qdcount = int.from_bytes(query[4:6], "big")
        if qdcount != 1:
            return ident + (0x8181).to_bytes(2, "big") + b"\x00\x00\x00\x00\x00\x00"
        pos = 12
        labels = []
        while pos < len(query):
            n = query[pos]
            if n & 0xC0 or n > 63:
                return ident + (0x8181).to_bytes(2, "big") + b"\x00\x00\x00\x00\x00\x00"
            pos += 1
            if n == 0:
                break
            if pos + n > len(query):
                return ident + (0x8181).to_bytes(2, "big") + b"\x00\x00\x00\x00\x00\x00"
            labels.append(query[pos:pos + n].decode("ascii", "ignore"))
            pos += n
        if pos + 4 > len(query):
            return ident + (0x8181).to_bytes(2, "big") + b"\x00\x00\x00\x00\x00\x00"
        qtype, qclass = struct.unpack_from(">HH", query, pos)
        qend = pos + 4
        question = query[12:qend]
        name = ".".join(labels).rstrip(".")
        answers = []
        rcode = 0
        if qclass == 1 and qtype in (1, 255) and name:
            try:
                infos = socket.getaddrinfo(name, None, family=socket.AF_INET, type=socket.SOCK_STREAM)
                seen = set()
                for info in infos:
                    addr = socket.inet_aton(info[4][0])
                    if addr not in seen:
                        seen.add(addr)
                        answers.append(b"\xc0\x0c" + struct.pack(">HHIH", 1, 1, HostNetworkGateway.DNS_TTL, 4) + addr)
                    if len(answers) >= 8:
                        break
            except socket.gaierror as exc:
                no_name = getattr(socket, "EAI_NONAME", -2)
                rcode = 3 if getattr(exc, "errno", None) == no_name else 2
            except OSError:
                rcode = 2
        # Do not return AAAA records: this adapter routes IPv4 only, so the
        # guest should naturally retry with an A query instead of selecting a
        # broken IPv6 destination.
        rd = flags & 0x0100
        response_flags = 0x8000 | rd | 0x0080 | rcode
        header = (ident + response_flags.to_bytes(2, "big") + b"\x00\x01"
                  + len(answers).to_bytes(2, "big") + b"\x00\x00\x00\x00")
        return header + question + b"".join(answers)

    def _handle_udp(self, client_mac, client_ip, client_port, remote_ip, remote_port, data):
        if remote_port == 0 or client_port == 0 or len(self._udp) >= self.MAX_UDP_FLOWS and not any(
                key[0] == client_ip and key[1] == client_port and key[2] == remote_ip and key[3] == remote_port
                for key in self._udp):
            return
        key = (bytes(client_ip), int(client_port), bytes(remote_ip), int(remote_port))
        flow = self._udp.get(key)
        if flow is None:
            sock = None
            try:
                sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                sock.setblocking(False)
                sock.connect((socket.inet_ntoa(remote_ip), remote_port))
                flow = _UdpFlow(key, sock, bytes(client_mac), bytes(client_ip), int(client_port),
                                bytes(remote_ip), int(remote_port))
                self._udp[key] = flow
            except OSError as exc:
                self._note_error(exc)
                if sock is not None:
                    try:
                        sock.close()
                    except OSError:
                        pass
                return
        flow.client_mac = bytes(client_mac)
        flow.last_activity = time.monotonic()
        if data:
            try:
                flow.sock.send(bytes(data))
                self.stats["udp"] += 1
            except (BlockingIOError, InterruptedError):
                pass
            except OSError as exc:
                self._note_error(exc)
                self._drop_udp(key)

    @staticmethod
    def _seq_ge(a, b):
        return ((a - b) & 0xFFFFFFFF) < 0x80000000

    @staticmethod
    def _seq_lt(a, b):
        return a != b and not HostNetworkGateway._seq_ge(a, b)

    @staticmethod
    def _tcp_mss(options):
        at = 0
        while at < len(options):
            kind = options[at]
            if kind == 0:
                break
            if kind == 1:
                at += 1
                continue
            if at + 1 >= len(options):
                break
            size = options[at + 1]
            if size < 2 or at + size > len(options):
                break
            if kind == 2 and size == 4:
                value = int.from_bytes(options[at + 2:at + 4], "big")
                if value:
                    return max(536, min(1460, value))
            at += size
        return 1460

    @staticmethod
    def _inprogress_codes():
        return {getattr(errno, name) for name in ("EINPROGRESS", "EWOULDBLOCK", "EALREADY", "EINTR", "EAGAIN")
                if hasattr(errno, name)} | {10035, 10036, 10037}

    def _target_allowed(self, address):
        try:
            ip = ipaddress.IPv4Address(address)
        except ipaddress.AddressValueError:
            return False
        if (ip.is_unspecified or ip.is_multicast or ip.is_link_local
                or ip == ipaddress.IPv4Address(self.SUBNET_BROADCAST)
                or ip == ipaddress.IPv4Address("255.255.255.255")):
            return False
        if ip == ipaddress.IPv4Address(self.ROUTER_IP):
            return False                      # the guest's .1 is this virtual router, not a LAN address
        if ip.is_loopback and not self.allow_loopback:
            return False                      # do not expose host-only 127/8 services to guest firmware
        return True

    def _handle_tcp(self, segment, client_mac, client_ip, remote_ip):
        if len(segment) < 20:
            return
        client_port, remote_port, seq, ack = struct.unpack_from(">HHLL", segment, 0)
        offset = (segment[12] >> 4) * 4
        flags = segment[13]
        if offset < 20 or offset > len(segment) or not client_port or not remote_port:
            return
        window = int.from_bytes(segment[14:16], "big")
        payload = segment[offset:]
        key = (bytes(client_ip), client_port, bytes(remote_ip), remote_port)
        flow = self._tcp.get(key)

        if flags & TCP_RST:
            if flow is not None:
                self._drop_tcp(key)
            return
        if flags & TCP_SYN and not flags & TCP_ACK:
            if flow is not None:
                if seq == ((flow.client_next - 1) & 0xFFFFFFFF) and flow.unacked and flow.unacked[2] & TCP_SYN:
                    self._frames.append(self._tcp_frame(flow, flow.unacked[0], flow.client_next,
                                                         flow.unacked[2], flow.unacked[3]))
                    return
                self._drop_tcp(key)
            self._open_tcp(key, client_mac, client_ip, client_port, remote_ip, remote_port,
                           seq, window, self._tcp_mss(segment[20:offset]))
            return
        if flow is None:
            self._tcp_reply_without_flow(client_mac, client_ip, client_port, remote_ip, remote_port,
                                         seq, ack, flags, len(payload))
            return

        flow.client_mac = bytes(client_mac)
        flow.peer_window = window
        flow.last_activity = time.monotonic()
        if flags & TCP_ACK:
            self._ack_tcp(flow, ack)
        if payload:
            expected = flow.client_next
            if seq == expected:
                accepted = payload
                flow.client_next = (flow.client_next + len(accepted)) & 0xFFFFFFFF
            elif self._seq_lt(seq, expected):
                already = (expected - seq) & 0xFFFFFFFF
                if already < len(payload):
                    accepted = payload[already:]
                    flow.client_next = (flow.client_next + len(accepted)) & 0xFFFFFFFF
                else:
                    accepted = b""       # duplicate data: acknowledge, do not forward twice
            else:
                accepted = b""           # out of order: duplicate ACK requests the missing bytes
            if accepted:
                if len(flow.to_host) + len(accepted) <= self.TCP_BUFFER_LIMIT:
                    flow.to_host.extend(accepted)
                else:
                    self._fail_tcp(flow, "guest TCP send buffer full")
                    return
            if not accepted or len(accepted) != len(payload):
                self._frames.append(self._tcp_frame(flow, flow.server_next, flow.client_next, TCP_ACK,
                                                     window=max(0, self.TCP_BUFFER_LIMIT - len(flow.to_host))))
        if flags & TCP_FIN:
            fin_seq = (seq + len(payload)) & 0xFFFFFFFF
            if fin_seq == flow.client_next:
                flow.client_next = (flow.client_next + 1) & 0xFFFFFFFF
                flow.guest_fin = True
            elif self._seq_lt(fin_seq, flow.client_next):
                pass                            # retransmitted FIN
            self._frames.append(self._tcp_frame(flow, flow.server_next, flow.client_next, TCP_ACK))
        elif payload and (not flow.unacked or not flow.unacked[2] & TCP_SYN):
            # The guest's stream bytes are accepted into the host-socket queue;
            # an immediate ACK keeps its TCP window moving independently of the
            # host network's latency.
            self._frames.append(self._tcp_frame(flow, flow.server_next, flow.client_next, TCP_ACK,
                                                 window=max(0, self.TCP_BUFFER_LIMIT - len(flow.to_host))))

    def _open_tcp(self, key, client_mac, client_ip, client_port, remote_ip, remote_port,
                  client_isn, peer_window, mss):
        if not self._target_allowed(remote_ip) or remote_port == 0 or len(self._tcp) >= self.MAX_TCP_FLOWS:
            self._tcp_reply_without_flow(client_mac, client_ip, client_port, remote_ip, remote_port,
                                         client_isn, 0, TCP_SYN)
            return
        sock = None
        try:
            sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            sock.setblocking(False)
            result = sock.connect_ex((socket.inet_ntoa(remote_ip), remote_port))
        except OSError as exc:
            self._note_error(exc)
            if sock is not None:
                try:
                    sock.close()
                except OSError:
                    pass
            self._tcp_reply_without_flow(client_mac, client_ip, client_port, remote_ip, remote_port,
                                         client_isn, 0, TCP_SYN)
            return
        connected = result in (0, getattr(errno, "EISCONN", 106))
        if not connected and result not in self._inprogress_codes():
            self._note_error(OSError(result, "host TCP connect failed"))
            sock.close()
            self._tcp_reply_without_flow(client_mac, client_ip, client_port, remote_ip, remote_port,
                                         client_isn, 0, TCP_SYN)
            return
        import secrets
        server_isn = secrets.randbits(32)
        flow = _TcpFlow(key, sock, bytes(client_mac), bytes(client_ip), int(client_port), bytes(remote_ip),
                        int(remote_port), (client_isn + 1) & 0xFFFFFFFF, (server_isn + 1) & 0xFFFFFFFF,
                        mss, peer_window, connected=connected, connecting=not connected)
        flow.unacked = (server_isn, flow.server_next, TCP_SYN | TCP_ACK, b"", time.monotonic(), 0)
        self._tcp[key] = flow
        self._frames.append(self._tcp_frame(flow, server_isn, flow.client_next, TCP_SYN | TCP_ACK))
        self.stats["tcp_open"] += 1

    def _ack_tcp(self, flow, ack):
        if flow.unacked is None:
            return
        seq, end, flags, payload, sent_at, retries = flow.unacked
        if self._seq_ge(ack, end):
            if flags & TCP_SYN:
                flow.handshake_acked = True
            if flags & TCP_FIN:
                flow.local_fin_acked = True
            flow.unacked = None

    def _poll(self):
        self._poll_dns()
        self._poll_udp()
        self._poll_tcp()

    def _poll_dns(self):
        now = time.monotonic()
        pending = []
        for future, context, created in self._dns_tasks:
            if future.done():
                mac, client_ip, client_port = context
                try:
                    answer = future.result()
                except Exception as exc:
                    self._note_error(exc)
                    answer = b""
                if answer:
                    self._frames.append(self._udp_frame(mac, self.ROUTER_IP, client_ip, 53, client_port, answer))
            elif now - created < self.DNS_IDLE_S:
                pending.append((future, context, created))
            else:
                future.cancel()
        self._dns_tasks = pending

    def _poll_udp(self):
        now = time.monotonic()
        if not self._udp:
            return
        sockets = [flow.sock for flow in self._udp.values()]
        try:
            readable, _writable, exceptional = select.select(sockets, [], sockets, 0)
        except (OSError, ValueError) as exc:
            self._note_error(exc)
            readable, exceptional = [], []
        ready = set(readable) | set(exceptional)
        for key, flow in list(self._udp.items()):
            if flow.sock in ready:
                try:
                    data = flow.sock.recv(65507)
                    if data:
                        self._frames.append(self._udp_frame(flow.client_mac, flow.remote_ip, flow.client_ip,
                                                             flow.remote_port, flow.client_port, data))
                        flow.last_activity = now
                except (BlockingIOError, InterruptedError):
                    pass
                except OSError as exc:
                    self._note_error(exc)
                    self._drop_udp(key)
            if now - flow.last_activity > self.UDP_IDLE_S:
                self._drop_udp(key)

    def _poll_tcp(self):
        if not self._tcp:
            return
        now = time.monotonic()
        reads, writes, errors = [], [], []
        for flow in self._tcp.values():
            if flow.sock.fileno() < 0:
                continue
            errors.append(flow.sock)
            if flow.connecting or (flow.connected and flow.to_host):
                writes.append(flow.sock)
            if flow.connected and not flow.remote_fin and len(flow.to_guest) < self.TCP_BUFFER_LIMIT:
                reads.append(flow.sock)
        try:
            readable, writable, exceptional = select.select(reads, writes, errors, 0)
        except (OSError, ValueError) as exc:
            self._note_error(exc)
            readable, writable, exceptional = [], [], []
        rset, wset, eset = set(readable), set(writable), set(exceptional)

        for key, flow in list(self._tcp.items()):
            if flow.sock.fileno() < 0:
                self._drop_tcp(key)
                continue
            try:
                if flow.sock in eset:
                    code = flow.sock.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR)
                    if code:
                        self._fail_tcp(flow, OSError(code, "host TCP socket error"))
                        continue
                if flow.connecting and flow.sock in wset:
                    code = flow.sock.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR)
                    if code:
                        self._fail_tcp(flow, OSError(code, "host TCP connect failed"))
                        continue
                    flow.connecting, flow.connected = False, True
                if flow.connected and flow.sock in wset and flow.to_host:
                    sent = flow.sock.send(flow.to_host[:65536])
                    if sent:
                        del flow.to_host[:sent]
                if flow.connected and flow.sock in rset:
                    while len(flow.to_guest) < self.TCP_BUFFER_LIMIT:
                        try:
                            data = flow.sock.recv(min(16384, self.TCP_BUFFER_LIMIT - len(flow.to_guest)))
                        except (BlockingIOError, InterruptedError):
                            break
                        if not data:
                            flow.remote_fin = True
                            break
                        flow.to_guest.extend(data)
                        if len(data) < 16384:
                            break
                if flow.guest_fin and flow.connected and not flow.to_host and not flow.write_shutdown:
                    try:
                        flow.sock.shutdown(socket.SHUT_WR)
                    except OSError:
                        pass
                    flow.write_shutdown = True
            except (BlockingIOError, InterruptedError):
                pass
            except OSError as exc:
                self._fail_tcp(flow, exc)
                continue

            if flow.unacked is not None:
                seq, end, flags, payload, sent_at, retries = flow.unacked
                if now - sent_at >= self.TCP_RETRANSMIT_S:
                    if retries >= self.TCP_MAX_RETRIES:
                        self._fail_tcp(flow, OSError("guest TCP peer stopped acknowledging"))
                        continue
                    self._frames.append(self._tcp_frame(flow, seq, flow.client_next, flags, payload))
                    flow.unacked = (seq, end, flags, payload, now, retries + 1)
            if flow.handshake_acked and flow.unacked is None:
                self._flush_tcp(flow, now)
            if now - flow.last_activity > self.TCP_IDLE_S:
                self._drop_tcp(key)
            elif (flow.guest_fin and flow.remote_fin and not flow.to_host and not flow.to_guest
                  and flow.unacked is None):
                self._drop_tcp(key)

    def _flush_tcp(self, flow, now):
        if flow.to_guest and flow.peer_window > 0:
            n = min(len(flow.to_guest), flow.mss, flow.peer_window)
            payload = bytes(flow.to_guest[:n])
            del flow.to_guest[:n]
            seq = flow.server_next
            end = (seq + len(payload)) & 0xFFFFFFFF
            self._frames.append(self._tcp_frame(flow, seq, flow.client_next, TCP_ACK | TCP_PSH, payload))
            flow.server_next = end
            flow.unacked = (seq, end, TCP_ACK | TCP_PSH, payload, now, 0)
        elif flow.remote_fin and not flow.local_fin_sent and not flow.to_guest:
            seq = flow.server_next
            end = (seq + 1) & 0xFFFFFFFF
            self._frames.append(self._tcp_frame(flow, seq, flow.client_next, TCP_ACK | TCP_FIN))
            flow.server_next = end
            flow.local_fin_sent = True
            flow.unacked = (seq, end, TCP_ACK | TCP_FIN, b"", now, 0)

    def _fail_tcp(self, flow, exc):
        self._note_error(exc)
        if flow.sock.fileno() >= 0:
            self._frames.append(self._tcp_frame(flow, flow.server_next, flow.client_next, TCP_RST | TCP_ACK))
        self._drop_tcp(flow.key)

    def _drop_tcp(self, key):
        flow = self._tcp.pop(key, None)
        if flow is not None:
            try:
                flow.sock.close()
            except OSError:
                pass

    def _drop_udp(self, key):
        flow = self._udp.pop(key, None)
        if flow is not None:
            try:
                flow.sock.close()
            except OSError:
                pass

    def _handle_icmp(self, packet, ihl, src_ip, dst_ip):
        if dst_ip != self.ROUTER_IP or len(packet) < ihl + 8:
            return
        icmp = bytearray(packet[ihl:])
        if icmp[0] != 8:                    # echo request; other ICMP is not proxied
            return
        icmp[0] = 0
        icmp[2:4] = b"\x00\x00"
        icmp[2:4] = self._checksum(bytes(icmp)).to_bytes(2, "big")
        reply = self._ipv4(self.ROUTER_IP, src_ip, IP_ICMP, bytes(icmp))
        self._frames.append(self._ether(self.client_mac or b"\x00" * 6, self.ROUTER_MAC, ETH_IPV4, reply))

    def reset(self):
        """Forget guest-side leases and flows while keeping this gateway reusable."""
        with self._lock:
            for key in list(self._tcp):
                self._drop_tcp(key)
            for key in list(self._udp):
                self._drop_udp(key)
            for future, _context, _created in self._dns_tasks:
                future.cancel()
            self._dns_tasks.clear()
            self._frames.clear()
            self.client_mac = None

    def close(self):
        with self._lock:
            if self._closed:
                return
            self.reset()
            self._closed = True
        self._executor.shutdown(wait=False, cancel_futures=True)

    def __del__(self):
        try:
            self.close()
        except Exception:
            pass
