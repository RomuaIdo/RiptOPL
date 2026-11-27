#!/usr/bin/env python3
"""Xbox 360 style (XInput) USB pads in PADEMU (modules/pademu) and the menu (modules/ds34usb/iop).

Hardware-tested bring-up (8BitDo Ultimate C 2.4G, 2DC8:3106, through RIPPS2 builds 173-176):
  - matched by the first interface (FF/5D/01), not by VID/PID;
  - the four string descriptors are read before SET_CONFIGURATION (the receiver answers none until they are);
  - once configured: the player LED on the OUT endpoint and xpad's vendor request (C1 01 0100, 20 bytes);
  - it reports only when something changes, so the menu, which polls from its GUI thread, never waits for a report.
The report translation itself is tested on the host in tests/host/test_xinput.cpp.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PADEMU = ROOT / 'modules/pademu/ds34usb.c'
PADEMU_H = ROOT / 'modules/pademu/ds34usb.h'
MENU = ROOT / 'modules/ds34usb/iop/ds34usb.c'
MENU_H = ROOT / 'modules/ds34usb/iop/ds34usb.h'
COMMON = ROOT / 'include/ds34common.h'


def strip_comments(text):
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    return re.sub(r'//[^\n]*', '', text)


def function(text, name):
    match = re.search(r'\n[^\n;{}]*\b' + name + r'\([^;{]*\)[^;{\n]*\n\{', text)
    assert match, name
    depth, i = 0, match.end() - 1
    while True:
        depth += {'{': 1, '}': -1}.get(text[i], 0)
        i += 1
        if depth == 0:
            return text[match.start():i]


def branch(body, condition):
    """The block of the first `if (condition)` / `else if (condition)` in body."""
    start = body.index(condition)
    i = body.index('{', start)
    depth, j = 0, i
    while True:
        depth += {'{': 1, '}': -1}.get(body[j], 0)
        j += 1
        if depth == 0:
            return body[i:j]


class CommonTests(unittest.TestCase):
    def test_interface_and_packets(self):
        text = COMMON.read_text()
        self.assertIn('#define XINPUT_IS_INTERFACE(cls, sub, proto) ((cls) == 0xFF && (sub) == 0x5D && (proto) == 0x01)', text)
        self.assertIn('#define XINPUT_LED_PLAYER1                   {0x01, 0x03, 0x02}', text)
        body = function(strip_comments(text), 'translate_pad_xinput')
        self.assertIn('in[0] != XINPUT_INPUT_TYPE || in[1] != XINPUT_INPUT_LEN', body)


class DriverTests(unittest.TestCase):
    """The same bring-up in both drivers."""

    def for_each_driver(self):
        for path in (PADEMU, MENU):
            yield path, strip_comments(path.read_text())

    def test_probe_accepts_an_xinput_interface_after_the_known_pads(self):
        for path, text in self.for_each_driver():
            body = function(text, 'usb_probe')
            self.assertLess(body.index('SHANWAN_PS3_PID'), body.index('usb_is_xinput(devId, device)'), path)
            helper = function(text, 'usb_is_xinput')
            self.assertIn('config == NULL', helper, path)
            self.assertIn('bNumEndpoints > 0', helper, path)
            self.assertIn('XINPUT_IS_INTERFACE(interface->bInterfaceClass, interface->bInterfaceSubClass, interface->bInterfaceProtocol)', helper, path)

    def test_connect_types_it_before_the_pid_checks(self):
        for path, text in self.for_each_driver():
            body = function(text, 'usb_connect')
            self.assertLess(body.index('type = XINPUT'), body.index('device->idProduct == DS3_PID'), path)
            self.assertLess(body.index('SHANWAN_PS3_PID'), body.index('type = XINPUT'), path)

    def test_strings_before_set_configuration(self):
        for path, text in self.for_each_driver():
            body = function(text, 'usb_connect')
            xin = branch(body, 'if (ds34pad[pad].type == XINPUT)')
            self.assertIn('ds34pad[pad].cfg_value = config->bConfigurationValue;', xin, path)
            self.assertIn('xinput_str_next(pad);', xin, path)
            self.assertIn('return 0;', xin, path)
            self.assertNotIn('UsbSetDeviceConfiguration', xin, path)
            # The other pads are configured as before.
            self.assertIn('UsbSetDeviceConfiguration(ds34pad[pad].controlEndp, config->bConfigurationValue, usb_config_set, (void *)pad);', body, path)
            nxt = function(text, 'xinput_str_next')
            self.assertIn('USB_REQ_GET_DESCRIPTOR, xinput_str_req[i], i ? 0x0409 : 0', nxt, path)
            self.assertIn('UsbSetDeviceConfiguration(ds34pad[pad].controlEndp, ds34pad[pad].cfg_value, usb_config_set, (void *)pad);', nxt, path)
            self.assertIn('{0x0300, 0x0302, 0x0301, 0x0303}', text, path)
            cb = function(text, 'xinput_str_cb')
            self.assertIn('ds34pad[pad].devId == -1', cb, path)

    def test_led_and_vendor_request_once_configured(self):
        for path, text in self.for_each_driver():
            start = function(text, 'xinput_start')
            self.assertIn('UsbInterruptTransfer(ds34pad[pad].outEndp, xinput_led, sizeof(xinput_led), NULL, NULL);', start, path)
            self.assertIn('USB_DIR_IN | USB_TYPE_VENDOR | USB_RECIP_INTERFACE, 0x01, 0x0100, 0,', start, path)
            self.assertIn('xinput_vendor_buf[pad]', start, path)
            cfg = function(text, 'usb_config_set')
            xin = branch(cfg, 'if (ds34pad[pad].type == XINPUT)')
            self.assertIn('xinput_start(pad);', xin, path)
            self.assertIn('DS34USB_STATE_RUNNING', xin, path)
            self.assertIn('return;', xin, path)
            self.assertNotIn('LEDRumble', xin, path)
            self.assertNotIn('DS3USB_init', xin, path)

    def test_buffers_are_its_own(self):
        for path, text in self.for_each_driver():
            for buf in (r'xinput_str_buf\[MAX_PADS\]\[64\]', r'xinput_vendor_buf\[MAX_PADS\]\[20\]',
                        r'xinput_rumble_buf\[MAX_PADS\]\[XINPUT_RUMBLE_LEN\]', r'xinput_led\[\]'):
                self.assertRegex(text, r'static u8 ' + buf + r' __attribute\(\(aligned\(4\)\)\)', path)

    def test_rumble_packet_only_on_change(self):
        for path, text in self.for_each_driver():
            body = function(text, 'xinput_rumble')
            self.assertIn('big == ds34pad[pad].xrum_big && small == ds34pad[pad].xrum_small', body, path)
            self.assertIn('xinput_rumble_buf[pad][1] = 0x08;', body, path)
            self.assertIn('xinput_rumble_buf[pad][3] = big;', body, path)
            self.assertIn('xinput_rumble_buf[pad][4] = small;', body, path)
            self.assertIn('rrum ? 0xFF : 0x00', body, path)
            self.assertIn('UsbInterruptTransfer(ds34pad[pad].outEndp, xinput_rumble_buf[pad]', body, path)


class PademuTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = strip_comments(PADEMU.read_text())

    def test_report_is_translated_and_filtered(self):
        body = function(self.text, 'readReport')
        xin = branch(body, 'if (pad->type == XINPUT)')
        self.assertIn('translate_pad_xinput(data, &pad->ds2)', xin)
        self.assertIn('if (guide >= 0)', xin)
        self.assertIn('padMacroPerform(&pad->ds2, guide);', xin)
        self.assertIn('return;', xin)

    def test_rumble_replaces_the_ds3_ds4_packet(self):
        body = function(self.text, 'ds34usb_get_data')
        xin = branch(body, 'else if (ds34pad[port].type == XINPUT)')
        self.assertIn('xinput_rumble(port) == USB_RC_OK', xin)
        self.assertIn('TransferWait(ds34pad[port].cmd_sema);', xin)
        self.assertNotIn('LEDRumble', xin)

    def test_out_endpoint_starts_unopened(self):
        # usb_connect opens the OUT endpoint only while outEndp < 0; a zeroed global would skip it on the first connect.
        init = function(self.text, 'ds34usb_init')
        self.assertIn('ds34pad[pad].outEndp = -1;', init)

    def test_type_number_is_free(self):
        header = strip_comments(PADEMU_H.read_text())
        numbers = re.findall(r'#define (DS3|DS4|GUITAR_GH|GUITAR_RB|SHANWAN|XINPUT)\s+(\d+)', header)
        self.assertEqual(len(numbers), 6)
        self.assertEqual(len({n for _, n in numbers}), 6)


class MenuTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = strip_comments(MENU.read_text())

    def test_report_is_never_waited_for(self):
        body = function(self.text, 'ds34usb_get_data')
        xin = branch(body, 'if (ds34pad[port].type == XINPUT)')
        self.assertNotIn('TransferWait', xin)
        self.assertIn('if (!ds34pad[port].xin_pending', xin)
        self.assertLess(xin.index('ds34pad[port].xin_pending = 1;'), xin.index('UsbInterruptTransfer(ds34pad[port].interruptEndp, xinput_report_buf[port]'))
        self.assertIn('if (!ds34pad[port].xin_result)', xin)
        self.assertIn('translate_pad_xinput(xinput_report_buf[port], &ds34pad[port].ds2);', xin)
        self.assertIn('mips_memcpy(dst, ds34pad[port].data, size);', xin)
        self.assertIn('SignalSema(ds34pad[port].sema);', xin)
        self.assertIn('return;', xin)

    def test_completion_marks_done_before_not_pending(self):
        cb = function(self.text, 'usb_xinput_cb')
        self.assertLess(cb.index('xin_done = 1;'), cb.index('xin_pending = 0;'))
        self.assertNotIn('SignalSema', cb)

    def test_release_forgets_the_queued_transfer(self):
        body = function(self.text, 'usb_release')
        self.assertIn('ds34pad[pad].xin_pending = 0;', body)
        self.assertIn('ds34pad[pad].xin_done = 0;', body)

    def test_no_bluetooth_pairing(self):
        for name in ('ds34usb_get_bdaddr', 'ds34usb_set_bdaddr'):
            self.assertIn('ds34pad[port].type == XINPUT', function(self.text, name), name)

    def test_menu_rumble(self):
        body = function(self.text, 'LEDRUM')
        xin = branch(body, 'else if (ds34pad[pad].type == XINPUT)')
        self.assertIn('xinput_rumble(lrum, rrum, pad)', xin)

    def test_fields(self):
        header = strip_comments(MENU_H.read_text())
        for field in ('volatile u8 xin_pending;', 'volatile u8 xin_done;', 'volatile int xin_result;'):
            self.assertIn(field, header)
        numbers = re.findall(r'#define (DS3|DS4|DS5|SHANWAN|XINPUT)\s+(\d+)', header)
        self.assertEqual(len({n for _, n in numbers}), len(numbers))


if __name__ == '__main__':
    unittest.main()
