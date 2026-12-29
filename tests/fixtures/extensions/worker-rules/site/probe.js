async function probe(tracker) {
    const checks = ["control", "worker-only", "page-only"];
    if (tracker)
        checks.push("tracker");
    return Promise.all(checks.map(async name => {
        try {
            const url = name === "tracker" ? "http://ad.doubleclick.net:18762/probe.js" : "/probe.js?" + name;
            const response = await fetch(url, { cache: "no-store", mode: "no-cors" });
            if (name === "tracker")
                return response.type === "opaque" ? "loaded" : "blocked";
            return response.ok && (await response.text()).includes("function probe") ? "loaded" : "blocked";
        } catch {
            return "blocked";
        }
    }));
}
