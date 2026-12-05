# servers.py DIR BASEPORT: TLS test servers on BASEPORT+0..6 (run-servers.sh starts them; Python 3.12).
import http.server, ssl, sys, threading, os
D, B = sys.argv[1], int(sys.argv[2])
class H(http.server.SimpleHTTPRequestHandler):
    def log_message(self, f, *a): sys.stderr.write("%d %s\n" % (self.server.server_address[1], f % a)); sys.stderr.flush()
    def do_GET(self):
        body = ("<title>ok %d</title><h1>ok port %d</h1>" % (self.server.server_address[1], self.server.server_address[1])).encode()
        self.send_response(200); self.send_header("Content-Type", "text/html"); self.send_header("Content-Length", str(len(body)))
        if self.server.server_address[1] == B + 6: self.send_header("Strict-Transport-Security", "max-age=600")
        self.end_headers(); self.wfile.write(body)
def serve(port, ctx=None):
    s = http.server.ThreadingHTTPServer(("0.0.0.0", port), H)
    if ctx: s.socket = ctx.wrap_socket(s.socket, server_side=True)
    threading.Thread(target=s.serve_forever, daemon=True).start()
def ctx(cert, ciphers=None, maxv=None, minv=None):
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(os.path.join(D, cert + ".pem"), os.path.join(D, cert + ".key"))
    if ciphers: c.set_ciphers(ciphers)
    if maxv: c.maximum_version = maxv
    if minv: c.minimum_version = minv
    return c
serve(B + 0, ctx("good"))                                   # self-signed-CA cert: warning, Continue
serve(B + 1)                                                # plain http
serve(B + 2, ctx("good", "AES128-GCM-SHA256:AES256-GCM-SHA384:AES128-SHA:@SECLEVEL=0", ssl.TLSVersion.TLSv1_2))  # RSA key exchange only
serve(B + 3, ctx("good", "ECDHE-RSA-AES128-SHA:@SECLEVEL=0", ssl.TLSVersion.TLSv1_2))  # CBC-SHA1 only
serve(B + 4, ctx("good", "DEFAULT:@SECLEVEL=0", ssl.TLSVersion.TLSv1_1, ssl.TLSVersion.TLSv1))  # TLS 1.1 at most
serve(B + 5, ctx("good", "ECDHE-RSA-AES128-GCM-SHA256", ssl.TLSVersion.TLSv1_2))  # control: ECDHE GCM over 1.2
serve(B + 6, ctx("good"))                                   # sends Strict-Transport-Security
threading.Event().wait()
