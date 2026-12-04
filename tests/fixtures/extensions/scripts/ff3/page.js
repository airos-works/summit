window.addEventListener('load', () => {
    document.title = ['isolated=' + self.crossOriginIsolated, 'sab=' + typeof SharedArrayBuffer, 'eval=' + (() => { try { return eval('1'); } catch (e) { return 'blocked'; } })()].join(' ');
});
