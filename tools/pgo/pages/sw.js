// The training pages' service worker (app.html registers it for /pages/sw/):
// it makes the page under its scope itself, and that page's data requests go
// through it and its cache.
self.addEventListener("install", (event) => event.waitUntil(self.skipWaiting()));
self.addEventListener("activate", (event) => event.waitUntil(self.clients.claim()));
self.addEventListener("fetch", (event) => {
    const url = new URL(event.request.url);
    if (url.pathname.endsWith("/sw/frame.html")) {
        event.respondWith(new Response(`<!DOCTYPE html><meta charset="utf-8"><title>Offline</title><script>
            (async () => {
                let records = 0;
                for (let i = 0; i < 3; i++)
                    records += (await (await fetch("/__pgo/data.json?n=300")).json()).length;
                parent.postMessage({ pgoFrame: true, records }, "*");
            })();
            </script>`, { headers: { "Content-Type": "text/html; charset=utf-8" } }));
        return;
    }
    if (url.pathname == "/__pgo/data.json") {
        event.respondWith(caches.open("pgo").then(async (cache) => {
            const cached = await cache.match(event.request);
            if (cached)
                return cached;
            const response = await fetch(event.request);
            await cache.put(event.request, response.clone());
            return response;
        }));
    }
});
