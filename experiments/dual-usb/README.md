# Dual USB gamepad test

One question: **does macOS turn one ESP32-S3 with two HID interfaces into two usable game controllers?**

This is a separate firmware with synthetic input and no radio code. It does not touch the receiver's source or settings. **It has not run on hardware yet.** The question is still open.

## What it presents

One USB device with two independent HID interfaces. Both use the DualShock 4 IDs (054c:09cc) and the report descriptor of the receiver at `c4c4899`, which Apple's Game Controller framework accepted with one interface. The input encoder comes from the receiver's `main/ds4.h`.

| | Interface | Endpoints | Synthetic input |
|---|---|---|---|
| Pad 1 | 0 | 0x81 IN, 0x02 OUT | Left stick X with L1 |
| Pad 2 | 1 | 0x82 IN, 0x03 OUT | Right stick X with R1 |

Each pad returns its own address in feature report 0x12, in case the host uses it to recognize duplicates. The USB serial number is shared, because USB has one per device.

A 12-second pattern moves pad 1 alone, pad 2 alone, then both together.

## Safety

* Every boot stays in USB serial. Gamepads attach only after a serial command.
* Attached pads send no input reports until you tap BOOT, or until 10 seconds after macOS configures the device if you chose `auto`. They do answer the host's own control requests.
* Hold BOOT for one second to return to serial. It also returns by itself after three minutes, a crash or a power cycle.
* If serial is ever missing, hold BOOT while resetting the board to enter the ROM downloader.

The pattern reaches whatever app listens to controllers. Close games first.

## Build and test

Dependencies are pinned to the receiver's versions. For an offline build, first copy the receiver's `managed_components` here. From an activated ESP-IDF 6.1.1 shell, in this folder:

```sh
idf.py build
bash tests/run.sh
```

The tests open no USB device. On macOS they also compile `build-host/verify`.

## Run it on a Mac

Use the native USB port and Python with pyserial and esptool. Replace only the application. The receiver's Studio binding is in the last sector of the same partition, so back up the whole partition first and keep the file private. Never overwrite an existing backup.

```sh
export DS3_PORT=/dev/your-receiver-port
backup=$(mktemp -d "$HOME/receiver-backup.XXXXXXXX") &&
esptool --chip esp32s3 -p "$DS3_PORT" read-flash 0x10000 0x100000 "$backup/receiver-app.bin" &&
test "$(wc -c < "$backup/receiver-app.bin")" -eq 1048576 &&
esptool --chip esp32s3 -p "$DS3_PORT" verify-flash 0x10000 "$backup/receiver-app.bin" &&
esptool --chip esp32s3 -p "$DS3_PORT" write-flash 0x10000 build/dual_usb_test.bin
```

This assumes the receiver's bootloader and partition table are installed. Do not use `idf.py flash`, which rewrites both.

Start the watcher in one terminal and the test in another:

```sh
build-host/verify 60
python tools/send.py auto
```

For the one-pad control, start `build-host/verify 60 --one` before `python tools/send.py one`, then tap BOOT once the pad is attached. Start a fresh verifier before each run and keep other controllers off. `send.py two` waits for BOOT with both pads. After returning to serial, `send.py status` shows the reports sent, completed and failed for each pad, plus which DS4 feature reports the host read.

To restore the receiver, return to serial and run:

```sh
esptool --chip esp32s3 -p "$DS3_PORT" write-flash 0x10000 "$backup/receiver-app.bin"
```

## Reading the result

| Verdict | Meaning |
|---|---|
| `PASS` | Two controllers, each with only its own input, active together. The answer is yes on this macOS version. |
| `MERGED` | One controller received both pads. |
| `ONE ONLY` | Game Controller showed input from only one pad. |
| `RAW ONLY` | Both USB and HID work far enough to deliver input, but Game Controller ignored it. |
| `DUPLICATED`, `PARTIAL` | Extra controllers showed the input, or the two were never active together. |
| `NO DEVICE`, `NO PATTERN`, `INTERFACES` | The run cannot answer the question. |
| `CONTROL OK` | The one-pad control worked. |

