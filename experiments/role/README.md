# Can the S3 run the Bluetooth clock?

**Yes, with one physical DualShock 3.** The controller normally sets the Bluetooth clock because it calls the address saved during USB pairing. In this experiment the ESP32-S3 took over that clock and received 425 complete wireless reports. That gives the receiver a way to schedule turns for multiple players. Two simultaneous wireless links still need testing.

## What happened on the bench

The [serial capture](ds3-capture.csv) covers one successful handoff. The DS3 advertised feature byte `0xfc` and accepted the switch. The S3 sent two FHS packets, heard an ID and received a valid answer to its first POLL on the new hopping sequence. On that same link, `state=5` and `ack=1` held across 86 snapshots. The player LED came on and all three acceleration axes changed when the pad was tilted.

The ID arrived four samples early. The POLL reply needed a further correction of **+36 samples (2.25 µs)** at 16 MS/s. The old decoder searched only four samples either side of the ID prediction. The lab now locates the new sync word independently while the rest of the packet arrives. The host test includes those measured shifts. Earlier trials that relied on ID timing alone timed out. One of them still delivered 1,297 reports after fallback, showing why a lit LED alone is inconclusive.

**Throughput still needs work.** From 8.6206 to 29.8724 seconds in the capture the input count rose from zero to 425, about 20 reports/s. All 425 reached the mapper. The retry counter rose from 7 to 152 over that interval, covering 145 packet attempts with weak symbols or CRC failures. This counter does not measure lost gamepad reports. The serial logger samples counters in sequence, so adjacent fields can differ by one while a report arrives. The 30-second diagnostic timer ended the run. There was no USB gamepad or latency measurement in this test.

