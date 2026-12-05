# HSTS preload list (#407)

`preload.bin` holds the hosts of Chromium's HSTS preload list
(`net/http/transport_security_state_static.json`, BSD licence, the list
Chrome, Firefox, Safari and Edge ship) that must only be loaded over HTTPS,
hashed: see `tools/hsts-preload.py`, which rebuilds it. Summit never loads
these hosts (or, where the list says so, their subdomains) over http and
offers no way past a certificate error on them.
