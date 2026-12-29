"""Small local session sidecars. Only confirmation opens a file for append."""

import csv
import json
import os
import re
import stat
from contextlib import contextmanager
from datetime import UTC, datetime
from pathlib import Path

from .model import CATEGORIES, FIELDS, Proposal, unique_keys

SCHEMA = "pocket-live.lab.v1"
MAX_BYTES = 8 * 1024 * 1024
HEADER = (
    "schema",
    "kind",
    "simulated",
    "session_id",
    "packet_id",
    "received_utc",
    "clock_uncertainty_ms",
)
COLUMNS = (*HEADER, "source", *FIELDS, "resolved_utc", "resolution_uncertainty_ms")


def check_id(value):
    if not isinstance(value, str) or not re.fullmatch(
        r"[A-Za-z0-9][A-Za-z0-9_.-]{0,63}", value
    ):
        raise ValueError(
            "Use a 1–64 character ID starting with a letter or digit (A-Z, a-z, 0-9, _.-)."
        )
    return value


def check_uncertainty(value):
    if value is not None and (type(value) is not int or not 0 <= value <= 86_400_000):
        raise ValueError(
            "Use a clock uncertainty in whole milliseconds (0–86400000) or omit it."
        )
    return value


def timestamp(when):
    if when.utcoffset() is None:
        raise ValueError("The host clock must supply a time zone.")
    return (
        when.astimezone(UTC).isoformat(timespec="milliseconds").replace("+00:00", "Z")
    )


def _fold(index, event):
    """Validate a single event and fold the log in append order, never by clock order."""
    if (
        not isinstance(event, dict)
        or event["schema"] != SCHEMA
        or event["simulated"] is not True
    ):
        raise ValueError
    key = check_id(event["session_id"]), check_id(event["packet_id"])
    received = event["received_utc"]
    if timestamp(datetime.fromisoformat(received)) != received:
        raise ValueError
    check_uncertainty(event["clock_uncertainty_ms"])
    if event["kind"] == "note":
        if key in index or set(event) != {*HEADER, "note", "source"}:
            raise ValueError
        if event["source"] not in ("local", "openai", "edited"):
            raise ValueError
        Proposal.parse(event["note"])
        row = dict(event)
        row.update(row.pop("note"))
        index[key] = dict(row, resolved_utc=None, resolution_uncertainty_ms=None)
    elif event["kind"] == "resolved":
        if set(event) != set(HEADER):
            raise ValueError
        row = index[key]
        if not row["reminder"] or row["resolved_utc"]:
            raise ValueError
        row.update(
            resolved_utc=received,
            resolution_uncertainty_ms=event["clock_uncertainty_ms"],
        )
    else:
        raise ValueError


def _read(file):
    data = file.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES or (data and not data.endswith(b"\n")):
        raise ValueError(
            "Sidecar exceeds 8 MiB or ends with an incomplete event. Check it before use."
        )
    index = {}
    for number, line in enumerate(data.splitlines(), 1):
        try:
            _fold(
                index, json.loads(line.decode("utf-8"), object_pairs_hook=unique_keys)
            )
        except (ValueError, KeyError, TypeError, OverflowError, RecursionError):
            raise ValueError(
                f"Invalid sidecar at line {number}. No events appended."
            ) from None
    return index


@contextmanager
def _locked(path, append):
    # All simulator processes share this lock. Closing the descriptor releases it.
    flags = os.O_CREAT | os.O_APPEND | os.O_RDWR if append else os.O_RDONLY
    for option in ("O_BINARY", "O_NOFOLLOW", "O_NONBLOCK"):
        flags |= getattr(os, option, 0)
    fd = os.open(path, flags, 0o600)
    with os.fdopen(fd, "r+b" if append else "rb", buffering=0) as file:
        if not stat.S_ISREG(os.fstat(fd).st_mode):
            raise ValueError("Choose a local, regular file.")
        if os.name == "nt":
            import msvcrt

            msvcrt.locking(fd, msvcrt.LK_LOCK if append else msvcrt.LK_RLCK, 1)
        else:
            import fcntl

            fcntl.flock(fd, fcntl.LOCK_EX if append else fcntl.LOCK_SH)
        yield file


def _cell(value):
    # Keep formula-like text inert when a CSV is opened in a spreadsheet.
    if isinstance(value, str) and value.lstrip().startswith(
        ("=", "+", "-", "@", "＝", "＋", "－", "＠")
    ):
        return "'" + value
    return value


class Timeline:
    def __init__(self, path):
        self.path = Path(path)

    def _index(self):
        try:
            with _locked(self.path, False) as file:
                return _read(file)
        except FileNotFoundError:
            return {}

    def get(self, session, packet):
        return self._index().get((check_id(session), check_id(packet)))

    def append(self, event, resolution=None):
        line = json.dumps(event, ensure_ascii=False, allow_nan=False).encode() + b"\n"
        self.path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        with _locked(self.path, True) as file:
            index = _read(file)
            row = index.get((event["session_id"], event["packet_id"]))
            if row and (event["kind"] == "note" or row["resolved_utc"]):
                return False
            if event["kind"] == "resolved" and (not row or row != resolution):
                raise ValueError(
                    "Reminder changed since preview. Read the timeline again."
                )
            _fold(index, event)
            if file.tell() + len(line) > MAX_BYTES:
                raise ValueError("Sidecar full. Start a new file for the next session.")
            if file.write(line) != len(line):
                raise OSError("Short sidecar write.")
            os.fsync(file.fileno())
        return True

    def rows(self, session, *, station=None, category=None, search=None, pending=False):
        check_id(session)
        if category is not None and category not in CATEGORIES:
            raise ValueError("Unknown category.")
        rows = []
        for row in self._index().values():
            if row["session_id"] != session:
                continue
            if station and (row["station"] or "").casefold() != station.casefold():
                continue
            if category and row["category"] != category:
                continue
            if pending and (not row["reminder"] or row["resolved_utc"]):
                continue
            if search and not any(
                search.casefold() in (row[k] or "").casefold() for k in FIELDS
            ):
                continue
            rows.append(row)
        return rows

    @staticmethod
    def export(path, rows):
        dest = Path(path)
        dest.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        fd = os.open(
            dest,
            os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, "O_BINARY", 0),
            0o600,
        )
        with os.fdopen(fd, "w", encoding="utf-8-sig", newline="") as file:
            writer = csv.DictWriter(file, fieldnames=COLUMNS, quoting=csv.QUOTE_ALL)
            writer.writeheader()
            for row in rows:
                writer.writerow({k: _cell(v) for k, v in row.items()})
