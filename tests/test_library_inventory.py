import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


WATCH = Path(__file__).resolve().parents[1] / "tools" / "security" / "library-watch.py"
SPEC = importlib.util.spec_from_file_location("library_watch", WATCH)
watch = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(watch)


class LibraryInventoryTests(unittest.TestCase):
    def test_offline_pins(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            forks = root / "forks"
            forks.mkdir()
            components = [
                {"name": "sqlite", "used_by": "Summit engine"},
                {"name": "openssl", "used_by": "Historical build stamp"},
            ]
            (forks / "forks.json").write_text(json.dumps({"components": components}))
            (forks / "forks.lock.json").write_text(json.dumps({
                "sqlite": {"base": "version-3.46.1"},
                "openssl": {"base": "openssl-3.3.2"},
            }))
            recipes = root / "deps" / "recipes"
            recipes.mkdir(parents=True)
            (recipes / "openssl.sh").write_text("VERSION=3.5.10\n")
            output = root / "inventory.json"
            result = subprocess.run(
                [sys.executable, WATCH, "--offline", "--airos-ci", root, "--json", output],
                check=True, text=True, capture_output=True)
            items = json.loads(output.read_text())
            sqlite = next(row for row in items if row["tag"] == "version-3.46.1")
            self.assertEqual(sqlite["version"], "3.46.1")
            self.assertNotIn("openssl-3.3.2", result.stdout)
            self.assertIn("openssl-3.5.10", result.stdout)
            self.assertEqual(result.stdout.count("not checked (offline)"), len(items))
            self.assertNotIn("none known", result.stdout)

    def test_openssl4_pin_covers_tarball_and_patches(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "forks").mkdir()
            (root / "forks/forks.json").write_text('{"components": []}')
            (root / "forks/forks.lock.json").write_text("{}")
            patches = root / "summit/patches/openssl.patchset"
            patches.parent.mkdir(parents=True)
            script = root / "summit/build-deps.sh"

            def pins(sha256="a" * 64, name="openssl.patchset"):
                script.write_text(f"OPENSSL4_URL=https://example.org/openssl-4.0.4.tar.gz\nOPENSSL4_SHA256={sha256}\n"
                                  f"OPENSSL4_PATCHES=$AIROS_CI/summit/patches/{name}\n")
                return [row["pins"] for row in watch.collect(root, None) if row["tag"] == "openssl-4.0.4"]

            patches.write_bytes(b"one")
            first = pins()
            self.assertEqual(first, [[f"sha256:{'a' * 64} patches sha256:{hashlib.sha256(b'one').hexdigest()}"]])
            self.assertNotEqual(pins(sha256="b" * 64), first)
            patches.write_bytes(b"two")
            self.assertNotEqual(pins(), first)
            self.assertEqual(pins(name="missing.patchset"), [[None]])

    def test_offline_inventory_cannot_change_issues(self):
        result = subprocess.run(
            [sys.executable, WATCH, "--offline", "--airos-ci", "unused", "--issues", "example/unused"],
            text=True, capture_output=True)
        self.assertEqual(result.returncode, 2)
        self.assertIn("--offline", result.stderr)
        self.assertIn("--issues", result.stderr)

    def test_reviews_match_exact_inputs_and_keep_new_reports(self):
        with tempfile.TemporaryDirectory() as directory, mock.patch.object(watch, "ROOT", directory):
            folder = Path(directory) / "tools/security"
            folder.mkdir(parents=True)
            patch = folder / "fix.patch"
            patch.write_bytes(b"reviewed")
            review = {"tag": "v1", "pins": ["fork@one", "recipe"],
                      "files": {"tools/security/fix.patch": hashlib.sha256(patch.read_bytes()).hexdigest()},
                      "reports": {"first": {"modified": "2026-11-09T16:00:00Z", "url": "https://example.org/fix"}}}
            (folder / "library-reviews.json").write_text(json.dumps({"example": review}))
            item = {"name": "example", "tag": "v1", "pins": ["recipe", "fork@one"], "where": ["Android", "CI"],
                    "osv": {"vulns": [{"id": "first", "modified": "2026-11-09T16:00:00Z"}, {"id": "second"}]}}
            watch.apply_reviews([item])
            self.assertEqual(watch.outstanding(item), [{"id": "second"}])
            self.assertIn("[first](https://example.org/fix)", watch.report([item]))
            self.assertEqual(len(item["osv"]["vulns"]), 2)
            for changed_report in ({"id": "first"}, {"id": "first", "modified": "2026-11-09T16:00:01Z"}):
                changed = dict(item, osv={"vulns": [changed_report]})
                watch.apply_reviews([changed])
                self.assertEqual(watch.outstanding(changed), [changed_report])
            for change in ({"tag": "v2"}, {"pins": ["recipe", "fork@two"]},
                           {"pins": ["recipe"]}, {"pins": item["pins"] + [None]}):
                changed = dict(item, **change)
                watch.apply_reviews([changed])
                self.assertEqual(watch.outstanding(changed), item["osv"]["vulns"])
            patch.write_bytes(b"changed")
            watch.apply_reviews([item])
            self.assertEqual(watch.outstanding(item), item["osv"]["vulns"])
            patch.unlink()
            watch.apply_reviews([item])
            self.assertEqual(watch.outstanding(item), item["osv"]["vulns"])

    def test_one_issue_per_library_and_no_partial_closure(self):
        title = "Bundled library example: known vulnerabilities"

        def actions(versions, state="OPEN"):
            existing = [{"title": title, "state": state, "number": 42, "body": ""},
                        {"title": watch.SUMMARY_TITLE, "body": "", "number": 23}]
            with mock.patch.object(watch, "gh", return_value=json.dumps(existing)) as gh, \
                    mock.patch.object(watch.subprocess, "run"):
                watch.sync_issues("example/unused", versions, "table")
                return [call for call in gh.call_args_list if call.args[2] == "42"]

        clear = {"name": "example", "tag": "v1", "osv": {"vulns": []}}
        flagged = {"name": "example", "tag": "v2", "where": ["CI"],
                   "osv": {"vulns": [{"id": "first", "aliases": [], "summary": "test"}]}}
        reviewed = dict(flagged, reviewed={"first": "https://example.org/fix"})
        self.assertEqual([c.args[1] for c in actions([clear, reviewed])], ["close"])
        for result in (None, {"error": "unavailable"}):
            self.assertEqual(actions([clear, dict(flagged, osv=result)]), [])
        self.assertEqual([c.args[1] for c in actions([flagged, clear])], ["edit"])
        result = actions([flagged, dict(flagged, tag="v3")], "CLOSED")
        self.assertEqual([c.args[1] for c in result], ["reopen", "edit"])
        for tag in ("v2", "v3"):
            self.assertIn(tag, result[1].kwargs["input_text"])


if __name__ == "__main__":
    unittest.main()
