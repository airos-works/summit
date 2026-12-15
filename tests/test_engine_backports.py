"""Offline checks for reviewed changes carried in the Summit port patch."""
from contextlib import redirect_stdout
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("engine_watch", ROOT / "tools/security/engine-watch.py")
watch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(watch)


class EngineBackports(unittest.TestCase):
    def setUp(self):
        self.lock = json.loads((ROOT / "engine/sources.lock.json").read_bytes())
        self.record = self.lock["patch"]

    def test_current_backports_match_the_port(self):
        self.assertEqual(watch.verified_backports(self.record), set(self.record.get("backports", {})))

    def test_change_requires_review_of_the_affected_file(self):
        first = b"diff --git a/file b/file\n+reviewed\n"
        second = b"diff --git a/other b/other\n+reviewed\n"
        hashes = {"file": hashlib.sha256(first).hexdigest(), "other": hashlib.sha256(second).hexdigest()}

        def verify(data):
            record = {"path": "unused", "sha256": hashlib.sha256(data).hexdigest(),
                      "backports": {"reviewed": hashes, "empty": {}}}
            with patch.object(Path, "read_bytes", return_value=data):
                return watch.verified_backports(record)

        self.assertEqual(verify(first + second), {"reviewed"})
        self.assertEqual(verify(first + second + b"diff --git a/third b/third\n+new\n"), {"reviewed"})
        self.assertFalse(verify(first))
        self.assertFalse(verify(second))
        self.assertFalse(verify(first + second.replace(b"reviewed", b"changed")))

    def test_corrupt_port_rejected(self):
        with self.assertRaises(ValueError):
            watch.verified_backports({**self.record, "sha256": "incorrect", "backports": {"test": {}}})

    def test_report_distinguishes_partial_and_unmatched_rows(self):
        advisory = {"id": "test", "url": "local", "date": "2026-12-01",
                    "bugs": [("test", i, []) for i in range(4)]}
        data = {"commit": {"committer": {"date": "2026-12-01"}}, "ahead_by": 1}
        results = [("missing", ["reviewed"]), ("missing", ["reviewed", "other"]),
                   ("no public commit", []), ("in pin", ["reviewed"])]
        with patch.object(sys, "argv", ["engine-watch.py"]), \
                patch.object(watch, "gh_json", return_value=data), \
                patch.object(watch, "advisories", return_value=[advisory]), \
                patch.object(watch, "verified_backports", return_value={"reviewed"}), \
                patch.object(watch, "fix_status", side_effect=results), \
                redirect_stdout(io.StringIO()) as output:
            self.assertEqual(watch.main(), 0)
        for status in ("back-ported", "missing", "no public commit", "in pin"):
            self.assertIn("1 " + status, output.getvalue())


if __name__ == "__main__":
    unittest.main()
