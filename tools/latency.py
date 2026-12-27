# SPDX-License-Identifier: AGPL-3.0-or-later
"""Record on-device complete DS3 input -> first completed USB transfer."""
import argparse
from collections import Counter
import csv
import math
import struct
import sys
import time


def read(device, feature, size):
    # Windows HidD_GetFeature uses the largest declared report (D0).
    length = 61 if sys.platform == "win32" else size + 1
    raw = bytes(device.get_feature_report(feature, length))
    if len(raw) not in (size + 1, length) or raw[0] != feature:
        raise ValueError(f"Expected feature {feature:#x} with {size} payload bytes. "
                         f"Received {len(raw)} total bytes. Check bridge firmware.")
    return raw[1:size+1]


def history(device):
    return {i: (rx, submit, done) for i, rx, submit, done in
            struct.iter_unpack("<4I", read(device, 0xd5, 48)) if i}


def counters(device):
    return struct.unpack("<6I", read(device, 0xd6, 24))


def delta(a, b):
    return (a - b) & 0xffffffff


def summarize(name, values):
    data = sorted(values)
    if data:
        print(name, "us min/p50/p95/max", data[0], data[math.ceil(.5*len(data))-1],
              data[math.ceil(.95*len(data))-1], data[-1], "n", len(data))


def radio_history(device):
    return {i: (first, accepted, offset, kind, fragments, controls)
            for i, first, accepted, offset, kind, fragments, controls in
            struct.iter_unpack("<IIIHBBI", read(device, 0xd7, 60)) if i}


def link_stats(device):
    # Link statistics are sampled on the board every 250 ms.
    return struct.unpack("<15I", read(device, 0xd0, 60))[12:]


def record(device, count, output, radio=False):
    # Exclude enumeration and any reports that predate this measurement.
    start = max(history(device), default=0)
    before = counters(device)
    print("start", start, "transfers/mapped/late/free/min_free/largest", *before, flush=True)
    if radio:
        initial_stats = link_stats(device)
    records = {}
    last_progress = time.monotonic()
    while len(records) < count:
        # A three-entry history at ~45 Hz covers ~67 ms. Poll once per
        # nominal input interval, leaving two slots for scheduling jitter.
        time.sleep(1/45)
        n = len(records)
        window = history(device)
        if radio:
            # EP0 reads can straddle a completion. Never join by ring index.
            acl = radio_history(device)
            window = {i: window[i]+acl[i] for i in window.keys() & acl.keys()}
        records.update((i, r) for i, r in window.items() if i > start)
        if len(records) != n:
            last_progress = time.monotonic()
        elif time.monotonic() - last_progress > 2:  # ~90 missing DS3 frames
            raise RuntimeError("No new timing samples in 2 seconds. Check the wireless link.")
    after = counters(device)
    print("end transfers/mapped/late/free/min_free/largest", *after)
    print("delta transfers/mapped/late", *(delta(a,b) for a,b in zip(after[:3],before[:3])))
    if radio:
        print("dispatch totals early/deferred/max_cycles/min_lead_cycles",
              *struct.unpack("<4I", read(device, 0xd8, 16)))
        print("delta sampled RX/TX/CRC", *(delta(a,b) for a,b in zip(link_stats(device),initial_stats)))
    rows = []
    intervals = []
    for i in sorted(records)[:count]:
        rx, submit, done, *extra = records[i]
        row = (i, rx, submit, done, delta(submit,rx), delta(done,submit), delta(done,rx))
        if radio:
            first, accepted, offset, kind, fragments, controls = extra
            row += (first, accepted, offset, kind, fragments, delta(accepted,first),
                    delta(rx,accepted), delta(done,accepted), offset+delta(done,first),
                    controls if controls!=0xffffffff else 0,
                    offset+controls if 0<controls<0xffffffff else 0,
                    int(controls==0xffffffff))
        rows.append(row)
        if i-1 in records:
            intervals.append(delta(rx,records[i-1][0]))
    with open(output, "w", newline="") as stream:
        writer = csv.writer(stream)
        fields = "id received_us submitted_us completed_us queue_us usb_us total_us"
        if radio:
            fields += (" first_acl_us last_acl_us slot_to_first_us first_type fragments"
                       " fragmentation_us deferred_us accepted_to_usb_us slot_to_usb_us"
                       " first_to_controls_us slot_to_controls_us full_fallback")
        writer.writerow(fields.split())
        writer.writerows(rows)
    print("unobserved IDs (includes recorder gaps)", rows[-1][0]-start-count)
    summarize("wireless interval", intervals)
    for k, label in enumerate(("queue", "usb", "total"), 4):
        summarize(label, (row[k] for row in rows))

    if radio:
        early = sum(bool(r[16]) for r in rows)
        fallback = sum(r[18] for r in rows)
        print(f"early transfers {early}/{len(rows)} matched reports, full fallback {fallback}, "
              f"no recorded change {len(rows)-early-fallback}")
        summarize("changing output incl. full fallback from first slot",
                  (r[17] or r[15] for r in rows if r[17] or r[18]))
        summarize("successful early transfers only from first acceptance", (r[16] for r in rows if r[16]))
        summarize("successful early transfers only from first slot", (r[17] for r in rows if r[16]))
        print("first BR packet type and fragments", dict(Counter((r[10], r[11]) for r in rows)))
        for k, label in enumerate(("fragmentation", "deferred", "accepted to USB", "slot to USB"), 12):
            summarize(label, (row[k] for row in rows))


def main():
    from watch import hid  # also enables shared HID access on macOS

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output")
    parser.add_argument("--radio", action="store_true", help="include packet acceptance timing (requires D7/D8)")
    parser.add_argument("--count", type=int, default=512, help="512 gives ~26 upper-tail samples")
    args = parser.parse_args()
    if args.count < 1:
        parser.error(f"--count must be at least 1, got {args.count}")
    print("Waiting for one S3 bridge. Press PS or Ctrl-C to cancel.", flush=True)
    while True:
        paths = {d["path"] for d in hid.enumerate(0x054c, 0x09cc)
                 if d["product_string"] == "S3 DualShock 3 Bridge"
                 and d["usage_page"] == 1 and d["usage"] == 5}
        if len(paths) > 1:
            raise SystemExit(f"Found {len(paths)} bridges. Connect just one.")
        if paths:
            break
        time.sleep(.1)  # same enumeration cadence as watch.py
    device = hid.device()
    device.open_path(paths.pop())
    try:
        record(device, args.count, args.output, args.radio)
    finally:
        device.close()


if __name__ == "__main__":
    main()
