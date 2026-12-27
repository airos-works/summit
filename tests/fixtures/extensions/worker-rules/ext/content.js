const action = location.port === "18762" ? new URL(location.href).searchParams.get("action") : null;
if (document.getElementById("reply"))
    chrome.runtime.sendMessage(action || "ping").then(
        result => document.getElementById("reply").textContent = result,
        error => document.getElementById("reply").textContent = String(error));
