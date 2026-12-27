importScripts("probe.js");
self.onconnect = event => {
    const port = event.ports[0];
    port.onmessage = message => probe(message.data).then(result => port.postMessage(result));
};
