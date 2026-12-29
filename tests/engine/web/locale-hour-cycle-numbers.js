// Numbering system availability must not determine the hour cycle.
for (const [tag, reference] of [
    ["en-u-nu-abc", "en"],
    ["de-u-nu-abc", "de"],
    ["en-u-nu-abc-sd-gbeng", "en-GB"],
    ["en-US-u-nu-abc-rg-gbzzzz", "en-GB"],
    ["en-GB-u-hc-h11-nu-abc", "en-GB-u-hc-h11"],
]) {
    const locale = new Intl.Locale(tag);
    const before = locale.toString();
    const expected = new Intl.Locale(reference).getHourCycles().join();
    if (locale.getHourCycles().join() !== expected || locale.numberingSystem !== "abc"
        || locale.toString() !== before)
        throw new Error("Numbering system changed hour cycles for " + tag);
}
if (new Intl.Locale("en", { numberingSystem: "abc" }).getHourCycles().join()
    !== new Intl.Locale("en").getHourCycles().join())
    throw new Error("Unexpected hour cycles for numberingSystem option");
