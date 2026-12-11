# Certificate Transparency log list (#408)

`logs.cnf` lists the Certificate Transparency logs of Chrome's log list
(`https://www.gstatic.com/ct/log_list/v3/log_list.json`, the list
Chrome enforces CT with): each log's key, operator and state (qualified,
usable, read-only or retired, and since when), and the list's date. Pending
and rejected logs are left out. `tools/ct-log-list.py` rebuilds it;
`.github/workflows/ct-log-list.yml` runs that every Monday and commits a
changed list, so each build ships a recent one. Summit never fetches the list
itself.

The network process checks the SCTs of every new TLS session against it
(`CurlCertificateTransparencyHaiku` in the engine; docs/link-and-network-privacy.md).
A build whose list is more than 70 days old keeps checking and logging but
stops refusing certificates, as Chrome does, so an old build never breaks the
web.
