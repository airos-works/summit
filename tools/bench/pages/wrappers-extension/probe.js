'use strict';
// The isolated world's half of tools/bench/pages/wrappers.html: the same
// work as the page's observer, timed here and left in an attribute.
(() => {
    const box = document.getElementById('wrappers-box');
    if (!box) return;
    const look = (records) => {
        let seen = 0;
        for (const record of records) {
            for (const node of record.addedNodes) {
                if (node.nodeType !== 1 || node.parentElement === null || node.localName === 'script') continue;
                seen += 1;
                if (node.firstElementChild === null) continue;
                for (const element of node.querySelectorAll('[id],[class]')) {
                    seen += 1;
                    element.getAttribute('class');
                }
            }
        }
        return seen;
    };
    new MutationObserver((records) => {
        if (box.dataset.world !== 'isolated') return;
        const start = performance.now();
        look(records);
        box.dataset.isolatedMs = String(performance.now() - start);
    }).observe(box, { childList: true, subtree: true });
    document.documentElement.dataset.wrappersProbe = '1';
})();
