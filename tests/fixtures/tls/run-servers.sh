#!/bin/sh
# run-servers.sh [DIR] [BASEPORT]: TLS test servers (#418, #408, #407) from the files make-certs.sh writes in DIR.
#   BASE+0 a certificate of the test CA          BASE+4 TLS 1.1 at most (refused)
#   BASE+1 plain http                            BASE+5 ECDHE-RSA AES-GCM over TLS 1.2 (loads)
#   BASE+2 RSA key exchange only (refused)       BASE+6 sends Strict-Transport-Security
#   BASE+3 ECDHE CBC-SHA1 only (refused)         BASE+7 staples a good OCSP response (loads)
#   BASE+8 staples "revoked" (refused)           BASE+9 must-staple certificate, no staple (refused)
# Hosts: tls-ok.test, tls-revoked.test, tls-staple.test (point them at the machine); trust ca.pem
# (WEBKIT_TLS_CAFILE_PEM: system roots + ca.pem) for all but the warning test. Python 3.12 and openssl.
D=${1:-$(dirname "$0")}; B=${2:-8915}
cd "$D" || exit 1
python3.12 servers.py "$D" "$B" > servers.log 2>&1 &
W="-www -quiet"
openssl s_server -accept 0.0.0.0:$((B + 7)) -cert good.pem -key good.key -status_file good.ocsp $W > s7.log 2>&1 &
openssl s_server -accept 0.0.0.0:$((B + 8)) -cert revoked.pem -key revoked.key -status_file revoked.ocsp $W > s8.log 2>&1 &
openssl s_server -accept 0.0.0.0:$((B + 9)) -cert staple.pem -key staple.key $W > s9.log 2>&1 &
echo started
