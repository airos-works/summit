async function run() {
    document.title = "wait";
    const page = await runChecks();
    const worker = await chrome.runtime.sendMessage("run");
    const { content } = await chrome.storage.local.get("content");
    const wrong = [...page.wrong.map(x => "page: " + x), ...worker.wrong.map(x => "worker: " + x)];
    if (content)
        wrong.push("content script: reached 127.0.0.2");
    const text = `${wrong.length ? "WRONG " + wrong.join(", ") : "RIGHT"} (127.0.0.4 ${page.optional ? "granted" : "not granted"}, content script ${content === undefined ? "not run" : "run"})`;
    document.title = document.getElementById("result").textContent = text;
}

const optional = { origins: ["http://127.0.0.4/*"] };
document.getElementById("grant").onclick = () => chrome.permissions.request(optional).then(run);
document.getElementById("remove").onclick = () => chrome.permissions.remove(optional).then(run);
run();
