chrome.extension.sendRequest({request: 1}, response => {
    document.documentElement.dataset.request = JSON.stringify(response);
});
