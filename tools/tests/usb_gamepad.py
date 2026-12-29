#!/usr/bin/env python3
"""Virtual USB HID gamepad for the WindClone USB test (v0.1.732).

QEMU has no built-in USB gamepad device, so the QEMU scenario attaches a
`usb-redir` device whose chardev is served by this file. It speaks the
usbredir protocol as the *host* side (the side a real USB device hangs off)
and emulates one full-speed USB HID gamepad:

  * device descriptor  idVendor 0x1209 idProduct 0x0001, class per-interface;
  * one HID interface (class 3) with one interrupt IN endpoint (0x81,
    bInterval 10 ms, wMaxPacketSize 8);
  * HID report descriptor: 12 buttons (bits 0..11 of the first 2 bytes), a
    4-bit hat switch / POV (bits 12..15, null state = centered) then six
    8-bit axes X, Y, Z, Rx, Ry, Rz (bytes 2..7);
  * standard / class control requests (GET_DESCRIPTOR, SET_CONFIGURATION,
    SET_IDLE, GET_REPORT, SET_REPORT, ...);
  * interrupt IN reports pushed when the test changes the pad state.

The guest side is the WindClone UHCI host controller driver + USB HID driver
(`src/kernel/drivers/uhci.c`), which enumerates the device over real control
transfers and reads real 8-byte input reports from the interrupt endpoint.

Hotplug: `drop()` closes the current usbredir connection only (unplug); the
server keeps listening and QEMU's chardev is started with `reconnect=1`, so
QEMU connects again (plug) and the server sends hello + device_connect anew.

Used from tools/tests/test-pe-seh.py:

    from usb_gamepad import GamepadServer
    pad = GamepadServer("/tmp/wc-usbpad.sock")
    pad.start()
    ...
    pad.set_input([255, 0, 128, 130, 128, 128], 0x5)   # X Y Z Rx Ry Rz, buttons
    pad.set_input([128] * 6, 0x100, pov=2)               # hat switch East
    pad.drop()                                           # unplug, then replug
    ...
    pad.close()

The socket protocol matches QEMU's hw/usb/redirect.c and the usb-redir
specification (usb-redirection-protocol.txt): 12-byte headers (32-bit ids, no
64-bit-id capability) and only the `ep_info_max_packet_size` capability
negotiated.

SPDX-License-Identifier: MIT
"""
import os
import socket
import struct
import threading
import time

VERSION = "windclone-gamepad 1.1"

# Capability bit 4: the ep_info packet carries max_packet_size[32].
CAP_EP_INFO_MAX_PACKET_SIZE = 1 << 4

# Packet types (usb_redir_*).
T_HELLO = 0
T_DEVICE_CONNECT = 1
T_DEVICE_DISCONNECT = 2
T_RESET = 3
T_INTERFACE_INFO = 4
T_EP_INFO = 5
T_SET_CONFIGURATION = 6
T_GET_CONFIGURATION = 7
T_CONFIGURATION_STATUS = 8
T_SET_ALT_SETTING = 9
T_GET_ALT_SETTING = 10
T_ALT_SETTING_STATUS = 11
T_START_INTERRUPT_RECEIVING = 15
T_STOP_INTERRUPT_RECEIVING = 16
T_INTERRUPT_RECEIVING_STATUS = 17
T_CANCEL_DATA_PACKET = 21
T_DEVICE_DISCONNECT_ACK = 23
T_CONTROL_PACKET = 100
T_BULK_PACKET = 101
T_ISO_PACKET = 102
T_INTERRUPT_PACKET = 103

ST_SUCCESS = 0
ST_STALL = 4

EP_IN = 0x81
EP_MAX_PACKET = 8