The normal firmware still uses the single-player driver. The build tool makes a second copy of the pinned [yu1745 driver](https://github.com/yu1745/esp32s3-classic-bt/tree/f0adc3366c8cab58a45f3218321f99901154dcd3) and applies [the lab changes](link.patch) only to that copy. The Studio packaging script forces the experiment off.

## Build and check without a board

From the firmware root in the [ESP-IDF environment](../../docs/setup.md), use a separate build directory. The option persists in its CMake cache.

```sh
python tools/prepare.py
bash experiments/role/run.sh
bash experiments/scheduler/run.sh
idf.py -B build-role -DPROJECT_VER=v0.4.0-dev -DDS3_ROLE_LAB=ON build
idf.py -B build-single -DPROJECT_VER=v0.4.0-dev -DDS3_ROLE_LAB=OFF build
```

The host test runs the generated link loop against a simulated peer. It modulates GFSK replies at 16 samples per symbol, decodes transmitted bits, and passes a complete 49-byte input through both HID channels' setup and the two-fragment receive path. It checks refusal, absent capabilities, missed ID and POLL responses, clock wrap, a feature reply on the deadline, a pending name response across the switch and fixed reply offsets from −1 to +1 µs and a separate timing step from −4 to +4 µs between the ID and the new clock. Both sweeps use quarter-microsecond steps.

The simulated peer shares the driver's packet codec. These tests can catch state and timing arithmetic errors. They cannot establish interoperability, measure CPU cycles, check RF quality or prove the controller supports role switching.

## What changes on air

1. The bound DS3 pages the receiver as usual. The S3 reads feature octet 0 from the peer's feature request or queries it. Bits 3 and 5 indicate slot offset and role switching. With either missing it accepts the ordinary connection.
2. On the host connection request the S3 defers acceptance. It sends its slot offset, address and a switch instant in the old clock. The lab delays the first link’s new frame boundary by 312 µs, a quarter of a 1,250 µs frame rounded down. That separates clock sampling from rollover. Admitting another player requires measuring the offset against that running clock.
3. The lab schedules the instant 128 slots (80 ms) ahead. The [Link Manager specification, §§4.1.1 and 4.4.2](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/br-edr-controller/link-manager-protocol-lmp--specification.html) requires at least 32 slots and twice the poll interval. The lab assumes a poll interval of at most 64 slots at setup. Verify this assumption in a capture before generalizing it. The lab requires a positive acceptance by the instant and skips the handoff if none arrived.
4. The S3 transmits synchronization packets (FHS) on the old hopping sequence and listens for an ID. The header uses the old link address. The payload gives the S3's clock and address and assigns link address 1 to the controller. The S3 uses the ID arrival time to center its receive window.
5. The S3 polls on the new hopping sequence. A matching NULL, DM1 or DH1 header confirms the switch. Pending Link Manager replies survive while the baseband sequence restarts. The S3 accepts the original connection request and queues setup completion. Both phases have a separate 32-slot deadline per the [Baseband specification, §8.6.5 and newconnectionTO](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/br-edr-controller/baseband--bb--specification.html). On timeout the S3 resumes the old schedule. If the peer changed roles but the response was lost, recovery may require a new connection.

With this offset, the S3 advertises the frame number at the start of FHS. The new clock ticks 312 µs later and again at 1,562 µs. The ID slot starts at 625 µs. The first POLL therefore uses the advertised frame **plus two**, modulo the 26-bit frame counter. The test reconstructs this clock from the FHS and elapsed time.

## Physical test

Use the paired test receiver with its existing binding and a verified private backup. The lab uses the normal binding layout, so preserve the last sector of the application partition. It does not pair the controller, save profiles, start a USB gamepad or start the radio on boot. The second board is unnecessary.

Open the receiver's native serial console, confirm the `ROLE idle` banner, send uppercase `R` once and press PS. The existing diagnostic session runs for up to 30 seconds. BOOT stops it early. The receiver restarts to serial afterward. Keep a log of the `ROLE` and `STAT` lines.

| Field | Reading |
| --- | --- |
| `peer` | Count of incoming connections matching the bound address. Compare counters within one attempt. |
| `features` | Hex. Zero means unknown. Otherwise bit 8 marks a received octet. Both capability bits set give a low-byte mask of `0x28`. |
| `state` | 0 initial, 1 querying, 2 requested, 3 accepted, 4 fallback, 5 S3 central, 6 aborted. |
| `instant`, `reject` | Planned old-clock slot and hexadecimal peer rejection reason. |
| `fhs`, `id`, `poll`, `ack` | Synchronization packets sent, ID heard, verification polls sent and valid answer headers. |
| `timeout` | 1 negotiation, 2 waiting for ID, 3 waiting for the POLL reply. |
| `late`, `full` | Handoff transmissions that missed their lead time and queue capacity failures. A stale queued switch can abort the trial to avoid retransmitting an expired instant. |
| `central_inputs` | Complete inputs accepted while the S3 owns the link. Look for an increasing count, with `state=5` and `ack=1` on the same connection. |

The five values after `central_inputs` in each lab `STAT` line describe the latest handoff. They give the ID timing correction, completed POLL captures, peak amplitude at the header, number of matching sync words and last timing correction relative to ID. Read the two corrections as signed 32-bit sample counts at 16 samples/µs. A strong signal alone cannot identify the sender. The original capture recorded 12,579 transmissions and 9,052 received headers between the first and last snapshots. The totals alone cannot identify individual missed replies or establish periodic dropouts at intervals shorter than the 250 ms log period.

New lab builds append the following fields to `STAT` in table order and print them by name on `ROLE`. They reset for each incoming connection and track only the period when the S3 owns the link.

| Field | Reading |
| --- | --- |
| `searches`, `relocks` | Wide timing searches after a gap and searches that found a valid header. Scheduled gaps can also trigger a search. |
| `misses`, `max_misses` | Completed captures without a valid header and the longest consecutive run of those captures. A valid NULL reply ends a run. Skipped polls and radio timeouts do not count as captures. |
| `idle_skips` | Transmit opportunities deliberately skipped by the idle polling policy. |
| `skew_samples`, `relock_samples` | Current receive timing offset and the last successful wide search correction, signed at 16 samples/µs. Read the latter only after a relock. |

The host test compares two simulated 70 ms input gaps during HID setup. With valid NULL replies it observed seven skipped polls and zero misses. With the peer silent it observed 56 consecutive misses and zero skips. The test checks the counters against the simulated radio's actual transmit times and withheld replies.

The first live capture predates the recovery change. In the simulator, moving the observed 36-sample step to the first report after setup left the narrow tracking loop unable to receive the report. The lab now searches for the sync word again after a missed answer, keeping the transmit clock fixed. The same test recovers on its first search. This experiment does not establish how often timing slips during actual play.

After 40 quiet frames the original central loop could wait eight frames between polls. The lab now polls an open controller at least every second frame after that idle threshold, matching a two-player rotation. A simulated 70 ms gap reduced the longest interval between scheduled polls from 10 to 2.5 ms. This increases idle radio activity. The physical DS3 needs another capture to measure any effect on throughput.

An LED or ordinary input alone can mean fallback. If `late` rises, measure staging against the 112 µs radio lead before changing retry policy. A feature rejection would constrain this DS3 and this procedure. It would leave other approaches open.

## Beyond one link

The [two-board experiment](../air/README.md) runs the scheduler with up to four preassigned link addresses, separate queues, sequence numbers and HID state. It restricts both directions to single-slot packets. The remaining work is to acquire a second physical controller while polling the first, align both to one running clock, and connect the live links to the [USB interfaces](../dual-usb/README.md).
