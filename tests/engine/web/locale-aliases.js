// Canonicalize the initial tag, then apply overrides and canonicalize again.
for (const [tag, options, expected] of [
    ["sh", {}, "sr-Latn"],
    ["sh-Cyrl", {}, "sr-Cyrl"],
    ["cnr-BA", {}, "sr-BA"],
    ["en", { region: "554" }, "en-NZ"],
    ["en-001", {}, "en-001"],
    ["hy-SU", {}, "hy-AM"],
    ["und-Armn-SU", { language: "ru" }, "ru-Armn-AM"],
    ["cel-gaulish-u-nu-latn-x-local", {}, "xtg-u-nu-latn-x-local"],
    ["cel-gaulish", { language: "fr" }, "fr"],
]) {
    const locale = new Intl.Locale(tag, options);
    if (locale.toString() !== expected || locale.baseName !== expected.split("-u-")[0])
        throw new Error(tag + " became " + locale.toString() + ", expected " + expected);
    if (Object.keys(options).length === 0 && Intl.getCanonicalLocales(tag)[0] !== expected)
        throw new Error("Different canonical form for " + tag);
}
if (Intl.getCanonicalLocales(["sh", "sr-Latn"]).length !== 1)
    throw new Error("Failed to drop a locale alias duplicate");
