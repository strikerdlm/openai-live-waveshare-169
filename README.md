# Pocket Live

An experimental OpenAI Live voice client for the **Waveshare ESP32-S3-LCD-1.69** (non-touch, SKU 27932). The ESP32 connects to OpenAI over Wi-Fi and handles WebRTC, Opus, captions and the BOOT button. The computer can supply microphone and speaker audio over USB. For standalone voice, connect an external I²S mic and amplifier instead.

![Ready with a Wi-Fi signal graph, Live with a Spanish caption, and Muted on three native 240 by 280 frames](preview.png)

These are output from the firmware renderer on a host. The board, USB timing, audio levels and live API session still need a bench test.

The status bar and BOOT instructions sit on tinted glass. Two bands of light bend at the curved edges, and the lower-right reflection picks up the current action color. Ready groups the tap and hold instructions on a single surface. [Glass rendering and contrast checks](docs/testing.md#glass-controls)

## Choose an audio path

The [board overview](https://docs.waveshare.com/ESP32-S3-LCD-1.69) and [schematics](https://docs.waveshare.com/ESP32-S3-LCD-1.69/Resources-And-Documents) show a buzzer but no microphone or speech playback hardware.

| Path | Equipment | What it does |
| --- | --- | --- |
| Screen demo | Board and USB power | Boots without credentials. Tap BOOT for a sample caption. No Wi-Fi or API call. |
| USB audio (default) | USB data cable and a computer with a headset | The local [bridge](tools/bridge.py) exchanges PCM over USB Serial/JTAG. It never receives the API key. |
| I²S audio | [Wired INMP441, MAX98357A and speaker](docs/hardware.md) | The ESP32 handles audio directly. The first build targets USB power on both board revisions. |

## Check Wi-Fi before a call

**Ready** shows the latest signal strength in dBm and about 30 seconds of history. Higher on the graph means stronger reception. For example, −55 dBm is stronger than −75 dBm. The dot at the right marks the latest reading. If you see **Weak**, try moving closer to your router and watch the trace before tapping BOOT.

During a call the header shows three mint bars for strong reception, two amber for fair and one coral for weak. Three gray dots mean the board is online without a current reading. Missing samples leave gaps. The graph starts fresh after a disconnect.

This is a local radio measurement. It cannot establish Internet access, latency or call quality. A weak reading never blocks or ends a call. [Signal thresholds and bench checks](docs/testing.md#wi-fi-signal)

### Compare redraws with a frozen display

The optional one-board UDP bench measures downlink packet loss and arrival jitter while the normal call renderer runs or the screen stays frozen. A wired computer sends one datagram every 20 ms. Both phases use synthetic captions and need only Wi-Fi credentials. Pocket Live and the reference bench use 80 MHz PSRAM. A second bench image uses 40 MHz. [Build profiles, sender command and results](docs/udp-bench.md)

## Build and test without a device

Clone with the pinned [OpenAI Live SDK](https://github.com/openai/openai-live-esp32/tree/4d7aacd963479d09f14b685946e8e4d0c42b8fa2) submodule. The SDK is experimental. This project uses ESP-IDF 5.5.6.

```sh
git clone --recurse-submodules https://github.com/strikerdlm/openai-live-waveshare-169.git
cd openai-live-waveshare-169
```

**Windows with Docker Desktop** — run these two commands in PowerShell. The container reads the checkout, normalizes the SDK patch line endings in a temporary copy, and exports a credential-free build. No device access is needed.

```powershell
$dest = New-Item -ItemType Directory -Force -Path build-verified
docker run --rm --mount "type=bind,source=$PWD,target=/src,readonly" --mount "type=bind,source=$($dest.FullName),target=/out" espressif/idf:v5.5.6 bash /src/tools/container.sh
```

**Linux with ESP-IDF activated** — use a clean LF checkout and Python 3.12 in the ESP-IDF environment.

```sh
python -m pip install idf-component-manager==2.5.2 esp-idf-nvs-partition-gen==0.1.9
bash tools/check.sh
bash tools/build.sh
python tools/bundle.py build-verified
```

The first run downloads pinned dependencies. The output contains a bootloader, partition table, application, flash arguments and SHA-256 checksums. The [test guide](docs/testing.md) explains what is covered and how to repeat the checks. No test requires an API key.

## Practice a lab annotation on the host

Run `python -m tools.labnotes simulate --file private/bench.jsonl --session bench-01` from the repository root with Python 3.11 or later. Type `record p1`, enter `caption Mark a loose cable on station two.` and type `preview`. Review the proposed note, then `save p1` or `cancel`.

The [lab notes guide](docs/lab-notes.md) covers reminders, timeline filters, CSV export and optional OpenAI extraction. The default simulator uses synthetic text offline. It has no access to the microphone or board. Host receipt time is approximate.

## Using a personal API key later

Use this only on a device and computer you control. [OpenAI recommends keeping keys off client devices](https://help.openai.com/en/articles/5112595-best-practices-for-api-key-safety). This bench design stores your key and Wi-Fi credentials in a **separate, unencrypted NVS partition**. Anyone with flash access may recover them. Use a dedicated, revocable project key with limited permissions, set usage alerts and rotate it if the device or file leaves your control. Keep the private image out of Git, CI, cloud sync and messages. For distribution, use an authenticated signaling service through the SDK's `exchange_sdp` callback.

The [provisioning and first-boot guide](docs/first-boot.md) covers private setup, flash offsets, the USB bridge, and key rotation. The public build contains no configured key. Generating an image and flashing the device are separate actions.

## One-button controls

| State | Tap BOOT | Hold BOOT for 0.9 s |
| --- | --- | --- |
| Unprovisioned | Toggle caption demo | Run the local sound check if the USB bridge is present |
| Ready | Start a Live call | Run a local mic and tone check |
| Connecting to Live | No action | Cancel |
| Active or standby | Mute or unmute | End the call |
| Sound check | No action | Stop |
| Sound check result or error | Return to idle | Repeat the local check if audio is available |

Release BOOT before reset. Idle never starts a call automatically. During **Standby** the microphone continues streaming for speech wake. Mute gates mic samples locally and tells the SDK to mute. End requests a graceful close. Wi-Fi loss, USB heartbeat loss in USB mode, or five minutes from start also trigger a stop. Reconnection requires a fresh tap.

During the final 30 seconds the header switches from elapsed time to **Ends in**, including while connecting, muted or in standby. The last ten seconds appear in coral. Captions and controls stay in place. After a local stop the screen shows what triggered it (BOOT, audio loss, Wi-Fi loss or the time limit) and whether Live confirmed closure. The countdown uses the device clock and does not estimate billable time.

### Guided sound check

With a USB headset and bridge or wired I²S audio ready, hold BOOT while idle. Start at low volume. Stay quiet for the baseline, listen for the 500 Hz tone, then say a few words when **Speak now** appears. The check runs locally and needs no API key over USB.

![Sound check screens showing the tone, a held mic peak while speaking and the final result](sound-check.png)

For quieter USB playback, [set the bridge level](docs/first-boot.md#set-a-quieter-playback-level) with `--speaker-db -12 --soft-start`. The mic level stays unchanged.

The bars rise with the mic level and fall gradually so short sounds stay visible. The amber triangle marks −12 dBFS, a starting point that leaves room for louder sounds. After the tone, the white marker and number hold the strongest input sample until the check ends. **Silent** means every sample in that window was zero. At **0 dBFS**, lower the input gain and repeat. The two RMS readings measure the 500 Hz component before and during the tone. A headset can keep the tone out of the mic.

Tap to leave the result or hold to repeat. The result clears after eight seconds. A fresh tap on **Ready** starts a Live call.

### Local call recap

For eight seconds after a normal or locally requested close, **Call ended** shows the local duration and total time you explicitly muted the microphone. The amber share of the bar shows the fraction muted. Durations display whole seconds after adding all mute intervals. The bar uses milliseconds.

Timing starts when the SDK accepts the request, includes setup and standby, and ends at the first local stop request or observed remote close. Waiting for confirmation adds no time. An unmuted interval can include silence. The counters stay in device memory and cannot establish speech time, transmission or billing. Sound checks and errors keep their own screens.

The [Live API](https://developers.openai.com/api/docs/guides/live) and delegated Responses requests may incur charges. The defaults in [App.cpp](main/App.cpp) match the pinned SDK's `gpt-live-1.2` and `gpt-6-luna`. Availability depends on your project. Camera, instant connect, web search and automatic paid calls are disabled.

## License

Apache-2.0 for this application. See [NOTICE](NOTICE), [SDK notices](https://github.com/openai/openai-live-esp32/blob/4d7aacd963479d09f14b685946e8e4d0c42b8fa2/THIRD_PARTY_NOTICES.md) and [font attribution](https://github.com/openai/openai-live-esp32/blob/4d7aacd963479d09f14b685946e8e4d0c42b8fa2/examples/common/fonts/NOTICE). Independent community project.
