importScripts("probe.js");
self.onmessage = event => event.waitUntil(probe(event.data).then(result => event.ports[0].postMessage(result)));
