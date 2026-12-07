// Run checkWindowThemes() from the background page with a browser window open.
async function checkWindowThemes() {
    const first = (await browser.windows.getLastFocused()).id;
    const second = (await browser.windows.create({ type: "popup", url: "about:blank" })).id;
    const baseline = (await browser.theme.getCurrent(first)).colors;
    const global = { images: { theme_frame: "images/frame + check.png" }, colors: { toolbar: "#146878", frame: "#126049" } };
    const local = { colors: { toolbar: "#b85e28", frame: "#81436c" } };
    const events = [];
    const changed = info => events.push({ id: info.windowId, toolbar: info.theme.colors?.toolbar });
    const toolbar = async id => (await browser.theme.getCurrent(id)).colors?.toolbar;
    function check(ok, message) { if (!ok) throw Error(message); }

    browser.theme.onUpdated.addListener(changed);
    try {
        await browser.theme.update(global);
        await browser.theme.update(second, local);
        check(await toolbar(second) === local.colors.toolbar, "target window lost its theme");
        check(await toolbar(first) === global.colors.toolbar, "another window changed");
        const focused = (await browser.windows.getLastFocused()).id;
        check(await toolbar() === await toolbar(focused), "getCurrent() missed the last focused window");
        await browser.theme.reset(second);
        check(await toolbar(second) === global.colors.toolbar, "window reset lost the global theme");
        await browser.theme.update(second, local);
        await browser.theme.update(global);
        check(await toolbar(second) === global.colors.toolbar, "global update left a window override");
        let rejected = false;
        try { await browser.theme.update(Number.MAX_SAFE_INTEGER - 1, local); } catch { rejected = true; }
        check(rejected, "update accepted an unknown window");
        check(events.some(e => e.id === second && e.toolbar === local.colors.toolbar), "missing scoped update");
        check(events.some(e => e.id === undefined && e.toolbar === global.colors.toolbar), "missing global update");
        await browser.theme.reset();
        check(await toolbar(first) === baseline?.toolbar, "reset lost the system theme");
        return "passed";
    } finally {
        browser.theme.onUpdated.removeListener(changed);
        await browser.theme.reset();
        try { await browser.windows.remove(second); } catch { }
    }
}
