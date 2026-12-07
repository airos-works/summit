// On install, record the result in the fragment of this fixture's result tab.
const api = globalThis.browser ?? globalThis.chrome;

api.runtime.onInstalled.addListener(async () => {
    const result = {};
    const created = [];
    try {
        for (const option of ["omitted", "false", "true"]) {
            const args = { type: "popup", url: "about:blank" };
            if (option !== "omitted")
                args.setSelfAsOpener = option === "true";
            try {
                const win = await api.windows.create(args);
                created.push(win.id);
                result[option] = "opened";
            } catch (error) {
                result[option] = error.message;
            }
        }
    } finally {
        for (const id of created) {
            try { await api.windows.remove(id); } catch { }
        }
        await api.tabs.create({ url: api.runtime.getURL("result.html") + "#" + encodeURIComponent(JSON.stringify(result)) });
    }
});
