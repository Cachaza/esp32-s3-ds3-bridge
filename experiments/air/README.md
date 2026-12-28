# Two S3s, one hopping channel sequence

This is a serial-only radio test for the v0.4.0 receiver. One ESP32-S3 owns the clock. The other plays up to four controller roles. Each has a separate logical transport address, transmit queue, acknowledgment bit, sequence number and L2CAP reassembly buffer. The receiver adds a player every 100 ms so the first player is already streaming while the next sets up. A lost reply on one link cannot acknowledge data on another.

## What crosses the air

Both boards use the pinned Classic driver for modulation, hopping, header checks and payload CRC. A private ID exchange on two frequencies establishes a common frame zero. The test preassigns link addresses 1 through 4. On each turn the receiver sends a POLL or a DH1 payload. The emulator decodes the address and replies one slot later. Only the addressed link advances.

The fixture sends a scripted sequence of L2CAP connection and configuration messages. Each virtual pad waits for the receiver's Sony enable command before sending two-fragment HID reports. Both fragments carry the player and report number. The receiver checks the two tags against its expected player and sequence and maps each complete input to a DS4 report in RAM. The LED handshake exercises the return channel.

This isolates scheduling and throughput. Real pads still need separate pairing records, paging and clock handoffs while the first link stays active. The emulator shares a single oscillator across its players. The air test has no USB HID interface and does not measure game latency.

## Results on two ESP32-S3 boards

One receiver handled **four simultaneous logical players over the air**. These were short bench runs with a single board simulating the pads. An actual DS3 has completed a [single role switch](../role/README.md). Multiple physical controllers have yet to connect.

The [bench log](bench.csv) includes unsuccessful runs as well as the six runs on the final image (u through z). Each row describes one logical player. Each run used 1,600 frames, with staggered starts. The table shows complete reports per second per player, measured between the first and last complete report on each link.

| Run | Players | Source period | Reports received | Per-player rate | Source periods skipped |
| --- | ---: | ---: | ---: | ---: | ---: |
| u | 4 | 22.5 ms | 318 | 44.28–44.44 Hz | 0 |
| v | 1 | 22.5 ms | 87 | 44.39 Hz | 0 |
| w | 2 | 22.5 ms | 170 | 44.32–44.42 Hz | 0 |
| x | 4 | 22.5 ms | 321 | 44.29–44.72 Hz | 0 |
| y | 2 | 10 ms | 384 | 99.94–100 Hz | 0 |
| z | 4 | 10 ms | 646 | 84.95–93.41 Hz | 76 |

All final links opened both HID channels, completed the LED exchange and finished with zero invalid player or sequence tags. The two-second window makes the endpoints matter. A measured rate just above the source frequency can occur if the first report was delayed. The stress source is synthetic. These numbers say nothing about how fast a physical pad scans its buttons.

The age columns measure frames from the scheduled source update to the frame containing its final fragment. Multiply by 1.25 ms. This omits within-frame time, controller sampling, USB, the game and display. For the two normal-rate four-player runs, mean ages were 9.19 and 7.31 ms, with maxima of 26.25 and 18.75 ms. A high average report rate alone cannot establish low latency.

### What changed between runs

* **a–d** established the radio path. The emulator sometimes ran out of the driver's 112 µs transmit lead when trying to send a full DH1 immediately after a full LED fragment. In c, player three delivered only one report.
* **e–m** answered full DH1s with an acknowledgment-only NULL and saved the outgoing payload for the next turn. Run j lost the acquisition handshake. No reports came through.
* **n–t** returned the emulator to acquisition after four unanswered opportunities, bounded by the original deadline. Both roles now report an error on an incomplete setup. The first attempt still has to land within the train.
* **u–z** kept the newest due input while a retry was in flight. Once the retry clears the next free turn carries that sample. One newer sample replaces any unsent older one. Runs t and u used the same hopping sequence. The receiver went from 284 to 318 reports, with 35 and zero skipped periods respectively. Channel conditions differed, so this is a single comparison. At four players and 100 Hz, two fragments per report consume every turn even before retries.

The receiver checks the player button and sequence against the matching tail of each input. A duplicate is discarded before reassembly. `rx_bad` counts rejected payloads and `rx_dup` counts duplicates. Late counters and return codes apply to the whole board and repeat on each player's row. The final image was 224,336 bytes, SHA-256 `1fc1c16fb119a908acbe82471b3f968d146fe6f4d74edfa48df3bac9f8d58bca`.

## Reproduce

From the firmware root, prepare the pinned dependencies and run the host checks first.

```sh
python tools/prepare.py
bash experiments/air/run.sh
cd experiments/air
idf.py -DPROJECT_VER=v0.4.0-air build
```

Use dedicated S3s with matching partitions and verified backups. Both boards run the same app. The serial console accepts `?` followed by a newline and responds with `AIR idle v1`. Every reset returns to idle. There is no automatic start or profile storage.

In a controlled bench setup, send `AIR E 2 18 5a8e12` to the emulator and then `AIR C 2 18 5a8e12` to the central, each terminated by a newline. Send the second command within the two-second acquisition window. Pick a fresh six-digit hexadecimal test LAP for each run, away from inquiry codes. The example uses two players and one report every 18 frames (22.5 ms). Select 1, 2 or 4 players. Period 8 is a stress case at 10 ms, the theoretical two-fragment limit with four equal turns and no retries.

The clock runs for 1,600 frames (two seconds), short enough to stay below the five-second task watchdog. The bench uses the lowest transmit step and the driver's per-transmission watchdog. BOOT or the receiver's 60 °C thermal limit stops a run. Check both summaries for a clean exit and each player's open and LED flags. An unfinished final report can leave the emulator one ahead. Check for invalid tags and missed source periods before interpreting throughput.

For a second S3 acting as one preconfigured player alongside a real DS3, use the [mixed radio fixture](../role/README.md#mixed-radio-fixture). Use `LONG llllll uu` for the 18-second mixed stream, or `JOIN llllll uu` for the two-second standalone check. Both follow the running receiver clock. The longer run uses the driver's radio sleep intervals to let the idle task feed the watchdog. The same thermal limit and BOOT stop apply. The original `AIR E` and `AIR C` commands still start a separate two-board test at clock zero.