If `RAW ONLY` or `ONE ONLY` appears, repeat with `verify 60 --gc-only` to rule out interference from the raw HID listener. Compare the log's controller count before and after the pattern starts, since macOS might wait for a first report.

## What we know so far

On macOS 26.6, Apple's DualShock 4 rules in `AppleGameControllerPersonality.kext` 13.6.2 match a HID interface by vendor and product ID, without an interface number. That suggests both interfaces can match. It does not show how the Game Controller service handles two pads with one USB location and serial number.

A pass would cover this Mac and macOS version only. It would not cover Windows, Linux, individual games, rumble, motion, reconnecting one pad, or two radio links on one S3. Both pads appear and disappear together here. Removing just one would need a USB re-enumeration, which interrupts the other.

## Four players

| Resource | Two pads | Four pads | Limit |
|---|---:|---:|---:|
| IN endpoints, including EP0 | 3 | **5** | **5** |
| Endpoint numbers, including EP0 | 4 | 6 | 7 |
| USB FIFO, 32-bit words | 124 | 156 | 256 |
| HID interfaces in esp_tinyusb | 2 | **4** | **4** |

The limits come from the pinned TinyUSB driver and esp_tinyusb configuration, and `tests/run.sh` checks the endpoint and FIFO figures. The FIFO figures include the driver's DMA reserve, which slave mode does not need.

Four pads fit on paper and use every IN endpoint. That leaves none for a serial or debug interface next to them, and a fifth pad with its own interface is impossible. Polling all eight endpoints every millisecond needs eight 64-byte transfers per frame. Full-speed USB allows up to 19, so bandwidth is not the first limit. This firmware does not offer a four-pad mode.

## Simulate two or four pads on a spare S3

The optional UART build runs a Bluetooth Basic Rate packet test entirely in RAM. The programming port is enough for this test. For the separate USB gamepad test, connect the board's native data port as well. This build keeps its console on UART0.

Run `python tools/prepare.py` from the receiver root first. From this experiment directory, in an activated ESP-IDF environment, build with a separate configuration so the existing USB console build stays unchanged.

```sh
bash tests/loopback.sh
idf.py -B build-uart -DSDKCONFIG="$PWD/build-uart/sdkconfig" \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.uart" \
  -DDS3_PAD_BENCH=ON -DPROJECT_VER=v0.4.0-bench build
```

The app is `build-uart/dual_usb_test.bin`. Confirm the board's identity and partition table and verify a backup before replacing its app. Set `DS3_PORT` to that board's programming port. After installation, run the following commands.

```sh
python tools/send.py --uart "$DS3_PORT" status
python tools/send.py --uart "$DS3_PORT" bench
```

The firmware starts idle. The `bench` command never mounts gamepads or transmits. The simulator generates full 27-byte DH1 fragments with distinct link addresses and changing inputs, modulates them at 16 samples per symbol, then feeds the packed samples to the S3 decoder. It verifies fragment order, CRC, reassembly, stick and button mapping, player identity and each DS4 counter. Each pad sends 1,024 reports, matching the size of the original single-pad capture. The two USB interfaces still use their own separate, deterministic pattern.

### Measured on an ESP32-S3 at 240 MHz with PSRAM disabled

| Simulated pads | Complete reports | DH1 packets | Mean processing per packet | Largest observed |
| --- | ---: | ---: | ---: | ---: |
| 2 | 2,048 | 4,096 | 27,352 cycles (114.0 µs) | 65,422 cycles (272.6 µs) |
| 4 | 4,096 | 8,192 | 27,327 cycles (113.9 µs) | 33,294 cycles (138.7 µs) |

Both runs passed twice on the spare board. The simulator used 2,256 bytes per player for its host, test data, output and counters. The test image reported a minimum of 350,700 bytes free in internal byte-addressable memory. The SDR radio buffers are absent here.

The clock covers scheduling, decoding an already captured packet, HID reassembly, mapping, DS4 encoding on the second fragment and scheduler feedback. Signal generation is outside the measurement. The test starts with open channels, ideal samples and a busy queue. It skips radio switching, real slot deadlines, retransmissions and USB delivery. These numbers measure processing cost only. A complete multi-controller receiver still needs live RF and USB tests.