# HID report descriptor: Game Pad, 12 buttons + 4 pad bits, six 8-bit axes.
REPORT_DESC = bytes([
    0x05, 0x01,              # Usage Page (Generic Desktop)
    0x09, 0x05,              # Usage (Game Pad)
    0xA1, 0x01,              # Collection (Application)
    0x05, 0x09,              #   Usage Page (Button)
    0x19, 0x01,              #   Usage Minimum (Button 1)
    0x29, 0x0C,              #   Usage Maximum (Button 12)
    0x15, 0x00,              #   Logical Minimum (0)
    0x25, 0x01,              #   Logical Maximum (1)
    0x75, 0x01,              #   Report Size (1)
    0x95, 0x0C,              #   Report Count (12)
    0x81, 0x02,              #   Input (Data, Variable, Absolute)
    0x05, 0x01,              #   Usage Page (Generic Desktop)
    0x09, 0x39,              #   Usage (Hat switch)
    0x15, 0x00,              #   Logical Minimum (0)
    0x25, 0x07,              #   Logical Maximum (7)
    0x35, 0x00,              #   Physical Minimum (0)
    0x46, 0x3B, 0x01,        #   Physical Maximum (315)
    0x65, 0x14,              #   Unit (Degrees)
    0x75, 0x04,              #   Report Size (4)
    0x95, 0x01,              #   Report Count (1)
    0x81, 0x42,              #   Input (Data, Var, Abs, Null State) -> bits 12..15
    0x05, 0x01,              #   Usage Page (Generic Desktop)
    0x09, 0x30,              #   Usage (X)
    0x09, 0x31,              #   Usage (Y)
    0x09, 0x32,              #   Usage (Z)
    0x09, 0x33,              #   Usage (Rx)
    0x09, 0x34,              #   Usage (Ry)
    0x09, 0x35,              #   Usage (Rz)
    0x15, 0x00,              #   Logical Minimum (0)
    0x26, 0xFF, 0x00,        #   Logical Maximum (255)
    0x75, 0x08,              #   Report Size (8)
    0x95, 0x06,              #   Report Count (6)
    0x81, 0x02,              #   Input (Data, Variable, Absolute)
    0xC0,                    # End Collection
])

# How a test drives the pad: six axes 0..255, a 12-bit button mask and the
# hat switch (POV): 0=N, 1=NE, 2=E, 3=SE, 4=S, 5=SW, 6=W, 7=NW, 8+ = centered.
AXIS_X, AXIS_Y, AXIS_Z, AXIS_RX, AXIS_RY, AXIS_RZ = range(6)
POV_CENTER = 8
POV_N, POV_NE, POV_E, POV_SE, POV_S, POV_SW, POV_W, POV_NW = range(8)


def _str_desc(text):
    data = text.encode("utf-16-le")
    return bytes([2 + len(data), 0x03]) + data


