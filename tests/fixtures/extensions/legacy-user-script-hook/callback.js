(async () => {
    const count = await runCallback(async value => ({count: value.count + 1}));
    document.documentElement.dataset.callbackResult = count;
})().catch(error => { document.documentElement.dataset.callbackResult = String(error); });
