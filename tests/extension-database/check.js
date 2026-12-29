const store = chrome.storage.local;
const rules = chrome.declarativeNetRequest;
const output = document.querySelector("pre");
async function check(seed) {
    try {
        if (seed) {
            await store.set({marker: "kept"});
            await rules.updateDynamicRules({
                removeRuleIds: [2],
                addRules: [{id: 2, action: {type: "block"},
                    condition: {urlFilter: "/blocked-from-database.js|", resourceTypes: ["script"]}}]
            });
        }
        const [data, dynamic] = await Promise.all([store.get("marker"), rules.getDynamicRules()]);
        output.textContent = JSON.stringify({marker: data.marker, dynamic: dynamic.map(rule => rule.id)});
    } catch (error) {
        output.textContent = String(error);
    }
}
document.querySelector("button").onclick = () => check(true);
check(false);
