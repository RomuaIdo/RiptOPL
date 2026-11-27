#!/usr/bin/env python3
"""Run, on a PC, what RiptOPL's USB pad drivers do with an Xbox 360 style (XInput) pad on the PS2, step by step.

It follows modules/pademu/ds34usb.c (games) and modules/ds34usb/iop/ds34usb.c (menu), which do the same bring-up:
  1. usbd: device descriptor, then the configuration descriptor (wTotalLength bytes)
  2. usb_probe / usb_is_xinput: the descriptor right after the configuration descriptor is the interface; it is taken
     when it is an interface with endpoints and class/subclass/protocol FF/5D/01
  3. usb_connect: the first endpoint descriptor, then bNumEndpoints of them walked by bLength; the interrupt IN and OUT
  4. xinput_str_next: the string descriptors 0300 (wIndex 0), 0302, 0301, 0303 (wIndex 0409), 64 bytes each
  5. SET_CONFIGURATION
  6. xinput_start: the player LED (01 03 02) on the OUT endpoint, then the vendor request C1 01 0100 (20 bytes)
  7. reports: each one decoded by translate_pad_xinput itself (include/ds34common.h, compiled here with the host cc)
  8. --rumble: the rumble packet the drivers send (00 08 00 <big> <small> 00 00 00)

The PC is not a PS2: Linux has already enumerated the device its own way. For the closest start, unload xpad BEFORE
plugging the receiver in, so nothing has talked to it:

    sudo modprobe -r xpad          # then plug the receiver in, controller on
    sudo python3 tools/pc/xinput_probe.py --rumble
    sudo modprobe xpad             # afterwards

Needs pyusb (pip install pyusb), libusb and a C compiler. Default device: 8BitDo Ultimate C 2.4G (2DC8:3106).
Exit status 0 when the pad was taken and at least one input report was decoded.
"""
import argparse
import ctypes
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

try:
    import usb.core
    import usb.util
except ImportError:
    sys.exit("pyusb is missing: pip install pyusb")

ROOT = Path(__file__).resolve().parents[2]
LED = bytes([0x01, 0x03, 0x02])
STR_REQ = (0x0300, 0x0302, 0x0301, 0x0303)
DS2_NAMES = ("SELECT", "L3", "R3", "START", "UP", "RIGHT", "DOWN", "LEFT",
             "L2", "R2", "L1", "R1", "TRIANGLE", "CIRCLE", "CROSS", "SQUARE")
KNOWN = {(0x054C, 0x0268): "DS3", (0x054C, 0x05C4): "DS4", (0x054C, 0x09CC): "DS4", (0x2563, 0x0575): "ShanWan",
         (0x12BA, 0x0100): "Guitar Hero", (0x12BA, 0x0200): "Rock Band"}


def hexs(b):
    return " ".join("%02x" % x for x in b)


def say(tag, msg):
    print("[%s] %s" % (tag, msg), flush=True)


def load_translator():
    """translate_pad_xinput from include/ds34common.h, built as a host shared library."""
    tmp = Path(tempfile.mkdtemp(prefix="xinput-probe-"))
    src = tmp / "xin.c"
    src.write_text('#include "ds34common.h"\n'
                   'int xin(const uint8_t *in, uint8_t *out) { return translate_pad_xinput(in, (struct ds2report *)out); }\n'
                   'int ds2size(void) { return sizeof(struct ds2report); }\n')
    lib = tmp / "xin.so"
    cc = os.environ.get("CC", "cc")
    subprocess.run([cc, "-shared", "-fPIC", "-O1", "-I" + str(ROOT / "include"), str(src), "-o", str(lib)], check=True)
    so = ctypes.CDLL(str(lib))
    so.xin.argtypes = (ctypes.c_char_p, ctypes.c_char_p)
    assert so.ds2size() == 18
    return so


def decode(so, packet):
    buf = bytes(packet[:64]).ljust(64, b"\0")
    out = ctypes.create_string_buffer(18)
    guide = so.xin(buf, out)
    if guide < 0:
        return None
    d = out.raw
    word = d[0] | d[1] << 8
    held = [DS2_NAMES[i] for i in range(16) if not word & (1 << i)]
    if guide:
        held.append("GUIDE(PS)")
    return ("%-40s LX %3d LY %3d RX %3d RY %3d  L2 %3d R2 %3d"
            % (" ".join(held) or "-", d[4], d[5], d[2], d[3], d[16], d[17]))


def ctrl_get_desc(dev, value, index, length):
    return bytes(dev.ctrl_transfer(0x80, 6, value, index, length, timeout=1000))


