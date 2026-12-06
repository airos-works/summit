#!/usr/bin/env python3
"""Run Summit's privacy self-test (#473) through its MCP server and fail on a leak.

  privacy-selftest.py --url http://HOST:PORT/mcp --token TOKEN [--private] [--json OUT]

Summit must run with its MCP server on (Preferences > Developer, or
SUMMIT_MCP_PORT/SUMMIT_MCP_TOKEN); --private also needs private windows
allowed to MCP clients. The test runs inside Summit against its own server on
127.0.0.1 and localhost (summit:privacy-test); nothing leaves the machine.
Exit status: 0 when every protection the settings turn on held, 1 when one
did not (listed), 2 when the test could not run. Meant for lab scripts and
for a CI job that has a Summit running (there is none yet: CI builds only).
"""
import argparse, json, sys, urllib.request


def call(url, token, tool, arguments, timeout):
    headers = {"Content-Type": "application/json", "Accept": "application/json", "Authorization": "Bearer " + token}
    session = None
    def rpc(method, params, ident):
        nonlocal session
        body = {"jsonrpc": "2.0", "method": method, "params": params}
        if ident is not None: body["id"] = ident
        request_headers = dict(headers)
        if session: request_headers["Mcp-Session-Id"] = session
        request = urllib.request.Request(url, json.dumps(body).encode(), request_headers)
        with urllib.request.urlopen(request, timeout=timeout) as response:
            session = response.headers.get("Mcp-Session-Id") or session
            data = response.read().decode()
        return json.loads(data) if data.strip() else None
    rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "privacy-selftest", "version": "1"}}, 1)
    rpc("notifications/initialized", {}, None)
    answer = rpc("tools/call", {"name": tool, "arguments": arguments}, 2)
    if "error" in answer: raise RuntimeError(json.dumps(answer["error"]))
    result = answer["result"]
    text = "".join(part.get("text", "") for part in result.get("content", []))
    if result.get("isError"): raise RuntimeError(text)
    return result.get("structuredContent") or json.loads(text)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--url", required=True)
    parser.add_argument("--token", required=True)
    parser.add_argument("--private", action="store_true", help="run it in a new private window")
    parser.add_argument("--json", help="write the results here")
    options = parser.parse_args()
    try:
        results = call(options.url, options.token, "privacy_test", {"kind": "private" if options.private else "normal", "timeout": 90}, 120)
    except Exception as error:  # noqa: BLE001 - any failure to run is status 2
        print("privacy test could not run:", error, file=sys.stderr)
        return 2
    if options.json:
        with open(options.json, "w") as out: json.dump(results, out, indent=1)
    for check in results.get("checks", []):
        print(f"{check['status']:>10}  {check['name']}\n            {check['detail']}")
    for item in results.get("untested", []): print(f"  untested  {item}")
    if not results.get("finished"):
        print("the run did not finish", file=sys.stderr)
        return 2
    failures = results.get("failures", [])
    print("failures:", ", ".join(failures) if failures else "none")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
