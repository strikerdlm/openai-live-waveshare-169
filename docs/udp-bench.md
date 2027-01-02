# One-board UDP redraw test

Use one Waveshare ESP32-S3-LCD-1.69, an ordinary 2.4 GHz access point and a computer connected to it by Ethernet. The computer sends 80-byte UDP datagrams to the board every 20 ms. The test measures delivery while Pocket Live's display driver reads PSRAM. The motivation is a published weak-signal Wi-Fi observation on another ESP32-S3R8 setup. [Upstream measurements](https://github.com/aaronn/esp32-s3-desense/blob/dd997efa0191d62f364a7660ae22dc5eb72f7b8e/results/README.md#wi-fi)

| Firmware profile | PSRAM | Entry point |
| --- | --- | --- |
| `live` (default) | 80 MHz octal | Ordinary Pocket Live voice client |
| `bench-80` | 80 MHz octal | Local UDP receiver |
| `bench-40` | 40 MHz octal | Same receiver and display workload |

The LCD SPI clock is 40 MHz in all three images. Each bench starts both phases with the same synthetic call frame, backlight on. In **normal**, the production renderer updates the meter, timer and captions at its usual 125 ms target. In **frozen**, the display task keeps the same schedule but skips all further presentations, including framebuffer comparisons and LCD transfers. A separate task receives packets in both cases. Audio capture, playback, time synchronization and Live sessions stay idle throughout.

## Build without a board

The PR workflow exports all three verified images in the `pocket-live-firmware` artifact. The root contains the voice firmware. Each bench has its own subdirectory with flash arguments and SHA256SUMS.

To build the same set locally in Docker, use the [README build command](../README.md#build-and-test-without-a-device) with `all` after `/src/tools/container.sh`. The output goes to `build-verified/`, `build-verified/bench-80/` and `build-verified/bench-40/`. With the pinned ESP-IDF environment active, individual bench builds use

```sh
bash tools/build.sh bench-80
python tools/bundle.py build-verified/bench-80 --profile bench-80
bash tools/build.sh bench-40
python tools/bundle.py build-verified/bench-40 --profile bench-40
```

Each bench has an isolated build directory and generated sdkconfig. Packaging verifies the selected mode, resolved PSRAM clock, image and partition table. The offline suite also exercises the actual socket receiver and Python sender on loopback.

## Run on hardware later

1. Choose the verified `bench-80` image first. When ready to flash, use that bundle's directory and flash arguments in [first boot](first-boot.md#2-optional-first-boot-without-a-key). Existing Pocket Live provisioning works for either bench. The receiver reads only the SSID and password. For a fresh device, run `python tools/provision.py --wifi-only` to prepare a private `~/.pocket-live/wifi-only.bin`, then use that file in the [private partition procedure](first-boot.md#5-write-only-the-private-partition). Writing a Wi-Fi-only image replaces any previous credentials in that partition. An app-only update preserves them.
2. Keep the board position, orientation, USB power, access point and host the same within each pair. Start near the access point, then repeat at a fixed weak-signal location. Test channels 1, 6 and 11 separately with comparable RSSI and the same channel width. The board displays its IPv4 address and PSRAM clock after DHCP.
3. Run the sender on the wired computer. Replace the example address with the one on the LCD. The sender uses Python's standard library.

```sh
python tools/udp_bench.py 192.168.1.42 --expect-mhz 80 --pairs 3 --packets 500 --label ch1-weak --output ch1-weak-80.csv
```

4. Each pair contains one normal and one frozen phase. The first mode alternates between pairs. Use `--first frozen` to reverse the starting order. A phase of 500 packets takes about ten seconds. The CSV is flushed after each completed phase. An interrupted phase produces no row.
5. Repeat with `bench-40`, `--expect-mhz 40` and a new output filename. Compare the normal and frozen rows within each pair at each clock and signal level. Repeating pairs gives a reference for variation between runs. The voice client can be restored later using the root `live` bundle.

## Read the CSV

| Field | Interpretation |
| --- | --- |
| `sent`, `received`, `missing`, `loss_pct` | Expected numbered datagrams and unique arrivals. Missing packets at either end count. Duplicate arrivals cannot cancel loss. |
| `duplicates`, `reordered` | Repeats of an observed sequence and unique arrivals below the highest previously observed sequence. |
| `mean_abs_jitter_ms`, `jitter_pairs` | For adjacent sequence numbers received at both positions, mean absolute difference between receiver spacing and actual sender spacing. A missing sequence breaks the pair. A blank indicates insufficient data. |
| `sender_max_gap_ms` | Largest gap between host sends. Use it to spot host scheduling delays. |
| `channel`, `rssi_min_dbm`, `rssi_max_dbm`, `rssi_samples` | Associated AP channel and range of valid RSSI samples at the start, periodically, and at the end. Missing RSSI stays blank. Reassociation or an observed channel change invalidates the phase. |
| `psram_mhz`, `redraws` | Clock reported by the firmware and presentations after the common initial frame, including the final receive grace period. Frozen must report zero. |

The board timestamps application-level UDP reads with its monotonic clock. Sender and board clocks need no synchronization. Wi-Fi retries, queuing and task scheduling all contribute to the result. Attributing a difference to RF sensitivity or estimating its effect on calls requires additional measurements.

The sender uses TCP port 47169 for setup and results. The board announces a per-phase UDP port and accepts data from the same computer's declared UDP source port with the matching trial ID. Use a local network that permits traffic between the wired host and the Wi-Fi station. After the final send, the board allows 250 ms for delayed datagrams. Loss of the control connection aborts the phase.
