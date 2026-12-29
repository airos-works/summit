#!/usr/bin/env python3
"""Back, forward, reload and history.go(), also when the page cancels them.

Requires a running WPEWebDriver in the same test environment, with an empty
HOME and SUMMIT_HTTPS_FIRST=0. Pass the absolute path to summit-gnome or
summit-kde; set SUMMIT_SITE_ISOLATION=1 to test with site isolation. After each
step the driver must answer, and the address, the page and the list must agree.
"""
import argparse
import http.client
import http.server
import json
import sys
import threading
import time

# A page counted as loading for good makes the driver wait: a command that takes longer than this fails.
LONGEST = 12
CANCEL = "<script>block = true; navigation.onnavigate = e => { if (block && e.navigationType === 'traverse') e.preventDefault(); }</script>"


class Fixture(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = f"<!doctype html><title>{self.path}</title><h1>{self.path}</h1>"
        if self.path == "/cancel":
            body += CANCEL
        elif self.path == "/frame":
            body += f"<iframe src='http://localhost:{self.server.server_port}/inner'></iframe>"
        elif self.path == "/inner":
            body += "<script>onhashchange = () => parent.postMessage('moved', '*')</script>"
        body = body.encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class Driver:
    def __init__(self, binary, port):
        self.port, self.path = port, ""
        arguments = ["--testing", "--automation", "--profile", "wpt"]
        capabilities = {"alwaysMatch": {"wpe:browserOptions": {"binary": binary, "args": arguments}}}
        self.path = "/session/" + self("POST", "/session", {"capabilities": capabilities}, 60)["sessionId"]

    def __call__(self, method, path, body=None, timeout=LONGEST):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=timeout)
        try:
            connection.request(method, self.path + path, None if body is None else json.dumps(body))
            answer = json.loads(connection.getresponse().read())["value"]
        finally:
            connection.close()
        if isinstance(answer, dict) and "error" in answer:
            raise RuntimeError(f"{answer['error']}: {answer.get('message', '')[:200]}")
        return answer

    def go(self, url):
        self("POST", "/url", {"url": url})

    def script(self, text):
        return self("POST", "/execute/sync", {"script": text, "args": []})

    def press(self, command):
        self("POST", "/" + command, {})


def another_host(base):
    return base.replace("127.0.0.1", "localhost")


def check(driver, base, name, expected):
    """The address the browser shows and the page's own, once they no longer change."""
    deadline = time.monotonic() + 4
    while True:
        shown = driver("GET", "/url").replace(base, "").replace(another_host(base), "")
        page = driver.script("return location.pathname + location.hash")
        if shown == page == expected or time.monotonic() > deadline:
            break
        time.sleep(0.1)
    passed = shown == page == expected
    print(f"{'ok  ' if passed else 'FAIL'} {name}: shown {shown}, page {page}, expected {expected}", flush=True)
    return passed


def hashes(driver, url):
    driver.go(url)
    for part in ("1", "2", "3"):
        driver.script(f"location.hash = '{part}'")
        time.sleep(0.2)


def cases(driver, base):
    def step(command, name, expected):
        driver.press(command)
        return check(driver, base, name, expected)

    driver.go(base + "/a")
    driver.go(base + "/b")
    yield step("back", "back to another document", "/a")
    yield step("forward", "forward to another document", "/b")
    yield step("refresh", "reload", "/b")
    hashes(driver, base + "/page")
    yield step("back", "back within the document", "/page#2")
    yield step("forward", "forward within the document", "/page#3")
    driver.script("history.pushState(1, '', '/pushed')")
    yield step("back", "back after pushState", "/page#3")
    driver.script("history.go(-2)")
    yield check(driver, base, "history.go(-2)", "/page#1")

    hashes(driver, base + "/cancel")
    yield step("back", "Back, canceled by the page", "/cancel#3")
    yield step("back", "Back, canceled again", "/cancel#3")
    driver.script("block = false")
    yield step("back", "the next Back goes one step", "/cancel#2")
    driver.script("block = true")
    yield step("forward", "Forward, canceled by the page", "/cancel#2")
    driver.script("history.back()")
    time.sleep(0.5)
    yield check(driver, base, "history.back(), canceled by the page", "/cancel#2")
    driver.script("block = false")
    yield step("forward", "the next Forward goes one step", "/cancel#3")
    driver.script("block = true; history.go(-1)")
    time.sleep(0.5)
    yield step("refresh", "reload after a canceled Back", "/cancel#3")

    # A step that loads nothing does not lend its navigation to the page's next load. One to another host changes the
    # web process, and was dropped (#857).
    driver.script("block = true")
    driver.press("back")
    driver.script(f"location.href = '{another_host(base)}/other'")
    yield check(driver, base, "a load after a canceled Back", "/other")
    yield step("back", "and Back from it", "/cancel#3")
    driver.go(base + "/frame")
    time.sleep(1)
    driver.script("document.querySelector('iframe').src += '#1'")
    time.sleep(0.5)
    driver.press("back")
    time.sleep(0.5)
    driver.script(f"location.href = '{another_host(base)}/other'")
    yield check(driver, base, "a load after a Back in a frame", "/other")
    yield step("back", "and Back from it", "/frame")
    # With site isolation the same page opened again here would be moved by its frame's steps below (#455).
    driver.go(base + "/a")

    # A frame that goes back and forward while the driver asks: with site isolation the UI process moves it.
    # Each step waits for the one before: at one every 2 ms they can still move the page itself on KDE (#455).
    driver.go(base + "/frame")
    time.sleep(1)
    driver.script("""window.steps = 0; window.finished = false; const frame = document.querySelector('iframe');
        onmessage = () => { if (!finished) setTimeout(() => history.go(steps++ % 2 ? 1 : -1), 10); };
        frame.src = frame.src + '#1';""")
    for _ in range(150):
        driver.script("return 1")
    driver.script("finished = true")
    steps = driver.script("return steps")
    print(f"     the frame made {steps} steps", flush=True)
    yield steps > 5
    yield check(driver, base, "150 commands while a frame goes back and forward", "/frame")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("browser")
    parser.add_argument("--port", type=int, default=4444)
    options = parser.parse_args()
    server = http.server.ThreadingHTTPServer(("0.0.0.0", 0), Fixture)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base = f"http://127.0.0.1:{server.server_port}"
    driver = Driver(options.browser, options.port)
    passed = True
    try:
        for result in cases(driver, base):
            passed = passed and result
    except TimeoutError:
        print(f"FAIL the driver did not answer within {LONGEST} s", flush=True)
        passed = False
    else:
        driver("DELETE", "")
    print("passed" if passed else "FAILED")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
