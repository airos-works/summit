#!/usr/bin/env python3
"""Run Summit's privacy self-test (#473) through its MCP server and fail on a leak.

  privacy-selftest.py --url http://HOST:PORT/mcp --token TOKEN [--private] [--json OUT] [--require-all]

Summit must run with its MCP server on (Preferences > Developer, or
SUMMIT_MCP_PORT/SUMMIT_MCP_TOKEN); --private also needs private windows
allowed to MCP clients. The test runs inside Summit against its own server on
127.0.0.1 and localhost (summit:privacy-test); nothing leaves the machine.
Exit status: 0 when every protection the settings turn on held, 1 when one
did not (listed), 2 when the test could not run, 3 when the first request got
no answer because its new connection was closed (nothing was started then, and
the caller may know whose fault it was). The stock Haiku VM uses
--require-all to also reject a missing, disabled or untested protection.
"""
import argparse, http.client, json, sys, urllib.error, urllib.parse


REQUIRED = frozenset({
    "gpc", "link-parameters", "referrer", "third-party-cookies",
    "storage-partitioning", "cache-partitioning", "fingerprint-canvas",
    "fingerprint-audio", "fingerprint-webgl", "fingerprint-fonts",
    "fingerprint-cores", "webrtc",
})


def verify(results, private, require_all):
    if results.get("finished") is not True or not isinstance(results.get("failures"), list):
        raise ValueError("the run did not return a complete result")
    failures = set(results["failures"])
    seen = set()
    for check in results["checks"]:
        name = check["id"]
        if name in seen:
            raise ValueError("duplicate check " + name)
        seen.add(name)
        if check["status"] == "exposed":
            failures.add(name)
        if require_all and (name in REQUIRED or check.get("expected")):
            if check.get("expected") is not True or check["status"] != "protected":
                failures.add(name)
    if require_all:
        if results.get("settings", {}).get("private") is not private:
            raise ValueError("the test ran in the wrong window kind")
        if REQUIRED - seen:
            raise ValueError("missing checks: " + ", ".join(sorted(REQUIRED - seen)))
    return sorted(failures)


class NotTaken(ConnectionError):
    """The first request on a new connection got no answer."""


def call(url, token, tool, arguments, timeout):
    # One connection for the whole call. Nothing is sent twice: a request that
    # gets no answer may have been carried out.
    address = urllib.parse.urlsplit(url)
    kind = http.client.HTTPSConnection if address.scheme == "https" else http.client.HTTPConnection
    connection = kind(address.hostname, address.port, timeout=timeout)
    try:
        return converse(connection, url, address.path or "/", token, tool, arguments)
    finally:
        connection.close()


def converse(connection, url, path, token, tool, arguments):
    headers = {"Content-Type": "application/json", "Accept": "application/json", "Authorization": "Bearer " + token}
    session = None
    def rpc(method, params, ident):
        nonlocal session
        body = {"jsonrpc": "2.0", "method": method, "params": params}
        if ident is not None: body["id"] = ident
        request_headers = dict(headers)
        if session: request_headers["Mcp-Session-Id"] = session
        try:
            connection.request("POST", path, json.dumps(body).encode(), request_headers)
            response = connection.getresponse()
        except (ConnectionResetError, BrokenPipeError) as error:
            if method == "initialize": raise NotTaken(str(error)) from error
            raise
        data = response.read().decode()
        if response.status >= 400:
            raise urllib.error.HTTPError(url, response.status, response.reason, response.headers, None)
        session = response.headers.get("Mcp-Session-Id") or session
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
    parser.add_argument("--token", required=True, help="MCP token, or - to read it from standard input")
    parser.add_argument("--private", action="store_true", help="run it in a new private window")
    parser.add_argument("--require-all", action="store_true", help="require all default protections in the requested window")
    parser.add_argument("--json", help="write the results here")
    options = parser.parse_args()
    try:
        token = sys.stdin.readline().strip() if options.token == "-" else options.token
        if not token:
            raise ValueError("no MCP token")
        results = call(options.url, token, "privacy_test", {"kind": "private" if options.private else "normal", "timeout": 90}, 120)
        failures = verify(results, options.private, options.require_all)
    except NotTaken as error:
        print("the first request got no answer:", error, file=sys.stderr)
        return 3
    except Exception as error:  # noqa: BLE001 - any failure to run is status 2
        print("privacy test could not run:", error, file=sys.stderr)
        return 2
    if options.json:
        with open(options.json, "w") as out: json.dump(results, out, indent=1)
    for check in results.get("checks", []):
        print(f"{check['status']:>10}  {check['name']}\n            {check['detail']}")
    for item in results.get("untested", []): print(f"  untested  {item}")
    print("failures:", ", ".join(failures) if failures else "none")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
