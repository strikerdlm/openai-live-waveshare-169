# Verification and limits

[GitHub Actions](https://github.com/strikerdlm/openai-live-waveshare-169/actions/workflows/build.yml) runs the build and offline suites on a clean checkout. It has read-only repository permissions and uses synthetic input. It never requests an API key.

| Check | Evidence | Boundary |
| --- | --- | --- |
| Host C++ | Renderer and session CTest targets with AddressSanitizer and UBSan, plus a Unix socket loopback target | Fake SDK calls exercise start gating, overlapping captions, local mute, reconnect, disconnect, expiry, diagnostic, and confirmed versus unconfirmed close. |
| UDP bench | The Python sender drives the firmware receiver over loopback with a simulated display sink and radio. Known missing, repeated, reordered and delayed datagrams exercise loss, jitter, sender isolation and results. CI checks the resolved 80 and 40 MHz configurations and both bench images. | Measuring reception, actual redraw timing or a PSRAM clock effect requires the [one-board test](udp-bench.md). |
| Display | Fifteen modes at 240 × 280, rounded-corner mask, long words, extended Latin, malformed UTF-8 and 200 deterministic random captions | Both [call](../preview.png) and [sound check](../sound-check.png) previews are compared byte for byte against RGB565 renders converted to PNG. The panel requires an optical check. |
| Audio | PCM limits, damaged/fragmented packets, C++ and Python byte agreement, mocked streams, 150 synthetic frames and variable block sizes | No measurement of USB throughput, speaker quality, feedback, echo or real-time jitter. |
| [Lab notes simulator](lab-notes.md) | Synthetic captions, explicit consent and review, duplicate and concurrent saves, clock metadata, disconnects, reminder closure, sidecar validation and CSV export | The Responses API is mocked. These tests do not connect to the audio bridge or a board. |
| Credentials | Dummy USB and I²S images with non-ASCII and quoted input, byte limits, NVS structure and ESP-IDF integrity checker | Does not access a real key or probe the flash on a device. |
| Upstream | SDK's 25 host regression tests with the pinned source | Includes portable protocol and other example tests. This is separate from a connected WebRTC session. |
| Firmware | ESP-IDF v5.5.6, ESP32-S3, 16 MB flash, 8 MB octal PSRAM at 80 MHz, esp_audio_codec 2.4.1 | Image SHA-256 trailer, partition bounds, flash file allowlist, console configuration and certificate bundle checked by [bundle.py](../tools/bundle.py). |

The Windows desktop tools were also exercised with Python 3.13. Repeat the Python tests after generating the C++ fixture `build-host/packet.bin` with CTest. For the complete test path use [the Docker build](../README.md). The container's package output intentionally excludes test data and private NVS. Build timestamps and paths can change digests between compilations. Keep the matching local SHA256SUMS with each build.

## Sound check and display

The [Zoom R12 meter](https://zoomcorp.com/manuals/r12-en) separates current level, held peak and overload indication. The [Tascam DR-05X manual](https://cf.tascam.com/wp-content/uploads/downloads/products/tascam/dr-05x/e_dr-05x_rm_vf.pdf) uses a −12 dB reference for input adjustment. Pocket Live uses one mono meter and resets the peak for each local check. Its scale covers roughly −60 to 0 dBFS in 2 dB steps, with one segment for quieter nonzero input. Magnitudes of 32767 or 32768 trigger the gain warning. A single such sample cannot prove analog clipping.

The [pinned SDK diagnostic](https://github.com/openai/openai-live-esp32/blob/4d7aacd963479d09f14b685946e8e4d0c42b8fa2/components/live_esp32/live_esp32.cpp#L1599-L1689) runs 150 reads of 480 samples at 24 kHz. Progress follows successful reads, independent of wall time. Frames 0–24 are quiet, 25–74 play the tone and 75–149 feed the held peak. Recheck these boundaries and the RMS status format when updating the SDK. The mic can still pick up delayed output. No speech detection or recording is involved.

The meter rises immediately and falls by roughly 1.2 dB per quiet 20 ms frame. Its decay resets at the speaking cue so the tone cannot hold the bar up. The sound check targets a 50 ms refresh. Other modes retain their previous cadence. A second 134,400-byte frame in PSRAM lets the driver skip identical ten-row stripes, with full transfers on first draw or if allocation fails. Each [ESP-IDF LCD transfer](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/api-reference/peripherals/lcd/index.html) still finishes before the DMA buffer is reused.

Run `ctest --test-dir build-host -V` after the host build to see the stripe count for 60 synthetic refreshes. The test reconstructs every frame, checks pixel equality and requires fewer than half the full-frame transfers. This measures pixel traffic only. On hardware, check for tearing, audio gaps, control lag and available PSRAM during a call.

### Glass controls

The status bar and BOOT guide use tinted glass. On Ready, the taller guide groups both button gestures below the connection and audio readings. Captions, meter values and signal history sit on the dark content surface. Apple’s iOS 27 design notes emphasize uniform refraction and legibility. Its material guidelines place glass on the control layer and use tint to keep labels readable. [iOS 27 design refinements](https://www.apple.com/os/ios/) · [Materials](https://developer.apple.com/design/human-interface-guidelines/materials) · [Meet Liquid Glass](https://developer.apple.com/videos/play/wwdc2025/219/)

At build time, the generator samples two original bands of light. A rounded bevel displaces the sample along its surface normal. A two-tap filter softens the interior, while directional highlights and a shadow define the edge. Ordered dithering smooths the gradients on the RGB565 panel. Precomputing refraction and reflections follows the method illustrated in this [optics walkthrough](https://kube.io/blog/liquid-glass-css-svg). The generator and lighting are specific to Pocket Live. [Material generator](../tools/glass.py)

The two layouts share their upper pixels and together use 37,130 bytes of flash tables. Each refresh expands one layout into the existing framebuffer, tints the lower-right reflection with the current action color, then composites the foreground onto the local pixel color. The glass uses the existing display cadence and stripe comparison.

The renderer tests check coverage of every pixel, the reflection’s extent, antialiased text over colored glass, and a 4.5:1 minimum contrast target for the secondary text color in the header, reading area and BOOT label interiors. The measured minimum on native RGB565 frames was 5.51:1. Inactive Wi-Fi bars measured at least 3.24:1 against the glass. The 60-refresh sound-check replay sent 320 of 1,680 possible LCD stripes. On the physical panel, check label readability at the intended backlight level and look for flicker or tearing during a call. [Contrast measurement](https://www.w3.org/TR/WCAG22/#contrast-minimum) · [Host checks](../tests/test.cpp)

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
