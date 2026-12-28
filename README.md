# DualShock 3 wireless receiver for ESP32-S3

**Bring your PS3 controller back into the game.** One ESP32-S3 gives your DualShock 3 a wireless USB receiver with automatic reconnect, analog triggers and rumble on Mac.

[**Build your receiver**](docs/setup.md) · [**Get S3 Studio**](https://github.com/Cachaza/s3-studio/releases/latest) · [Compatibility](#compatibility) · [How the radio works](#how-the-radio-works)

I wanted to play games on my Apple Silicon Mac with the PS3 controller I already owned. Now I press **PS** on my DualShock 3 and macOS sees a USB DualShock 4. When I turn the controller off, the player slot opens up again.

The DualShock 3 uses Bluetooth Classic. The ESP32-S3 officially supports only Bluetooth LE, so the firmware [handles Bluetooth Classic in software](#how-the-radio-works) using the board’s built-in radio. No extra radio module, controller modifications or background app.

**Have an Xbox Wireless Controller, DualShock 4, DualSense or Switch Pro?** I’ve added [two experimental receiver builds](https://github.com/Cachaza/esp32-s3-ds3-bridge/tree/controller-lab/controllers). They compile and pass simulated input tests. I only have a DualShock 3, so I’d love help testing real connections. [Tell me how far you get](https://github.com/Cachaza/esp32-s3-ds3-bridge/issues/new), even if pairing fails. PRs are welcome.

## Get connected

You need a DualShock 3, an ESP32-S3 with a native USB data port and a USB data cable for each. Download [S3 Studio](https://github.com/Cachaza/s3-studio/releases/latest) for macOS, Windows or Linux. The new USB installer is in beta. You can also [build from source](docs/setup.md).

1. **Install and pair once.** Plug in one fully erased S3 or existing DS3 receiver and your wired controller. In Studio, open [Receiver setup](https://github.com/Cachaza/s3-studio/blob/main/docs/setup.md), check the firmware version and choose **Check devices**. Confirm the board and controller, then choose **Install and pair**. Studio backs up the board and the pad’s previous host before replacing each.
2. **Unplug the pad and press PS.** Leave it still for about three seconds for motion calibration. Launch your game when the controller connects.
3. **Hold PS to power off.** When the lights go out, the gamepad disappears from the Mac and frees up the player slot. Next time, just press PS.

BOOT pauses or resumes listening. Keep the paired build and backup files private.

## Same controller, different games

With [S3 Studio](https://github.com/Cachaza/s3-studio), a light squeeze of R2 can fire a shot in one game and give you just a little throttle in another. Tune stick response, remap buttons and adjust rumble. Horizontal gyro aiming is optional.

**Change R1 speed while you play.** With [Studio](https://github.com/Cachaza/s3-studio/releases/latest) and [receiver firmware](https://github.com/Cachaza/esp32-s3-ds3-bridge/releases/latest) v0.2.3, choose **Buttons → R1 Turbo**, set 1–10 taps per second and apply. Hold **PS** and tap **Up** or **Down** on the D-pad to change speed by one step. Tap **R1** while holding **PS** to pause or resume. LED 2 lights when active. Reconnecting or applying a profile restores your saved rate.

**Check the rate without changing it.** With firmware v0.2.4 and Turbo configured, hold PS for half a second, then release. The player lights briefly show the rate. Add the numbers next to the lit LEDs. For example, 1 + 3 + 4 means 8 Hz. The same preview appears when you adjust speed. Afterward LED 1 shows the connection and LED 2 shows active Turbo. A short PS tap still goes through to the game.

**Try a different feel.** Repeat while holding R1 or choose a three- or five-tap burst. Press PS to cancel a burst. **Rumble** can soften vibration when you hold your aim button. **Sticks** can filter small movements independently on each stick. All four features work with Studio closed. New effects default to off. Use repeated inputs only where allowed.

Apply a profile, close Studio and play. The S3 handles the controls and saves your settings when you turn the pad off.

## Compatibility

I tested one DualShock 3 on an Apple Silicon Mac running macOS 26.6. [Apple’s Game Controller framework](docs/evidence/native-check.log) picked up both sticks, analog triggers, the D-pad and Cross. I also tested both rumble motors, acceleration and rotation. Games may show PS4 button prompts. The DS3 has no touchpad.

| Host | Result |
| --- | --- |
| Apple Silicon Mac | Wireless controller, automatic reconnect, controls, rumble, acceleration and yaw. SDL3 also recognized the gamepad. |
| Windows through CrossOver | DirectInput read Cross and both horizontal axes from 0 to 65,535. No XInput emulation. |
| Linux 6.12 arm64 in QEMU | Replayed USB reports through hid-playstation. evdev read stick motion and sent a force feedback report. |

Native Windows and Linux USB testing is still open. [Here’s how to try it](docs/setup.md#diagnostics).

## How the radio works

The S3 officially supports Bluetooth LE. To receive Bluetooth Classic, the firmware processes the raw radio signal itself.

[h0m3us3r’s original demo](https://www.reddit.com/r/esp32/comments/1wq37xz/got_raw_iq_streaming_out_of_an_esp32s3_at_80_mss/) showed how to read raw I/Q samples from the S3’s radio. [ESPARGOS](https://espargos.net/espsdr/) credits h0m3us3r with the first public disclosure on this chip and independently developed ESP-SDR. [yu1745](https://github.com/yu1745/esp32s3-classic-bt) used that capability to implement Bluetooth Basic Rate in software.

I replaced the serial demo with a [DS3 HID host](link/hid_host.c) and connected it to [TinyUSB](main/usb.c). The S3 processes the radio samples on the board. The Mac gets ordinary USB gamepad reports. [Radio research and measurements](RESEARCH.md) · [Original eSpDR project](https://github.com/h0m3us3r/eSpDR)

## Latency while playing

Why wait for the battery level before telling a game you pressed Cross?

My DS3 splits each report into two packets, typically **11.25 ms apart**. Both sticks, both triggers and the buttons fit in the first one. The receiver forwards changes as soon as that packet checks out. Fresh gyro data, acceleration and battery status arrive in the second.

[![One measured input reached USB after 0.874 ms. The full report with motion followed at 11.870 ms.](docs/bridge.svg)](docs/evidence/slot-final.csv#L903)

Across [703 changes](docs/evidence/slot-final-host.log), the median from the first radio slot to USB completion was **0.874 ms**. My pad sent fresh reports roughly every **22.5 ms**. Controller sampling, the game and the display all add time beyond the receiver measurement.

<details>
<summary>Timing captures and test conditions</summary>

| First radio slot to USB completion | Median | 95th percentile |
| --- | ---: | ---: |
| [Original full reports](docs/evidence/slot-before.log), pad at rest | 12.978 ms | 13.474 ms |
| [Changed controls](docs/evidence/slot-final.log), pad moving | 0.874 ms | 1.368 ms |
| Full reports in the same moving run | 12.122 ms | 13.111 ms |

Each run covered 1,024 complete reports. All 703 early changes in the moving run reached USB before the next fragment, including small stick movements from drift. The receiver keeps the previous motion values until the next complete report. After 100 ms without a complete report, it releases the controls.

The moving run had 79 radio rejections versus 23 at rest. Neither recorded a late reply. I need matched tests to separate movement and radio conditions from the firmware change. [Measurement details](RESEARCH.md#earlier-delivery-for-buttons-sticks-and-triggers)

[Raw timing captures](docs/evidence/)

</details>

## Could this become a universal Bluetooth controller adapter?

**The hardware-tested build connects one DualShock 3 and presents it as a wired DualShock 4 over USB.** The experimental builds keep that USB output and change the wireless input. Retro console output is still a proposal.

### Other wireless controllers on Mac and PC

The [controller-lab branch](https://github.com/Cachaza/esp32-s3-ds3-bridge/tree/controller-lab/controllers) has two separate firmware images for testing basic controls. Neither has been tested with a physical controller.

* **Xbox One S and Series X/S** with compatible [BLE firmware](https://news.xbox.com/en-us/2021/09/08/xbox-controller-firmware-update-rolling-out-to-insiders-starting-today/) use the S3’s native Bluetooth LE stack. Check the [controller model](https://github.com/ricardoquesada/bluepad32/blob/main/docs/FAQ.md) first. The experiment doesn’t implement proprietary Xbox Wireless or XInput.
* **DualShock 4, DualSense and original Switch Pro** use an experimental outbound Bluetooth Classic connection. The software radio lacks authenticated pairing and encryption. Controllers requiring either will fail before sending input. Testing where the connection stops is as useful as a successful gamepad test.

### Bluetooth adapters for PS2 and Nintendo Wii

| Target | What a port would need to emulate |
| --- | --- |
| PlayStation 2 | A wired controller on the PS2 controller port. [This external PS1/PS2 receiver](https://github.com/Micha213/BlueRetro-PS1-2-Receiver) shows the idea. |
| Nintendo Wii | A [Classic Controller on a Wii Remote’s extension port](https://github.com/darthcloud/BlueRetro/wiki/BlueRetro-System-Specific-User-Manual#wii-ext), or a GameCube controller on [Wii models with those ports](https://en-americas-support.nintendo.com/app/answers/detail/a_id/2650/~/what-is-the-difference-between-the-models-of-wii-consoles). The game must support that input. |

[BlueRetro](https://github.com/darthcloud/BlueRetro) already implements these interfaces on the original ESP32. Start with an external adapter before considering an internal mod. Either build needs console-specific signaling, timing and electrical checks. Soldering in this USB receiver alone won’t add support.

For a port, start with [`pad_t`](main/pad.h). It carries buttons, sticks and triggers through the [profile settings](main/profile.h) to the [USB encoder](main/ds4.h). Feed it from a new controller or send it to a console port. Motion and rumble follow separate paths in [the main loop](main/main.c).

## Hardware and radio notes

The v0.2.0 app image was 280,320 bytes. The target is 2 MiB of flash with PSRAM disabled. I tested a 16 MiB board. A physical 2 MiB board remains untested.

This prototype uses Sony’s USB IDs (054c:09cc) for driver matching. It has no USB ID allocation or RF certification. The wireless link has no authentication or encryption and can answer a connection request before checking the controller address. [Technical limitations](RESEARCH.md#bench-limits)

## Firmware updates

Open **Receiver setup** to check GitHub for [compatible firmware](docs/setup.md#studio-installer-build). Nothing flashes until you confirm. The receiver disconnects after 30 minutes without input and listens for PS again. Actual controller power-off and the new installer still need hardware testing.

You can also switch input timing while playing. Normal waits for both packets. Beta uses the early delivery measured above in v0.1.0. A fresh install defaults to Normal.

## Contributing

Have another controller or a retro console you can test with? [Open an issue](https://github.com/Cachaza/esp32-s3-ds3-bridge/issues) with the controller model, firmware version, target computer or console and the game you want to play. Mention whether you can test a build.

I’m also interested in other DS3 revisions, native Windows and Linux tests, and whether the controller can send fresh inputs more often. Include your board, OS and results in test reports. Remove Bluetooth addresses, serial numbers and local paths from logs. PRs are welcome.

## Credit and license

[AGPL-3.0-or-later](LICENSE). The build fetches [yu1745’s esp32s3-classic-bt](https://github.com/yu1745/esp32s3-classic-bt/tree/f0adc3366c8cab58a45f3218321f99901154dcd3). The HID host adapts its ACL queue and reassembly. Its radio work builds on [NoModem](https://github.com/jonathanmuller/NoModem), [ESPARGOS](https://github.com/ESPARGOS/esp-sdr) and [esp-sdr-zephyr](https://github.com/cyber-murmel/esp-sdr-zephyr). Keep upstream licenses and notices, including the GPL radio driver and tuning tables. ESP-IDF, the PHY libraries and TinyUSB retain their respective licenses. [Bluepad32](https://github.com/ricardoquesada/bluepad32) informed DS3 setup and [DsHidMini](https://github.com/nefarius/DsHidMini/blob/master/docs/MOTION.md) provided the factory calibration research.

I used Codex, Claude and Gemini for this project. This is an independent experiment, unaffiliated with Sony or Espressif.
