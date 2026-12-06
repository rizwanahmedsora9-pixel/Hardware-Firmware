"""A minimal USB RNDIS Ethernet adapter backed by the host network gateway.

It is intentionally not advertised as an RT5370, RT3070, or MT7601 Wi-Fi
chipset. It presents the standards-based RNDIS USB function; the emulated
receiver firmware must contain an RNDIS/USB-Ethernet driver for it to bind.
"""
from __future__ import annotations

import struct

from host_network import HostNetworkGateway
from usb_host import LANGID_STRING, VirtualDevice, VirtualModem, _endpoint_desc, _interface_desc, _string, _take


class VirtualRNDISAdapter(VirtualModem):
    """A standalone high-speed RNDIS device using the host's IPv4 routes.

    RNDIS data endpoints are 0x82 (IN) and 0x03 (OUT), with an interrupt
    response notification on 0x81. Host sockets are only opened for guest-
    initiated unicast TCP/UDP flows. See :mod:`host_network` for its NAT scope
    and limitations.
    """

    VID, PID = 0x1209, 0x0005
    MANUFACTURER = "AliSimulator"
    PRODUCT = "Virtual RNDIS Ethernet"
    SERIAL = "000000000005"
    FUNCTION = "Host network adapter"
    RNDIS_MAC = bytes.fromhex("02 41 4c 49 53 02")
    RNDIS_IN = 2
    RNDIS_OUT = 3
    NOTIFY_EP = 1
    AT_IN = {}
    AT_OUT = {}

    OID_GEN_SUPPORTED_LIST = 0x00010101
    OID_GEN_HARDWARE_STATUS = 0x00010102
    OID_GEN_MEDIA_SUPPORTED = 0x00010103
    OID_GEN_MEDIA_IN_USE = 0x00010104
    OID_GEN_MAXIMUM_LOOKAHEAD = 0x00010105
    OID_GEN_MAXIMUM_FRAME_SIZE = 0x00010106
    OID_GEN_LINK_SPEED = 0x00010107
    OID_GEN_TRANSMIT_BUFFER_SPACE = 0x00010108
    OID_GEN_RECEIVE_BUFFER_SPACE = 0x00010109
    OID_GEN_TRANSMIT_BLOCK_SIZE = 0x0001010A
    OID_GEN_RECEIVE_BLOCK_SIZE = 0x0001010B
    OID_GEN_VENDOR_ID = 0x0001010C
    OID_GEN_VENDOR_DESCRIPTION = 0x0001010D
    OID_GEN_CURRENT_PACKET_FILTER = 0x0001010E
    OID_GEN_CURRENT_LOOKAHEAD = 0x0001010F
    OID_GEN_DRIVER_VERSION = 0x00010110
    OID_GEN_MAXIMUM_TOTAL_SIZE = 0x00010111
    OID_GEN_PROTOCOL_OPTIONS = 0x00010112
    OID_GEN_MAC_OPTIONS = 0x00010113
    OID_GEN_MEDIA_CONNECT_STATUS = 0x00010114
    OID_GEN_VENDOR_DRIVER_VERSION = 0x00010116
    OID_GEN_PHYSICAL_MEDIUM = 0x00010202
    OID_802_3_PERMANENT_ADDRESS = 0x01010101
    OID_802_3_CURRENT_ADDRESS = 0x01010102
    OID_802_3_MULTICAST_LIST = 0x01010103
    OID_802_3_MAXIMUM_LIST_SIZE = 0x01010104
    OID_802_3_MAC_OPTIONS = 0x01010105

    PACKET_FILTER_DIRECTED = 0x00000001
    PACKET_FILTER_MULTICAST = 0x00000002
    PACKET_FILTER_ALL_MULTICAST = 0x00000004
    PACKET_FILTER_BROADCAST = 0x00000008
    PACKET_FILTER_PROMISCUOUS = 0x00000020

    def __init__(self, gateway=None, allow_loopback=False):
        iad = bytes([8, 0x0B, 0, 2, 0xE0, 0x01, 0x03, 4])
        control = _interface_desc(0, 1, 0xE0, 0x01, 0x03, 4)
        # CDC functional descriptors identify the RNDIS control/data interface
        # pair to generic CDC/RNDIS host stacks.
        functional = (bytes([5, 0x24, 0x00, 0x10, 0x01])       # Header, CDC 1.10
                      + bytes([5, 0x24, 0x01, 0x00, 1])       # Call Management -> data IF 1
                      + bytes([4, 0x24, 0x02, 0x00])         # Abstract Control Management
                      + bytes([5, 0x24, 0x06, 0, 1]))         # Union: master 0, slave 1
        notification = _endpoint_desc(0x81, 3, 8, 16)
        data = _interface_desc(1, 2, 0x0A, 0, 0, 0)
        ep_in = _endpoint_desc(0x80 | self.RNDIS_IN, 2, 512)
        ep_out = _endpoint_desc(self.RNDIS_OUT, 2, 512)
        body = iad + control + functional + notification + data + ep_in + ep_out
        total = 9 + len(body)
        device = bytes([18, 0x01, 0x00, 0x02, 0xEF, 0x02, 0x01, 64,
                        self.VID & 0xFF, self.VID >> 8, self.PID & 0xFF, self.PID >> 8,
                        0x00, 0x01, 1, 2, 3, 1])
        config = bytes([9, 0x02, total & 0xFF, total >> 8, 2, 1, 0, 0x80, 50]) + body
        strings = {0: LANGID_STRING, 1: _string(self.MANUFACTURER), 2: _string(self.PRODUCT),
                   3: _string(self.SERIAL), 4: _string(self.FUNCTION)}
        VirtualDevice.__init__(self, device, config, strings)
        self.qualifier = bytes([10, 0x06, 0x00, 0x02, 0xEF, 0x02, 0x01, 64, 1, 0])
        self.gateway = gateway if gateway is not None else HostNetworkGateway(allow_loopback=allow_loopback)
        self.rndis_answers = []
        self.rndis_in = []
        self.rndis_messages = []
        self.rndis_frames = []
        self.rndis_gather = b""
        self.rndis_ready = False
        self.rndis_filter = None
        self.multicast_list = b""
        self.notifications = []
        # The inherited VirtualModem.setup() sees this flag when configured.
        # This adapter has no AT ports or modem boot messages.
        self.boot_messages = False
        self.out = {}
        self.later = []
        self.closed = False

    def setup_data(self, packet, data):
        if (packet[0] == 0x21 and packet[1] == 0x00
                and (packet[4] | packet[5] << 8) == 0):       # SEND_ENCAPSULATED_COMMAND
            self._rndis_control(bytes(data))
            if self.rndis_answers:
                self.notifications.append(bytes([0xA1, 0x01, 0, 0, 0, 0, 0, 0]))
            return b""
        return VirtualDevice.setup(self, packet)

    def class_request(self, rtype, request, value, index, length):
        if rtype == 0xA1 and request == 0x01 and index == 0:   # GET_ENCAPSULATED_RESPONSE
            return self.rndis_answers.pop(0)[:length] if self.rndis_answers else b"\x00"
        return VirtualDevice.class_request(self, rtype, request, value, index, length)

    def _query_value(self, oid):
        supported = [self.OID_GEN_SUPPORTED_LIST, self.OID_GEN_HARDWARE_STATUS,
                     self.OID_GEN_MEDIA_SUPPORTED, self.OID_GEN_MEDIA_IN_USE,
                     self.OID_GEN_MAXIMUM_LOOKAHEAD, self.OID_GEN_MAXIMUM_FRAME_SIZE,
                     self.OID_GEN_LINK_SPEED, self.OID_GEN_TRANSMIT_BUFFER_SPACE,
                     self.OID_GEN_RECEIVE_BUFFER_SPACE, self.OID_GEN_TRANSMIT_BLOCK_SIZE,
                     self.OID_GEN_RECEIVE_BLOCK_SIZE, self.OID_GEN_VENDOR_ID,
                     self.OID_GEN_VENDOR_DESCRIPTION, self.OID_GEN_CURRENT_PACKET_FILTER,
                     self.OID_GEN_CURRENT_LOOKAHEAD, self.OID_GEN_DRIVER_VERSION,
                     self.OID_GEN_MAXIMUM_TOTAL_SIZE, self.OID_GEN_PROTOCOL_OPTIONS,
                     self.OID_GEN_MAC_OPTIONS, self.OID_GEN_MEDIA_CONNECT_STATUS,
                     self.OID_GEN_VENDOR_DRIVER_VERSION,
                     self.OID_GEN_PHYSICAL_MEDIUM, self.OID_802_3_PERMANENT_ADDRESS,
                     self.OID_802_3_CURRENT_ADDRESS, self.OID_802_3_MULTICAST_LIST,
                     self.OID_802_3_MAXIMUM_LIST_SIZE, self.OID_802_3_MAC_OPTIONS]
        if oid == self.OID_GEN_SUPPORTED_LIST:
            return b"".join(struct.pack("<I", v) for v in supported)
        if oid in (self.OID_802_3_PERMANENT_ADDRESS, self.OID_802_3_CURRENT_ADDRESS):
            return self.RNDIS_MAC
        if oid == self.OID_802_3_MULTICAST_LIST:
            return self.multicast_list
        if oid in (self.OID_GEN_VENDOR_DESCRIPTION,):
            return (self.MANUFACTURER + " " + self.PRODUCT).encode("ascii") + b"\x00"
        values = {
            self.OID_GEN_HARDWARE_STATUS: 0,          # ready
            self.OID_GEN_MEDIA_SUPPORTED: 0,           # 802.3 Ethernet
            self.OID_GEN_MEDIA_IN_USE: 0,
            self.OID_GEN_MAXIMUM_LOOKAHEAD: 1500,
            self.OID_GEN_MAXIMUM_FRAME_SIZE: 1500,
            self.OID_GEN_LINK_SPEED: 1000000,          # 100 Mbps in 100-bps units
            self.OID_GEN_TRANSMIT_BUFFER_SPACE: 65536,
            self.OID_GEN_RECEIVE_BUFFER_SPACE: 65536,
            self.OID_GEN_TRANSMIT_BLOCK_SIZE: 1514,
            self.OID_GEN_RECEIVE_BLOCK_SIZE: 1514,
            self.OID_GEN_VENDOR_ID: 0x00FFFFFF,
            self.OID_GEN_CURRENT_PACKET_FILTER: int(self.rndis_filter or 0),
            self.OID_GEN_CURRENT_LOOKAHEAD: 1500,
            self.OID_GEN_DRIVER_VERSION: 0x00010000,
            self.OID_GEN_MAXIMUM_TOTAL_SIZE: 1514,
            self.OID_GEN_PROTOCOL_OPTIONS: 0,
            self.OID_GEN_MAC_OPTIONS: 0,
            self.OID_GEN_MEDIA_CONNECT_STATUS: 0,       # connected
            self.OID_GEN_VENDOR_DRIVER_VERSION: 0x00010000,
            self.OID_GEN_PHYSICAL_MEDIUM: 0,             # unspecified
            self.OID_802_3_MAXIMUM_LIST_SIZE: 32,
            self.OID_802_3_MAC_OPTIONS: 0,
        }
        value = values.get(oid)
        return None if value is None else struct.pack("<I", value)

    def _rndis_control(self, message):
        if len(message) < 12:
            return
        kind, declared, request_id = struct.unpack_from("<III", message)
        if declared < 12 or declared > len(message):
            return
        self.rndis_messages.append(kind)
        if len(self.rndis_messages) > 2048:
            del self.rndis_messages[:-1024]
        if kind == 2:                                      # INITIALIZE
            self.rndis_ready = True
            response = struct.pack("<IIIIIIIIIIIII", 0x80000002, 52, request_id, 0,
                                   1, 0, 1, 0, 1, 1600, 0, 0, 0)
            self.rndis_answers.append(response)
        elif kind == 4 and len(message) >= 28:             # QUERY
            oid = struct.unpack_from("<I", message, 12)[0]
            info = self._query_value(oid)
            status = 0 if info is not None else 0xC00000BB  # NDIS_STATUS_NOT_SUPPORTED
            info = b"" if info is None else bytes(info)
            offset = 16 if info else 0                  # relative to RequestId at byte 8
            response = (struct.pack("<IIIIII", 0x80000004, 24 + len(info), request_id,
                                    status, len(info), offset) + info)
            self.rndis_answers.append(response)
        elif kind == 5 and len(message) >= 28:             # SET
            oid = struct.unpack_from("<I", message, 12)[0]
            size = struct.unpack_from("<I", message, 16)[0]
            offset = struct.unpack_from("<I", message, 20)[0]
            start = 8 + offset
            info = message[start:start + size] if start + size <= len(message) else b""
            status = 0
            if oid == self.OID_GEN_CURRENT_PACKET_FILTER and len(info) >= 4:
                self.rndis_filter = int.from_bytes(info[:4], "little")
            elif oid == self.OID_802_3_MULTICAST_LIST and size % 6 == 0 and len(info) == size:
                self.multicast_list = bytes(info)
            elif oid in (self.OID_GEN_CURRENT_LOOKAHEAD, self.OID_GEN_PROTOCOL_OPTIONS) and len(info) >= 4:
                pass                                      # accepted; this endpoint is always Ethernet-frame aware
            elif oid not in (self.OID_GEN_CURRENT_PACKET_FILTER, self.OID_802_3_MULTICAST_LIST):
                status = 0xC00000BB
            self.rndis_answers.append(struct.pack("<IIII", 0x80000005, 16, request_id, status))
        elif kind == 6:                                    # RESET
            self.rndis_filter = None
            self.multicast_list = b""
            self.rndis_ready = False
            self.rndis_in.clear()
            self.gateway.reset()
            self.rndis_answers.append(struct.pack("<IIII", 0x80000006, 16, 0, 0))
        elif kind == 8:                                    # KEEPALIVE
            self.rndis_answers.append(struct.pack("<IIII", 0x80000008, 16, request_id, 0))
        elif kind == 3:                                    # HALT: no response by specification
            self.rndis_ready = False

    def _queue_frame(self, frame):
        frame = bytes(frame)
        if len(frame) < 14:
            return
        message = struct.pack("<IIII", 1, 44 + len(frame), 36, len(frame)) + bytes(28) + frame
        self.rndis_in.append(message)
        if len(message) % 512 == 0:
            self.rndis_in.append(b"")
        if len(self.rndis_in) > 2048:
            del self.rndis_in[:-1024]

    def _network(self, frame):
        self.rndis_frames.append(bytes(frame))
        if len(self.rndis_frames) > 4096:
            del self.rndis_frames[:-2048]
        for response in self.gateway.handle_frame(frame):
            self._queue_frame(response)

    def network_frame(self, frame):
        """Inject an Ethernet frame from the virtual router to the guest (test/helper API)."""
        self._queue_frame(frame)

    def bulk_out(self, endpoint, data):
        if endpoint != self.RNDIS_OUT:
            return True
        if not self.rndis_ready:
            return True
        # RNDIS messages can span bulk packets; retain fragments until the
        # MessageLength field says the command/frame is complete.
        if not self.rndis_gather and len(data) == 1 and data == b"\x00":
            return True                         # harmless terminator after an exact-size OUT transfer
        gather = self.rndis_gather + bytes(data)
        if not gather:
            return True
        if len(gather) < 8:
            self.rndis_gather = gather
            return True
        message_len = int.from_bytes(gather[4:8], "little")
        if message_len < 8 or message_len > 1024 * 1024:
            self.rndis_gather = b""
            return True
        if len(gather) < message_len:
            self.rndis_gather = gather
            return True
        self.rndis_gather = b""
        if len(gather) >= 44 and int.from_bytes(gather[0:4], "little") == 1:
            data_offset = int.from_bytes(gather[8:12], "little")
            data_length = int.from_bytes(gather[12:16], "little")
            start = 8 + data_offset
            end = start + data_length
            if start >= 44 and end <= message_len:
                self._network(gather[start:end])
        elif int.from_bytes(gather[0:4], "little") == 0 and len(gather) == 1:
            # A few device-side RNDIS stacks append a terminating single zero
            # byte after an exact-packet-length transfer.
            return True
        return True

    def _accept_frame(self, frame):
        if self.rndis_filter is None:
            return True                       # allow early DHCP on simple RNDIS hosts
        filt = self.rndis_filter
        if filt & self.PACKET_FILTER_PROMISCUOUS:
            return True
        dst = bytes(frame[:6])
        if dst == self.RNDIS_MAC:
            return bool(filt & self.PACKET_FILTER_DIRECTED)
        if dst == b"\xff" * 6:
            return bool(filt & self.PACKET_FILTER_BROADCAST)
        if dst[0] & 1:
            return bool(filt & (self.PACKET_FILTER_MULTICAST | self.PACKET_FILTER_ALL_MULTICAST)
                        or dst in (self.multicast_list[i:i + 6] for i in range(0, len(self.multicast_list), 6)))
        return False

    def in_transfer(self, endpoint, count, maxp):
        if endpoint == self.NOTIFY_EP:
            if self.notifications:
                return self.notifications.pop(0)
            return None
        if endpoint != self.RNDIS_IN:
            return None
        for response in self.gateway.poll():
            self._queue_frame(response)
        while self.rndis_in:
            message = self.rndis_in[0]
            if not message:                         # a ZLP after an exact max-packet boundary
                self.rndis_in.pop(0)
                return b""
            # Filter against the complete queued RNDIS message before taking a
            # possibly short USB chunk from it.
            if len(message) >= 58 and int.from_bytes(message[:4], "little") == 1:
                data_offset = int.from_bytes(message[8:12], "little")
                data_length = int.from_bytes(message[12:16], "little")
                start = 8 + data_offset
                if start + data_length <= len(message) and not self._accept_frame(
                        message[start:start + data_length]):
                    self.rndis_in.pop(0)
                    if self.rndis_in and not self.rndis_in[0]:
                        self.rndis_in.pop(0)
                    continue
            return _take(self.rndis_in, count)
        return None

    def restart(self):
        self.configuration = 0
        self.rndis_answers.clear()
        self.rndis_in.clear()
        self.rndis_messages.clear()
        self.rndis_frames.clear()
        self.rndis_gather = b""
        self.rndis_ready = False
        self.rndis_filter = None
        self.multicast_list = b""
        self.notifications.clear()
        self.in_toggle.clear()
        self.out_toggle.clear()
        self.gateway.reset()

    def close(self):
        if not self.closed:
            self.closed = True
            self.gateway.close()

    def __del__(self):
        try:
            self.close()
        except Exception:
            pass
