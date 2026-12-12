# Certificate Transparency log list (#408)

`logs.cnf` lists the Certificate Transparency logs of Chrome's log list
(`https://www.gstatic.com/ct/log_list/v3/log_list.json`, the list
Chrome enforces CT with): each log's key, operator and state (qualified,
usable, read-only or retired, and since when), and the list's date. Pending
and rejected logs are left out. Its `summit_public_roots` section names the
public roots (SHA-256 of each root's DER) from Mozilla's list as curl
publishes it (`https://curl.se/ca/cacert.pem`): Linux and Android check only
chains to them, so a root the system or the person added (a company's, a
router's) is left alone; air/OS takes its system bundle as the public roots.
`tools/ct-log-list.py` rebuilds it; `.github/workflows/ct-log-list.yml` runs
that every Monday and commits a changed list, so each build ships a recent
one. Summit never fetches the list itself.

The network process checks the SCTs of every new TLS session against it
(`SummitCertificateTransparency` in the engine, with
`CurlCertificateTransparencyHaiku` on air/OS and `SoupNetworkSession` on Linux
and Android; docs/link-and-network-privacy.md).
A build whose list is more than 70 days old keeps checking and logging but
stops refusing certificates, as Chrome does, so an old build never breaks the
web.
