# Can the S3 run the Bluetooth clock?

**Yes, with one physical DualShock 3.** The controller normally sets the Bluetooth clock because it calls the address saved during USB pairing. In this experiment the ESP32-S3 took over that clock and received 425 complete wireless reports. That gives the receiver a way to schedule turns for multiple players. A later [mixed test](#hardware-results) received one real and one emulated controller at the same time. Two physical controllers remain untested.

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

The first live capture predates the recovery change. In the simulator, moving the observed 36-sample step to the first report after setup left the narrow tracking loop unable to receive the report. The lab now searches for the sync word again after a missed answer, keeping the transmit clock fixed. The same test recovers on its first search. After the mixed hardware runs we also tested abrupt shifts from −10 to +10 µs in 2 µs steps. The −10 µs step exhausted the simulated link's 400-slot test horizon. The recovery path now adds one 8 µs block to each side of the search after an actual miss. The simulation relocks on the first retry at every tested nonzero step. The wider window still needs a physical test. This experiment does not establish how often timing slips during actual play.

After 40 quiet frames the original central loop could wait eight frames between polls. The lab now polls an open controller at least every second frame after that idle threshold, matching a two-player rotation. A simulated 70 ms gap reduced the longest interval between scheduled polls from 10 to 2.5 ms. This increases idle radio activity. The physical DS3 needs another capture to measure any effect on throughput.

An LED or ordinary input alone can mean fallback. If `late` rises, measure staging against the 112 µs radio lead before changing retry policy. A feature rejection would constrain this DS3 and this procedure. It would leave other approaches open.

## Beyond one link

The [two-board experiment](../air/README.md) runs the scheduler with up to four preassigned link addresses, separate queues, sequence numbers and HID state. It restricts both directions to single-slot packets. The remaining work is to acquire a second physical controller while polling the first, align both to one running clock, and connect the live links to the [USB interfaces](../dual-usb/README.md).

## Timing complete inputs

`R` keeps the baseline poll policy. `C` rotates through 3, 1, 2 and 9 frames between central transmissions on an open link. One frame is 1.25 ms. Nine frames match the measured 11.25 ms between fragments, three divides it evenly, and two models alternating turns. A three-second block fits about 130 reports at normal speed. Connection setup takes part of the 30-second budget. Each new serial trial requires a fresh command.

An `INPUT` line carries the peer counter, role state, session report ID, first accepted fragment time, last accepted fragment time, HID dispatch time, fragment count, first packet type and the current poll interval in frames. Times are unsigned 32-bit receiver microseconds. The serial reader's timestamp includes buffering and scheduling. Use consecutive **last fragment** times for wireless cadence. Dispatch follows a different path when a poll is deferred. Neither measures button-to-screen latency. The interval field describes the scheduling policy at print time. Drop boundary samples before comparing blocks. `STAT` appends the sweep flag and current interval after the timing corrections.

[Physical report timing](cadence.csv) uses the interval count divided by elapsed time from the first to last complete report, with nearest-rank p95. Whole runs include every report. Per-block rows trim the first and last report to reduce boundary ambiguity. The first timestamp build (run6) did not print the final interval column and used the baseline policy. All listed reports were consecutive, with a single peer and state 5.

* Run6 delivered **980 reports in 29.53 seconds** (33.15 Hz). Of these, 618 needed two fragments and 313 needed four. The 95th percentile gap was 46.25 ms. Compare with the earlier 20 Hz capture cautiously. Those sessions had different RF conditions and the earlier log sampled aggregate counters.
* Run7 was exploratory. Two stretches reached approximately 44 Hz. The nine-frame setting had gaps up to 123.76 ms. Longer intervals also changed the receiver's search window and idle polling could override the requested interval. These results cannot isolate the effect of pacing. The current sweep uses wide acquisition for every open-link interval and suppresses idle pacing during the comparison. The host test includes a quiet period longer than the idle threshold.
* After a failed handoff or a promoted connection that delivered no input, the next connection attempt in that trial accepts the DS3's clock. This is a one-attempt safety measure for the bound controller. It does not force a working link to disconnect or change its clock based on a brief dip in report rate.

### Why 44.4 Hz per player?

The goal is to preserve the cadence of the working single-player receiver when a second player joins. In the [512-report capture](../../docs/evidence/studio-diagnostics.csv), the median time between complete reports was 22.50 ms. That gives 1,000 / 22.50 ≈ **44.4 fresh reports per second**. Polls, fragments and repeated USB reports do not count as new inputs. This is a measurement from one controller. A faster source could justify a higher target.

The 54 bytes on the air include a 49-byte input, one HID transaction byte and a four-byte L2CAP header. Two 27-byte DH1 payloads can carry that report. A DM1 payload holds 17 bytes because it includes extra error correction, so an all-DM1 report takes four packets. Mixed reports can take three. In run6 all 313 four-part reports began with DM1. The receiver still accepts all three layouts.

Once the S3 takes over the clock, the lab stops advertising a five-slot allowance or sending an unsolicited rate preference at setup. If the controller enables rate requests after setup with `LMP_AUTO_RATE`, the S3 asks once for a single-slot packet without FEC (DH1). [Bluetooth Core, Vol 2, Part C, §4.1.7](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/br-edr-controller/link-manager-protocol-lmp--specification.html) lets the sender ignore the preference. CRC, weak-symbol checks and retries remain active. In run10 the DS3 enabled rate requests once and the receiver queued one preference. The DS3 still used both packet types.

Each `RATE` line shows cumulative counters since the latest connection. `auto` counts valid auto-rate notices, including early or repeated ones. `preferred` counts preferences queued after setup. `dm1` and `dh1` count accepted, nonduplicate ACL data fragments, including channel setup. `weak` counts payloads retried for weak symbols after passing CRC. `saved` counts guest polls skipped during confirmed idle time. These fields follow the original guest counters in `STAT`. Use `INPUT` to measure complete reports and compare first packet types (3 for DM1, 4 for DH1).

## Mixed radio fixture

`J` on the spare starts a radio-only trial with a bound DS3. Once player one's LED handshake and input arrive, start the [air bench](../air/README.md) on the other S3 with `LONG llllll uu`, substituting the receiver's six hex LAP digits and two hex UAP digits from the Bluetooth address. The emulator listens for up to two seconds. A private DH1 clock announcement at the receiver's clock-zero hop uses whitening seed zero and carries the current central clock. The emulator requires the expected access code, header, CRC, marker and clock alignment before following the hopping sequence. It only responds to a POLL for link address 2.

The receiver allows two seconds for acquisition and 18 seconds for streaming, enough for 800 source periods. Both must fit inside the original 30-second trial. Start the emulator promptly. A late connection or start can shorten the overlap. Check the emulator’s final `late` count and both sets of completion counters.

The receiver budgets a three-frame rotation. Player one keeps the real DS3 connection, player two gets a turn, and the last frame allows the receiver to restage the original DS3 acknowledgment. Only a turn with a POLL ready and no outstanding payload can be shared. Pending real control traffic has priority. The DS3 resumes baseline polling after the window.

After a confirmed idle reply, the receiver skips guest turns until the next report is due. It keeps polling while either half or the final acknowledgment is outstanding. The first accepted half establishes the schedule. Retries of later reports leave that schedule in place. The three-frame rotation divides the measured nine-frame spacing between DS3 fragments, so each player gets repeated opportunities to recover before the next report.

Player two uses a preconfigured interrupt channel and sends two tagged 27-byte fragments per report. Its sequence, acknowledgments and decoder are separate. A report only counts after both fragments match the expected input, player and sequence. `GUEST` shows announcements, polls, missed transmit deadlines, reply headers, failed CRCs, complete reports, invalid payloads and duplicates. These counters also follow the guest-mode flag on `STAT`. A successful run requires increasing physical inputs and guest reports over the same period. This fixture bypasses pairing and HID negotiation for the guest and does not expose USB gamepads.

### Hardware results

The [mixed capture](mixed.csv) lists cumulative counters every 250 ms while guest polls advanced. Run8 timed out on the emulator, even though the DS3 kept playing. To isolate acquisition, command `B` runs the guest exchange on the receiver without the DS3. Use the short `JOIN llllll uu` command as soon as the first `GUEST` line appears. The standalone `B` trial still lasts only four seconds including acquisition. Both standalone tests returned 89 complete guest reports with no invalid payloads. Extra acquisition diagnostics were enabled for the retry. The cause of the first timeout remains unknown.

In run9 one physical DS3 and one emulated controller sent reports to the same S3. Between 9.8717 and 11.6217 seconds, DS3 inputs advanced from 8 to 83 and guest reports from 6 to 84. That's **75 physical and 78 emulated inputs over the same 1.75 seconds** (approximately 43 and 45 Hz). These are short, rounded estimates from successive counter snapshots. The guest finished with 89 verified reports, 19 CRC failures, four duplicates, zero invalid tags and zero late guest transmissions. The emulator independently recorded 89 acknowledged inputs. Across the whole DS3 session, including the time after the guest left, the physical rate was 36.03 Hz. A sustained 44 Hz on the real controller remains an open goal.

### 18-second hardware test

Run10 used firmware `d191b1c` with a physical DS3 and a second S3 emulating player two. The emulator acknowledged all 800 reports and recorded 240 retries and zero late sends. The receiver counted 800 valid guest reports, 151 guest CRC failures, 24 duplicates, two late guest transmissions and zero invalid tags. It skipped 2,103 idle guest polls. The last two seconds of the receiver's guest budget included polls after the emulator stopped.

The [receiver snapshots](run10-counters.csv) at 2.3668 and 20.1173 seconds are the first and last with the guest count above zero and below 800. Over those 17.7505 seconds, the physical count rose from 6 to 626 (**34.93 Hz**) and the emulated count from 5 to 794 (**44.45 Hz**). Each snapshot uses the serial reader's time for the `ROLE` line, followed by `RATE` and `GUEST` counters in the same print cycle.

The [physical input timestamps](run10-inputs.csv) use receiver microseconds relative to the first accepted fragment. Reports 7–626 include 440 two-part, 18 three-part and 162 four-part reports. Across the 619 intervals within this window, the median gap was 22.50 ms, p95 was 48.75 ms and the longest gap was 60 ms. The median gap ending at a two-part report was 22.50 ms. For a four-part report it was 45 ms. Four-part reports accounted for 3.52 of the 3.78 extra seconds above a steady 22.5 ms cadence.

The DS3 returned to 42.88 Hz during the [final single-frame polling block](cadence.csv) after the guest left. Both the traffic and polling interval changed, so the trial cannot separate their effects. A useful comparison would keep three-frame polling on the same connection and alternate periods with and without guest traffic. The current lab has demonstrated simultaneous reception, with the physical pad still below the single-player target.

### Longer simulation

The host regression drives the generated receiver with two simulated sources. The guest starts in the first player's 70 ms quiet interval, so it gets three extra reports. The test delivered 800 player-one reports at 22.5 ms intervals and 803 acknowledged guest reports, with 2,412 guest polls sent and 2,401 skipped. It loses a final acknowledgment, the first half of the next report and an idle reply. It checks every subsequent guest deadline, the real link's hop and whitening seed, and both input streams. A separate peer enables rate requests, ignores the DH1 preference and successfully delivers the input in four DM1 fragments.

These checks exercise scheduling and decoding on the host. The hardware results above include radio losses that the simulation does not reproduce. The regular one-player build excludes these experiments.

### Gaming comparison after restoring the receiver

The [single-player timing capture](../../docs/evidence/studio-diagnostics.csv) used the restored v0.3.0-dev firmware with Studio running on the Mac and early control delivery enabled. All 512 consecutive reports began with DH1 and took two fragments. The last-fragment timestamps covered 511 intervals in 11.474 seconds (44.54 Hz). The median interval was 22.50 ms and the p95 absolute deviation from the median was 1.25 ms. The driver recorded no late slots during this sample.

For the 222 reports with changed controls, the median time from the first radio slot to USB completion was 0.924 ms and p95 was 1.423 ms. Full reports including motion took a median 12.178 ms from that first slot. Those measurements exclude waiting for the controller to scan a button and the game to present a frame. The serial-only role lab does not have a comparable USB measurement.
