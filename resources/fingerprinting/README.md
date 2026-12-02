# Known fingerprinting scripts

`script-sites.txt` is built into Summit (resource `fingerprinting-script-sites`)
and given to the engine with `BWebKitContext::SetFingerprintingScriptHosts`
(#323). On a page under fingerprinting protection, a script from one of these
sites, loaded as a third party, gets WebKit's script tracking privacy:
canvas read-back returns a fixed image of the page's site,
`speechSynthesis.getVoices()` is empty, and the screen, the processor count,
`document.referrer` and tracking query parameters are reduced for it.

What belongs here: services whose product is identifying browsers by their
fingerprint for advertising or analytics, by their script's own site.

What does not:

- Anti-fraud and bot defence (ThreatMetrix, iovation, DataDome, PerimeterX,
  Arkose, Sift, Kount, Forter, reCAPTCHA, hCaptcha, Cloudflare): banks, shops
  and sign-in pages use them, and a browser whose canvas they cannot read
  gets turned away or sent through extra checks. Fingerprinting protection's
  noise still applies to them, as to every script.
- Scripts served from the site's own domain or a shared CDN path (Summit can
  only match the script's site).

Not used, because of their licences: Disconnect's tracking protection list
(the "Fingerprinting" categories Firefox uses) and DuckDuckGo's Tracker Radar
are CC BY-NC-SA 4.0, which does not allow shipping them in Summit.
