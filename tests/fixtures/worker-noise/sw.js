// Fingerprinting noise probe (Summit #538): the same drawing and measureText in every kind of context.
self.probeRun = async () => {
  const r = {};
  const c = new OffscreenCanvas(120, 30);
  const x = c.getContext('2d');
  x.font = '14px sans-serif';
  r.mt = x.measureText('mmmmmmmmmmlli').width;
  x.fillStyle = '#f60'; x.fillRect(0, 0, 60, 20);
  x.fillStyle = '#069'; x.fillText('CreepJS probe', 2, 15);
  const g = x.createLinearGradient(0, 0, 120, 0); g.addColorStop(0, 'red'); g.addColorStop(1, 'blue');
  x.fillStyle = g; x.fillRect(0, 20, 120, 10);
  const d = x.getImageData(0, 0, 120, 30).data;
  let h = 0; for (let i = 0; i < d.length; i++) h = (h * 31 + d[i]) >>> 0;
  r.canvas = h;
  return r;
};
const started = Date.now() + '-' + Math.random().toString(36).slice(2, 8);
self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', e => { self.fetches = (self.fetches || 0) + 1; });
self.addEventListener('message', async e => {
  const r = await probeRun();
  r.started = started; r.fetches = self.fetches || 0;
  e.ports[0].postMessage(r);
});
