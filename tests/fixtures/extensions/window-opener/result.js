const api = globalThis.browser ?? globalThis.chrome;

async function checkDocument(option) {
    const token = crypto.randomUUID();
    window.testOpenerToken = token;
    let onMessage;
    let timer;
    const reply = new Promise(resolve => {
        onMessage = message => {
            if (message.token === token)
                resolve(message.opener);
        };
        api.runtime.onMessage.addListener(onMessage);
        timer = setTimeout(() => resolve("timed out"), 15000);
    });
    let win;
    try {
        const args = { type: "popup", url: api.runtime.getURL("child.html") + "#" + token };
        if (option !== undefined)
            args.setSelfAsOpener = option;
        win = await api.windows.create(args);
        const opener = await reply;
        return opener === token ? "caller" : opener;
    } catch (error) {
        return error.message;
    } finally {
        clearTimeout(timer);
        api.runtime.onMessage.removeListener(onMessage);
        if (win) {
            try { await api.windows.remove(win.id); } catch { }
        }
    }
}

async function run() {
    if (window !== window.top) {
        parent.postMessage({ frameOpener: await checkDocument(true) }, location.origin);
        return;
    }
    const worker = JSON.parse(decodeURIComponent(location.hash.slice(1)));
    const documentOpener = {};
    for (const option of [undefined, false, true])
        documentOpener[option === undefined ? "omitted" : option] = await checkDocument(option);
    const frame = document.createElement("iframe");
    const nested = new Promise(resolve => {
        function onMessage(event) {
            if (event.origin === location.origin && event.source === frame.contentWindow) {
                clearTimeout(timer);
                window.removeEventListener("message", onMessage);
                resolve(event.data.frameOpener);
            }
        }
        window.addEventListener("message", onMessage);
        const timer = setTimeout(() => {
            window.removeEventListener("message", onMessage);
            resolve("timed out");
        }, 20000);
    });
    frame.src = "result.html?frame";
    document.body.append(frame);
    documentOpener.frame = await nested;
    frame.remove();
    const results = { worker, documentOpener };
    document.querySelector("pre").textContent = JSON.stringify(results, null, 2);
    const passed = worker.omitted === "opened" && worker.false === "opened" && worker.true?.includes("setSelfAsOpener")
        && documentOpener.omitted === null && documentOpener.false === null && documentOpener.true === "caller" && documentOpener.frame === "caller";
    document.title = passed ? "Window opener checks passed" : "Window opener checks failed";
}

run();
