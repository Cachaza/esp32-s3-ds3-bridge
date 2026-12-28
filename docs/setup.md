# Build, pair and restore

For the easiest setup, use [Studio’s beta installer](https://github.com/Cachaza/s3-studio/blob/main/docs/setup.md). It checks GitHub for firmware, then lets you confirm the devices before flashing. The instructions below cover the manual alternative.

## Manual setup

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

Stop if the backup already existed or the read failed. Verify the backup independently and preserve it before proceeding. Never overwrite an existing backup. Review sdkconfig.defaults for your hardware. The receiver starts listening on reset. Its wireless link is unencrypted and unauthenticated.

```sh
idf.py -p "$DS3_PORT" flash
.venv/bin/python tools/board.py status
.venv/bin/python tools/pair.py pair
```

Pairing replaces the controller’s saved host. The helper first saves the original six bytes under .local, then reads back F5 to verify the change. Preserve .local privately for restoration. The controller address and calibration are compiled into the image. Repeat identification and rebuild before switching controllers. The USB setup helper has been tested on macOS only. All setup and diagnostic logs containing controller addresses should stay private.

Unplug the DS3, lay it flat and press PS. Leave it still for about three seconds for gyro zeroing. The receiver waits for a successful controller handshake following the LED command and a subsequent valid input before attaching USB. BOOT only toggles listening and maintenance. It does not create an empty player slot. An LED rejection causes a retry. The board cannot directly observe the physical LED. Launch the game once connected. Hold PS until the LEDs go out to finish. BOOT deliberately pauses the whole bridge. Tap BOOT again or cycle board power to resume. To undo pairing, reconnect the DS3 by USB and run `.venv/bin/python tools/pair.py restore` from the same directory.

## Studio installer build

**Idle disconnect.** After 30 minutes without input, the receiver releases the controls, requests a Bluetooth disconnect and returns to listening for PS. This matches the longest [PS3 controller auto-off setting](https://manuals.playstation.net/document/en/ps3/current/settings/powersave.html). The timer runs on the S3 with Studio closed. BOOT still pauses listening.

Held buttons, D-pad directions, trigger pressure and stick deflection keep the connection alive. The timer tolerates 10 raw counts of stick drift, about twice the resting offset on the test pad. It also counts changes in tilt or acceleration of about ⅛ g per axis and calibrated yaw of at least 10°/s. These are estimated activity thresholds only. They leave the game profile and USB inputs unchanged. A drifting pad outside these limits can keep the session awake.

The host test simulates the timeout and automatic re-arm. To verify power saving on hardware, leave the wireless pad still after a final button press. Confirm that the USB gamepad disappears, the pad’s LEDs go out and stay off, then press PS once and check that input returns without BOOT. A USB disconnect alone does not confirm that the pad powered down.

### Publish a compatible release

In an activated ESP-IDF 6.1.1 shell, commit the firmware changes and run the following from the repository root. Replace the example version with the new release tag.

```sh
tag=v0.2.0
bash tools/release.sh "$tag"
git tag "$tag" HEAD
git push origin "refs/tags/$tag"
gh release create "$tag" --verify-tag --draft --generate-notes build-releases/"$tag"/*
```

Review the draft and publish it as a regular release. You can also attach those files through the GitHub website. The script exports a clean copy of HEAD and runs the host tests. Publish only its five files. Never upload manual builds, bindings or flash backups.

The development version of Studio checks the latest 100 public releases. Stable offers compatible numeric tags from v0.2.0. Beta lists GitHub prereleases and tags ending in `-alpha.N`, `-beta.N` or `-rc.N`. The user chooses when to install. It expects `bootloader.bin`, `partition-table.bin` and `ds3bridge-studio-v1.bin` with GitHub SHA-256 digests. The tag must match the ESP-IDF app version. A tag alone, a draft or a controller-lab build does not qualify. Keep published files unchanged so interrupted installations can resume. A new flash layout or binding format needs a new installer contract and matching Studio support.

### Binding and recovery

Studio writes a 32-byte binding into the final 4 KiB sector of the 1 MiB factory partition at 0x10f000. The app must fit within 0xff000 bytes. The record contains the eight bytes DS3BIND1, six controller address bytes, gyro trim, a zero byte, six little-endian 16-bit calibration values and an IEEE CRC-32 over the first 28 bytes. Missing or invalid data leaves the board in serial mode without starting the radio. After installation, the serial command `I` returns the loaded checksum and Bluetooth host address. Keep this output private.

Studio updates preserve the bootloader, partition table and NVS. A new delivery key defaults to complete reports. Beta enables early delivery of buttons, sticks and triggers. Change the mode while connected, then turn the pad off before removing receiver power to persist it. The game profile is separate.

To restore a Studio pairing backup, plug in the matching DS3 and run `.venv/bin/python tools/pair.py restore "/absolute/path/to/peer-host.host"` with the original filename. Without a path, restore still uses the manual backup in `.local`.

## Diagnostics

While the pad is off, use `tools/board.py status` with the helper Python environment. The serial port disappears during play because USB OTG and Serial/JTAG share a PHY. Use `pause` to enter maintenance, then `test` for ten seconds of simulated right-stick motion without RF. Use `arm` to leave maintenance.

* Run `.venv/bin/python tools/latency.py .local/timing.csv` while playing with one bridge attached. This records the time between completed wireless input reassembly and USB transfer completion on the receiver. It excludes controller sampling, radio reception, OS and game processing, and display delay. The recorder needs firmware with features D5 and D6.
* Add `--radio --count 1024` to include D7 and D8. On the tested DS3, changed controls reached USB in 0.874 ms at the median from the first radio slot. Motion and battery still need the second packet. See [measurements and limitations](../RESEARCH.md) for the packet timing, missing-sample rules and comparison with full reports.
* On macOS, run `swift tools/gamecontroller.swift 180` for controls or `swift tools/effects.swift` for motion. Add `--rumble` to the latter for two brief motor checks. Use `.venv/bin/python tools/effects.py` for raw sensor samples and motor counters.
* On Linux, check the physical USB device with evtest and the PlayStation driver. For a repeatable driver-only test, run `.venv/bin/python tools/capture.py .local/capture` during the simulated stick test. The capture replaces the Bluetooth address. In a disposable Linux guest with uhid, hid-playstation and evdev loaded, compile tests/uhid.c and run it from the capture directory with access to /dev/uhid and /dev/input. It creates a temporary virtual controller.
* On Windows, build tests/windows.c with MinGW using `gcc tests/windows.c -o windows.exe -ldinput8 -ldxguid`. Use the bridge as the sole DS4-compatible gamepad. Move both sticks to their limits and press Cross. [DirectInput and XInput](https://learn.microsoft.com/en-us/windows/win32/xinput/xinput-and-directinput) have different device support.

See [engineering notes](../RESEARCH.md) for measurements and test boundaries.
