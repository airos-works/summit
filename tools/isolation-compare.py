#!/usr/bin/env python3
"""Compare two private isolation-lab.html runs. Print aggregates, never the samples."""
import argparse
import base64
import json
import math
import statistics
import struct
from pathlib import Path


def compare(left, right):
    if len(left) != len(right) or not left:
        raise ValueError("need two equally sized, nonempty samples")
    distances = [abs(x - y) for x, y in zip(left, right)]
    scale = math.hypot(*left) * math.hypot(*right)
    return {
        "changed_percent": round(100 * sum(x != 0 for x in distances) / len(left), 3),
        "max_difference": max(distances),
        "mean_absolute_difference": statistics.mean(distances),
        "cosine": math.fsum(x*y for x, y in zip(left, right)) / scale if scale else None,
    }


def canvas(left, right):
    a, b = (base64.b64decode(r["pixels"]["sample"], validate=True) for r in (left, right))
    if len(a) != 192*24*4 or len(b) != len(a):
        raise ValueError("unexpected RGBA sample size")
    pixels = range(0, len(a), 4)
    return {
        "changed_pixels_percent": round(100 * sum(a[i:i+4] != b[i:i+4] for i in pixels) / len(pixels), 3),
        "channels": compare(a, b),
        "upper_five_bits": compare([x >> 3 for x in a], [x >> 3 for x in b]),
        "repeat_stable": all(r["pixels"]["same"] for r in (left, right)),
        "stable_outside_draw": all(r["pixels"]["stableOutside"] for r in (left, right)),
        "stable_after_draw": all(r["pixels"]["stableAfterDraw"] for r in (left, right)),
        "edit_max_error": max(r["pixels"]["error"] for r in (left, right)),
    }


def audio(left, right):
    def samples(record):
        return struct.unpack("<4096f", base64.b64decode(record["sample"], validate=True))

    if [r["rate"] for r in left] != [44100, 44100, 48000] or [r["rate"] for r in right] != [44100, 44100, 48000]:
        raise ValueError("unexpected offline render rates")
    return {
        "read_and_edit": all(r["same"] and r["edit"] for r in left + right),
        "repeat_stable": all(samples(r[0]) == samples(r[1]) for r in (left, right)),
        "sign_changes_44100": sum((x < 0) != (y < 0) for x, y in zip(samples(left[0]), samples(right[0]))),
        "44100": compare(samples(left[0]), samples(right[0])),
        "48000": compare(samples(left[2]), samples(right[2])),
    }


def font_checks(page):
    metrics = page["metrics"]
    generics = {"Arial": "sans-serif", "Verdana": "sans-serif", "Tahoma": "sans-serif",
                "Georgia": "serif", "Courier New": "monospace"}
    return {
        "test_face_hidden": metrics["Summit Lab"] == metrics["MissingLabFont"],
        "aliases_matching_generic": sum(metrics[name] == metrics[generic] for name, generic in generics.items()),
    }


def summary(left, right):
    result = {}
    for key, a, b in (("page", left, right), ("worker", left["worker"], right["worker"])):
        if "math" not in a or "math" not in b:
            raise ValueError(f"{key} did not finish")
        names = "sin cos tan asin acos atan atan2 exp log sqrt sinh cosh tanh division LN2 SQRT2".split()
        result[key] = {
            "canvas": canvas(a, b) if "pixels" in a and "pixels" in b else None,
            "fonts": [font_checks(r) if "metrics" in r else None for r in (a, b)],
            "probe_agrees": a["math"]["value"] == b["math"]["value"],
            "sweep_differences": [n for n, x, y in zip(names, a["math"]["byOp"], b["math"]["byOp"], strict=True) if x != y],
            "positive_pair_trials": [sum(t > 0 for t in r["clock"]["pairs"]) for r in (a, b)],
        }
    result["css"] = [{
        "test_face_hidden": r["fonts"]["Summit Lab"] == r["fonts"]["MissingLabFont"],
        "local_hidden": r["local"] is None if "local" in r else None,
        "download_ok": r["download"] == 48,
    } for r in (left, right) if "fonts" in r]
    result["audio"] = audio(left["audio"], right["audio"]) if "audio" in left and "audio" in right else None
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("left", type=Path)
    parser.add_argument("right", type=Path)
    parser.add_argument("--check", action="store_true", help="fail on unstable 2D readback, edit or offline audio regression")
    args = parser.parse_args()
    result = summary(json.loads(args.left.read_text()), json.loads(args.right.read_text()))
    print(json.dumps(result, indent=2))
    if args.check:
        for surface in ("page", "worker"):
            pixels = result[surface]["canvas"]
            if not pixels:
                raise SystemExit(f"No {surface} pixels to verify")
            if not (pixels["repeat_stable"] and pixels["stable_outside_draw"] and pixels["stable_after_draw"]
                    and pixels["edit_max_error"] == 0):
                raise SystemExit(f"Unstable {surface} canvas readback or edit")
        sound = result["audio"]
        if sound and not (sound["repeat_stable"] and sound["read_and_edit"]):
            raise SystemExit("Offline audio readback or edit failed")
