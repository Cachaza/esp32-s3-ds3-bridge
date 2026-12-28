# Polling two or four pads from one radio

The replay here runs offline. `scheduler.h` and `scheduler.c` decide which DS3 link a piconet central polls in each 1.25 ms frame. The [two-board radio bench](../air/README.md) uses this scheduler with two or four emulated players. The shipping receiver still supports one physical pad.

```sh
bash experiments/scheduler/run.sh
```

Run `python tools/prepare.py` from the firmware root first. This test runs the unit checks, replays `docs/evidence/slot-final.csv` and rewrites `results.txt`. It takes about a second.

The integration test also interleaves two and four simulated players through the real HID reassembly and DS4 encoder. It replaces player one between fragments, rejects the orphaned continuation and checks each remaining pad’s buttons, stick, final byte and USB sequence. It starts with configured channels. Actual admission, feedback and per-player radio timing are outside this test.

## Result

The longest wait added by sharing the radio, with no lost packets, is **3.125 ms for two pads and 5.625 ms for four**.

| Slot-ready to USB, ms | Source | Median | 95th | Maximum |
| --- | --- | ---: | ---: | ---: |
| Changed controls, one pad as central | measured | 0.874 | 1.368 | 1.380 |
| Changed controls, 2 pads | modeled | 2.856 | 4.105 | 4.500 |
| Changed controls, 4 pads | modeled | 4.107 | 6.397 | 7.002 |
| Complete report, one pad as central | measured | 12.122 | 13.111 | 18.850 |
| Complete report, 2 pads | modeled | 14.106 | 15.501 | 21.859 |
| Complete report, 4 pads | modeled | 15.346 | 17.752 | 24.359 |

These exclude the wait for the DS3 to sample a button, as the measurements do. Percentiles are nearest ranks. Modeled rows pool every pad and clock phase, so they are not independent samples.

| Condition, modeled | Longest added wait, 2 pads | 4 pads |
| --- | ---: | ---: |
| No loss | 3.124 ms | 5.624 ms |
| 0.44% of exchanges lost | 5.681 ms | 14.916 ms |
| 10% lost | 11.373 ms | 27.299 ms |
| One pad silent until it is removed (other pads) | 3.124 ms | 5.624 ms |
| 11.25 ms of page scan every 1.28 s | not run | 16.853 ms |

With loss there is no upper bound. Those maxima belong to this seed and run length. Each lost exchange costs one more rotation, 2.5 or 5 ms.

## Policy

* Strict rotation, one frame per link. A link's turns are at most N frames apart, whatever the other pads do. This is the best worst case available without predicting when a pad will have data.
* A lost exchange waits for the link's next turn. Retrying at once would let a weak pad delay the others.
* If the bridge misses its own transmit deadline, the same link goes again once. Everyone waits one more frame. Skipping would cost that link a whole rotation.
* A frame used for something else is just not offered to the scheduler. The order is kept.
* A link without a valid header for 2,000 frames (2.5 s, the driver's existing limit) is removed on its next failed turn. The rotation then gets shorter.
* A lone link is polled every other frame. With two or more links the reply is rendered during another link's capture, when its acknowledgement is already known. Polling one link back to back means predicting it. The driver loses a frame when that is wrong.

Added wait is at most `preparation + (N + unusable frames) × 1.25 ms`. The replay fails if a lossless run exceeds it.

## Cost

* **Polls.** All 800 frames per second are used with two or more pads, 400 per pad with two and 200 with four (calculated). In the model 78% and 55% of them carry no input. A POLL answered by a NULL is 252 µs on air in a 1,250 µs frame (126 bits each). The radio and its core get no idle frames.
* **Capacity.** A DS3 report takes two DH1 packets, two frames of the measured 18-frame period. Four pads need 8 of 18 frames, 44%.
* **Output.** Rumble and LED packets replace a POLL in the same slot. They take no extra frame.
* **Code.** 302 bytes of text and 48 bytes of state, compiled with the S3 compiler (GCC 15.2.0, `-Os`). The longest path through both calls is roughly 125 instructions, counted by hand from the disassembly. Cycles on the board are unmeasured.

## Does a frame fit?

By geometry, yes. The tight step is the same as today: accept a packet, then transmit in the next slot. In the recording the latest first-fragment acceptance was 395 µs into its slot, leaving 230 µs. After dispatch, the measured minimum was 219.5 µs, 44.5 µs above the 175 µs normal preparation lead. The scheduler and a per-link state change must fit there or run during a capture. On the other side, a full DH1 from us ends at 366 µs. That leaves 259 µs for a retune measured at 103.1 µs at most.

This is an argument from single-link numbers. Running it with several links is the first thing to test on hardware.

## Measured and assumed

Measured, from one DS3 with one receiver and `RESEARCH.md`: report times and their jitter, fragment spacing, slot start to acceptance, acceptance to USB, and 79 rejected packets per 17,988 received.

Assumed:

* **The pad behaves the same when we are central.** All recordings have the DS3 as central. Its 22.5 ms cadence could change.
* **Data is ready when its recorded slot starts.** It was ready earlier by an unknown amount, up to a frame if the pad sent at its first chance. In that case the added wait is overstated by as much.
* **A reply must be loaded one slot ahead**, when our poll starts. Loading instantly or two slots ahead changes every wait by exactly −0.625 or +0.625 ms.
* **The second fragment is ready when it was recorded**, about 11.25 ms after the first. If the pad queues both together, complete reports take at most 6.989 ms with two pads and 11.994 ms with four. Controls barely change, since they are in the first fragment.
* **Loss is independent per exchange.** The 0.44% is a floor. It leaves out headers that never arrived. The 10% case is an arbitrary stress level. Fading comes in bursts.
* **USB delay per report stays as recorded**, with no contention between pads.
* Each pad replays the same recording from a different quarter, at every 125 µs clock phase of the rotation. Four real pads may differ.

## Before physical multiplayer

1. **Role switch.** The DS3 pages the receiver and becomes central. The [role-switch lab](../role/README.md) took over one physical DS3 link. The S3 received about 20 complete reports/s. Measure individual packet and report times in that mode before using the replay to predict multiplayer performance.
2. **State per link.** The driver has one static host, sequence state and gain table inside a loop for one link.
3. **Early controls.** `early_input()` returns false when we are central. Without that change controls wait for the next capture, which the model does not include.
4. **Page scan.** New and returning pads need scan time. A full 11.25 ms window costs the others nine frames. Shorter windows trade reconnection time for latency.
5. **Watchdog yield.** The driver sleeps one tick about every 2 s. Count at least one unusable frame each time.
6. **One-slot packets.** Never grant the pads more slots. A longer reply would overrun the next link's turn.
7. **USB.** The [USB lab](../dual-usb/README.md) demonstrated two and four independent gamepads on macOS 26.6 using synthetic inputs. Contention with the radio remains unmeasured.

Polling near each pad's expected report could lower the median, since the cadence is regular. It would not improve the worst case after a phase change, and needs a recording with the bridge as central first.