def walk(blob):
    out, i = [], 0
    while i + 2 <= len(blob) and blob[i] >= 2:
        out.append((i, blob[i:i + blob[i]]))
        i += blob[i]
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--vid", type=lambda s: int(s, 16), default=0x2DC8)
    ap.add_argument("--pid", type=lambda s: int(s, 16), default=0x3106)
    ap.add_argument("--seconds", type=int, default=15, help="how long to read reports (default 15)")
    ap.add_argument("--rumble", action="store_true", help="afterwards, send the rumble packets the drivers send")
    args = ap.parse_args()

    so = load_translator()
    dev = usb.core.find(idVendor=args.vid, idProduct=args.pid)
    if dev is None:
        idle = usb.core.find(idVendor=0x2DC8, idProduct=0x3016)
        sys.exit("%04X:%04X not found%s" % (args.vid, args.pid,
                 " (the receiver is in IDLE mode, 2DC8:3016: turn the controller on)" if idle is not None else ""))
    for i in range(8):
        try:
            if dev.is_kernel_driver_active(i):
                dev.detach_kernel_driver(i)
                say("0 host", "detached the kernel driver from interface %d (xpad): it had already set the pad up" % i)
        except (usb.core.USBError, NotImplementedError):
            pass

    # 1. usbd
    d = ctrl_get_desc(dev, 0x0100, 0, 18)
    vid, pid = d[8] | d[9] << 8, d[10] | d[11] << 8
    say("1 usbd", "device %04X:%04X class %02X/%02X/%02X ep0 %d" % (vid, pid, d[4], d[5], d[6], d[7]))
    head = ctrl_get_desc(dev, 0x0200, 0, 4)
    cfg = ctrl_get_desc(dev, 0x0200, 0, head[2] | head[3] << 8)
    for off, raw in walk(cfg):
        say("1 usbd", "  +%3d type %02X: %s" % (off, raw[1], hexs(raw)))

    # 2. usb_probe
    if (vid, pid) in KNOWN:
        sys.exit("[2 usb_probe] %04X:%04X is taken as %s before the XInput check: not this path" % (vid, pid, KNOWN[(vid, pid)]))
    intf = cfg[cfg[0]:cfg[0] + 9]
    xin = len(intf) == 9 and intf[1] == 4 and intf[4] > 0 and (intf[5], intf[6], intf[7]) == (0xFF, 0x5D, 0x01)
    say("2 usb_probe", "interface: type %02X class %02X/%02X/%02X, %d endpoints -> %s"
        % (intf[1], intf[5], intf[6], intf[7], intf[4], "XINPUT, taken" if xin else "not XInput"))
    if not xin:
        return 1

    # 3. usb_connect
    first = next((off for off, raw in walk(cfg) if raw[1] == 5), None)
    ep_in = ep_out = None
    i = first
    for n in range(intf[4]):  # do { ... } while (epCount--) with epCount = bNumEndpoints - 1
        raw = cfg[i:i + cfg[i]]
        if raw[1] == 5 and raw[3] == 3:  # interrupt endpoint
            if raw[2] & 0x80 and ep_in is None:
                ep_in = raw[2]
            elif not raw[2] & 0x80 and ep_out is None:
                ep_out = raw[2]
        i += raw[0]
    say("3 usb_connect", "interrupt IN %s, OUT %s" % ("%02X" % ep_in if ep_in else "none", "%02X" % ep_out if ep_out else "none"))
    if ep_in is None or ep_out is None:
        say("3 usb_connect", "!! XINPUT needs both: connect releases the pad")
        return 1

    # 4. strings, as xinput_str_next (a refused one is skipped)
    for k, value in enumerate(STR_REQ):
        try:
            s = ctrl_get_desc(dev, value, 0x0409 if k else 0, 64)
            text = s[2:].decode("utf-16-le", "replace") if k else hexs(s)
            say("4 strings", "%04X: %d bytes %s" % (value, len(s), text))
        except usb.core.USBError as e:
            say("4 strings", "%04X: refused (%s), skipped" % (value, e))

    # 5. SET_CONFIGURATION
    t = time.monotonic()
    dev.ctrl_transfer(0x00, 9, cfg[5], 0, None, timeout=2000)
    say("5 set-config", "configuration %d answered in %.0f ms" % (cfg[5], (time.monotonic() - t) * 1000))
    usb.util.claim_interface(dev, intf[2])

    # 6. xinput_start
    dev.write(ep_out, LED, timeout=500)
    say("6 start", "LED %s sent on %02X" % (hexs(LED), ep_out))
    try:
        v = bytes(dev.ctrl_transfer(0xC1, 0x01, 0x0100, 0, 20, timeout=1000))
        say("6 start", "vendor request C1 01 0100: %d bytes %s" % (len(v), hexs(v)))
    except usb.core.USBError as e:
        say("6 start", "vendor request C1 01 0100: %s (the drivers do not wait for its answer)" % e)

    # 7. reports
    say("7 reports", "reading %02X for %ds: PRESS EVERY BUTTON, BOTH TRIGGERS, MOVE BOTH STICKS" % (ep_in, args.seconds))
    end, inputs, skipped, seen = time.monotonic() + args.seconds, 0, 0, set()
    while time.monotonic() < end:
        try:
            p = bytes(dev.read(ep_in, 64, timeout=200))
        except usb.core.USBTimeoutError:
            continue  # nothing changed: the drivers keep the last state
        text = decode(so, p)
        if text is None:
            skipped += 1
            say("7 reports", "not input, dropped: %s" % hexs(p))
            continue
        inputs += 1
        seen.update(w for w in text.split("LX")[0].split() if w != "-")
        say("7 reports", "%s | %s" % (hexs(p[:14]), text))
    say("7 reports", "%d input reports decoded, %d other packets dropped" % (inputs, skipped))
    missing = [n for n in DS2_NAMES if n not in seen]
    say("7 reports", "DS2 buttons seen: %s" % (" ".join(sorted(seen)) or "none"))
    if missing:
        say("7 reports", "not pressed during the test: %s" % " ".join(missing))

    # 8. rumble
    if args.rumble:
        for big, small, what in ((0x40, 0, "big motor, low"), (0xFF, 0, "big motor, full"), (0, 0xFF, "small motor"),
                                 (0xFF, 0xFF, "both"), (0, 0, "off")):
            dev.write(ep_out, bytes([0x00, 0x08, 0x00, big, small, 0, 0, 0]), timeout=500)
            say("8 rumble", "%-16s 00 08 00 %02x %02x 00 00 00" % (what, big, small))
            time.sleep(1.0)

    usb.util.release_interface(dev, intf[2])
    return 0 if inputs else 1


if __name__ == "__main__":
    sys.exit(main())
