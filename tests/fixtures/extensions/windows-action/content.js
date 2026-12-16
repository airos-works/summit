const version = chrome.runtime.getManifest().version;
let platform = '';
function updateTitle() {
    const mode = document.documentElement.dataset.readingLight;
    if (mode) document.title = ['Reading light', version, mode, platform].join(' ').trim();
}
function applyLight(warm) {
    const mode = warm ? 'warm' : 'cool';
    document.documentElement.dataset.readingLight = mode;
    document.getElementById('state').textContent = warm ? 'Warm light' : 'Cool light';
    updateTitle();
}
chrome.storage.onChanged.addListener((changes, area) => {
    if (area === 'local' && changes.warm) applyLight(changes.warm.newValue);
});
chrome.storage.local.get('warm').then(({ warm }) => applyLight(warm));
chrome.runtime.sendMessage('reading-light-check').then(result => {
    platform = result || 'no worker reply';
    updateTitle();
});
