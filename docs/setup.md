# Build, pair and restore

Use an ESP32-S3 with native USB data, GPIO0 BOOT and a compatible flash layout. The tested board has 16 MiB of flash. The default build now targets 2 MiB of flash, DIO at 80 MHz, with a 1 MiB factory application partition ending at 0x110000. PSRAM is disabled. A physical 2 MiB board still needs testing. For an existing checkout, review any generated sdkconfig overrides before rebuilding. The USB-to-UART port cannot present the gamepad. Use a data cable for the DS3 during setup.

Start from an activated ESP-IDF 6.1.1 shell with Git and Python 3.12. Commands below use a POSIX shell. Set DS3_PORT to the actual native Serial/JTAG port. Check the board identity, capacity and partition layout and back up the board before writing. The full IDF flash command below replaces the bootloader, partition table and application. Use a dedicated test board.

```sh
export DS3_PORT=/dev/your-receiver-port
python -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
.venv/bin/python tools/prepare.py
tests/run.sh
.venv/bin/python tests/check_calibration.py
.venv/bin/python tests/check_pair.py
```

Connect exactly one DS3 by USB. Identification reads its Bluetooth address and factory motion data. Keep it connected for pairing.

```sh
.venv/bin/python tools/pair.py identify
idf.py build
if test -e .local/board-backup.bin; then
    echo "Backup exists. Preserve it and verify the board before continuing."
else
    esptool --chip esp32s3 -p "$DS3_PORT" read-flash 0 ALL .local/board-backup.bin
fi
```

Stop if the backup already existed or the read failed. Verify the backup independently and preserve it before proceeding. Never overwrite an existing backup. Review sdkconfig.defaults for your hardware. Only flash in the controlled setup. On reset the receiver starts listening.

```sh
idf.py -p "$DS3_PORT" flash
.venv/bin/python tools/board.py status
.venv/bin/python tools/pair.py pair
```

Pairing replaces the controller’s saved host. The helper first saves the original six bytes under .local, then reads back F5 to verify the change. Preserve .local privately for restoration. The controller address and calibration are compiled into the image. Repeat identification and rebuild before switching controllers. The USB setup helper has been tested on macOS only. All setup and diagnostic logs containing controller addresses should stay private.

Unplug the DS3, lay it flat and press PS. Leave it still for about three seconds for gyro zeroing. The receiver waits for a successful controller handshake following the LED command and a subsequent valid input before attaching USB. BOOT only toggles listening and maintenance. It does not create an empty player slot. An LED rejection causes a retry. The board cannot directly observe the physical LED. Launch the game once connected. Hold PS until the LEDs go out to finish. BOOT deliberately pauses the whole bridge. Tap BOOT again or cycle board power to resume. To undo pairing, reconnect the DS3 by USB and run `.venv/bin/python tools/pair.py restore` from the same directory.

## Diagnostics

While the pad is off, use `tools/board.py status` with the helper Python environment. The serial port disappears during play because USB OTG and Serial/JTAG share a PHY. Use `pause` to enter maintenance, then `test` for ten seconds of simulated right-stick motion without RF. Use `arm` to leave maintenance. Keep the receiver unplugged outside the controlled environment.

* Run `.venv/bin/python tools/latency.py .local/timing.csv` while playing with one bridge attached. This records the time between completed wireless input reassembly and USB transfer completion on the receiver. It excludes controller sampling, radio reception, OS and game processing, and display delay. The recorder needs firmware with features D5 and D6.
* Add `--radio --count 1024` to include D7 and D8. On the tested DS3, changed controls reached USB in 0.874 ms at the median from the first radio slot. Motion and battery still need the second packet. See [measurements and limitations](../RESEARCH.md) for the packet timing, missing-sample rules and comparison with full reports.
* On macOS, run `swift tools/gamecontroller.swift 180` for controls or `swift tools/effects.swift` for motion. Add `--rumble` to the latter for two brief motor checks. Use `.venv/bin/python tools/effects.py` for raw sensor samples and motor counters.
* On Linux, check the physical USB device with evtest and the PlayStation driver. For a repeatable driver-only test, run `.venv/bin/python tools/capture.py .local/capture` during the simulated stick test. The capture replaces the Bluetooth address. In a disposable Linux guest with uhid, hid-playstation and evdev loaded, compile tests/uhid.c and run it from the capture directory with access to /dev/uhid and /dev/input. It creates a temporary virtual controller.
* On Windows, build tests/windows.c with MinGW using `gcc tests/windows.c -o windows.exe -ldinput8 -ldxguid`. Use the bridge as the sole DS4-compatible gamepad. Move both sticks to their limits and press Cross. [DirectInput and XInput](https://learn.microsoft.com/en-us/windows/win32/xinput/xinput-and-directinput) have different device support.

See [engineering notes](../RESEARCH.md) for measurements and test boundaries.
