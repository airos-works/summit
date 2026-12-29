// ECMA-402 TextDirectionOfLocale prefers an explicit script to the language.
for (const [tag, expected] of [
    ["ar-Latn", "ltr"],
    ["en-Arab", "rtl"],
    ["abcdefgh-Hebr", "rtl"],
    ["und", "ltr"],
    ["pa", "ltr"],
    ["pa-PK", "rtl"],
    ["ar-Zyyy", undefined],
    ["en-Zinh", undefined],
    ["en-Brai", undefined],
    ["en-Zzzz", undefined],
    ["und-Qaaq", undefined],
]) {
    const locale = new Intl.Locale(tag);
    const info = locale.getTextInfo();
    if (!Object.hasOwn(info, "direction") || info.direction !== expected)
        throw new Error(tag + " expected " + expected + ", got " + info.direction);
}
