# make-certs.sh: a test CA, certificates for tls-ok.test, tls-revoked.test and tls-staple.test (must-staple),
# and OCSP responses (good, revoked) for run-servers.sh. Run it in the folder to fill.
set -e

openssl req -x509 -newkey rsa:2048 -nodes -keyout ca.key -out ca.pem -days 30 -subj "/CN=Summit TLS Test CA" -addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign,cRLSign" 2>/dev/null
mk() { # name extra-ext
  openssl req -newkey rsa:2048 -nodes -keyout $1.key -out $1.csr -subj "/CN=$2" 2>/dev/null
  printf "subjectAltName=DNS:%s,DNS:localhost,IP:192.168.1.219\nauthorityInfoAccess=OCSP;URI:http://127.0.0.1:9/\n%s\n" "$2" "$3" > $1.ext
  openssl x509 -req -in $1.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out $1.pem -days 30 -extfile $1.ext 2>/dev/null
}
mk good tls-ok.test ""
mk revoked tls-revoked.test ""
mk staple tls-staple.test "tlsfeature=status_request"
# OCSP responses (CA signs them directly)
touch index.txt
printf "V\t300101000000Z\t\t%s\tunknown\t/CN=tls-ok.test\n" $(openssl x509 -in good.pem -noout -serial | cut -d= -f2) >> index.txt
printf "R\t300101000000Z\t251201000000Z\t%s\tunknown\t/CN=tls-revoked.test\n" $(openssl x509 -in revoked.pem -noout -serial | cut -d= -f2) >> index.txt
printf "V\t300101000000Z\t\t%s\tunknown\t/CN=tls-staple.test\n" $(openssl x509 -in staple.pem -noout -serial | cut -d= -f2) >> index.txt
for c in good revoked staple; do
  openssl ocsp -issuer ca.pem -cert $c.pem -reqout $c.req -no_nonce 2>/dev/null
  openssl ocsp -index index.txt -rsigner ca.pem -rkey ca.key -CA ca.pem -reqin $c.req -respout $c.ocsp -ndays 7 2>/dev/null
  openssl ocsp -respin $c.ocsp -CAfile ca.pem -issuer ca.pem -cert $c.pem 2>&1 | head -2
done
