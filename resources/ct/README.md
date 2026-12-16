# Summit certificate policy (#408)

`logs.cnf` contains [Chrome's Certificate Transparency logs](https://www.gstatic.com/ct/log_list/v3/log_list.json).
Each entry identifies the operator, key, state and the time the log entered
that state. Pending and rejected logs are omitted. The section
`summit_public_roots` lists the SHA-256 fingerprints of Summit's public
TLS roots. The engine checks SCTs on new connections to public sites.
After 70 days without a fresh log list it keeps checking and logging SCTs
but stops enforcing CT. Root trust and revocation checks stay in effect.

`roots.pem` comes from [Mozilla NSS certdata](https://raw.githubusercontent.com/mozilla-firefox/firefox/release/security/nss/lib/ckfw/builtins/certdata.txt),
under the [Mozilla Public License 2.0](https://mozilla.org/MPL/2.0/).
`tools/nss_roots.py` matches each certificate with its trust record by
the NSS fingerprint, issuer and serial. It exports only trusted TLS server
delegators. The comments beginning with `# Summit-Distrust-After` pair
a root's DER SHA-256 with its last permitted issuance time in UTC. The
network process compares that time to the leaf certificate's `notBefore`.

The weekly workflow runs `python3 -B tools/ct-log-list.py` and commits
changes to both files. air/OS, Linux and Android ship them with the
browser. Android also checks the enabled system authorities and adds
user-installed ones only when requested. A separate
[signed update](../../docs/updates.md#signed-runtime-lists-526) distributes
revocations without sending site addresses.

Run `python3 -B tools/test_nss_roots.py` to verify the packaged files and
the extraction rules. For a local fixture, pass `--out` and `--roots-out`
with paths outside the repository. Test-only inputs include `--extra-root`
and `--list-time`.
