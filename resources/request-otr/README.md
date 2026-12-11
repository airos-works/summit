# Request-OTR sites (#345)

`request-otr.json` is Brave's list of sites to offer an off-the-record visit
for, from
[brave/adblock-lists](https://github.com/brave/adblock-lists/tree/master/brave-lists)
(commit 34ac06c, 10 Dec 2026), under the Mozilla Public License 2.0
(https://mozilla.org/MPL/2.0/); it is unchanged. Summit reads the host of each
`include` pattern (`core/RequestOtr.h`): a main-frame navigation to the host or
one of its subdomains asks first, before its request is made, whether to visit
the site off the record. A site can ask by itself with the response header
`Request-OTR: 1` (see `docs/off-the-record.md`).

A file `request-otr.json` in the profile folder, in the same format, adds
sites to the list (for testing, or sites of one's own); it is read at start.
Patterns whose host has no dot (`localhost`) are skipped.
