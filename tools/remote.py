#!/usr/bin/env python3
"""Talk to a running WSJT-W the way Logbook Magic does. See PROTOCOL.md.

  tools/remote.py                         print what comes in, until Ctrl-C
  tools/remote.py SetBand 20m             send one message and print the answer
  tools/remote.py StartCQ 120 --allow-transmit --keep-alive --seconds 130
  tools/remote.py --list                  every message and its fields

It takes the place of the UDP server, so nothing else can be using the port.
Messages that can start transmitting are refused without --allow-transmit.
"""
import argparse
import random
import socket
import struct
import sys
import time

MAGIC = 0xADBCCBDA
NO_CHANGE = 0xFFFFFFFF

# name: (type, fields). Added messages (1100 and up) also carry a request number.
SEND = {
    "GetCapabilities": (1100, []),
    "SetFrequency": (1101, [("hz", "u64")]),
    "SetBand": (1102, [("band", "utf8")]),
    "SetMode": (1103, [("mode", "utf8"), ("submode", "utf8", "")]),
    "SetSlot": (1104, [("transmit_first", "bool")]),
    "SetCQMessage": (1105, [("text", "utf8")]),
    "StartCQ": (1106, [("seconds", "u32")]),
    "SetTxEnabled": (1107, [("on", "bool"), ("seconds", "u32", "0")]),
    "SelectTxMessage": (1108, [("number", "u8")]),
    "SetOffsets": (1109, [("rx", "u32"), ("tx", "u32")]),
    "KeepAlive": (1110, []),
    "Reply": (4, [("ms_since_midnight", "u32"), ("snr", "i32"), ("dt", "f64"), ("df", "u32"),
                  ("mode", "utf8"), ("message", "utf8"), ("low_confidence", "bool", "off"),
                  ("modifiers", "u8", "0")]),
    "HaltTx": (8, [("auto_tx_only", "bool", "off")]),
    "FreeText": (9, [("text", "utf8"), ("send", "bool", "off")]),
    "SwitchConfiguration": (14, [("name", "utf8")]),
    "Configure": (15, [("mode", "utf8", ""), ("tolerance", "u32", "-"), ("submode", "utf8", ""),
                       ("fast", "bool", "off"), ("period", "u32", "-"), ("rx_offset", "u32", "-"),
                       ("dx_call", "utf8", ""), ("dx_grid", "utf8", ""), ("generate", "bool", "off")]),
}
NAMES = {number: name for name, (number, _) in SEND.items()}

RECEIVE = {
    0: ("Heartbeat", [("schema", "u32"), ("version", "utf8"), ("revision", "utf8")]),
    1: ("Status", None), 2: ("Decode", None), 3: ("Clear", None), 5: ("QSOLogged", None),
    6: ("Close", None), 10: ("WSPRDecode", None), 12: ("LoggedADIF", None),
    1000: ("Capabilities", [("protocol", "u32"), ("app", "utf8"), ("version", "utf8"), ("accepting", "bool"),
                            ("longest_limit", "u32"), ("keepalive_timeout", "u32"), ("commands", "list")]),
    1001: ("Result", [("request", "u32"), ("command", "u32"), ("outcome", "u8"), ("code", "utf8"),
                      ("reason", "utf8")]),
    1002: ("ControlState", [("accepting", "bool"), ("online", "bool"), ("monitoring", "bool"), ("dial_hz", "u64"),
                            ("band", "utf8"), ("mode", "utf8"), ("submode", "utf8"), ("tx_first", "bool"),
                            ("cq_running", "bool"), ("tx_enabled", "bool"), ("transmitting", "bool"),
                            ("tx_message", "u8"), ("cq_message", "utf8"), ("rx_offset", "u32"),
                            ("tx_offset", "u32"), ("permission_left", "u32"), ("last_stop", "utf8")]),
}
OUTCOMES = {0: "done", 1: "refused", 2: "failed", 3: "timed out"}
NUMBERS = {"u8": ">B", "u32": ">I", "i32": ">i", "u64": ">Q", "f64": ">d"}


def pack(kind, text):
    if kind == "utf8":
        data = text.encode()
        return struct.pack(">I", len(data)) + data
    if kind == "bool":
        if text.lower() not in ("on", "off", "true", "false", "1", "0"):
            raise ValueError(f"{text!r} is not on or off")
        return struct.pack(">B", text.lower() in ("on", "true", "1"))
    if kind == "u32" and text == "-":
        return struct.pack(">I", NO_CHANGE)
    return struct.pack(NUMBERS[kind], float(text) if kind == "f64" else int(text))


class Reader:
    def __init__(self, data):
        self.data, self.at = data, 0

    def take(self, kind):
        if kind == "utf8":
            size = self.take("u32")
            if size == NO_CHANGE:       # a null string
                return ""
            if self.at + size > len(self.data):
                raise ValueError("string runs past the end")
            self.at += size
            return self.data[self.at - size:self.at].decode("utf8", "replace")
        if kind == "bool":
            return bool(self.take("u8"))
        if kind == "list":
            return [self.take("u32") for _ in range(self.take("u32"))]
        (value,) = struct.unpack_from(NUMBERS[kind], self.data, self.at)
        self.at += struct.calcsize(NUMBERS[kind])
        return value


def decode(data):
    """Returns (type, id, fields), or None if it isn't a WSJT-X message."""
    try:
        r = Reader(data)
        if r.take("u32") != MAGIC:
            return None
        r.take("u32")
        kind, ident = r.take("u32"), r.take("utf8")
        layout = RECEIVE.get(kind, (None, None))[1]
        return kind, ident, {f[0]: r.take(f[1]) for f in layout or []}
    except (struct.error, ValueError):
        return None


