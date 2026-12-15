import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


WATCH = Path(__file__).resolve().parents[1] / "tools" / "security" / "library-watch.py"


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

    def test_offline_inventory_cannot_change_issues(self):
        result = subprocess.run(
            [sys.executable, WATCH, "--offline", "--airos-ci", "unused", "--issues", "example/unused"],
            text=True, capture_output=True)
        self.assertEqual(result.returncode, 2)
        self.assertIn("--offline", result.stderr)
        self.assertIn("--issues", result.stderr)


if __name__ == "__main__":
    unittest.main()
