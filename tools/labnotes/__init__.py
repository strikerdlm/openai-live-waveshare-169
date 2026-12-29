"""A deliberate, simulated caption workflow independent of the audio bridge."""

from copy import deepcopy
from dataclasses import asdict
from datetime import UTC, datetime

from .model import FIELDS, Proposal, check_text, local, structured
from .timeline import SCHEMA, Timeline, check_id, check_uncertainty, timestamp

__all__ = ["NoteHost", "Proposal", "Timeline", "structured"]


def _utc_now():
    return datetime.now(UTC)


class NoteHost:
    """Handle one operator action at a time, including interruptions during extraction."""

    def __init__(self, timeline, session, *, uncertainty_ms=None, clock=_utc_now):
        self.timeline = timeline
        self.session = check_id(session)
        self.uncertainty_ms = check_uncertainty(uncertainty_ms)
        self.clock = clock
        self.connected = True
        self.started = True
        self.muted = False
        self._clear()

    def _clear(self):
        self._packet = None
        self._receipt = None
        self._caption = None
        self._preview = None
        self._resolution = None

    @property
    def recording(self):
        return self._packet is not None and self._receipt is None

    def control(self, action):
        if action == "cancel":
            self._clear()
            return
        if action in ("mute", "unmute"):
            self.muted = action == "mute"
        elif action in ("stop", "start"):
            self.started = action == "start"
        elif action in ("disconnect", "reconnect"):
            self.connected = action == "reconnect"
        else:
            raise ValueError("Unknown control.")
        if action in ("mute", "stop", "disconnect"):
            self._clear()

    def _idle(self):
        if not self.connected or not self.started or self.muted:
            raise ValueError("Requires a connected, started, unmuted simulator.")
        if self._packet is not None:
            raise ValueError("Save or cancel the active packet first.")

    def _event(self, kind, packet):
        return {
            "schema": SCHEMA,
            "kind": kind,
            "simulated": True,
            "session_id": self.session,
            "packet_id": packet,
            "received_utc": timestamp(self.clock()),
            "clock_uncertainty_ms": self.uncertainty_ms,
        }

    def begin(self, packet):
        self._idle()
        if self.timeline.get(self.session, check_id(packet)):
            raise ValueError("This packet was already recorded in this session.")
        self._packet = packet

    def receive(self, caption):
        if not self.recording:
            raise ValueError("Use record with a new packet ID first.")
        check_text(caption, 1000)
        self._receipt = self._event("note", self._packet)
        self._caption = caption
        return self._receipt["received_utc"]

    def preview(self, extractor=None):
        if self._caption is None:
            raise ValueError("Record one synthetic caption first.")
        self._preview = None
        receipt = self._receipt
        proposal = (
            local(self._caption) if extractor is None else extractor(self._caption)
        )
        if receipt is not self._receipt:
            raise ValueError("Capture interrupted. Proposal discarded.")
        if not isinstance(proposal, Proposal):
            raise TypeError("Invalid proposal.")
        self._preview = {
            **receipt,
            "note": asdict(proposal),
            "source": "local" if extractor is None else "openai",
        }
        return deepcopy(self._preview)

    def edit(self, field, value):
        if self._preview is None or field not in FIELDS or self._resolution is not None:
            raise ValueError(
                "Edit a station, category, description or reminder after preview."
            )
        note = Proposal.parse({**self._preview["note"], field: value})
        self._preview.update(note=asdict(note), source="edited")
        return deepcopy(self._preview)

    def resolve(self, packet):
        self._idle()
        row = self.timeline.get(self.session, check_id(packet))
        if not row or not row["reminder"] or row["resolved_utc"]:
            raise ValueError("No open reminder for that packet in this session.")
        self._receipt = self._event("resolved", packet)
        self._packet = packet
        self._resolution = row
        self._preview = self._receipt
        return {**self._preview, "reminder_to_close": row["reminder"]}

    def confirm(self, packet):
        if self._preview is None or self._packet != packet or not self.connected:
            raise ValueError("Confirm the exact packet shown in an active preview.")
        try:
            return self.timeline.append(self._preview, self._resolution)
        finally:
            # A failed write can be ambiguous. Require a fresh read before retrying.
            self._clear()
