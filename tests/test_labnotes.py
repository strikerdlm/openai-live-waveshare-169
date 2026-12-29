"""No device, real captions, credentials or network access."""

import csv
import io
import json
import os
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from contextlib import redirect_stderr, redirect_stdout
from datetime import UTC, datetime
from pathlib import Path
from unittest.mock import Mock, patch

from tools.labnotes import NoteHost, Proposal, Timeline, structured
from tools.labnotes.__main__ import main

CAPTION = "Mark a loose cable on station two. Add a reminder to check the connector."
NOW = datetime(2026, 6, 1, 8, 20, 2, 987000, UTC)
DETAIL = {
    "station": "2",
    "category": "equipment",
    "description": "Loose cable",
    "reminder": "Check connector",
}


def model_reply(fields=None):
    return {
        "status": "completed",
        "output": [
            {
                "type": "message",
                "status": "completed",
                "role": "assistant",
                "content": [
                    {
                        "type": "output_text",
                        "text": json.dumps(DETAIL if fields is None else fields),
                    }
                ],
            }
        ],
    }


class Simulation(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.file = Path(directory.name) / "notes.jsonl"
        self.timeline = Timeline(self.file)
        self.host = self.open_host()

    def open_host(self, session="bench-01"):
        return NoteHost(self.timeline, session, uncertainty_ms=37, clock=lambda: NOW)

    def pending(self, host=None, packet="p1"):
        host = host or self.host
        host.begin(packet)
        self.assertTrue(host.recording)
        host.receive(CAPTION)
        self.assertFalse(host.recording)

    def save(self, host=None, packet="p1"):
        host = host or self.host
        self.pending(host, packet)
        host.preview()
        return host.confirm(packet)

    def test_preview_uses_host_time_and_no_audio(self):
        self.pending()
        self.host.clock = Mock(side_effect=AssertionError("late timestamp"))
        entry = self.host.preview()
        self.assertEqual(entry["received_utc"], "2026-06-01T08:20:02.987Z")
        self.assertEqual(entry["clock_uncertainty_ms"], 37)
        self.assertEqual(entry["note"]["station"], "2")
        self.assertEqual(entry["note"]["category"], "equipment")
        self.assertEqual(entry["note"]["reminder"], "check the connector")
        self.assertFalse(self.file.exists())
        entry["note"]["description"] = "not the preview"
        with self.assertRaises(ValueError):
            self.host.confirm("different")
        self.assertTrue(self.host.confirm("p1"))
        raw = self.file.read_text("utf-8")
        self.assertNotIn("not the preview", raw)
        self.assertNotIn(CAPTION, raw)
        self.assertNotIn("audio", raw)
        self.assertTrue(json.loads(raw)["simulated"])
        self.assertEqual(json.loads(raw)["session_id"], "bench-01")

    def test_cancel_and_interruptions_never_save_or_resume(self):
        for action in ("cancel", "mute", "stop", "disconnect"):
            for stage in ("recording", "received", "preview"):
                host = self.open_host()
                host.begin("x")
                if stage != "recording":
                    host.receive(CAPTION)
                if stage == "preview":
                    host.preview()
                host.control(action)
                self.assertFalse(host.recording)
                with self.assertRaises(ValueError):
                    host.confirm("x")
                if action == "disconnect":
                    with self.assertRaises(ValueError):
                        host.begin("x")
                    host.control("reconnect")
                    with self.assertRaises(ValueError):
                        host.confirm("x")
                self.assertFalse(self.file.exists())

    def test_mute_and_stop_are_distinct(self):
        self.host.control("mute")
        with self.assertRaises(ValueError):
            self.host.begin("test")
        self.host.control("unmute")
        self.host.control("stop")
        self.host.control("reconnect")
        with self.assertRaises(ValueError):
            self.host.begin("test")
        self.host.control("start")
        self.save()

    def test_disconnect_during_provider_discards_proposal(self):
        self.pending()

        def interrupted(_caption):
            self.host.control("disconnect")
            self.host.control("reconnect")
            return Proposal(**DETAIL)

        with self.assertRaises(ValueError):
            self.host.preview(interrupted)
        with self.assertRaises(ValueError):
            self.host.confirm("p1")
        self.assertFalse(self.file.exists())

    def test_duplicate_across_restart_and_sessions(self):
        self.assertTrue(self.save())
        with self.assertRaises(ValueError):
            self.open_host().begin("p1")
        self.assertTrue(self.save(self.open_host("bench-02")))
        self.assertEqual(len(self.file.read_text("utf-8").splitlines()), 2)
        self.assertEqual(len(self.timeline.rows("bench-01")), 1)

    def test_concurrent_confirmations_write_once(self):
        hosts = [self.open_host(), self.open_host()]
        for host in hosts:
            self.pending(host)
            host.preview()
        with ThreadPoolExecutor(max_workers=2) as pool:
            results = list(pool.map(lambda host: host.confirm("p1"), hosts))
        self.assertEqual(sorted(results), [False, True])
        self.assertEqual(len(self.file.read_text("utf-8").splitlines()), 1)

    def test_incomplete_or_invalid_sidecar_blocks_append(self):
        for bad in (b"not json\n", b"{}", b"{}\n", b'{"schema":"invalid"}\n'):
            self.file.write_bytes(bad)
            with self.assertRaises(ValueError):
                self.save()
            self.assertEqual(self.file.read_bytes(), bad)
            self.host.control("cancel")

    def test_reminder_resolution_is_a_separate_confirmed_entry(self):
        self.save()
        initial = self.file.read_bytes()
        self.assertEqual(len(self.timeline.rows("bench-01", pending=True)), 1)
        with self.assertRaises(ValueError):
            self.open_host("other").resolve("p1")
        self.host.resolve("p1")
        self.host.control("cancel")
        self.assertEqual(self.file.read_bytes(), initial)
        self.host.resolve("p1")
        self.host.confirm("p1")
        self.assertTrue(self.file.read_bytes().startswith(initial))
        self.assertEqual(len(self.file.read_text("utf-8").splitlines()), 2)
        self.assertEqual(self.timeline.rows("bench-01", pending=True), [])
        with self.assertRaises(ValueError):
            self.host.resolve("p1")
        self.assertTrue(self.timeline.rows("bench-01")[0]["resolved_utc"])

    def test_filter_fix_fields_and_spreadsheet_safe_export(self):
        self.pending()
        self.host.preview()
        self.host.edit("station", "A3")
        self.host.edit("description", "=1+1")
        self.host.edit("reminder", "recheck á")
        self.host.confirm("p1")
        self.save(packet="p2")
        self.save(self.open_host("other"), "p3")
        rows = self.timeline.rows(
            "bench-01", station="a3", category="equipment", search="RECHECK Á"
        )
        self.assertEqual([r["packet_id"] for r in rows], ["p1"])
        dest = self.file.with_suffix(".csv")
        self.timeline.export(dest, rows)
        with dest.open(encoding="utf-8-sig", newline="") as stream:
            exported = list(csv.DictReader(stream))
        self.assertEqual(exported[0]["description"], "'=1+1")
        self.assertEqual(exported[0]["session_id"], "bench-01")
        self.assertEqual(exported[0]["reminder"], "recheck á")
        self.assertEqual(rows[0]["description"], "=1+1")
        with self.assertRaises(FileExistsError):
            self.timeline.export(dest, rows)

    def test_invalid_ids_caption_or_uncertainty_are_never_processed(self):
        for invalid in (-1, 1.5, True, float("inf")):
            with self.assertRaises(ValueError):
                NoteHost(self.timeline, "bench", uncertainty_ms=invalid)
        for name in ("", "../another", "a\nb", "a" * 120):
            with self.assertRaises(ValueError):
                self.host.begin(name)
        self.host.begin("p1")
        for caption in ["", "  ", "a" * 5000, "\x1b[1mtext", "data\nsplit", b"\x00"]:
            with self.assertRaises(ValueError):
                self.host.receive(caption)
        self.host.control("cancel")
        with self.assertRaises(ValueError):
            self.host.preview()
        self.assertFalse(self.file.exists())

    def test_repl_cancel_save_repeat_resolution_disconnect(self):
        output = io.StringIO()
        commands = [
            "record t0",
            "caption " + CAPTION,
            "preview",
            "cancel",
            "record t1",
            "caption " + CAPTION,
            "preview",
            "save t1",
            "record t1",
            "record t2",
            "caption " + CAPTION,
            "preview",
            "disconnect",
            "save t2",
            "reconnect",
            "save t2",
            "quit",
        ]
        with patch("builtins.input", side_effect=commands), redirect_stdout(output):
            self.assertEqual(
                main(["simulate", "--session", "run01", "--file", str(self.file)]), 0
            )
        self.assertEqual(output.getvalue().count("Saved "), 1)
        self.assertIn("RECORDING", output.getvalue())
        self.assertEqual(len(self.timeline.rows("run01")), 1)
        self.assertIsNone(self.timeline.rows("run01")[0]["clock_uncertainty_ms"])

    def test_repl_default_does_not_route_captions_to_network(self):
        with (
            patch("tools.labnotes.__main__.structured") as send,
            patch(
                "builtins.input",
                side_effect=["record p1", "caption " + CAPTION, "send", "quit"],
            ),
            redirect_stdout(io.StringIO()),
        ):
            main(["simulate", "--session", "demo", "--file", str(self.file)])
        send.assert_not_called()
        self.assertFalse(self.file.exists())

    def test_confirmation_needs_a_preview_and_valid_fields(self):
        self.pending()
        with self.assertRaises(ValueError):
            self.host.confirm("p1")
        self.host.preview()
        for field, value in [
            ("category", "none"),
            ("station", "a" * 49),
            ("reminder", "b" * 161),
            ("received_utc", "tomorrow"),
            ("description", None),
        ]:
            with self.assertRaises(ValueError):
                self.host.edit(field, value)
        self.host.edit("station", None)
        self.host.edit("reminder", None)
        self.host.confirm("p1")
        self.assertIsNone(self.timeline.rows("bench-01")[0]["station"])
        with self.assertRaises(ValueError):
            self.host.resolve("p1")

    def test_editing_the_sidecar_invalidates_a_reminder_preview(self):
        self.save()
        self.host.resolve("p1")
        self.file.write_bytes(
            self.file.read_bytes().replace(b"check the connector", b"another reminder")
        )
        with self.assertRaises(ValueError):
            self.host.confirm("p1")
        self.assertEqual(len(self.timeline.rows("bench-01", pending=True)), 1)

    def test_invalid_event_sequences_block_the_whole_file(self):
        self.save()
        original = self.file.read_bytes()
        self.host.resolve("p1")
        self.host.confirm("p1")
        resolved = self.file.read_bytes()[len(original) :]
        for data in [
            original * 2,
            resolved,
            original + resolved * 2,
            original.replace(b'"simulated": true', b'"simulated": false'),
            original.replace(
                b'"simulated": true', b'"simulated": true, "simulated": true'
            ),
            original.replace(b'Z"', b'"'),
            b"\xff\n",
        ]:
            self.file.write_bytes(data)
            with self.assertRaises(ValueError):
                self.timeline.rows("bench-01")

    def test_file_limit_refuses_growth(self):
        self.save()
        original = self.file.read_bytes()
        with (
            patch("tools.labnotes.timeline.MAX_BYTES", len(original)),
            self.assertRaises(ValueError),
        ):
            self.save(packet="p2")
        self.assertEqual(original, self.file.read_bytes())

    def test_write_error_never_acknowledges_save(self):
        output = io.StringIO()
        commands = [
            "record t1",
            "caption " + CAPTION,
            "preview",
            "save t1",
            "save t1",
            "quit",
        ]
        with (
            patch("builtins.input", side_effect=commands),
            patch("tools.labnotes.timeline.os.fsync", side_effect=OSError),
            redirect_stdout(output),
        ):
            main(["simulate", "--session", "demo", "--file", str(self.file)])
        self.assertNotIn("Saved ", output.getvalue())
        self.assertIn("Storage error", output.getvalue())
        self.assertEqual(len(self.timeline.rows("demo")), 1)

    def test_timeline_command_exports_one_filtered_reminder(self):
        self.save()
        self.save(packet="p2")
        self.host.resolve("p1")
        self.host.confirm("p1")
        dest = self.file.with_suffix(".csv")
        args = [
            "timeline",
            "--session",
            "bench-01",
            "--file",
            str(self.file),
            "--pending",
            "--search",
            "cable",
            "--station",
            "2",
            "--category",
            "equipment",
            "--csv",
            str(dest),
        ]
        with redirect_stdout(io.StringIO()) as out:
            self.assertEqual(main(args), 0)
        self.assertEqual([r["packet_id"] for r in json.loads(out.getvalue())], ["p2"])
        with dest.open(encoding="utf-8-sig", newline="") as csvfile:
            self.assertEqual([r["packet_id"] for r in csv.DictReader(csvfile)], ["p2"])
        with redirect_stderr(io.StringIO()):
            self.assertEqual(main(args), 1)
            self.assertEqual(main([*args[:-1], str(self.file)]), 1)

    def test_network_requires_both_opt_in_and_send(self):
        commands = [
            "record t1",
            "caption " + CAPTION,
            "preview",
            "cancel",
            "record t2",
            "caption " + CAPTION,
            "send",
            "save t2",
            "quit",
        ]
        with (
            patch("builtins.input", side_effect=commands),
            patch.dict(os.environ, {"OPENAI_API_KEY": "fictitious"}),
            patch(
                "tools.labnotes.__main__.structured", return_value=Proposal(**DETAIL)
            ) as send,
            redirect_stdout(io.StringIO()) as output,
        ):
            main(
                ["simulate", "--session", "demo", "--file", str(self.file), "--openai"]
            )
        send.assert_called_once_with(CAPTION, "fictitious")
        self.assertEqual([r["source"] for r in self.timeline.rows("demo")], ["openai"])
        self.assertNotIn("fictitious", output.getvalue() + self.file.read_text("utf-8"))

    def test_failed_send_clears_previous_proposal(self):
        self.pending()
        self.host.preview()
        with self.assertRaises(ValueError):
            self.host.preview(Mock(side_effect=ValueError("no proposal")))
        with self.assertRaises(ValueError):
            self.host.confirm("p1")
        self.assertFalse(self.file.exists())
        self.host.preview()
        self.assertTrue(self.host.confirm("p1"))


class Provider(unittest.TestCase):
    def test_https_transport_uses_the_documented_origin_with_no_redirects(self):
        with patch("tools.labnotes.model.HTTPSConnection") as connection:
            client = connection.return_value
            response = client.getresponse.return_value
            response.status = 200
            response.read.return_value = json.dumps(model_reply()).encode("utf-8")
            self.assertEqual(structured(CAPTION, "fixture"), Proposal(**DETAIL))
            connection.assert_called_once_with("api.openai.com", timeout=15)
            method, path, body, headers = client.request.call_args.args
            self.assertEqual((method, path), ("POST", "/v1/responses"))
            self.assertEqual(json.loads(body)["input"], CAPTION)
            self.assertEqual(headers["Authorization"], "Bearer fixture")
            self.assertNotIn("fixture", body.decode())
            response.status = 307
            with self.assertRaises(ValueError):
                structured(CAPTION, "fixture")
            self.assertEqual(client.close.call_count, 2)
            self.assertEqual(client.request.call_count, 2)

    def test_structured_payload_has_no_host_metadata(self):
        transport = Mock(return_value=model_reply())
        self.assertEqual(structured(CAPTION, "fixture", transport), Proposal(**DETAIL))
        (payload, key), _ = transport.call_args
        self.assertEqual(payload["input"], CAPTION)
        self.assertFalse(payload["store"])
        schema = payload["text"]["format"]
        self.assertEqual(schema["type"], "json_schema")
        self.assertTrue(schema["strict"])
        self.assertFalse(schema["schema"]["additionalProperties"])
        self.assertEqual(set(schema["schema"]["required"]), set(DETAIL))
        self.assertNotIn("session_id", json.dumps(payload))
        self.assertNotIn("received_utc", json.dumps(payload))
        self.assertEqual(key, "fixture")

    def test_refusals_incomplete_or_invalid_output_do_not_fall_through(self):
        refused = model_reply()
        refused["output"][0]["content"].append({"type": "refusal", "refusal": "No."})
        for response in [
            refused,
            {},
            None,
            {"status": "completed", "output": []},
            {**model_reply(), "status": "incomplete"},
            model_reply({**DETAIL, "station": 3}),
            model_reply({**DETAIL, "category": "invalid"}),
            model_reply({**DETAIL, "urgent": True}),
            model_reply({**DETAIL, "description": " "}),
            model_reply({**DETAIL, "description": "a\nb"}),
        ]:
            with self.assertRaises(ValueError):
                structured(CAPTION, "fixture", Mock(return_value=response))

    def test_provider_failure_never_exposes_content(self):
        send = Mock(side_effect=TimeoutError("private details"))
        with self.assertRaises(ValueError) as error:
            structured(CAPTION, "fixture", send)
        self.assertNotIn("private", str(error.exception))
        with self.assertRaises(ValueError):
            structured(CAPTION, "", send)
        send.assert_called_once()
