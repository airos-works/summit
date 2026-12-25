// Run in a Summit WebView or with Summit's jsc.
for (const [name, key] of [
    ["calendar", "ca"],
    ["collation", "co"],
    ["firstDayOfWeek", "fw"],
    ["numberingSystem", "nu"],
]) {
    for (const [value, expected] of [["UnKnOwN", "unknown"], ["TRUE", ""], ["MiXeD-CaSe", "mixed-case"]]) {
        const locale = new Intl.Locale("en-u-" + key + "-old", { [name]: value });
        const tag = "en-u-" + key + (expected ? "-" + expected : "");
        if (locale[name] !== expected || locale.toString() !== tag)
            throw new Error(name + " returned " + locale[name] + " for " + locale.toString());
    }
}
for (const [key, value] of [["hourCycle", "H12"], ["caseFirst", "UPPER"]]) {
    try {
        new Intl.Locale("en", { [key]: value });
        throw new Error("Unexpectedly accepted " + key);
    } catch (error) {
        if (!(error instanceof RangeError))
            throw error;
    }
}
