# Can the S3 run the Bluetooth clock?

A DualShock 3 connects by paging the address stored during USB setup. That puts the controller in charge of the Bluetooth clock and hopping sequence. A receiver that owns the clock could poll different players in successive frames. This lab tries to take over **one existing connection** and keep receiving gamepad input. It has passed simulated radio tests. A physical DS3 has yet to try the switch.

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

The host test runs the generated link loop against a simulated peer. It modulates GFSK replies at 16 samples per symbol, decodes transmitted bits, and passes a complete 49-byte input through both HID channels' setup and the two-fragment receive path. It checks refusal, absent capabilities, missed ID and POLL responses, clock wrap, a feature reply on the deadline, a pending name response across the switch and reply offsets from −1 to +1 µs in quarter-microsecond steps.

The simulated peer shares the driver's packet codec. These tests can catch state and timing arithmetic errors. They cannot establish interoperability, measure CPU cycles, check RF quality or prove the controller supports role switching.

## What changes on air

1. The bound DS3 pages the receiver as usual. The S3 reads feature octet 0 from the peer's feature request or queries it. Bits 3 and 5 indicate slot offset and role switching. With either missing it accepts the ordinary connection.
2. On the host connection request the S3 defers acceptance. It sends its slot offset, address and a switch instant in the old clock. For this first link the software clock starts in phase with the DS3, so the offset is zero. Its subsequent edges come from the S3. Admitting another player requires measuring the offset against that running clock.
3. The lab schedules the instant 128 slots (80 ms) ahead. The [Link Manager specification, §§4.1.1 and 4.4.2](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/br-edr-controller/link-manager-protocol-lmp--specification.html) requires at least 32 slots and twice the poll interval. The lab assumes a poll interval of at most 64 slots at setup. Verify this assumption in a capture before generalizing it. The lab requires a positive acceptance by the instant and skips the handoff if none arrived.
4. The S3 transmits synchronization packets (FHS) on the old hopping sequence and listens for an ID. The header uses the old link address. The payload gives the S3's clock and address and assigns link address 1 to the controller. The S3 uses the ID arrival time to center its receive window.
5. The S3 polls on the new hopping sequence. A matching NULL, DM1 or DH1 header confirms the switch. Pending Link Manager replies survive while the baseband sequence restarts. The S3 accepts the original connection request and queues setup completion. Both phases have a separate 32-slot deadline per the [Baseband specification, §8.6.5 and newconnectionTO](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/br-edr-controller/baseband--bb--specification.html). On timeout the S3 resumes the old schedule. If the peer changed roles but the response was lost, recovery may require a new connection.

## First physical test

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

An LED or ordinary input alone can mean fallback. If `late` rises, measure staging against the 112 µs radio lead before changing retry policy. A feature rejection would constrain this DS3 and this procedure. It would leave other approaches open.

## Beyond one link

The [poll scheduler](../scheduler/README.md) and [USB test](../dual-usb/README.md) are separate experiments. The driver still accepts one binding and runs one live host. A two-pad build needs a second admission window while polling the first player, independent link addresses, sequence numbers, queues, timing, outputs and disconnect handling. The normal driver permits multi-slot traffic. A scheduler with one frame per player must limit both directions to single-slot packets first.