class GamepadServer:
    """usbredir host emulating one USB HID gamepad, with a small state API."""

    def __init__(self, path, log=print):
        self.path = path
        self.log = log
        self.sock = None
        self.conn = None
        self._wlock = threading.Lock()
        self._slock = threading.Lock()
        self._running = False
        self._thread = None
        self._rxbuf = bytearray()
        self._int_id = 0
        self._started_ep = None
        self._config = 0
        self._last_sent = None
        self._axes = [128] * 6
        self._buttons = 0
        self._pov = POV_CENTER
        self._connected = False

    # ----- descriptor helpers -------------------------------------------
    def _device_desc(self):
        return bytes([
            18, 0x01,            # bLength, DEVICE
            0x10, 0x01,          # bcdUSB 1.10
            0x00, 0x00, 0x00,    # class / subclass / protocol (per interface)
            64,                  # bMaxPacketSize0
            0x09, 0x12,          # idVendor  0x1209
            0x01, 0x00,          # idProduct 0x0001
            0x00, 0x01,          # bcdDevice 1.00
            1, 2, 0,             # iManufacturer, iProduct, iSerial
            1,                   # bNumConfigurations
        ])

    def _config_desc(self):
        total = 9 + 9 + 9 + 7
        return bytes([
            9, 0x02,             # CONFIGURATION
            total & 0xFF, total >> 8,
            1,                   # bNumInterfaces
            1,                   # bConfigurationValue
            0,                   # iConfiguration
            0x80,                # bmAttributes (bus powered)
            50,                  # bMaxPower 100 mA
            # interface 0: HID
            9, 0x04, 0, 0, 1,
            3, 0, 0,             # class HID
            0,
            # HID descriptor
            9, 0x21,
            0x11, 0x01,          # bcdHID 1.11
            0,                   # bCountryCode
            1,                   # bNumDescriptors
            0x22, len(REPORT_DESC) & 0xFF, len(REPORT_DESC) >> 8,
            # endpoint 0x81: interrupt IN
            7, 0x05, EP_IN,
            0x03,                # interrupt
            EP_MAX_PACKET & 0xFF, EP_MAX_PACKET >> 8,
            10,                  # bInterval 10 ms
        ])

    def _string_desc(self, idx):
        if idx == 1:
            return _str_desc("WindClone")
        if idx == 2:
            return _str_desc("USB HID Gamepad")
        return None

    # ----- state driven by the test -------------------------------------
    def set_input(self, axes, buttons=0, pov=POV_CENTER):
        """Set the six axes (0..255), the 12-button mask and the hat switch
        (0..7 = N..NW, None or 8..15 = centered), send a report."""
        with self._slock:
            self._axes = [max(0, min(255, int(a))) for a in axes[:6]]
            while len(self._axes) < 6:
                self._axes.append(128)
            self._buttons = int(buttons) & 0xFFF
            if pov is None:
                self._pov = POV_CENTER
            else:
                p = int(pov) & 0xF
                self._pov = p if p <= 7 else POV_CENTER
        self._push_report()

    def report_bytes(self):
        with self._slock:
            b = (self._buttons & 0xFFF) | ((self._pov & 0xF) << 12)
            return struct.pack("<H6B", b, *self._axes)

    def get_input(self):
        with self._slock:
            return list(self._axes), self._buttons, self._pov

    def drop(self):
        """Close the current usbredir connection only (unplug). The listening
        socket stays open so QEMU's chardev (reconnect=1) connects again."""
        with self._wlock:
            conn = self.conn
            self.conn = None
        if conn is None:
            return
        try:
            conn.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            conn.close()
        except OSError:
            pass

    # ----- socket plumbing ------------------------------------------------
    def start(self):
        try:
            os.unlink(self.path)
        except FileNotFoundError:
            pass
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.bind(self.path)
        self.sock.listen(1)
        self._running = True
        self._thread = threading.Thread(target=self._accept_loop, daemon=True)
        self._thread.start()
        return self

    def close(self):
        self._running = False
        for s in (self.conn, self.sock):
            try:
                if s is not None:
                    s.close()
            except OSError:
                pass
        self.conn = None
        self.sock = None
        try:
            os.unlink(self.path)
        except OSError:
            pass

    def _accept_loop(self):
        while self._running:
            try:
                conn, _ = self.sock.accept()
            except OSError:
                return
            self.conn = conn
            self._connected = True
            self._rxbuf = bytearray()
            self._started_ep = None
            self._last_sent = None
            self._config = 0
            self._int_id = 0
            self.log("usbpad: qemu connected")
            try:
                # hello packets always use the 32-bit id header.
                self._send(T_HELLO, 0, VERSION.encode() + b"\0" * (64 - len(VERSION))
                           + struct.pack("<I", CAP_EP_INFO_MAX_PACKET_SIZE))
                self._read_loop(conn)
            except OSError:
                pass
            finally:
                self._connected = False
                try:
                    conn.close()
                except OSError:
                    pass
                self.log("usbpad: qemu disconnected")

    def _send(self, ptype, pid, payload=b""):
        data = struct.pack("<III", ptype, len(payload), pid & 0xFFFFFFFF) + payload
        with self._wlock:
            conn = self.conn
            if conn is not None:
                conn.sendall(data)

    def _read_loop(self, conn):
        while self._running:
            chunk = conn.recv(65536)
            if not chunk:
                return
            self._rxbuf += chunk
            while len(self._rxbuf) >= 12:
                ptype, plen, pid = struct.unpack_from("<III", self._rxbuf, 0)
                if len(self._rxbuf) < 12 + plen:
                    break
                payload = bytes(self._rxbuf[12:12 + plen])
                del self._rxbuf[:12 + plen]
                self._dispatch(ptype, pid, payload)

    # ----- usbredir host side --------------------------------------------
    def _send_info(self, connect=True):
        # ep_info: type[32], interval[32], interface[32], max_packet_size[32]
        types = [255] * 32
        intervals = [0] * 32
        ifaces = [0] * 32
        maxpkt = [0] * 32
        types[0] = 0       # EP0 OUT: control
        types[16] = 0      # EP0 IN: control
        types[17] = 3      # EP1 IN: interrupt
        intervals[17] = 10
        maxpkt[17] = EP_MAX_PACKET
        ep = bytes(types) + bytes(intervals) + bytes(ifaces) + \
            b"".join(struct.pack("<H", m) for m in maxpkt)
        self._send(T_EP_INFO, 0, ep)
        # interface_info: one HID interface (class 3)
        icount = struct.pack("<I", 1)
        names = bytearray(32)
        classes = bytearray(32)
        sub = bytearray(32)
        proto = bytearray(32)
        classes[0] = 3
        self._send(T_INTERFACE_INFO, 0, icount + bytes(names) + bytes(classes)
                   + bytes(sub) + bytes(proto))
        if connect:
            # device_connect without the connect_device_version capability:
            # speed, class, subclass, protocol, vid, pid (little endian).
            payload = struct.pack("<BBBBHH", 1, 0, 0, 0, 0x1209, 0x0001)
            self._send(T_DEVICE_CONNECT, 0, payload)
            self.log("usbpad: device connected 1209:0001 (HID Gamepad)")

    def _configuration_status(self, pid, status=ST_SUCCESS):
        self._send(T_CONFIGURATION_STATUS, pid,
                   struct.pack("<BB", status, self._config))

    def _handle_control(self, pid, payload):
        # Control packet header: 10 bytes (endpoint, request, requesttype,
        # status, value, index, length); the data stage follows.
        if len(payload) < 10:
            return
        (endpoint, request, rtype, _status, value, index, length) = \
            struct.unpack_from("<BBBBHHH", payload, 0)
        data = payload[10:]
        out = b""
        status = ST_SUCCESS
        if request == 6 and (rtype & 0x80):        # GET_DESCRIPTOR
            dtype = (value >> 8) & 0xFF
            didx = value & 0xFF
            if dtype == 1:
                out = self._device_desc()
            elif dtype == 2:
                out = self._config_desc()
            elif dtype == 3:
                out = self._string_desc(didx)
            elif dtype == 0x21:
                out = self._config_desc()[18:27]  # HID descriptor
            elif dtype == 0x22:
                out = REPORT_DESC
            else:
                status = ST_STALL
            if status == ST_SUCCESS:
                out = out[:max(0, length)] if length else out
        elif request == 0 and (rtype & 0x80):      # GET_STATUS
            out = b"\x00\x00"
        elif request == 0x0A and (rtype & 0xE0) == 0x20:   # HID SET_IDLE
            out = b""
        elif request == 0x0B and (rtype & 0xE0) == 0x20:   # HID SET_PROTOCOL
            out = b""
        elif request == 0x01 and (rtype & 0xE0) == 0x20:   # HID GET_REPORT
            out = self.report_bytes()
        elif request == 0x09 and (rtype & 0xE0) == 0x20:   # HID SET_REPORT
            if len(data) >= 8:
                b, x, y, z, rx, ry, rz = struct.unpack_from("<H6B", data, 0)
                self.set_input([x, y, z, rx, ry, rz], b)
            out = b""
        else:
            status = ST_STALL
        self.log("usbpad: ctrl type=0x%02x req=0x%02x val=0x%04x len=%d -> %s %d"
                 % (rtype, request, value, length,
                    "stall" if status else "ok", len(out)))
        hdr = struct.pack("<BBBBHHH", endpoint, request, rtype, status,
                          value, index, len(out))
        self._send(T_CONTROL_PACKET, pid, hdr + (out if (rtype & 0x80) else b""))

    def _dispatch(self, ptype, pid, payload):
        if ptype == T_HELLO:
            ver = payload[:64].split(b"\0")[0].decode("ascii", "replace")
            self.log("usbpad: hello from qemu '%s'" % ver)
            self._send_info(connect=True)
        elif ptype == T_SET_CONFIGURATION:
            self._config = payload[0] if payload else 0
            self._send_info(connect=False)
            self._configuration_status(pid)
            self.log("usbpad: set configuration %d" % self._config)
        elif ptype == T_GET_CONFIGURATION:
            self._configuration_status(pid)
        elif ptype == T_SET_ALT_SETTING:
            iface = payload[0] if len(payload) > 0 else 0
            alt = payload[1] if len(payload) > 1 else 0
            self._send(T_ALT_SETTING_STATUS, pid,
                       struct.pack("<BBB", ST_SUCCESS, iface, alt))
        elif ptype == T_GET_ALT_SETTING:
            iface = payload[0] if payload else 0
            self._send(T_ALT_SETTING_STATUS, pid,
                       struct.pack("<BBB", ST_SUCCESS, iface, 0))
        elif ptype == T_START_INTERRUPT_RECEIVING:
            ep = payload[0] if payload else EP_IN
            self._started_ep = ep
            self._last_sent = None
            self._send(T_INTERRUPT_RECEIVING_STATUS, 0,
                       struct.pack("<BB", ST_SUCCESS, ep))
            self.log("usbpad: interrupt receiving started ep=0x%02x" % ep)
            self._push_report(force=True)
        elif ptype == T_STOP_INTERRUPT_RECEIVING:
            ep = payload[0] if payload else EP_IN
            self._started_ep = None
            self._send(T_INTERRUPT_RECEIVING_STATUS, 0,
                       struct.pack("<BB", ST_SUCCESS, ep))
        elif ptype == T_CONTROL_PACKET:
            self._handle_control(pid, payload)
        elif ptype == T_RESET:
            self._config = 0
            self._started_ep = None
        elif ptype == T_CANCEL_DATA_PACKET:
            pass
        elif ptype in (T_INTERRUPT_PACKET, T_BULK_PACKET, T_ISO_PACKET):
            pass
        elif ptype == T_DEVICE_DISCONNECT_ACK:
            pass
        else:
            self.log("usbpad: unhandled packet type %d len %d" %
                     (ptype, len(payload)))

    def _push_report(self, force=False):
        if not self._connected or self._started_ep is None:
            return
        rep = self.report_bytes()
        with self._slock:
            if not force and rep == self._last_sent:
                return
            self._last_sent = rep
        self._int_id = (self._int_id + 1) & 0xFFFFFFFF
        hdr = struct.pack("<BBH", EP_IN, 0, len(rep))
        try:
            self._send(T_INTERRUPT_PACKET, self._int_id, hdr + rep)
        except OSError:
            pass


def main():
    import sys
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/wc-usbpad.sock"
    srv = GamepadServer(path).start()
    print("usbpad: listening on %s; type 'x y z rx ry rz buttons [pov]' or 'quit'"
          % path, flush=True)
    try:
        for line in sys.stdin:
            line = line.strip()
            if not line:
                continue
            if line in ("quit", "exit"):
                break
            parts = line.split()
            if len(parts) >= 6:
                btns = int(parts[6], 0) if len(parts) > 6 else 0
                pov = int(parts[7], 0) if len(parts) > 7 else POV_CENTER
                srv.set_input([int(p, 0) for p in parts[:6]], btns, pov)
    finally:
        srv.close()


if __name__ == "__main__":
    main()