def encode(name, ident, values, request):
    number, layout = SEND[name]
    needed = sum(len(f) == 2 for f in layout)
    if not needed <= len(values) <= len(layout):
        raise ValueError(f"{name} takes: {describe(layout) or 'nothing'}")
    body = struct.pack(">I", request) if number >= 1100 else b""
    for i, field in enumerate(layout):
        body += pack(field[1], values[i] if i < len(values) else field[2])
    return struct.pack(">III", MAGIC, 3, number) + pack("utf8", ident) + body


def can_transmit(name, data):
    return (name in ("StartCQ", "Reply")
            or name == "SetTxEnabled" and data[-5] != 0
            or name == "FreeText" and data[-1] != 0)


def describe(layout):
    return " ".join(f"<{f[0]}>" if len(f) == 2 else f"[{f[0]}]" for f in layout)


def show(kind, ident, fields, before):
    name = RECEIVE.get(kind, (f"type {kind}",))[0]
    shown = dict(fields)
    if kind == 1001:
        shown["command"] = NAMES.get(fields["command"], fields["command"])
        shown["outcome"] = OUTCOMES.get(fields["outcome"], fields["outcome"])
    if kind == 1000:
        shown["commands"] = [NAMES.get(c, c) for c in fields["commands"]]
    if kind == 1002:
        old = before.get(ident)
        before[ident] = fields
        if old == fields:
            shown = {"(no change)": ""}
        elif old:
            shown = {k: v for k, v in fields.items() if old[k] != v}
    text = "  ".join(f"{k}={v!r}" if v != "" or k != "(no change)" else k for k, v in shown.items())
    print(f"{time.strftime('%H:%M:%S')}  {ident}  {name}  {text}".rstrip(), flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("message", nargs="?", help="the message to send")
    p.add_argument("values", nargs="*", help="its fields, in order")
    p.add_argument("--port", type=int, default=2240)
    p.add_argument("--id", help="which copy to talk to, if several are running, e.g. 'WSJT-W - dev'")
    p.add_argument("--seconds", type=float, help="how long to listen")
    p.add_argument("--repeat", type=int, default=1, help="send the same bytes this many times")
    p.add_argument("--request", type=int, default=random.randrange(1, 2**31), help="the request number")
    p.add_argument("--stock", action="store_true", help="print the stock messages too")
    p.add_argument("--allow-transmit", action="store_true", help="allow messages that can key the radio")
    p.add_argument("--keep-alive", action="store_true", help="also send KeepAlive every 5 seconds while listening")
    p.add_argument("--list", action="store_true", help="list the messages")
    a = p.parse_args()

    if a.list:
        for name, (number, layout) in SEND.items():
            print(f"{number:5}  {name} {describe(layout)}".rstrip())
        return 0
    if a.message:
        if a.message not in SEND:
            p.error(f"unknown message {a.message}, see --list")
        try:
            sample = encode(a.message, "", a.values, a.request)
        except (ValueError, struct.error) as e:
            p.error(str(e))
        if can_transmit(a.message, sample) and not a.allow_transmit:
            p.error(f"{a.message} can key the radio. Add --allow-transmit if that is all right")

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.bind(("127.0.0.1", a.port))
    except OSError as e:
        sys.exit(f"Can't listen on port {a.port}: {e.strerror}. Is another program using it?")
    sock.settimeout(0.2)
    if a.message or a.seconds is None:
        print(f"Listening on port {a.port}. WSJT-W calls in every 15 seconds.", file=sys.stderr, flush=True)

    end = time.monotonic() + a.seconds if a.seconds else None
    if a.message and not end:
        end = time.monotonic() + 20     # longer than a heartbeat
    sent, answers, before, next_alive = False, 0, {}, 0
    try:
        while end is None or time.monotonic() < end:
            if a.keep_alive and sent and time.monotonic() >= next_alive:
                next_alive = time.monotonic() + 5
                sock.sendto(encode("KeepAlive", to[0], [], random.randrange(1, 2**31)), to[1])
            try:
                data, sender = sock.recvfrom(65535)
            except socket.timeout:
                continue
            got = decode(data)
            if not got:
                continue
            kind, ident, fields = got
            if a.id and ident != a.id:
                continue
            if (kind >= 1000 or a.stock) and not (kind == 1001 and fields["command"] == 1110 and a.message != "KeepAlive"):
                show(kind, ident, fields, before)
            if a.message and not sent:
                packet = encode(a.message, ident, a.values, a.request)
                for _ in range(a.repeat):
                    sock.sendto(packet, sender)
                print(f"{time.strftime('%H:%M:%S')}  sent {a.message} to {ident}"
                      + (f", request {a.request}" if SEND[a.message][0] >= 1100 else ""), flush=True)
                sent, to = True, (ident, sender)
                if not a.seconds:
                    end = time.monotonic() + 12     # longer than a halt and a radio timeout
            if kind == 1001 and sent and fields["request"] == a.request:
                answers += 1
                if answers == a.repeat and not a.seconds:
                    return 0 if fields["outcome"] == 0 else 1
    except KeyboardInterrupt:
        return 0
    if a.message and not sent:
        sys.exit("Nothing heard. Is WSJT-W running, and sending to this port?")
    if a.message and SEND[a.message][0] >= 1100 and not answers:
        sys.exit("No result. Is \"Accept UDP requests\" on?")
    return 0


if __name__ == "__main__":
    sys.exit(main())
