# Link privacy rules (#324, #326)

`query-filter.json`, `clean-urls.json` and `debounce.json` are Brave's lists from
[brave/adblock-lists](https://github.com/brave/adblock-lists/tree/master/brave-lists)
(commit a28ed4807b1f, 3 Dec 2026), under the Mozilla Public License 2.0
(https://mozilla.org/MPL/2.0/); they are unchanged. Summit updates them with its
filter lists from the same place (`src/ui/LinkPrivacyService.cpp`).
`summit-query-filter.json` holds Summit's own additions in the same format
(Brave's `mkt_tok` condition: kept on unsubscribe links).

- `query-filter.json` + `summit-query-filter.json`: removed from navigations to
  another site (Preferences › Privacy › Remove tracking parameters from links).
- `clean-urls.json`: also removed by Copy Clean Link.
- `debounce.json`: tracking redirectors skipped (Skip tracking redirects); the
  rules with `"pref": "brave.de_amp.enabled"` are the AMP ones.
