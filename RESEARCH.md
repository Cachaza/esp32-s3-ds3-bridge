# Basic Rate on the ESP32-S3

## Who showed this was possible?

[**h0m3us3r’s original demonstration**](https://www.reddit.com/r/esp32/comments/1wq37xz/got_raw_iq_streaming_out_of_an_esp32s3_at_80_mss/) used the S3’s own receiver to capture raw I/Q samples. Those are two numbers per sample that preserve both amplitude and phase. A separate FPGA and USB interface carried the stream to a computer for analysis. [ESPARGOS](https://espargos.net/espsdr/) credits h0m3us3r with the first public disclosure of this capability on the ESP32-S3 and describes its own independent work on the capture path.

That demonstration and this firmware use the radio differently. The receiver here processes short bursts on the S3 itself and sends gamepad reports over USB. The code comes from [yu1745](https://github.com/yu1745/esp32s3-classic-bt), who adapted [Jonathan Muller’s NoModem driver](https://github.com/jonathanmuller/NoModem). The driver draws on [ESP-SDR](https://github.com/ESPARGOS/esp-sdr) through [esp-sdr-zephyr](https://github.com/cyber-murmel/esp-sdr-zephyr).

## Which hardware path?

The S3 IDF target has SOC_BLE_SUPPORTED and no Classic controller. The
[Espressif controller matrix](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/ble/overview.html)
describes the supported modes. This settles the stock HCI question only.
Even with the same symbol rate, LE 1M normally uses h near 0.5 and a fixed
LE packet engine. BR needs h near 0.32, 68-bit page IDs, clock-dependent
whitening and hopping, header protection and replies on 625 µs slot
boundaries. I found no working S3 BLE controller interface exposing that
combination. I did not rule out undocumented BLE modes by experiment.

[yu1745's S3 software BR implementation](https://github.com/yu1745/esp32s3-classic-bt/tree/f0adc3366c8cab58a45f3218321f99901154dcd3)
already runs the lower layers over raw I/Q. This was the highest-value
path to test. Its Linux SPP results are upstream evidence only. Serial
Port Profile does not talk to a DS3.

## What was reused

* [esp32-s3-elrs-tx](https://github.com/Cachaza/esp32-s3-elrs-tx), commit 716bd24599d7f2f566f8f26dda918eeb291de7fe.
  Reused its IDF 6.1.1 tools, sdkconfig defaults, native USB console pattern,
  channel preload strategy, lowest gain setting and bank ownership model.
  See main/app.c prepare_radio, main/wave.c, docs/maintenance.md and
  docs/bench.md there. The upstream BR component already contains a
  Bluetooth-timed derivative of the same NoModem driver. Do not initialize a
  second copy. ELRS slot timing, CRC and LoRa synthesis are inapplicable.
  ELRS uses 125 µs TX settle in this revision. The BR driver uses 18 µs
  fast-lock settle and its own per-slot deadlines. The actual retune time
  also includes register and PLL operations.
* [ESPARGOS esp-sdr](https://github.com/ESPARGOS/esp-sdr/tree/3ab3b65bb62f2d9427ee33c2c3b627427e729294)
  describes the capture path. The BR driver takes 16 MS/s bursts and
  streams during longer packets. [iq-tx research](https://github.com/jochenhammes/esp32-sdr-trx/blob/6de35a5138c8f6d7bf6af2b6c8dd0c99342e72f0/docs/research/DESIGN-IQ-TX.md)
  documents the 40/80 MS/s playback engine, packed signed ten-bit I/Q,
  clipping and corruption with simultaneous writes. The BR driver stages
  40 samples per bit in a separate bank. Its LUT amplitude of 480 is above
  the linear range reported in that other setup. Distortion and actual
  radiated power on this board are unknown.
* [eSpDR](https://github.com/h0m3us3r/eSpDR/tree/f279bf823eee41796dfd1ac21f13e1ed9b418c82)
  uses an FPGA and FT600 for full-rate export. [d8rx](https://github.com/mb6611/esp32-d8rx/tree/8ea74c3666189d6e9c52f0e0bb92c3b8f82e1072)
  demonstrates scheduled hopping and sign-only sampling on an original
  ESP32. Neither supplies a standalone S3 BR controller.
* [BTstack L2CAP](https://github.com/bluekitchen/btstack/blob/80847419689c627717684551d3dde0e8c47299cf/src/l2cap.c)
  was a reference for channel setup. The reused baseband passes ACL
  fragments directly to its host. Integrating a full HCI controller to
  feed BTstack adds another interface and memory pressure.
  [Bluepad32 DS3](https://github.com/ricardoquesada/bluepad32/blob/d49ff7afb30ea29317d913b1fdea4434515cfe6e/src/components/bluepad32/parser/uni_hid_parser_ds3.c)
  and its [pairing notes](https://github.com/ricardoquesada/bluepad32/blob/main/docs/pair_ds3.md)
  supply the report layout, feature enable and USB pairing procedure.
  Neither library is linked.

## Measurements and interpretation

CPU clock was 240 MHz. One pass over all 79
frequencies from 2402 through 2480 MHz in even then odd order gave
79 completed captures of 3072 samples each. Every capture varied.
The mean retune took 1824036 / 79 / 240 = 96.2 µs and the maximum
24752 / 240 = 103.1 µs. Staging a 68-bit ID took at most 22.2 µs and
the detector took at most 169.6 µs. These maxima include cold calls.
The synthetic check resampled staged DAC memory into ADC format and
found 79/79 correct access codes. No RF loopback, packet error rate,
frequency accuracy or worst-case slot guarantee can be inferred.

The initial probe log shows IDF falling back to full PHY calibration
without NVS initialization and a 2 MB bootloader header on 16 MB flash.
The existing 1 MiB factory partition fits within that header. The
bootloader and partition table were intentionally retained.

Core 1 handles BR. Core 0 handles USB OTG and the gamepad mapper.
[The two USB controllers share one internal PHY](https://docs.espressif.com/projects/esp-iot-solution/en/release-v2.0/usb/usb_overview/usb_phy.html).
The first USB-only run enumerated and delivered reports, then a soft
restart left the serial interface unavailable. The follow-up explicitly
returns the PHY to Serial/JTAG before restart.

The standard receiver does not implement EDR, out-of-band audio, authentication,
encryption, role switch, general SDP, or a full HID host. The DS3 is
expected to initiate both HID channels. The FHS address check is a filter,
not authentication. A page response necessarily precedes knowledge of
the central address. Keep the setup isolated.

## First over-the-air result with generic USB HID

The local board established a two-way Basic Rate link to the address
read from the DS3 over USB. In the generic HID trial
the device detected 14 candidate page IDs, decoded one FHS matching the
controller, completed link setup and accepted both incoming L2CAP channels.
The control handshake field 256 means a received HIDP success byte of zero
with the presence flag set. The player-one LED lit. The controller then
supplied 49-byte input reports over interrupt PSM 0x13. The S3 forwarded
them as USB report 1. SDL independently observed the physical input changes.
This demonstrates the raw I/Q approach for this controller and board.
It does not establish a general BR/EDR controller or a way to enable Classic
in the stock BLE peripheral.

After the first USB-removal trigger failed to enumerate, a separate serial
trial succeeded. The cause of the first trigger failure is unresolved.
Physical BOOT activation worked in both subsequent combined runs. The
first combined logger only printed selected changes. The final logger
uses nonexclusive HID access and records every changed input. The
Swift observation and SDL observation
are different API tests. The former did not expose a GCController.

The radio-only development build logged a PLL calibration warning at
startup, then linked. The final build requests full calibration directly
as in the ELRS RF configuration. There is no evidence that the earlier
warning prevented the link. No calibrated spectrum measurement was made.

## Native Game Controller experiment on macOS 26.6

The [public API](https://developer.apple.com/documentation/gamecontroller/discovering-game-controllers)
client enables background input so a command-line process can observe events
without taking focus. The RF-free test alternates right X between 128 and 160.
The original profile enumerated over USB but
returned no GCController. The installed GameControllers-SDL.bundle PS3
personality maps triggers to button indices 8 and 9. To keep analog triggers
I chose the dedicated DS4 USB input layout. AppleGameControllerPersonality
on this installation matches the second DS4 revision at vendor 1356 and
product 2508. No Mac system preferences or device databases were modified.

The adapter keeps its own product strings and sends 64-byte USB reports.
The serializer follows TinyUSB's host/hid_controller example and Bluepad32's
DS4 report 01 definitions. One input report carries the four stick axes,
hat, buttons, wrapping six-bit sequence, analog triggers and inert auxiliary
fields. That first implementation ignored output reports. Vendor diagnostics moved to 0xd0 and
0xd1 to avoid standard DS4 feature numbers. The logger converts input to
the prior logical format and leaves out the changing packet counter.

Under the same test, Apple's framework found
the extended profile and right X alternated between 0 and 0.148 after
framework processing. The live wireless test
then exercised real controller inputs without a host translation app.
These logs describe polled, changed values. They are not RF packet counts,
latency measurements or evidence of behavior in a particular game.

## Automatic standby, effects and motion

The current firmware waits in page scan with USB Serial/JTAG available. It
keeps the existing radio scheduling deadlines, yielding one tick at the
upstream idle checkpoint to let the watchdog run. USB gamepad enumeration
requires fresh DS3 input. Normal link loss resets into listening. BOOT and
the thermal trip set a one-shot RTC marker to pause instead. The first
automatic build missed the S3 USB reset reason used by the flasher.
Adding ESP_RST_USB made the readback reset enter standby. A software reset
after controller power-down also restored listening on two live runs.

The [Apple haptics test](https://developer.apple.com/documentation/gamecontroller/gcdevicehaptics/createengine%28withlocality%3A%29)
requested separate left and right handle effects. Output report 5 reached
the native OUT endpoint. The adapter coalesces updates, prioritizes stops
and sends HIDP output to the DS3 in a free ACL queue. Two commands drove
different motors, one at amplitude 124 and the other binary. Eight nonzero
updates and two stops were transmitted. The controller returned eleven
successful handshakes including the initial LED command. Handshakes alone
do not establish motor movement. Both pulses were independently felt.

The DS3 update includes a finite duration of 32 units, estimated at 320 ms,
refreshed every 100 ms to tolerate missed frames. The firmware limits an
unchanged effect without fresh host writes to one link supervision interval.
A game that sends one constant effect for longer may see it cut short.
The physical duration was not measured.

The first [GCMotion](https://developer.apple.com/documentation/gamecontroller/gcmotion/sensorsactive)
test showed tilt, but an apparent constant 6.47 rad/s spin. Untrimmed raw
yaw only varied from 3 to 6. Following [DsHidMini's measurements](https://github.com/nefarius/DsHidMini/blob/master/docs/MOTION.md),
USB feature 1 identified field 7. Selecting feature EF page A0 required
48 bytes including the ID on macOS. A 49-byte request returned zeros.
F5 was unchanged. Each subsequent LED/rumble packet sent FF and the
factory trim at payload offsets 5 and 6. Resting yaw moved to about 346,
far enough from both rails to measure turns. The offset still differs
from the factory center. Full-scale turns can saturate asymmetrically.

After 32 settling reports, a stable 64-report window sets the center.
The initial 96 reports take roughly 2.2 s at 44–45 Hz. The 204–819 rest
bounds follow the measured tracker. The estimated ±3 count quiet band
covers most observed static variation. Some small residual drift remains.
Holding a very steady turn at startup can bias zero. Let the pad rest
during connection. An unstable pad may take longer. The scale follows the
inverse of [RPCS3's nominal DS4 conversion](https://github.com/RPCS3/rpcs3/blob/master/rpcs3/Input/ds4_pad_handler.cpp).
Acceleration uses individual factory gains and the X, −Z, −Y convention
from [Linux](https://github.com/torvalds/linux/blob/master/drivers/hid/hid-sony.c).
Apple reported bidirectional yaw and all three acceleration axes. Absolute
angle accuracy, sensor latency and drift over extended play remain unmeasured.

[Linux hid-playstation](https://github.com/torvalds/linux/blob/master/drivers/hid/hid-playstation.c)
reads features 12, A3 and 02 (hex) on USB. They provide receiver identity,
firmware metadata and identity calibration for normalized motion values.
A Linux guest probed all three using real HID captures with a substituted
address. ABS_RX followed the RF-free 160 to 128 transition. FF_RUMBLE
produced report 5 with weak 64 and strong 128. This covers kernel parsing
and output generation. It does not exercise Linux USB enumeration or RF.
A separate x64 DirectInput program ran against the live bridge in CrossOver.
It does not establish native Windows or [XInput support](https://learn.microsoft.com/en-us/windows/win32/xinput/xinput-and-directinput).


## Bench limits

The driver uses its lowest TX step. Its 60 °C trip follows the ELRS bench
guard, 5 °C above that project's recorded receiver reading. This is a lab
threshold, not a component rating. The 250 ms statistics cadence also
checks temperature. Stale input goes neutral after 100 ms, roughly four
missing reports at the observed 44–45 Hz. The 2.5 s link timeout follows
2,000 Bluetooth frames. BOOT debounce is an estimated 50 ms.

The 10 s synthetic stick mode alternates once a second to give USB time to
enumerate and capture several transitions. The 30 s radio bench modes and
three-minute observation windows are estimates for manual interaction.
The 350 ms motor checks with two-second spacing make the effects easy to
distinguish. The USB host tools sample at 8–20 ms to observe the roughly
22 ms input cadence. These are polling intervals, not latency measurements.

## Turbo

The receiver can repeat a physical button before mapping. D3 byte 30 bits 0–5 select the rate and D4 byte 31 bit 0 advertises support. Zero preserves legacy behavior. The 1–10 taps/s options are trial rates with equal press and release times. The shortest fixed phase (50 ms) spans two measured 22.5 ms DS3 periods. The existing USB loop checks deadlines on its 1 ms retry tick. A new press after a generated release needs fresh complete input. No new wireless samples are generated.

In v0.2.6, D9 byte 2 bit 1 advertises optional timing variation. Set D3 byte 30 bit 6 with a nonzero rate to use it. The first press is immediate. Each later press gets a pseudorandom offset of up to 4% from the fixed schedule. Adjacent offsets can differ by up to 8% of the period. Splitting each resulting interval evenly keeps each phase at least 46 ms at 10 Hz, enough for two observed 22.5 ms reports and one 1 ms retry tick. A stall that would leave less than 45 ms in the next phase restarts the deadline from the current time. This can lower the average during stalls.

In a host simulation of 1,000 intervals per rate with 1 ms service ticks and 22.5 ms input reports, gaps at 8 Hz ranged from 116 to 134 ms and averaged 125.005 ms. At 5 Hz they ranged from 185 to 215 ms and averaged 200.008 ms. These measurements cover the scheduler. USB delivery and game input sampling can change the observed timing.

With a nonzero rate, holding PS and pressing the selected button toggles a session flag on a complete report. Early fragments suppress the shortcut without toggling. The button remains suppressed until released, including when PS comes up first.

Starting in v0.2.5, D9 reads advertise R2 support in byte 2 bit 0. D3 byte 30 bit 7 selects physical R2. Zero keeps R1, including on earlier profiles. R2 repetition uses the configured hair-trigger threshold or the DS3 digital R2 bit. Each pulse updates both the digital bit and analog pressure before remapping. Pausing restores the ordinary trigger path. The shortcut consumes residual analog pressure as well as the digital bit. A solo PS tap reaches USB on release for one complete report. Holding PS to power off still runs on the controller. A wake press is ignored until PS comes up.

DS3 output byte 11 (including HIDP and report ID) carries LED 1 for the connection and LED 2 for active Turbo. A steady LED does not require periodic commands. Motor changes carry both LED bits. D4 byte 31 bit 1 advertises the shortcut and bit 2 reports the live state. The saved D3 rate stays unchanged.

Host tests drive the session loop and DS4 encoder with a held button, remapping to R2, release, re-press and signal loss. These tests establish simulated button timing only. For timing measurements of physical input, leave Turbo off.

With v0.2.3, PS and a fresh cardinal Up or Down press adjust the session rate by 1 Hz on a complete report. D4 byte 31 bit 3 indicates extended settings and the high nibble reports the live rate even while paused. D3 byte 31 has four two-bit fields from low to high. They select repeat mode (hold, three or five presses), adaptive rumble (off, physical L1 or L2), left stabilization and right stabilization. The two unused mode values of 3 are invalid. Zero preserves old profiles.

An optional burst finishes after release. PS cancels it. Signal loss, profile changes and disconnect discard pending repeats. The optional rumble preset halves the large motor command and mutes the binary motor during aim. Each stick can ignore changes within 1–3 raw counts of the last accepted value. This trial range uses the two bits available per stick. Start at one count for the smallest observable change on an 8-bit axis. Center and endpoints pass immediately. No future report is required. Small deliberate movements inside the band can be lost.

Starting in v0.2.4 a half-second PS hold or a rate adjustment temporarily replaces the normal LED mask. Each mask uses the sum of the printed numbers 1 through 4, picking a single light when possible. A 1.5 second preview gives time to glance down without masking normal status for the whole session. Both timings are initial usability choices. The receiver uses complete reports to time PS and discards a pending query on loss of freshness. The same coalesced rumble command carries the preview or restored lights. No extra radio task or change to USB input scheduling is required.

## Gamepad presence and applied profiles

On this receiver, toggling BOOT with the DS3 off left the native serial port available. The first USB gamepad observation after PS saw one successful HIDP output handshake and 18 accepted input reports. macOS detected the gamepad at the same polling timestamp. The firmware now requires success after queuing the LED command and another valid input in both automatic and timed wireless modes. The test did not optically timestamp LED 1. The controller sends no report identifier in the handshake. A delayed enable response is a possible ambiguity. Successful inputs and page scan are distinct states.

Studio applied Shooter over a nonexclusive HID feature channel while the Apple Game Controller client continued reading. The DS3 charge byte was 5 (full). Across 131 distinct raw R2 values, pressure below the 12% threshold mapped to zero and pressure above it to 255. During L2 yaw assist, mapped horizontal right-stick values spanned 0–255 with the physical stick inside the configured deadzone. The app restored Standard and the input transform returned to identity.

A separate USB-only test set the right deadzone to 30%, large enough to suppress the simulated 32-count excursion. Stick X changed from 160 to 128. On restart the setting read back correctly. A second restart restored defaults. The firmware stores only the active 32-byte settings record in its own NVS namespace and does no explicit partition erasure. Comparing live records before and after the test found all 43 previous records intact. No flash write is attempted until radio and HID shutdown. Cutting power beforehand can discard a pending update.

## Input timing and memory

On an Apple Silicon Mac the earlier build delivered 12,002 USB inputs in
12.001 seconds. The receiver's mapped input counter increased by 535 over
the same window (44.58 new DS3 samples per second). A USB packet arrived
roughly every millisecond, but most packets carried a repeated sample.
The mean interval between wireless samples was about 22.4 ms. These counts
do not establish the delay from a button press to a game.

The new build uses the existing receive semaphore. The consumer waits at
most one 1 kHz scheduler tick so it still services USB retries, BOOT,
thermal checks and neutralization. Each complete new input gets a USB
transfer even when the controls are held. After a successful transfer the
IN endpoint can idle until a new sample or a change in mapped output.
Settings and loss of input can change output without a new wireless packet.
The USB-only diagnostic retains the original continuous traffic.

For the calibrated receiver built with ESP-IDF 6.1.1 and size optimization,
the application image went from 284,672 to 277,536 bytes. Static DIRAM in
the linker report fell from 158,942 to 140,894 bytes. These figures include
the new diagnostic reports. A clean checkout with different calibration
data or build paths can give slightly different sizes. The maintenance
probe now allocates its 3,072 32-bit samples only while it runs. The
generated radio component omits outgoing paging, inquiry responses and
the unused RFCOMM send path. It keeps the full signaling receive buffer.
The multi-slot radio still reserves 192 KiB at 0x3fcb0000–0x3fce0000.
Do not treat the linker report's remaining capacity as free heap.
The 2 MiB default keeps the same single-app partition layout. Both builds
disable external RAM. Testing so far used a 16 MiB flash board.

### Measured on the receiver

The same DS3, Dell dock and Apple Silicon Mac ran the older firmware with
timing instrumentation and then the optimized build. Both images passed
flash readback. Studio was open with Standard applied. Each build supplied
two windows of 512 complete reports with the controller at rest. The first
window started just after enumeration. The second started later in the same
connection, with a longer gap on the baseline. This is a short comparison
on one setup. Differences in USB polling phase can shift individual medians.

| Receiver interval | Baseline | Optimized |
| --- | ---: | ---: |
| Median time to submit to USB | 522 µs | 35 µs |
| Median time to USB completion | 1,246 µs | 416 µs |
| 95th percentile to completion | 1,752 µs | 907 µs |
| Longest time to completion | 1,839 µs | 915 µs |
| Minimum free internal 8-bit heap reported by D6 | 60,100 B | 78,216 B |
| Largest free internal block | 31,744 B | 36,864 B |

Percentiles use nearest ranks over the 1,024 samples per build. The two
individual completion medians were 1,240 and 1,325 µs before optimization,
394 and 646 µs afterward. All four windows had a median interval of
22.5 ms between incoming DS3 reports, zero unobserved IDs within each
window and zero increments in the late-slot counter. The first window
used 11,505 USB transfers for 512 mapped inputs on the baseline and 512
transfers for 512 mapped inputs on the optimized build.

A separate optimized window covered 512 inputs during physical trigger
movement. Its median, 95th percentile and maximum were 703, 969 and 973 µs.
Apple Game Controller saw full travel on all four stick axes, both analog
triggers, both D-pad axes and Cross. Input returned to neutral and the
receiver resumed listening after power-off. PS alone reconnected the pad.
Apple recorded Cross down and up before BOOT stopped the connection.
The receiver was re-armed and stayed absent from the gamepad list while
the controller was off. The maintenance test captured
all 79 channels and recognized 79 synthetic IDs in memory.

These times start once the receiver has assembled a valid HID report and
end in the first successful USB IN completion callback. They exclude the
wait for a controller sample, over-the-air transfer, host processing and
rendering. The DS3 did not start producing new samples more often.

### Repeat the measurement

For a hardware comparison use two images with identical D5/D6 timing
instrumentation. Keep the USB port, host clients, controller, profile,
position and RF conditions fixed. Run the recorder in the README on each
image after enumeration. The default 512 samples give about 26 samples
in the slowest 5%. Compare median, 95th percentile, maximum, missing IDs
and late-slot counter changes together. Report a gap as unobserved, since
a slow host reader can miss a complete sample. Avoid extrapolating a
latency improvement from a size report or packet counts alone.

* D5 contains three little-endian records of four 32-bit words. Each has
  the mapped input ID, reassembly time, submission time and first USB IN
  completion callback time. Timestamps use the same microsecond clock
  modulo 2^32. The receiver retains three completions to fit one 64-byte
  control packet. The recorder excludes the initial snapshot.
* D6 contains six little-endian 32-bit values. They are successful IN
  transfers, mapped inputs, late slots, free internal byte-addressable
  heap, its low-water mark and largest contiguous free block. Read it
  at the beginning and end to avoid traversing the heap for every input.

## Earlier delivery for buttons, sticks and triggers

The first latency benchmark started after assembly of the whole HID
report. Extending the timer back to packet acceptance revealed a wait
that the earlier benchmark could not see. In an instrumented baseline
on the same DS3, all 1,024 complete inputs used two DH1 packets. The
first packet carried 27 bytes, including the four-byte L2CAP header and
the HIDP tag. That left 22 DS3 report bytes. Buttons and both sticks fit
in bytes 2–9, and L2 and R2 are in bytes 18–19. The second packet carried
the remaining bytes including battery status and inertial measurements.

The median gap between accepted fragments was 11.250 ms. After the second
fragment passed validation, the radio waited another 854 µs in the median
case before handing it to the HID code. The baseline median from the first
slot start to USB completion was 12.978 ms. Compare with the much narrower
485 µs median from assembled HID to USB within that same baseline capture.

In a live session, the bridge now decodes the control bytes from the first
validated fragment. It sends changed output without waiting for the tail.
No future controls are predicted. The early path carries the last complete
motion reading. Only complete reports refresh the connection deadline,
advance calibration, update battery and motion, or establish a session.
When the first packet is valid but the continuation is lost, the control
change may already have reached the game. It cannot reset the 100 ms
stale-input timer. The receiver falls back to complete reports if the
fragment layout does not match or there is insufficient FIFO space.

### Measured on the same DS3, receiver and Mac

Each image passed application readback. The baseline was stationary.
The new run used Standard and included active play, with a second Mac
reader checking the USB values. Each capture covers 1,024 complete inputs.
Both had zero gaps in recorded complete IDs and zero new late slots.

| Measurement | Median | 95th percentile | Maximum |
| --- | ---: | ---: | ---: |
| Baseline first slot to complete USB report, 1,024 samples | 12.978 ms | 13.474 ms | 14.728 ms |
| New first slot to changed USB controls, 703 samples | 0.874 ms | 1.368 ms | 1.380 ms |
| New first slot to complete USB report, 1,024 samples | 12.122 ms | 13.111 ms | 18.850 ms |

The 703 changes include raw stick jitter. The other 321 inputs had no
recorded control change. All 703 reached USB before acceptance of the
second packet, with zero observed full-report fallbacks. Each matched
the raw and mapped control bytes read independently on the Mac. The mean
time from the first slot to changed controls was 0.981 ms. Comparing
each change to the full USB transfer for that same input, controls arrived
11.255 ms earlier on average. New motion readings still require both
packets. Processing after final packet acceptance went from a median
854 µs to 3 µs before reassembly was reported.

At capture end, 2,091 eligible fragments since boot had run ahead of
their replies. None missed the dispatch guard. The maximum measured
dispatch cost was 3,386 cycles (14.1 µs), with at least 52,687 cycles
(219.5 µs) remaining to the scheduled reply. This leaves 44.5 µs above
the normal preparation lead in this run. It is not a worst-case guarantee.

Sampled RX / TX / CRC counter deltas were 18,293 / 2,058 / 23 in the
baseline and 17,988 / 2,083 / 79 in the active run. The CRC counter
also includes packets rejected for weak symbols. The interval between
complete reports had the same 22.500 ms median but its 95th percentile
rose from 22.501 to 23.750 ms. Movement, antenna orientation, traffic
and host readers were not controlled between runs. Repeat matched trials
before drawing conclusions about RF reliability. The calibrated app
was 278,944 bytes, used 142,310 bytes of static DIRAM and reported a
minimum free internal heap of 76,932 bytes. No external RAM was enabled.

Apple Game Controller registered 809 distinct consecutive states during
the whole session, including full travel on all four stick axes, both
analog triggers, D-pad and Cross. It returned to neutral and disconnected.
The receiver resumed listening and no gamepad remained enumerated.

### How to measure

Use a connected DS3 and run the following command. Move both sticks
continuously and vary trigger pressure during the capture. The default
Standard profile makes physical and mapped inputs comparable.

```sh
.venv/bin/python tools/latency.py .local/radio.csv --radio --count 1024
```

D7 holds three 20-byte records in little-endian order. Each contains the
complete report ID, first and last accepted fragment timestamps (three
32-bit words in total), the estimated slot-to-first-acceptance delay
(16 bits), first packet type and fragment count (one byte each), then
the first-fragment-to-early-USB duration (32 bits). Time units are µs.
D5 retains its original meaning and timing boundaries. The host matches
D5 and D7 by ID. A zero duration means no change was recorded.
The sentinel 0xffffffff marks changed output delivered on the full
transfer without a matching early completion. The recorder includes
these in its changing-output summary and also lists the faster subset.
The early distribution includes only matched completions. A lost
continuation cannot appear in that distribution. Unobserved IDs count
gaps between complete reports in the recorder and cannot establish the
absence of lost radio packets.

Changes refer to mapped output. Gyro aiming or a profile update can
change it when the full report arrives. If USB stalls until a new
prefix arrives, the receiver retries the pending motion sample with the
latest controls. The completion is credited to the pending report. D7
cannot assign a separate early time to that newer prefix. Check the
wire data against D4 when investigating stalled transfers.

D8 returns four little-endian 32-bit values. The first two count eligible
packets processed early and deferred by the timing guard since boot.
A refused acknowledgement can skip transmission before this guard.
Those packets do not increment the deferred counter.
The last two give maximum dispatch cost and minimum remaining time to the
scheduled reply in CPU cycles (240 cycles per µs). They are measured around
payload handling and reader notification. Other work before transmit is
outside that interval. Check D6 for late slots as well.

Neon traced the extra wait to the next receive callback and proposed
moving payload handling ahead of the scheduled reply. Only established
DS3 input in the observed two-DH1 layout takes this path. The reply is
already prepared. At the latest observed baseline acceptance (395 µs),
625 − 395 − 175 leaves 55 µs before normal transmit preparation. The
guard budgets 25 µs for dispatch, initially estimated as just under half
that window. When time is tight, processing stays in the next receive
callback. The driver's final 112 µs deadline is unchanged.

### What sets the lower bound

The [Bluetooth baseband specification](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/br-edr-controller/baseband--bb--specification.html)
defines 625 µs slots and 1 Mbit/s Basic Rate. A full, unencrypted DH1 here
has 72 access bits, 54 coded header bits, a one-byte payload header, 27
data bytes and a 16-bit CRC. That is 366 µs on air before the receiver
can validate the first packet. The board estimated 389 µs from the
synchronized slot start to software acceptance in the median baseline
sample. The slot origin comes from the receiver's radio clock, with
microsecond rounding. It is not an independent RF measurement.

The [S3 USB peripheral](https://docs.espressif.com/projects/esp-iot-solution/en/latest/usb/usb_overview/usb_otg.html)
uses full speed at 12 Mbit/s. The HID endpoint requests the shortest
[full-speed interrupt polling period](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbspec/ns-usbspec-_usb_endpoint_descriptor)
of one 1 ms frame. The 64 data bytes alone take 42.7 µs on the bus.
Adding 366 and 42.7 gives an optimistic lower bound of 409 µs from
the first packet start. This excludes computation, USB protocol overhead
and the wait for the next poll. With uniform arrival phase, the mean
poll wait is half a frame, putting an idealized mean near 909 µs before
those overheads. Actual phases can cluster. A single sample or short
window can be faster than that mean.

New controller states arrived about every 22.5 ms. An event uniformly
distributed relative to periodic sampling at that rate would wait about
11.25 ms on average, but sampling inside the DS3 is not instrumented.
The report interval is observed on this controller and link. It is not a
limit of Bluetooth Basic Rate, a guaranteed DS3 rate, or a button-to-screen
measurement. A new USB transfer cannot create a new physical measurement.

## Onboard profiles in v0.3.0 development builds

[Studio’s protocol guide](https://github.com/Cachaza/s3-studio/blob/develop/v0.3.0/docs/protocol.md) specifies the versioned feature reports. The bank holds three profiles, one for each of the original Studio presets or any other local profile. It occupies 212 bytes before NVS overhead. Slot changes are in RAM during play. Disconnect commits the entire bank, including the selected slot. Empty slots are skipped.

D9 GET byte 2 bit 3 advertises the profile manager, so the full mask is 15. Feature DC has a 60-byte payload. Multibyte fields are little-endian.

* GET DC has the same ten-byte header as DA, including the revision. Three 16-byte UTF-8 labels follow at bytes 10, 26 and 42, NUL-padded unless all 16 bytes are used. Bytes 58 and 59 are zero.
* SET DC byte 0 is 1, byte 1 the operation, byte 2 the zero-based source, byte 3 the destination, bytes 4 and 5 zero, and bytes 6 to 9 the observed revision. Bytes 10 to 25 hold the label for a rename. Every unused byte must be zero.

| Operation | Effect |
| --- | --- |
| 1 rename | Label an occupied slot. An empty label removes the name |
| 2 swap | Exchange two different slots, either of which may be empty. The active settings stay active at their new position |
| 3 duplicate | Copy an occupied slot and its label to an empty one. The active slot does not change |
| 4 clear | Empty an occupied slot unless it is the last. Clearing the active slot selects the first occupied one |
| 5 activate | Select an occupied slot |

An accepted request adds one to the revision and discards any staged DA write. A rejected one changes nothing. USB gives no error for a rejection, so read DC back to check the result. Like any settings change, an accepted request releases toggles and resets the session's Turbo rate and pause state.

A DA write can name its slot with byte 42 set to 1, the label in bytes 43 to 58 and byte 59 zero. DB is unchanged. A DA/DB or D3 write without a label clears the name of the slot it overwrites. GET DA never returns labels.

Labels are saved on disconnect in a separate 258-byte `labels1` record next to `slots1`, whose layout is unchanged. The record also holds a copy of each slot's settings. On load a label is used only if that copy matches the slot, so a name is dropped if older firmware changed the settings under it. Older firmware ignores the record. A missing or damaged record loses names only.

The controller path applies calibration before stabilization and stick curves. It uses unmodified trigger pressure for stage and reset decisions. Toggles operate on physical button edges before remapping. Shift selects the destination map. Full-press actions add game outputs independently of that map. The monitor keeps both the untouched physical report and final output. Optional notifications use an estimated 100 ms pulse, one existing rumble refresh interval. Pulse feel, calibration tolerances, HID writes and shortcut timing still need hardware validation.


## One radio and multiple players in v0.4.0

In the [role-switch experiment](experiments/role/README.md), a physical DS3 handed timing to the S3. The first POLL reply arrived 2.25 µs away from the previous ID timing prediction. Independently finding its sync word let the receiver acquire the new clock. [One serial capture](experiments/role/ds3-capture.csv) shows 425 mapped reports in 21.25 seconds while the S3 was central. The default receiver still runs the original loop.

A [replay of 1,024 measured reports](experiments/scheduler/README.md) estimates how long ready data waits for a reply slot. At the 95th percentile, the lossless model adds 2.999 ms with two pads and 5.374 ms with four. It assumes the DS3 keeps its original cadence after switching roles. The first live central run delivered reports more slowly, so that assumption needs revisiting. These are scheduling estimates. They exclude the controller’s sampling delay, game engine and display.

The [USB lab](experiments/dual-usb/README.md) ran on a spare S3 over one cable. The [four-player capture](experiments/dual-usb/macos-4.txt) and [two-player capture](experiments/dual-usb/macos-2.txt) show independent simultaneous gamepads in macOS 26.6 Game Controller. Each interface completed 547 USB input transfers without a failed callback. The board generated the reports locally. The [air bench](experiments/air/README.md) separately tested multiple logical wireless links using one S3 as the controller emulator. It exercised the scheduler, L2CAP, HID, retransmission and report mapping. Multiple physical pads and simultaneous USB delivery remain untested.
