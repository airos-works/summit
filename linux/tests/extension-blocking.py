#!/usr/bin/env python3
"""Check saved rules, site exceptions and refused lists (#1072, #1200, #1276).

Run python3 linux/tests/extension-blocking.py /path/to/summit-kde (or
summit-gnome) under Xvfb and dbus-run-session in an isolated test container,
with the same environment as tools/linux/start-test.sh.
"""
import hashlib
import http.server
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request


class Site(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.requests.add(self.path)
        script = self.path.endswith(".js")
        # Issue the control request only once the first script has loaded or
        # failed. The preload scanner could otherwise ask for it first.
        body = b"" if script else (
            f'<!doctype html><script src="{self.path}-blocked.js"></script>'
            f'<script>fetch("{self.path}-control.js")</script>').encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/javascript" if script else "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def install(catalog, name, rules=None):
    permissions = ["declarativeNetRequest"] if rules else ["tabs"]
    manifest = dict(manifest_version=3, version="1", name=name, permissions=permissions)
    files = {}
    if rules:
        manifest["declarative_net_request"] = {"rule_resources": [dict(id="block", enabled=True, path="rules.json")]}
        files["rules.json"] = json.dumps(rules).encode()
    files["manifest.json"] = json.dumps(manifest).encode()
    package = "pkg-" + name[:6]
    folder = catalog / "packages" / package / "package"
    folder.mkdir(parents=True)
    # The engine's package fingerprint, as in tools/linux/start-test.sh.
    digest = hashlib.sha256(b"Kunanyi-WebExtension-Package-v1")
    digest.update(b"D" + bytes(16))
    for filename, data in sorted(files.items()):
        digest.update(b"F" + len(filename).to_bytes(8, "big") + filename.encode() + len(data).to_bytes(8, "big") + data)
        (folder / filename).write_bytes(data)
    return dict(identifier=name, name=name, version="1", fingerprint=digest.hexdigest().upper(), package=package,
                enabled=True, allow_file_urls=False, allow_private_browsing=False, excludes_private_browsing=False,
                installation_order=1 if rules else 2, permissions=permissions, origins=[])


def call(name, **arguments):
    data = json.dumps(dict(jsonrpc="2.0", id=1, method="tools/call", params=dict(name=name, arguments=arguments))).encode()
    request = urllib.request.Request("http://127.0.0.1:7791/mcp", data, {
        "Content-Type": "application/json", "Accept": "application/json, text/event-stream",
        "Authorization": "Bearer start-test"})
    answer = json.load(urllib.request.urlopen(request, timeout=45))
    if "error" in answer or answer["result"].get("isError"):
        raise RuntimeError(f"{name} failed: {answer}")
    return json.loads(answer["result"]["content"][0]["text"])


def wait(process, condition, description):
    until = time.monotonic() + 60
    while process.poll() is None and time.monotonic() < until:
        try:
            result = condition()
            if result:
                return result
        except ConnectionError:
            pass
        except urllib.error.URLError as error:
            if not isinstance(error.reason, ConnectionError):
                raise
        time.sleep(0.05)
    raise RuntimeError(f"Did not see {description}, browser exit code {process.poll()}")


def check(binary, home, server):
    config = home / ".config/summit"
    config.mkdir(parents=True)
    env = dict(os.environ, HOME=str(home), XDG_CONFIG_HOME=str(home / ".config"), XDG_DATA_HOME=str(home / ".local/share"),
               XDG_RUNTIME_DIR=str(home), XDG_CACHE_HOME=str(home / ".cache"))
    site = f"http://127.0.0.1:{server.server_port}"
    extensions = home / ".local/share/summit/extensions"
    catalog = extensions / "catalog"
    blocker = install(catalog, "blocker", [
        dict(id=1, priority=1, action={"type": "block"},
             condition={"urlFilter": "-blocked.js", "resourceTypes": ["script"]}),
        dict(id=2, priority=2, action={"type": "allowAllRequests"},
             condition={"requestDomains": ["localhost"], "resourceTypes": ["main_frame"]}),
    ])
    # Keep the placeholder work going even when the blocker starts disabled.
    other = install(catalog, "otherext")

    def start(entries, count, windows=1, **options):
        server.requests = set()
        (catalog / "catalog.json").write_text(json.dumps({"format": 1, "extensions": entries}))
        session = [dict(selected=0, tabs=[dict(title=f"Tab {i}", url=site + f"/{w}/tab{i}") for i in range(count)])
                   for w in range(windows)]
        profile = dict(version=1, bookmarks=[], history=[], tabs=[], contentBlocking="off", windows=session,
                       mcp=dict(enabled=True, port=7791, network=False, askClients=False, token="start-test"))
        (config / "profile.json").write_text(json.dumps(profile))
        return subprocess.Popen([binary, "--testing", "--no-first-run"], env=env, **options)

    for warm in (True, False):
        blocker["enabled"] = warm
        process = start([blocker, other], 1 if warm else 600)
        try:
            wait(process, lambda: call("extensions"), "extensions")
            if warm:
                wait(process, lambda: list(extensions.rglob("DeclarativeNetRequestContentRuleList.data.*.json")), "saved rules")
            else:
                if any(entry["loaded"] for entry in call("extensions")):
                    raise RuntimeError("Extensions loaded too early to exercise the startup wait")
                call("extension_control", extension="blocker", enabled=True)
                call("open_tab", url=site + "/soon")
                wait(process, lambda: "/soon-control.js" in server.requests, "the control request")
                if "/soon-blocked.js" in server.requests:
                    raise RuntimeError("The first page after enabling the blocker loaded its blocked script")
                # The exception for localhost must work there alone (#1200).
                call("open_tab", url=f"http://localhost:{server.server_port}/allowed")
                wait(process, lambda: "/allowed-control.js" in server.requests, "the excepted site's control request")
                if "/allowed-blocked.js" not in server.requests:
                    raise RuntimeError("The blocker ignored the site exception")
                call("open_tab", url=site + "/later")
                wait(process, lambda: "/later-control.js" in server.requests, "the later control request")
                if "/later-blocked.js" in server.requests:
                    raise RuntimeError("The exception turned off blocking for another site")
        finally:
            process.terminate()
            process.wait(timeout=30)

    # The front window answers while the others wait (#1311). Neither
    # quitting then nor finishing the restore should lose or reorder tabs.
    blocker["enabled"] = True
    count = 301
    expected = [[site + f"/{w}/tab{i}" for i in range(count)] for w in range(3)]
    for early in (True, False):
        process = start([blocker, other], count, windows=3)
        try:
            first = wait(process, lambda: call("tabs"), "the first window")
            if len(first) == 3 or first[-1]["tabs"][0]["url"] != expected[-1][0]:
                raise RuntimeError("The front window did not answer during restore")
            if not early:
                wait(process, lambda: all(f"/{w}/tab0-control.js" in server.requests for w in range(3)),
                     "the three restored pages")
                if any(path.endswith("-blocked.js") for path in server.requests):
                    raise RuntimeError("A restored page loaded before the blocker")
        finally:
            process.terminate()
            process.wait(timeout=30)
        saved = json.loads((config / "profile.json").read_text())["windows"]
        if [[tab["url"] for tab in window["tabs"]] for window in saved] != expected:
            raise RuntimeError("The restored session lost or reordered tabs")

    # A duplicate ID at the end of a long list. After a second of waiting
    # the log used to announce success even for a failed translation.
    rules = [dict(id=i, action={"type": "block"}, condition={"urlFilter": "-blocked.js"})
             for i in range(1, 60001)]
    bad = install(catalog, "badlist", rules + [rules[0]])
    log = home / "refused.log"

    def expect_refusal(reason):
        with log.open("w") as output:
            process = start([bad], 1, stderr=output)
            try:
                wait(process, lambda: f"blocking rules not in force: {reason}" in log.read_text(), "the refusal")
                wait(process, lambda: list(extensions.rglob("*.refused")), "a saved refusal")
            finally:
                process.terminate()
                process.wait(timeout=30)
        if "blocking rules work" in log.read_text():
            raise RuntimeError("Summit reported that the refused rules work")

    expect_refusal("invalid")
    # Mark the cached refusal with another valid reason. Seeing it on
    # restart proves that the engine skipped translation, without timing it.
    note, = extensions.rglob("*.refused")
    saved = json.loads(note.read_text())
    saved["reason"] = "too-large"
    note.write_text(json.dumps(saved))
    expect_refusal("too-large")
    # A new engine must try again and rediscover the duplicate ID.
    saved["version"] = "previous-engine"
    note.write_text(json.dumps(saved))
    expect_refusal("invalid")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder, http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            check(sys.argv[1], Path(folder), server)
        finally:
            server.shutdown()
