#!/usr/bin/env python3
"""Estimate Barista format age at host TX using an independent AP beacon observer.

On Linux, while streaming, run with CAP_NET_RAW and a second radio already
monitoring the GamePad channel, e.g. sudo python3 -I scripts/observe-ap-clock.py
wlan0 mon1. No interface changes, credentials, packet files or decryption.
Only kernel packet times and matching format/beacon timestamps are retained.
"""
import argparse
from bisect import bisect_left, bisect_right
import json
from pathlib import Path
import select
import socket
import statistics
import struct
import sys
import time


ETH_P_ALL = 3
SO_TIMESTAMPNS = getattr(socket, 'SO_TIMESTAMPNS', 35)  # Linux SO_TIMESTAMPNS_OLD
TIMESPEC = struct.Struct('=qq' if SO_TIMESTAMPNS == 64 else '@ll')
BARISTA_IPS = socket.inet_aton('192.168.1.10') + socket.inet_aton('192.168.1.11')


def format_stamp(data):
    # SOCK_DGRAM omits the Ethernet header. Exclude PCM on the same UDP port.
    if len(data) < 60 or data[0] >> 4 != 4 or data[9] != 17 or data[12:20] != BARISTA_IPS:
        return None
    ip = (data[0] & 15) * 4
    if ip < 20 or len(data) != ip + 40 or int.from_bytes(data[6:8], 'big') & 0x3fff:
        return None
    if struct.unpack_from('!HH', data, ip + 2) != (50121, 40) or data[ip+8:ip+12] != b'\x04\0\0\0':
        return None
    return struct.unpack_from('<I', data, ip + 16)[0]


def beacon_stamp(data, ap):
    if len(data) < 8 or data[0] != 0:
        return None
    size, fields = struct.unpack_from('<HI', data, 2)
    if size < 8 or size + 36 > len(data):
        return None
    frame = data[size:size+36]
    if frame[0] != 0x80 or frame[4:10] != b'\xff' * 6 or frame[10:22] != ap + ap:
        return None
    # Skip all presence words and optional radiotap TSFT (the observer's
    # clock) to check the bad-FCS flag. Use only the beacon body's AP time.
    pos, word = 8, fields
    while word & 0x80000000:
        if pos + 4 > size:
            return None
        word = struct.unpack_from('<I', data, pos)[0]
        pos += 4
    if fields & 1:
        pos = ((pos + 7) & ~7) + 8
    if pos > size or (fields & 2 and (pos == size or data[pos] & 0x40)):
        return None
    return struct.unpack_from('<Q', frame, 24)[0] or None


def kernel_us(control):
    for level, kind, value in control:
        if level == socket.SOL_SOCKET and kind == SO_TIMESTAMPNS and len(value) == TIMESPEC.size:
            sec, ns = TIMESPEC.unpack(value)
            if sec > 0 and 0 <= ns < 1_000_000_000:
                return sec * 1_000_000 + ns // 1000
    raise ValueError('Missing kernel packet timestamp')


def distribution(values):
    ordered = sorted(values)
    edge = round((len(ordered) - 1) * .1)
    return dict(p10=ordered[edge], p50=statistics.median(ordered), p90=ordered[-1-edge])


def analyze(beacons, formats):
    if len(beacons) < 5 or not formats:
        raise ValueError('Need matching AP beacons and outgoing formats. Check monitor channel and streaming.')
    times = [rx for rx, _ in beacons]
    if any(rx2 <= rx or ap2 <= ap for (rx, ap), (rx2, ap2) in zip(beacons, beacons[1:])):
        raise ValueError('Beacon clock reset or reordered observations. Retry on a stable AP.')
    ages, spreads = [], []
    for tx, stamp in formats:
        left, right = bisect_left(times, tx - 500000), bisect_right(times, tx + 500000)
        middle = bisect_left(times, tx)
        if right - left < 5 or not left < middle < right or times[middle] - times[middle-1] > 250000:
            continue
        offsets = sorted(tsf - rx for rx, tsf in beacons[left:right])
        # Discard one outlier on each side. The largest remaining AP-host
        # offset is the least-delayed estimate. Never extrapolate across gaps.
        spread = offsets[-2] - offsets[1]
        if spread > 500:
            continue
        spreads.append(spread)
        ages.append((tx + offsets[-2] - stamp + 2**31) % 2**32 - 2**31)
    if len(ages) < 10:
        raise ValueError('Too few formats bracketed by stable beacons (trimmed spread <= 500 us).')
    age = distribution(ages)
    return dict(beacons=len(beacons), formats=len(formats), matched=len(ages),
                estimated_host_format_age_us=age, median_minus_nominal_1250_us=age['p50'] - 1250,
                trimmed_local_beacon_spread_us=distribution(spreads),
                estimated_negative=sum(a < 0 for a in ages), estimated_at_least_8ms=sum(a >= 8000 for a in ages),
                limitations='Software TX precedes radio delivery. Observer RX latency biases age low. '
                            'Spread measures jitter only, not absolute error. GamePad receipt is unknown.')


def identify(ap, monitor):
    for name in (ap, monitor):
        socket.if_nametoindex(name)
    base = Path('/sys/class/net')
    if (base / ap / 'phy80211').samefile(base / monitor / 'phy80211'):
        raise ValueError('Monitor must use a different physical radio')
    if (base / monitor / 'type').read_text().strip() != '803':  # ARPHRD_IEEE80211_RADIOTAP
        raise ValueError('Expected an existing radiotap monitor')
    return bytes.fromhex((base / ap / 'address').read_text().strip().replace(':', ''))


def observe(ap, monitor, seconds):
    if sys.platform != 'linux':
        raise ValueError('Live observation requires Linux')
    bssid = identify(ap, monitor)
    beacons, formats = [], []
    with socket.socket(socket.AF_PACKET, socket.SOCK_DGRAM) as host, \
            socket.socket(socket.AF_PACKET, socket.SOCK_RAW) as radio:
        for sock, name in ((host, ap), (radio, monitor)):
            sock.setsockopt(socket.SOL_SOCKET, SO_TIMESTAMPNS, 1)
            sock.bind((name, ETH_P_ALL))
            sock.setblocking(False)
        deadline = time.monotonic() + seconds
        while (remaining := deadline - time.monotonic()) > 0:
            for sock in select.select([host, radio], [], [], remaining)[0]:
                try:
                    data, control, flags, address = sock.recvmsg(4096, socket.CMSG_SPACE(TIMESPEC.size))
                except BlockingIOError:
                    continue
                if flags & (socket.MSG_TRUNC | socket.MSG_CTRUNC):
                    continue
                if (address[2] == socket.PACKET_OUTGOING) != (sock is host):
                    continue
                stamp = format_stamp(data) if sock is host else beacon_stamp(data, bssid)
                if stamp is not None:
                    records = formats if sock is host else beacons
                    records.append((kernel_us(control), stamp))
    if identify(ap, monitor) != bssid:
        raise ValueError('AP identity changed during capture')
    return analyze(beacons, formats)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('ap', help='Barista access point interface')
    parser.add_argument('monitor', help='Second radio monitor on the AP channel')
    parser.add_argument('--seconds', type=int, choices=range(2, 31), default=8, metavar='2..30')
    args = parser.parse_args()
    try:
        print(json.dumps(observe(args.ap, args.monitor, args.seconds), indent=2))
    except (OSError, ValueError) as error:
        parser.exit(1, f'No reliable clock comparison: {error}\n')
