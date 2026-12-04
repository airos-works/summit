# webNavigation #375 fixture

MV2, persistent background, `webNavigation` only (no host permissions).
`firefox/` is the same extension as a Firefox package (gecko id): its
`onErrorOccurred.error` is Firefox's "Error code N" instead of `net::ERR_*`.
Serve `site/` with `python3 server.py 8903` (slow.js delays DOMContentLoaded).
Events are in the background's `self.events`; `checkFrames()` fills
`self.frameChecks` (getAllFrames + getFrame({documentId})).
