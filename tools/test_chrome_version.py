#!/usr/bin/env python3
"""The Chrome Web Store hears the Chrome version that extensions read in their user agent (#1045)."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent


class ChromeVersion(unittest.TestCase):
    def test_store_and_user_agent_name_the_same_version(self):
        header = (ROOT / "src/core/ExtensionStore.h").read_text(encoding="utf-8")
        store = re.search(r'kChromeStoreVersion = "(\d+)\.0"', header)
        self.assertIsNotNone(store)
        # The engine's extensionUserAgent code: the desktop string and Android's.
        engine = (ROOT / "engine/patches/0001-haiku-port.patch").read_text(encoding="utf-8", errors="replace")
        start = engine.index('getenv("SUMMIT_EXTENSION_STORE_UA")')
        agents = re.findall(r"Chrome/(\d+)\.0\.0\.0", engine[start:start + 3000])
        self.assertEqual(len(agents), 2)
        self.assertEqual(set(agents), {store.group(1)})

    def test_version_is_named_once(self):
        for path in (ROOT / "src/core").glob("Extension*"):
            self.assertNotRegex(path.read_text(encoding="utf-8"), r"prodversion=\d", path.name)


if __name__ == "__main__":
    unittest.main()
