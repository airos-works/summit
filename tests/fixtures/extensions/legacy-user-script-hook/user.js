(async () => {
    const value = details();
    const next = await later();
    document.documentElement.dataset.fixtureLabel =
        [describeFixture('page'), value.number, value.from, next.number,
         typeof globalThis.browser?.storage, typeof globalThis.prepared].join('/');
})().catch(error => { document.documentElement.dataset.fixtureLabel = String(error); });
