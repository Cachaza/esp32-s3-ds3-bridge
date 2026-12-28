# Try another controller on an ESP32-S3

I have a DualShock 3 here. If you have an Xbox Wireless Controller, DualShock 4, DualSense or Nintendo Switch Pro Controller, I'd love help finding out how far these two experimental receivers get on real hardware. [Report a result](https://github.com/Cachaza/esp32-s3-ds3-bridge/issues/new) even if the controller never connects. Fixes and PRs are welcome.

**Both images compile for the ESP32-S3. Only the DS3 has been verified wirelessly on hardware.** These builds use the same USB gamepad encoder and profiles. They run separately from the [DS3 firmware](https://github.com/Cachaza/esp32-s3-ds3-bridge) and from each other.

| Image | Controller to try | What the code does | Biggest unknown |
| --- | --- | --- | --- |
| Xbox BLE | Xbox One S with BLE firmware (045e:0b20), Xbox Series X/S (045e:0b13) | Scans on BOOT, opens BLE HID through ESP-IDF, checks the Microsoft product ID and decodes report 1 | Advertising, bonding and notifications on each firmware revision |
| Classic | DualShock 4 or DualSense | Initiates a Basic Rate connection to a specified controller, opens HID control and interrupt channels and reads simple or extended reports | Whether the controller permits the connection and sends input |
| Classic | Original Switch Pro Controller | Same connection path, requests mode 0x30 and also understands 0x3f | Pairing requirements, report mode and uncalibrated stick range |

**Try Xbox BLE first if you have a choice.** The [software Classic link](https://github.com/yu1745/esp32s3-classic-bt/tree/f0adc3366c8cab58a45f3218321f99901154dcd3) lacks pairing, authentication and encryption. A controller requiring those will fail before input reaches the decoder. The Classic build is a connection experiment. A failed connection is useful evidence. Use your own equipment in an authorized test setup.

## Build one image

Use a spare ESP32-S3 with native USB data and BOOT on GPIO0. Start in an activated ESP-IDF 6.1.1 shell with Git and Python. The Xbox build uses the HID host example supplied in that SDK. From a new directory run

```sh
git clone --branch controller-lab https://github.com/Cachaza/esp32-s3-ds3-bridge.git
cd esp32-s3-ds3-bridge
```

For Xbox BLE run

```sh
idf.py -C controllers -B "$PWD/controllers/build-xbox" -DRADIO=xbox build
```

For the Classic experiment run

```sh
python tools/prepare.py --controllers
idf.py -C controllers -B "$PWD/controllers/build-classic" -DRADIO=classic build
```

The builds use separate directories because ESP-IDF Bluetooth and the software radio cannot own the radio at the same time. Neither uses the DS3 pairing script or a DS3 binding.

### Install on the test board

Check your board and USB port first. These commands use the project's 2 MiB DIO 80 MHz layout, replacing the bootloader, partition table and app. Keep a verified full flash backup and any controller pairing backup private. Use a fresh board if the current layout or data needs to be preserved. BLE pairing can save a bond in NVS and change which host your controller remembers.

```sh
export PORT=/dev/your-test-board
RADIO=xbox  # change to classic for the other build
idf.py -C controllers -B "$PWD/controllers/build-$RADIO" -DRADIO="$RADIO" -p "$PORT" flash monitor
```

### Xbox BLE

1. Check the [model and firmware](https://github.com/ricardoquesada/bluepad32/blob/main/docs/supported_gamepads.md). Older Classic firmware, Xbox 360 and the proprietary Xbox Wireless protocol are outside this build.
2. Put one Xbox pad in pairing mode. Tap BOOT on the board to start the five-second HID scan. It expects exactly one device named `Xbox Wireless Controller`. Keep other pads off. If no unique match appears, try BOOT again.
3. Look for `Xbox BLE HID open` and move a stick. If opening fails, reset the board before retrying.

### DualShock 4, DualSense or Switch Pro

1. Find your own controller's Bluetooth device address in a system that shows its hardware details. A device name or macOS UUID won't work. Disconnect it from other hosts. The address stays in RAM for this session.
2. Put the pad into connection mode. Hold Share and PS on DS4, Create and PS on DualSense, or the sync button on Switch Pro until the lights flash.
3. In the serial monitor type one line and press Return. Use `ds4 AA:BB:CC:DD:EE:FF`, `ds5 AA:BB:CC:DD:EE:FF` or `pro AA:BB:CC:DD:EE:FF`, substituting the address of your pad. The board makes one outbound attempt. Reset to try again.
4. Save the `HID` status line without any device addresses. The counters show how far the attempt got through paging, link setup, the HID control channel and the interrupt channel. An open channel alone doesn't establish that controls work. Move a stick and check for valid input.

## What to check

The first valid input switches the native USB port from serial to gamepad. Losing the serial monitor then is expected. Close the monitor if it tries to reconnect. The USB identity is the same emulated DualShock 4 as the DS3 bridge. Test both sticks, D-pad diagonals, all four face buttons, triggers, shoulder buttons, stick clicks and release to neutral. Face buttons follow physical positions. Switch triggers are digital. Tap BOOT during play to end the session. Check that the gamepad disappears, then repeat setup for a second connection.

These builds target **basic controls only**. No controller rumble, motion, touchpad, adaptive triggers, battery reporting, idle timeout, automatic reconnect or XInput. Studio uses the existing profile format. Its DS3 radio timing diagnostics do not apply. If the board stays in gamepad mode, hold BOOT while tapping RESET and release BOOT to enter the ROM downloader.

In an [issue](https://github.com/Cachaza/esp32-s3-ds3-bridge/issues/new), include the Git revision, image, S3 board, controller model and firmware, OS, last status line, controls tested and what happened on disconnect. Redact Bluetooth addresses, serial numbers, keys and private paths. Please target code contributions at `controller-lab`.

## Reproduce the software checks

With a C compiler and sanitizers, run `python tools/prepare.py --controllers` then `bash controllers/tests/run.sh` from the repository root. Tests use synthetic Xbox notifications and Classic HID packets, including fragmented extended reports, CRC errors, configuration replies and disconnects. They exercise mapping to USB report bytes and simulate the USB session. They do not exercise the physical radio, controller or USB bus.

The [Classic host](main/classic_host.c) adapts [yu1745's Basic Rate implementation](https://github.com/yu1745/esp32s3-classic-bt) and the bridge's ACL queue. Report references include [Bluepad32](https://github.com/ricardoquesada/bluepad32/tree/d49ff7afb30ea29317d913b1fdea4434515cfe6e/src/components/bluepad32/parser), [SDL's DualSense driver](https://github.com/libsdl-org/SDL/blob/main/src/joystick/hidapi/SDL_hidapi_ps5.c) and [asukiaaa's Xbox parser](https://github.com/asukiaaa/arduino-XboxControllerNotificationParser/tree/77a449d77970166a01c25ef7c26c084a42c3a5d6). See the [original research and credits](../RESEARCH.md).
