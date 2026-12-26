# HTTPS-Only error pages on air/OS (#1017)

Use a fresh test profile with HTTPS-Only enabled. Map `other.test` to a test
server in the guest's hosts file. Serve plain HTTP on port 18878 and leave
18885 closed. The hostname matters because Summit exempts local IP addresses.

Type each address into the browser. After the failure, check the scheme in
the focused address field, the error and whether the page offers HTTP.

| Address | Scheme | Error | Offers HTTP |
| --- | --- | --- | --- |
| `https://other.test:18885/` | https | Connection failed | No |
| `https://other.test:18878/` | https | Secure connection failed | No |
| `https://badonly.invalid/` | https | Host not found | No |
| `http://other.test:18885/` | http | HTTPS unavailable | Yes |
| `http://other.test:18878/` | http | HTTPS unavailable | Yes |
