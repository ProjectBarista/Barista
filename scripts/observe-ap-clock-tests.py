"""Offline tests for observe-ap-clock.py. No privileges or radio required."""
import importlib.util
from pathlib import Path
import socket
import struct
import unittest
from unittest.mock import patch


spec = importlib.util.spec_from_file_location('observe', Path(__file__).with_name('observe-ap-clock.py'))
observe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(observe)
AP = bytes.fromhex('02123456789a')


def fixture(age=1250, latency=0):
    host, ap = 1_800_000_000_000_000, 0xffff0000
    beacons = [(host + t + latency, ap + t) for t in range(0, 2_000_001, 100_000)]
    formats = [(host + t, (ap + t - age) % 2**32) for t in range(5000, 1_999_999, 16683)]
    return beacons, formats


class ObserverTests(unittest.TestCase):
    def test_format_and_pcm(self):
        data = bytearray(60)
        data[0], data[9], data[12:20] = 0x45, 17, observe.BARISTA_IPS
        struct.pack_into('!HHHH', data, 20, 50021, 50121, 40, 0)
        data[28:36] = bytes.fromhex('0400000011118108')
        struct.pack_into('<I', data, 36, 0xabcdef01)
        self.assertEqual(observe.format_stamp(data), 0xabcdef01)
        self.assertIsNone(observe.format_stamp(data[:-1]))
        for pos in (6, 9, 17, 22, 24, 28):
            corrupt = data.copy()
            corrupt[pos] ^= 1
            self.assertIsNone(observe.format_stamp(corrupt))

    def test_beacon_uses_body_not_monitor_tsf(self):
        header = struct.pack('<HHII4xQB', 0, 25, 0x80000003, 0, 1234, 0)
        data = bytearray(header + b'\x80\0\0\0' + b'\xff'*6 + AP + AP + b'\0\0' +
                         struct.pack('<QHH', 0x200000000, 100, 0))
        self.assertEqual(observe.beacon_stamp(data, AP), 0x200000000)
        for i in range(len(data)):
            self.assertIsNone(observe.beacon_stamp(data[:i], AP))
        for pos in (24, 25, 25+10, 25+16):
            corrupt = data.copy()
            corrupt[pos] ^= 0x40
            self.assertIsNone(observe.beacon_stamp(corrupt, AP))

    def test_kernel_timestamp_required(self):
        pair = socket.SOL_SOCKET, observe.SO_TIMESTAMPNS
        self.assertEqual(observe.kernel_us([(*pair, observe.TIMESPEC.pack(10, 123456))]), 10000123)
        for bad in ([], [(*pair, b'')], [(*pair, observe.TIMESPEC.pack(10, -1))]):
            with self.assertRaises(ValueError):
                observe.kernel_us(bad)

    def test_signed_format_age_across_wrap_and_constant_delay(self):
        for age, delay in [(1250, 0), (1250, 350), (-10000, 0), (8000, 0), (7999, 0)]:
            result = observe.analyze(*fixture(age, delay))
            self.assertEqual(result['estimated_host_format_age_us']['p50'], age - delay)
            self.assertEqual(result['estimated_negative'], result['matched'] if age < delay else 0)
            self.assertEqual(result['estimated_at_least_8ms'], result['matched'] if age-delay >= 8000 else 0)

    def test_robust_to_one_delayed_beacon(self):
        beacons, formats = fixture()
        rx, stamp = beacons[10]
        beacons[10] = rx + 8000, stamp
        result = observe.analyze(beacons, formats)
        self.assertEqual(result['matched'], len(formats))
        self.assertEqual(result['median_minus_nominal_1250_us'], 0)

    def test_reject_uncertain_reference(self):
        beacons, formats = fixture()
        jitter = [(rx + 2000*(i % 2), tsf) for i, (rx, tsf) in enumerate(beacons)]
        restart = beacons[:-1] + [(beacons[-1][0], 12345)]
        for invalid in ([], jitter, restart, beacons[:5]):
            with self.assertRaises(ValueError):
                observe.analyze(invalid, formats[40:])
        with self.assertRaises(ValueError):
            observe.analyze(beacons[:9] + beacons[12:], formats[53:67])

    def test_same_radio_rejected(self):
        with patch.object(socket, 'if_nametoindex', return_value=1, create=True), \
                patch.object(Path, 'samefile', return_value=True):
            with self.assertRaisesRegex(ValueError, 'different physical radio'):
                observe.identify('wlan0', 'drcdtsf')


if __name__ == '__main__':
    unittest.main()
