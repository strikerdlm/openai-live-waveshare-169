"""Run with python -m tools.labnotes from the project root."""

import argparse
import json
import os
import sys
from pathlib import Path

from . import NoteHost, Timeline, structured
from .model import CATEGORIES

HELP = """record ID              arm one synthetic caption (microphone stays off)
caption TEXT           receive and display that caption with host time
preview                propose fields locally
send                   send this caption to OpenAI, only with --openai
edit FIELD TEXT        change station, category, description or reminder
                       use - to clear station or reminder
resolve ID             preview closing an existing reminder
save ID                confirm exactly the displayed event
cancel | mute | stop | disconnect     discard unsaved work
unmute | start | reconnect            restore one control, never a draft
help | quit"""


def display(event):
    print(json.dumps(event, indent=2, ensure_ascii=False))
    print(
        f"Review this preview. Type save {event['packet_id']} to confirm or cancel to discard."
    )


def simulate(host, online):
    print("LAB NOTES • synthetic input only • no audio • host UTC receipt time")
    print(
        "Clock uncertainty (ms):",
        host.uncertainty_ms if host.uncertainty_ms is not None else "unknown",
    )
    print("This time does not synchronize instruments.")
    if online:
        print(
            "Only send transmits the caption shown here. Check consent and content first. Charges may apply."
        )
    else:
        print("Offline. External requests disabled.")
    print(HELP)
    while True:
        if host.recording:
            print("RECORDING • waiting for synthetic caption • mic off")
        try:
            command = input("lab> ").strip()
            verb, _, arg = command.partition(" ")
            if verb == "quit" and not arg:
                break
            if verb == "help" and not arg:
                print(HELP)
            elif verb == "record":
                host.begin(arg)
            elif verb == "caption":
                received = host.receive(arg)
                print(f"Capture ended at {received}. Synthetic caption:", arg)
            elif verb == "preview" and not arg:
                display(host.preview())
            elif verb == "send" and not arg:
                if not online:
                    raise ValueError(
                        "External requests disabled. Use preview to stay offline."
                    )
                display(
                    host.preview(
                        lambda text: structured(
                            text, os.environ.get("OPENAI_API_KEY", "")
                        )
                    )
                )
            elif verb == "edit":
                field, _, value = arg.partition(" ")
                display(
                    host.edit(
                        field,
                        None
                        if value == "-" and field in ("reminder", "station")
                        else value,
                    )
                )
            elif verb == "resolve":
                display(host.resolve(arg))
            elif verb == "save":
                if host.confirm(arg):
                    print("Saved", arg)
                else:
                    print("Duplicate. No new event.")
            elif verb and not arg:
                host.control(verb)
                print(
                    f"Control applied: {verb}. Connected={host.connected}, started={host.started}, muted={host.muted}"
                )
            else:
                raise ValueError("Unknown command. Type help for commands.")
        except (EOFError, KeyboardInterrupt):
            break
        except ValueError as error:
            print("Cannot proceed.", error)
        except OSError:
            print("Storage error. Check the sidecar before retrying.")
    host.control("cancel")
    print("Exited. Any unconfirmed preview was discarded.")


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Simulate lab notes or inspect an existing session."
    )
    modes = parser.add_subparsers(dest="mode", required=True)
    sim = modes.add_parser(
        "simulate", allow_abbrev=False, help="Open a synthetic, text-only note session."
    )
    view = modes.add_parser("timeline", help="Read confirmed events in append order.")
    for mode in (sim, view):
        mode.add_argument(
            "--file", type=Path, required=True, help="Local JSONL sidecar."
        )
        mode.add_argument("--session", required=True, help="Synthetic session ID.")
    sim.add_argument(
        "--uncertainty-ms",
        type=int,
        help="Known bound on host clock error, otherwise omit.",
    )
    sim.add_argument(
        "--openai",
        action="store_true",
        help="Enable explicit send with a host OPENAI_API_KEY.",
    )
    view.add_argument("--station")
    view.add_argument("--category", choices=CATEGORIES)
    view.add_argument("--search", help="Match text in a note or reminder.")
    view.add_argument(
        "--pending", action="store_true", help="Only show unresolved reminders."
    )
    view.add_argument(
        "--csv", type=Path, help="Also export the filtered rows to a new CSV."
    )
    args = parser.parse_args(argv)
    timeline = Timeline(args.file)
    try:
        if args.mode == "simulate":
            simulate(
                NoteHost(timeline, args.session, uncertainty_ms=args.uncertainty_ms),
                args.openai,
            )
        else:
            rows = timeline.rows(
                args.session,
                station=args.station,
                category=args.category,
                search=args.search,
                pending=args.pending,
            )
            if args.csv:
                if (
                    args.csv.suffix.lower() != ".csv"
                    or args.csv.resolve() == args.file.resolve()
                ):
                    raise ValueError("Choose a separate new .csv file.")
                timeline.export(args.csv, rows)
            print(json.dumps(rows, indent=2, ensure_ascii=False))
    except FileExistsError:
        print("Choose a fresh export path. No files overwritten.", file=sys.stderr)
        return 1
    except (OSError, ValueError) as error:
        print("Cannot complete request.", error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
