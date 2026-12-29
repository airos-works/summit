// What the extension's own worker and pages may reach on this computer. 127.0.0.2 is granted, 127.0.0.3 is not,
// 127.0.0.4 only after the button. A server's CORS headers do not stand in for the grant. (127.0.0.5, the content
// script's page, counts as granted: its match is one.)
const checks = {
    granted: ["http://127.0.0.2:8095/plain", true],
    grantedPost: ["http://127.0.0.2:8095/plain", true, { method: "POST", body: "x" }],
    notGranted: ["http://127.0.0.3:8095/plain", false],
    notGrantedCORS: ["http://127.0.0.3:8095/cors", false],
    optional: ["http://127.0.0.4:8095/plain", null],
};

async function runChecks() {
    const optional = await chrome.permissions.contains({ origins: ["http://127.0.0.4/*"] });
    const wrong = [];
    for (const [name, [url, expected, init]] of Object.entries(checks)) {
        let reached = false;
        try {
            reached = (await fetch(url, init)).status == 200;
        } catch { }
        if (reached != (expected ?? optional))
            wrong.push(`${name} ${reached ? "reached" : "refused"}`);
    }
    return { optional, wrong };
}
