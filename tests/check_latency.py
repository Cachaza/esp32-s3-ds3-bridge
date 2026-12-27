"""Exercise the receiver timing reader without a gamepad."""
import contextlib
import csv
import io
from pathlib import Path
import struct
import sys
import tempfile
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import latency


class Device:
    # First read occurs during enumeration. Later reads overlap. The 32-bit
    # microsecond timer wraps between submission and completion.
    data = iter([(1, 2, 3), (2, 3, 4), (4, 5, 6), (9, 10, 11)])

    def get_feature_report(self, feature, length):
        if feature == 0xd6:
            result = bytes(24)
        else:
            assert feature == 0xd5
            result = b"".join(struct.pack("<4I", i, 0xfffffff0, 0xfffffff8, 24)
                              for i in next(self.data))
        return (bytes([feature])+result).ljust(length, b"\0")


with tempfile.TemporaryDirectory() as tmp, patch.object(latency.time, "sleep"):
    path = Path(tmp)/"samples.csv"
    log = io.StringIO()
    with contextlib.redirect_stdout(log), patch.object(sys, "platform", "win32"):
        latency.record(Device(), 4, path)
    with path.open() as stream:
        samples = list(csv.DictReader(stream))
    assert [int(r["id"]) for r in samples] == [4, 5, 6, 9]
    assert all([int(r[k]) for k in ("queue_us", "usb_us", "total_us")] == [8, 32, 40]
               for r in samples)
    assert "unobserved IDs (includes recorder gaps) 2" in log.getvalue()
print("PASS timing wrap, padding, duplicate history, gaps and enumeration")


class RadioDevice:
    # D7 advances one completion between control transfers. Only IDs 2
    # and 3 overlap. The counter wraps after the first fragment.
    def get_feature_report(self, feature, length):
        if feature == 0xd5:
            payload = b''.join(struct.pack("<4I", i, 28, 40, 100+i) for i in [1,2,3])
        elif feature == 0xd7:
            payload = b''.join(struct.pack("<IIIHBBI", i, 0xfffffff0, i, 380, 4, 2, 15 if i==2 else 0xffffffff)
                               for i in [2,3,4])
        else:
            assert feature in (0xd6,0xd0,0xd8)
            payload = bytes(length-1)
        return bytes([feature])+payload


with tempfile.TemporaryDirectory() as tmp, patch.object(latency.time, "sleep"):
    path = Path(tmp)/"radio.csv"
    device = RadioDevice()
    initial = latency.history
    with contextlib.redirect_stdout(io.StringIO()), patch.object(
            latency, "history", side_effect=[{}, initial(device)]):
        latency.record(device, 2, path, radio=True)
    with path.open() as stream:
        samples = list(csv.DictReader(stream))
    assert [int(r['id']) for r in samples] == [2,3]
    assert [int(r['fragmentation_us']) for r in samples] == [18,19]
    assert [int(r['deferred_us']) for r in samples] == [26,25]
    assert [int(r['accepted_to_usb_us']) for r in samples] == [100,100]
    assert [int(r["full_fallback"]) for r in samples] == [0,1]
    assert [int(r["slot_to_controls_us"]) for r in samples] == [395,0]
    assert [int(r['slot_to_usb_us']) for r in samples] == [498,499]
print("PASS D5/D7 matching across completion, ACL fragments and clock wrap")
