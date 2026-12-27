# ESP32-S3 DualShock 3 Receiver

**A wireless USB receiver for a PS3 controller using only the ESP32-S3’s built-in radio.** The DualShock 3 uses Bluetooth Classic. The S3 officially supports Bluetooth LE.

I reused the receiver from my [ExpressLRS project](https://github.com/Cachaza/esp32-s3-elrs-tx). I plug the board into my Mac, press PS on the controller and macOS sees a USB DualShock 4. With the Shooter profile I can hold L2 and turn the pad to aim left and right.

[h0m3us3r](https://www.reddit.com/r/esp32/comments/1wq37xz/got_raw_iq_streaming_out_of_an_esp32s3_at_80_mss/) showed how to capture raw I/Q samples from the S3’s radio in [eSpDR](https://github.com/h0m3us3r/eSpDR). [ESPARGOS](https://espargos.net/espsdr/) independently developed ESP-SDR and credits them with the first public disclosure on this chip. [yu1745](https://github.com/yu1745/esp32s3-classic-bt) got Bluetooth Classic Basic Rate working in software. I used that implementation to talk to a DualShock 3.

[Build and pair](docs/setup.md) · [S3 Studio](https://github.com/Cachaza/s3-studio) · [Radio notes](RESEARCH.md) · [Timing captures](docs/evidence/) · [First release](https://github.com/Cachaza/esp32-s3-ds3-bridge/releases/tag/v0.1.0)

> **Bench experiment.** Use your own hardware in controlled RF conditions. The link has no authentication or encryption. It can answer a page before checking the controller address. Pairing replaces the DS3’s previous host. The [setup tool](tools/pair.py) backs it up and can restore it. The prototype uses Sony’s USB IDs (054c:09cc) for driver matching. I have no allocation for those IDs or RF certification. Both need resolving before distributing hardware or firmware images.

## Gyro aiming

With L2 held and the right stick inside its deadzone, I turned the controller left and right. The [horizontal stick output](https://github.com/Cachaza/s3-studio/blob/main/docs/results.log) went from 0 to 255, the full range.

The DS3 already has a [single-axis gyro](https://github.com/nefarius/DsHidMini/blob/master/docs/MOTION.md). Hold the pad level and it measures how fast you turn left or right. The [receiver](main/profile.h) adds that movement to the right stick. Games that aim with the stick don’t need native gyro support. You still use your thumb for up and down. I’ve checked the output on the bench. How it feels in a shooter is still an open question.

In [S3 Studio](https://github.com/Cachaza/s3-studio), choose **Shooter → Motion** to adjust sensitivity, invert the direction or leave aiming on without L2. **Standard** leaves it off. Once applied, the mapping runs on the S3 with Studio closed.

## Try it

Use the S3’s native USB data port. The [setup guide](docs/setup.md) covers ESP-IDF, backing up the board, identifying the DS3 by USB, building the receiver and restoring the original pairing. The manual build includes your controller address and calibration. The v0.1.0 release is source only. Keep the build and pairing files private.

Once paired, unplug the controller, press PS and leave it still for about three seconds for gyro calibration. BOOT pauses or resumes listening. The receiver waits for a live controller before it takes a player slot.

The v0.1.0 app image on my board was 278,944 bytes. The build targets 2 MiB of flash with PSRAM disabled. I haven’t tested a physical 2 MiB board.

## What I tested

I used one DS3, an ESP32-S3 with 16 MiB of flash and a Mac running macOS 26.6. I got full travel on both sticks and triggers, the D-pad and Cross through [Apple’s Game Controller framework](docs/evidence/native-check.log). Both motors work. I also recorded acceleration on three axes and rotation on one. Games can show PS4 prompts. There’s no touchpad.

| Host | Result |
| --- | --- |
| Apple Silicon Mac | Wireless controller, automatic reconnect, controls, rumble, acceleration and yaw. SDL3 also recognized the gamepad. |
| Windows through CrossOver | DirectInput read Cross and both horizontal axes from 0 to 65,535. No XInput emulation. |
| Linux 6.12 arm64 in QEMU | Replayed USB reports through hid-playstation. evdev read stick motion and sent a force feedback report. |

I still need tests with the receiver plugged into native Windows and Linux machines. The [host tests](docs/setup.md#diagnostics) explain what to check.

## Latency while playing

The first time I measured the receiver, I started the timer after it had assembled the whole report. That missed the longest wait. On my DS3 the two packets of each report arrived **11.25 ms apart** at the median.

Both sticks, both triggers and the buttons fit in the first packet. The v0.1.0 firmware passes changed controls to USB as soon as that packet checks out. The second packet carries **fresh gyro data**, acceleration and battery status. Until it arrives, the receiver uses the previous motion reading. Only complete reports keep the link alive. After 100 ms without one, the receiver releases the controls.

[![One measured input reached USB after 0.874 ms. The full report with motion followed at 11.870 ms.](docs/bridge.svg)](docs/evidence/slot-final.csv#L903)

| First radio slot to USB completion | Median | 95th percentile |
| --- | ---: | ---: |
| [Original full reports](docs/evidence/slot-before.log), pad at rest | 12.978 ms | 13.474 ms |
| [Changed controls](docs/evidence/slot-final.log), pad moving | 0.874 ms | 1.368 ms |
| Full reports in the same moving run | 12.122 ms | 13.111 ms |

I recorded 1,024 complete reports per run. In the second run, [all 703 changes](docs/evidence/slot-final-host.log) reached USB before the next fragment. That includes small stick drift. The controller still sent a new report about every **22.5 ms**. These measurements exclude time waiting for the controller to sample a button, the game and the display.

The moving run had 79 radio rejections versus 23 at rest. Neither recorded a late reply. I need matched tests to separate movement and radio conditions from the firmware change. [Measurement details](RESEARCH.md#earlier-delivery-for-buttons-sticks-and-triggers)

## How it works

The [software radio](https://github.com/yu1745/esp32s3-classic-bt) handles the Bluetooth link. I replaced its serial profile with a [DS3 HID host](link/hid_host.c) and connected it to [TinyUSB](main/usb.c). The S3 runs the whole path for one paired controller. The Mac only handles USB. When the pad disconnects, the USB gamepad disappears and the board listens for the next press of PS.

The firmware runs in C. Python prepares the radio component, pairs the pad and records diagnostics. The optional profile editor runs in Rust.

## Contributing

I’m interested in other DS3 revisions, native Windows and Linux tests, and whether the controller can send fresh inputs more often. Please [open an issue](https://github.com/Cachaza/esp32-s3-ds3-bridge/issues) with your board, controller model, OS, firmware version and results. Remove Bluetooth addresses, serial numbers and local paths from logs. PRs are welcome.

## Credit and license

[AGPL-3.0-or-later](LICENSE). The build fetches [yu1745’s esp32s3-classic-bt](https://github.com/yu1745/esp32s3-classic-bt/tree/f0adc3366c8cab58a45f3218321f99901154dcd3). The HID host adapts its ACL queue and reassembly. Its radio work builds on [NoModem](https://github.com/jonathanmuller/NoModem), [ESPARGOS](https://github.com/ESPARGOS/esp-sdr) and [esp-sdr-zephyr](https://github.com/cyber-murmel/esp-sdr-zephyr). Keep upstream licenses and notices, including the GPL radio driver and tuning tables. ESP-IDF, the PHY libraries and TinyUSB retain their respective licenses. [Bluepad32](https://github.com/ricardoquesada/bluepad32) informed DS3 setup and [DsHidMini](https://github.com/nefarius/DsHidMini/blob/master/docs/MOTION.md) provided the factory calibration research.

I used Codex, Claude and Gemini for this project. This is an independent experiment, unaffiliated with Sony or Espressif.
