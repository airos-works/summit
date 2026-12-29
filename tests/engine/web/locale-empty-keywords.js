// Bare Unicode keys and explicit "true" have the same empty preference.
// Literal "yes" is a true alias only for specific collation options.
for (const [key, property, method] of [
    ["ca", "calendar", "getCalendars"],
    ["co", "collation", "getCollations"],
    ["nu", "numberingSystem", "getNumberingSystems"],
    ["hc", "hourCycle", "getHourCycles"],
    ["fw", "firstDayOfWeek"],
    ["kf", "caseFirst"],
]) {
    for (const value of ["", "true", "yes", "yes-other"]) {
        const expected = value === "true" ? "" : value;
        const base = "en-u-" + key;
        const locale = new Intl.Locale((base + (value ? "-" + value : "")).toUpperCase());
        if (locale[property] !== expected || locale.toString() !== base + (expected ? "-" + expected : ""))
            throw new Error(key + " value " + value + " returned " + locale[property] + " in " + locale);
        if (method) {
            const items = locale[method]();
            if (items.length !== 1 || items[0] !== expected)
                throw new Error(method + " lost the preferred value for " + locale);
        }
    }
}
for (const [tag, expected] of [
    ["en-u-kb-yes-kc-yes-kh-yes-kk-yes-kn-yes", "en-u-kb-kc-kh-kk-kn"],
    ["en-u-z0-yes", undefined],
    ["en-u-attr-nu-fw-yes-kn-true-aa-yes", "en-u-attr-aa-yes-fw-yes-kn-nu"],
    ["en-u-ca-x-other", "en-u-ca-x-other"],
    ["en-x-a-u-ca-true", "en-x-a-u-ca-true"],
    ["en-a-foo-u-nu-yes-x-u-co-true", "en-a-foo-u-nu-yes-x-u-co-true"],
]) {
    if (expected === undefined) {
        try {
            new Intl.Locale(tag);
            throw new Error("Accepted invalid key in " + tag);
        } catch (error) {
            if (!(error instanceof RangeError))
                throw error;
        }
    } else if (Intl.getCanonicalLocales(tag)[0] !== expected || new Intl.Locale(tag).toString() !== expected)
        throw new Error(tag + " expected " + expected);
}
const explicit = new Intl.Locale("en-u-fw", { firstDayOfWeek: "YeS", numeric: true });
if (explicit.firstDayOfWeek !== "yes" || !explicit.numeric || explicit.toString() !== "en-u-fw-yes-kn"
    || explicit.maximize().minimize().toString() !== "en-u-fw-yes-kn")
    throw new Error("Lost option override " + explicit);
