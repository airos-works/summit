#!/usr/bin/env python3
"""Watch Summit's WebKit pin for security fixes it lacks (#459, docs/engine-updates.md).

Reads the upstream commit Summit's engine is pinned to (engine/sources.lock.json)
and the WebKitGTK and WPE WebKit security advisories (WSA, webkitgtk.org): for
every WebKit bug an advisory names, it looks for the upstream commit that names
the bug (GitHub's commit search) and asks GitHub whether the pin contains it.
Also reports the pin's age and how many commits upstream main is ahead.

  engine-watch.py [--advisories N] [--json FILE] [--issues REPO] [--max-age DAYS]

Prints a Markdown report. With --issues (GH_TOKEN set, gh installed) it keeps
one issue (label "engine-security") open while the pin is older than
--max-age days (default 35) or misses a fix an advisory names, and closes it
when neither holds. Run weekly by .github/workflows/engine-watch.yml.
"""
import argparse
import datetime
import html
import json
import os
import re
import subprocess
import sys
import time
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
UPSTREAM = "WebKit/WebKit"
WSA_INDEX = "https://webkitgtk.org/security.html"
LABEL = "engine-security"
TITLE = "Engine security: the WebKit pin needs moving"


def fetch(url):
    request = urllib.request.Request(url, headers={"User-Agent": "summit-engine-watch"})
    with urllib.request.urlopen(request, timeout=60) as response:
        return response.read().decode("utf-8", "replace")


def gh(*args, check=True):
    result = subprocess.run(["gh", *args], capture_output=True, text=True)
    if check and result.returncode:
        raise RuntimeError(f"gh {' '.join(args)}: {result.stderr.strip()}")
    return result.stdout


def gh_json(path, **fields):
    args = ["api", "-X", "GET", path]
    for key, value in fields.items():
        args += ["-f", f"{key}={value}"]
    return json.loads(gh(*args))


def advisories(count):
    """[{id, date, url, bugs: [(cve, bug, versions)]}], newest first."""
    index = fetch(WSA_INDEX)
    found = re.findall(r'href="(/security/(WSA-\d{4}-\d{4})\.html)".*?<p class="news_entry">([^<]+)</p>', index, re.S)
    result = []
    for path, identifier, date in found[:count]:
        url = "https://webkitgtk.org" + path
        text = html.unescape(re.sub(r"<[^>]+>", " ", fetch(url)))
        bugs = []
        for match in re.finditer(r"(CVE-\d{4}-\d+)\s+Versions affected:\s*(.+?)\.\s+(?:Credit|Impact).*?WebKit Bugzilla:\s*([\d, ]+)", text, re.S):
            for bug in re.findall(r"\d+", match.group(3)):
                bugs.append((match.group(1), bug, " ".join(match.group(2).split())))
        result.append({"id": identifier, "date": datetime.datetime.strptime(date.strip().title(), "%d %B %Y").date().isoformat(),
                       "url": url, "bugs": bugs})
    return result


def fix_status(bug, pin):
    """("in pin" | "missing" | "no public commit", [shas])"""
    search = gh_json("search/commits", q=f'repo:{UPSTREAM} "show_bug.cgi?id={bug}"')
    # The search API allows 30 requests a minute.
    time.sleep(2.2)
    shas = [item["sha"] for item in search.get("items", [])]
    if not shas:
        return "no public commit", []
    for sha in shas:
        status = gh_json(f"repos/{UPSTREAM}/compare/{sha}...{pin}").get("status")
        if status in ("ahead", "identical"):
            return "in pin", shas
    return "missing", shas


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--advisories", type=int, default=2, help="how many of the newest advisories to check")
    parser.add_argument("--max-age", type=int, default=35)
    parser.add_argument("--json")
    parser.add_argument("--issues", metavar="REPO")
    options = parser.parse_args()

    lock = json.load(open(os.path.join(ROOT, "engine/sources.lock.json")))
    pin = lock["upstream"]["commit"]
    pin_date = gh_json(f"repos/{UPSTREAM}/commits/{pin}")["commit"]["committer"]["date"][:10]
    age = (datetime.date.today() - datetime.date.fromisoformat(pin_date)).days
    behind = gh_json(f"repos/{UPSTREAM}/compare/{pin}...main").get("ahead_by", 0)

    report = {"pin": pin, "pin_date": pin_date, "age_days": age, "upstream_ahead": behind, "advisories": []}
    missing = []
    for advisory in advisories(options.advisories):
        rows = []
        for cve, bug, versions in advisory["bugs"]:
            status, shas = fix_status(bug, pin)
            rows.append({"cve": cve, "bug": bug, "versions": versions, "status": status, "commits": shas})
            if status == "missing":
                missing.append((advisory["id"], cve, bug, shas))
        report["advisories"].append({**advisory, "bugs": rows})

    lines = [f"# WebKit pin `{pin[:10]}`", "",
             f"Committed upstream {pin_date} ({age} days ago); upstream main is {behind} commits ahead.", ""]
    for advisory in report["advisories"]:
        counts = {}
        for row in advisory["bugs"]:
            counts[row["status"]] = counts.get(row["status"], 0) + 1
        summary = ", ".join(f"{n} {status}" for status, n in sorted(counts.items()))
        lines += [f"## [{advisory['id']}]({advisory['url']}) ({advisory['date']}): {summary}", "",
                  "| CVE | WebKit bug | Fixed upstream in | In the pin |", "|---|---|---|---|"]
        for row in advisory["bugs"]:
            commits = ", ".join(f"[{sha[:10]}](https://github.com/{UPSTREAM}/commit/{sha})" for sha in row["commits"]) or "-"
            lines.append(f"| {row['cve']} | [{row['bug']}](https://bugs.webkit.org/show_bug.cgi?id={row['bug']}) | {commits} | {row['status']} |")
        lines.append("")
    text = "\n".join(lines)
    print(text)
    if options.json:
        json.dump(report, open(options.json, "w"), indent=1)

    if options.issues:
        stale = age > options.max_age
        existing = json.loads(gh("issue", "list", "-R", options.issues, "--label", LABEL, "--state", "open", "--json", "number,title"))
        number = existing[0]["number"] if existing else None
        if stale or missing:
            reasons = []
            if stale:
                reasons.append(f"the pin is {age} days old (the policy is at most {options.max_age})")
            if missing:
                reasons.append(f"{len(missing)} fixes named by advisories are not in the pin: back-port them or move the pin")
            body = ("Found by tools/security/engine-watch.py (docs/engine-updates.md): " + "; ".join(reasons) + ".\n\n" + text)
            if number:
                gh("issue", "edit", str(number), "-R", options.issues, "--body", body)
            else:
                gh("label", "create", LABEL, "-R", options.issues, "--color", "B60205", "--description", "WebKit security fixes and the engine pin", check=False)
                gh("issue", "create", "-R", options.issues, "--title", TITLE, "--label", LABEL, "--body", body)
        elif number:
            gh("issue", "close", str(number), "-R", options.issues, "-c", f"The pin {pin[:10]} is {age} days old and has every fix the checked advisories name.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
