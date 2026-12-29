#!/usr/bin/env python3
"""Exercise the tab screen and its saved profile on an English, disposable emulator."""
import json
import os
import re
import subprocess
import time
import xml.etree.ElementTree as ET


def adb(*args):
    return subprocess.check_output(["adb", *args], timeout=45).decode()


def profile():
    return json.loads(adb("exec-out", "run-as", "works.airos.summit", "cat", "files/profile/profile.json"))


def nodes():
    path = "/sdcard/summit-spaces-test.xml"
    adb("shell", "uiautomator", "dump", path)
    tree = ET.fromstring(adb("shell", "cat", path))
    return {n.get("text") or n.get("content-desc"): n for n in tree.iter("node")}


def tap(label):
    node = nodes().get(label)
    if node is None:
        raise RuntimeError(f"Missing {label!r} on the tab screen")
    x, y, right, bottom = map(int, re.findall(r"\d+", node.get("bounds")))
    adb("shell", "input", "tap", str((x + right) // 2), str((y + bottom) // 2))
    time.sleep(0.6)


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def main():
    check(os.getenv("ANDROID_SERIAL", "").startswith("emulator-"), "Set ANDROID_SERIAL to a disposable emulator")
    check("Space options" in nodes(), "Open the ordinary tab screen first")
    before = profile()
    original = set(before.get("spaces", {}))
    test_name = "Space" + str(int(time.time()))
    tap("New space")
    tap("Name")
    adb("shell", "input", "text", test_name)
    tap("Save")
    check(test_name in nodes(), "New space missing")
    saved = profile()
    current = saved["windows"][0]["space"]
    check(current not in original and saved["spaces"][current]["name"] == test_name, "Wrong space selected")
    check(current in saved["windows"][0]["tabSpaces"], "New tab has no space")
    tap("Space options")
    tap("Rename space")
    tap("Name")
    adb("shell", "input", "keyevent", "KEYCODE_MOVE_END")
    adb("shell", "input", "text", "Lab")
    tap("Save")
    check(test_name + "Lab" in nodes(), "Space name did not change")
    check(profile()["spaces"][current]["name"] == test_name + "Lab", "Rename changed the space id")
    tap("Private")
    private = nodes()
    check("Space options" not in private and test_name + "Lab" not in private, "Ordinary spaces shown in private")
    tap(next(label for label in private if label and label.startswith("Tabs (")))
    check(profile()["windows"][0]["space"] == current, "Unexpected change of space")
    tap("Space options")
    tap("Delete space")
    tap("Delete")
    check(test_name + "Lab" not in nodes(), "Deleted space still shown")
    after = profile()
    check(current not in after["spaces"] and original <= set(after["spaces"]), "Wrong space deleted")
    check(current not in after["windows"][0].get("tabSpaces", []), "Tab left in deleted space")
    check(len(after["windows"][0]["tabs"]) == len(saved["windows"][0]["tabs"]), "Lost tabs")
    print("Space creation, selection, rename, private view, deletion and session passed")


if __name__ == "__main__":
    main()
