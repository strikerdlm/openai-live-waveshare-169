# Verification and limits

[GitHub Actions](https://github.com/strikerdlm/openai-live-waveshare-169/actions/workflows/build.yml) runs the build and offline suites on a clean checkout. It has read-only repository permissions and uses synthetic input. It never requests an API key.

| Check | Evidence | Boundary |
| --- | --- | --- |
| Host C++ | Two CTest targets with AddressSanitizer and UBSan, using the production renderer, button debounce and session controller | Fake SDK calls exercise start gating, overlapping captions, local mute, reconnect, disconnect, expiry, diagnostic, and confirmed versus unconfirmed close. |
| Display | Sixteen modes at 240 × 280, rounded-corner mask, long words, extended Latin, malformed UTF-8 and 200 deterministic random captions | [Preview](../preview.png) comes from RGB565 output. The panel requires an optical check. |
| Audio | PCM limits, damaged/fragmented packets, C++ and Python byte agreement, mocked streams, 150 synthetic frames and variable block sizes | No measurement of USB throughput, speaker quality, feedback, echo or real-time jitter. |
| Credentials | Dummy USB and I²S images with non-ASCII and quoted input, byte limits, NVS structure and ESP-IDF integrity checker | Does not access a real key or probe the flash on a device. |
| Upstream | SDK's 25 host regression tests with the pinned source | Includes portable protocol and other example tests. This is separate from a connected WebRTC session. |
| Firmware | ESP-IDF v5.5.6, ESP32-S3, 16 MB flash, 8 MB octal PSRAM at 80 MHz, esp_audio_codec 2.4.1 | Image SHA-256 trailer, partition bounds, flash file allowlist, console configuration and certificate bundle checked by [bundle.py](../tools/bundle.py). |

The Windows desktop tools were also exercised with Python 3.13. Repeat the Python tests after generating the C++ fixture `build-host/packet.bin` with CTest. For the complete test path use [the Docker build](../README.md). The container's package output intentionally excludes test data and private NVS. Build timestamps and paths can change digests between compilations. Keep the matching local SHA256SUMS with each build.

## Known upstream warnings

The pinned libSRTP and usrsctp sources emit integer format warnings. The ESP-IDF linker warns that `pthread_rwlockattr_init` and `pthread_rwlockattr_destroy` are unimplemented. The [SDK preparation step](https://github.com/openai/openai-live-esp32/blob/4d7aacd963479d09f14b685946e8e4d0c42b8fa2/tools/prepare_peer.py) uses default (NULL) attributes for the actual locks. The warning calls remain in the third-party lifecycle code. The linker produced a valid image. Repeated setup and teardown still need to be exercised on hardware.

## Wi-Fi signal

The Ready trace adapts the [NetAlly Wi-Fi link graph](https://www.netally.com/user-guides/cyberscope-air/Content/B_Testing-Applications/AutoTest/Wi-Fi/Wi-Fi-Profile-Test-Results.htm) to the 240-pixel panel. [Cisco’s 8821 voice handset guidance](https://www.cisco.com/c/en/us/support/docs/collaboration-endpoints/wireless-ip-phone-8821/217219-troubleshoot-cp-8821-wireless-phones.html) informed the dotted −67 dBm reference. The fair/weak boundary and hysteresis are Pocket Live display choices.

- The first valid reading gives three bars at −67 dBm or higher, two from −75 through −68 and one below −75. Each threshold then moves 2 dB in the direction of change to reduce flicker. For example, strong drops to fair at −70 and returns at −65. The number and trace use raw readings.
- The graph spans −90 to −40 dBm. More extreme readings stay visible numerically. The display task reads the [last beacon RSSI](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/api-reference/network/esp_wifi.html#_CPPv421esp_wifi_sta_get_rssiPi) at an existing refresh about once per second after IP acquisition. No scans or additional redraws are requested. Only the last 30 samples are kept in RAM.
- Host tests cover timer rollover, sampling frequency, threshold chatter, missing samples, out-of-range values, disconnects between draws, and history eviction. A pixel comparison checks that signal changes during a captioned call with a countdown stay inside the icon.
- On the board, compare Ready near the router and farther away. Check that the numeric value and graph respond without repeated bar changes near a threshold. Interrupt Wi-Fi, reconnect and verify the previous trace is gone. During a call check audio continuity, button latency and caption readability as reception changes.

## First physical checks still pending

1. Confirm board model and power, boot into Setup and verify the panel window, color order and BOOT response.
2. Use the local audio check with a headset. Verify the bridge closes input when muted, when the board resets, and on exit. For I²S check sample clock, channel selection and feedback separately.
3. Provision locally, confirm Wi-Fi, time and TLS, then manually start one short conversation. Check caption order, speech wake, audio, mute, stop and usage in the OpenAI project.
4. Repeat across several calls. End the bridge during a call and interrupt Wi-Fi separately. Confirm microphone gating, local stop, no automatic paid restart and recovery on a fresh tap.

See [first boot](first-boot.md) for the bench procedure. No physical or paid API result is implied by the offline tests.
