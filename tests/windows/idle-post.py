"""HTTP/2 regression fixture for #1241. Requires Python h2.

Run with a test certificate and key and visit https://localhost:18941/
in a test profile that trusts that certificate. Expect eight POSTs, each
received exactly once on a different connection from the preceding GET.
The server closes the idle TLS socket without sending HTTP/2 GOAWAY.
"""
import argparse
import itertools
import socketserver
import ssl

from h2.config import H2Configuration
from h2.connection import H2Connection
from h2.events import DataReceived, RequestReceived, StreamEnded

PAGE = b"""<!doctype html><title>Idle POST</title><pre id="log"></pre>
<script>
(async () => {
    let passed = 0;
    for (let n = 1; n <= 8; n++) {
        const url = "/attempt/" + n;
        try {
            await (await fetch(url)).text();
            await new Promise(resolve => setTimeout(resolve, 2100 + 100 * (n % 4)));
            const answer = await fetch(url, {method: "POST", body: "item=" + n});
            if (await answer.text() !== "item=" + n) throw Error("wrong response body");
            passed++;
            log.textContent += n + " received\\n";
        } catch (e) {
            log.textContent += n + " " + e + "\\n";
        }
        document.title = "Idle POST " + passed + "/" + n;
    }
})();
</script>"""


class Handler(socketserver.BaseRequestHandler):
    connections = itertools.count(1)

    def handle(self):
        number = next(self.connections)
        self.request.settimeout(5)
        with tls.wrap_socket(self.request, server_side=True) as conn:
            if conn.selected_alpn_protocol() != "h2":
                return
            h2 = H2Connection(config=H2Configuration(client_side=False, header_encoding="utf-8"))
            h2.initiate_connection()
            conn.sendall(h2.data_to_send())
            requests = {}
            conn.settimeout(2)
            try:
                while data := conn.recv(65536):
                    for event in h2.receive_data(data):
                        stream = event.stream_id if hasattr(event, "stream_id") else None
                        if isinstance(event, RequestReceived):
                            requests[stream] = dict(event.headers), bytearray()
                        elif isinstance(event, DataReceived):
                            requests[stream][1].extend(event.data)
                            h2.acknowledge_received_data(event.flow_controlled_length, stream)
                        elif isinstance(event, StreamEnded):
                            headers, body = requests.pop(stream)
                            path = headers[":path"]
                            print(number, headers[":method"], path, bytes(body), flush=True)
                            h2.send_headers(stream, [(":status", "200"), ("content-type", "text/html"),
                                                     ("cache-control", "no-store")])
                            h2.send_data(stream, PAGE if path == "/" else bytes(body) or b"ok", end_stream=True)
                    conn.sendall(h2.data_to_send())
            except TimeoutError:
                # Send TLS close_notify, then close without waiting for a
                # response. A bare TCP reset follows a different curl path.
                conn.setblocking(False)
                try:
                    conn.unwrap().close()
                except ssl.SSLWantReadError:
                    pass
                print(number, "idle close", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("certificate")
    parser.add_argument("key")
    parser.add_argument("--port", default=18941, type=int)
    args = parser.parse_args()
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(args.certificate, args.key)
    tls.set_alpn_protocols(["h2"])
    with socketserver.ThreadingTCPServer(("127.0.0.1", args.port), Handler) as server:
        server.serve_forever()
