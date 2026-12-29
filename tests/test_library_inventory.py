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

    def test_external_recipe_pins_follow_contents_across_runners(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "forks").mkdir()
            (root / "forks/forks.json").write_text('{"components":[]}')
            (root / "forks/forks.lock.json").write_text('{}')
            (root / "deps/recipes").mkdir(parents=True)
            script = root / "deps/recipes/nghttp3.sh"
            script.write_text("VERSION=1.18.0\n")
            for runner in ("one", "two"):
                recipe = root / runner / "recipes/libepoxy.recipe"
                recipe.parent.mkdir(parents=True)
                recipe.write_text("version = '1.5.10'\n")

            def pins(runner):
                return {row["name"]: row["pins"] for row in watch.collect(root, root / runner)
                        if row["name"] in ("nghttp3", "libepoxy")}

            first = pins("one")
            self.assertEqual(first, pins("two"))
            self.assertTrue(all(first["nghttp3"]))
            script.write_text("VERSION=1.18.0\n# changed\n")
            recipe.write_text("version = '1.5.10'\n# changed\n")
            for library in first:
                self.assertNotEqual(first[library], pins("two")[library])

    def test_android_ffmpeg_recipe_is_not_a_build_input(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "forks").mkdir()
            (root / "forks/forks.json").write_text('{"components":[{"name":"ffmpeg"}]}')
            (root / "forks/forks.lock.json").write_text('{"ffmpeg":{"base":"n6.1.6"}}')
            (root / "recipes").mkdir()
            (root / "recipes/ffmpeg.recipe").write_text("version = '7.1'\n")
            versions = [row["tag"] for row in watch.collect(root, root) if row["name"] == "ffmpeg"]
            self.assertNotIn("n7.1", versions)
            self.assertIn("n6.1.6", versions)
            self.assertIn("n" + json.loads((WATCH.parents[2] / "engine/ffmpeg-headers.lock.json").read_text())["version"], versions)
        for dependency in ("ffmpeg", "gst-libav-1.0", "gst-android-1.0"):
            self.assertTrue(watch.android_ffmpeg("summit_cerbero build " + dependency, "", []))
        self.assertTrue(watch.android_ffmpeg("", 'GST_PLUGINS = ["libav"]', []))
        self.assertTrue(watch.android_ffmpeg("", "", ["deps = ['ffmpeg']"]))
        self.assertFalse(watch.android_ffmpeg("summit_cerbero build libavif", "", []))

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

    def test_mirrors_and_debian_records(self):
        item = {"name": "libsoup", "version": "3.6.6", "tag": "3.6.6", "repo": "mirror", "where": []}
        report = {"id": "GHSA-example", "aliases": ["CVE-2026-1234"]}
        tracker = {
            "libsoup3": {
                "CVE-2026-1234": {"releases": {"stable": {"status": "open"}}},
                "CVE-2026-1235": {"releases": {"stable": {"status": "resolved", "fixed_version": "1:3.6.5-3"}}},
                "CVE-2026-1236": {"releases": {"stable": {"status": "resolved", "fixed_version": "3.6.6-2"}}},
            },
            "libsoup": {"CVE-2026-1237": {"releases": {"sid": {"status": "open"}}}},
        }
        with mock.patch.object(watch, "osv", return_value={"vulns": [report]}) as query:
            watch.check_sources(item, tracker)
        self.assertEqual(query.call_args_list, [mock.call("mirror", "3.6.6"),
                                               mock.call("https://gitlab.gnome.org/GNOME/libsoup", "3.6.6")])
        self.assertEqual([r["id"] for r in watch.outstanding(item)],
                         ["GHSA-example", "CVE-2026-1236", "CVE-2026-1237"])
        self.assertIn("2 Debian candidates", watch.report([item]))
        self.assertFalse(watch.incomplete(item))

    def test_history_never_attaches_an_old_report_to_a_pin(self):
        item = {"name": "icu", "repo": "mirror", "version": "78.3", "tag": "release-78.3", "where": []}
        with mock.patch.object(watch, "osv", side_effect=[{"vulns": []}, {"vulns": []}, {"history": True}]) as query:
            watch.check_sources(item, {})
        self.assertEqual(query.call_args_list, [mock.call("mirror", "release-78.3"),
                                               mock.call("mirror", "release-78-3"), mock.call("mirror")])
        self.assertFalse(watch.incomplete(item))
        self.assertFalse(watch.outstanding(item))
        with mock.patch.object(watch, "osv", return_value={"error": "unavailable"}):
            watch.check_sources(item, {"icu": {"CVE-2026-1234": {"releases": {}}}})
        self.assertTrue(watch.incomplete(item))
        self.assertIn("incomplete check", watch.report([item]))

    def test_missing_coverage_fails_the_watch_until_reviewed(self):
        item = {"name": "example", "version": "1", "tag": "v1", "repo": "mirror", "where": [], "pins": ["pin"]}
        with tempfile.TemporaryDirectory() as directory, mock.patch.object(watch, "ROOT", directory), \
                mock.patch.object(watch, "collect", return_value=[item]), mock.patch.object(watch, "newest", return_value=None), \
                mock.patch.object(watch, "osv", side_effect=lambda repo, tag=None: {"vulns": []} if tag else {"history": False}), \
                mock.patch.object(watch.urllib.request, "urlopen") as fetch, \
                mock.patch.object(sys, "argv", ["watch", "--airos-ci", "."]), mock.patch("builtins.print"):
            fetch.return_value.__enter__.return_value.read.return_value = b'{"another": {}}'
            reviews = Path(directory) / "tools/security/library-reviews.json"
            reviews.parent.mkdir(parents=True)
            reviews.write_text("{}")
            self.assertEqual(watch.main(), 1)
            self.assertIn("not covered", watch.report([item]))
            reviews.write_text(json.dumps({"example": {"tag": "v1", "pins": ["pin"], "files": {},
                                                       "coverage": "https://example.org/review"}}))
            self.assertEqual(watch.main(), 0)
            self.assertIn("[review]", watch.report([item]))
            item["pins"] = ["new"]
            self.assertEqual(watch.main(), 1)

    def test_patch_mentions_are_only_hints_until_reviewed(self):
        with tempfile.TemporaryDirectory() as directory, mock.patch.object(watch, "ROOT", directory):
            path = "tools/android/cerbero-recipes/example/0001-fix.patch"
            patch = Path(directory) / path
            patch.parent.mkdir(parents=True)
            patch.write_bytes(b"Fix CVE-2026-1234")
            file = Path(directory) / "tools/security/library-reviews.json"
            file.parent.mkdir()
            file.write_text("{}")
            report = {"id": "CVE-2026-1234", "content": "reviewed", "source": "Debian"}
            item = {"name": "example", "tag": "v1", "pins": ["pin"], "osv": {"vulns": []},
                    "debian": {"vulns": [report]}}
            watch.apply_reviews([item])
            self.assertEqual(watch.outstanding(item)[0]["patches"], [path])
            file.write_text(json.dumps({"example": {"tag": "v1", "pins": ["pin"],
                "files": {path: hashlib.sha256(patch.read_bytes()).hexdigest()},
                "reports": {report["id"]: {"url": "https://example.org/fix", "content": "reviewed"}}}}))
            watch.apply_reviews([item])
            self.assertFalse(watch.outstanding(item))
            patch.write_bytes(b"changed")
            watch.apply_reviews([item])
            self.assertEqual(watch.outstanding(item), [report])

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
