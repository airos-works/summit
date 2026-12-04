// runtime.onInstalled as it came (the reason follows the package's browser, #360).
window.installed = [];
browser.runtime.onInstalled.addListener(details => installed.push(details));
window.settle = promise => promise.then(value => ({ value }), error => ({ error: String(error.message || error) }));
// A small PNG and JPEG for clipboard.setImageData (made with a canvas).
window.image = async type => {
    const canvas = new OffscreenCanvas(4, 3);
    const context = canvas.getContext('2d');
    context.fillStyle = '#c03080';
    context.fillRect(0, 0, 4, 3);
    return (await canvas.convertToBlob({ type: 'image/' + type })).arrayBuffer();
};
