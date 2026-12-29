# Simulate a bench note

Run this text-only exercise on a computer with Python 3.11 or later. It does not need a board, a microphone, the SDK, a network connection or a key. Use invented practice data. The simulator cannot receive the board's captions. The USB bridge, BOOT button and audio path are unchanged.

## Capture one note

From the repository root, start a private sidecar for your session.

```sh
python -m tools.labnotes simulate --file private/bench.jsonl --session bench-01
```

Enter one line at a time. Start with these three lines and review the result before continuing.

```text
record p1
caption Mark a loose cable on station two. Add a reminder to check the connector.
preview
```

The **RECORDING** indicator means the simulator is waiting for exactly one synthetic caption. It clears when the host receives that line. The local English template suggests station `2`, category `equipment`, description `a loose cable` and reminder `check the connector`. Other phrasing may need edits. If a proposed field is too long, cancel and try a shorter caption.

Check the packet ID, time, uncertainty and proposed fields. Use `edit station A3` to fix a station, `edit reminder -` to clear a reminder, or `edit category audio` to change a category. The categories are `equipment`, `audio`, `procedure`, `environment` and `other`. Edits show a fresh preview. Type `cancel` to discard everything, or deliberately confirm this example.

```text
save p1
quit
```

Only a confirmed event is appended. Session and packet IDs are case sensitive. Start each with an ASCII letter or digit and use letters, digits, periods, underscores or hyphens for up to 64 characters. Each note needs a new packet ID within its session. Replaying a saved ID leaves one note even after a restart. Keep a session together in one sidecar.

- `cancel`, `mute`, `stop` and `disconnect` discard unconfirmed work. `unmute`, `start` and `reconnect` restore only their respective controls. Start a fresh capture after an interruption. These are simulated controls and cannot change the board or a real call.
- The host supplies `received_utc` at receipt, before extraction or editing. Unknown `clock_uncertainty_ms` is JSON `null` and a blank CSV cell. Supply `--uncertainty-ms 37` only when you have an independently established 37 ms bound on the host clock error. The simulator does not measure that bound, speech delay or network latency. Never use a note as a synchronized instrument marker.

## Read notes and close a reminder

```sh
python -m tools.labnotes timeline --file private/bench.jsonl --session bench-01
python -m tools.labnotes timeline --file private/bench.jsonl --session bench-01 --station 2 --category equipment --search connector --pending --csv private/open.csv
```

The first command shows every confirmed note in append order. The second combines exact station and category filters with a case-insensitive substring search across the four fields, restricts results to open reminders and exports the same rows. Choose a new CSV path each time. Spreadsheet formula prefixes are escaped with a leading apostrophe in the CSV. The JSONL keeps the original values.

Reopen the simulator with the same file and session. Type `resolve p1`, verify the reminder, then type `save p1`. This appends a `resolved` event with its own host receipt time and uncertainty. The original event stays intact. The note now has a `resolved_utc` in the full timeline and drops out of `--pending`. No scheduler runs and no messages are sent.

## Optional Structured Outputs

Use only a synthetic caption you have permission to transmit. The offline `preview` works even if the API is unavailable.

1. On your own computer, supply `OPENAI_API_KEY` in the host process environment. Keep it out of commands, Git, device storage and captions. Run the first command above with `--openai` added.
2. Use `record p2`, type a `caption` line and inspect the echoed text. Type `send` only to submit that specific caption. This may incur charges. Each `send` submits a new request.
3. The host sends the text as input to `gpt-4.1-mini` through the [Responses API with Structured Outputs](https://developers.openai.com/api/docs/guides/structured-outputs), with `store: false`. Session, packet, clock and other notes stay local. Anything typed inside the caption is part of the transmission. Check the applicable provider data controls before use.
4. A refused, incomplete, malformed or failed response leaves no savable proposal. Use `preview` to try local extraction or `cancel`. Review any successful proposal, edit as needed and confirm the packet ID. Cancelling a proposal cannot undo a transmission.

## Storage and limits

The versioned `pocket-live.lab.v1` JSONL contains approved fields, a source label, simulated status, host metadata and reminder closure events. There is no raw audio or separate transcript field. The description or reminder can still contain the words you typed. Terminal output, sidecars and CSVs are plaintext. Use a private local folder with access controls and keep it out of shared backups. These files are not bundled into firmware.

The tool locks the local file while checking and appending each event. It rejects a damaged history, a truncated final line or a file over 8 MiB. Use separate files for new sessions before reaching the limit. If a save reports a storage error, check the timeline before retrying. A write may have reached disk without acknowledgement. Keep the original for investigation. Do not hand-edit or rotate an active sidecar.

## Verification

```sh
python -m unittest discover -s tests -p test_labnotes.py -v
```

The [full offline suite](testing.md) also runs these tests. Before any field use, establish an authenticated caption transport and verify visible recording state, privacy controls, real mute and stop, disconnect during review, duplicate delivery after reconnection, clock uncertainty against an independent reference and audio continuity on the actual board. Keep long-lived credentials off shared devices.
