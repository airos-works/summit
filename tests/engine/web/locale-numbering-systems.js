(() => {
    function systems(tag) {
        const locale = new Intl.Locale(tag);
        const result = locale.getNumberingSystems();
        if (result.length !== new Set(result).size || !result.length)
            throw new Error(tag + " duplicate or missing systems");
        if (result === locale.getNumberingSystems())
            throw new Error("reused result array");
        return result;
    }
    for (const tag of ["en", "ar", "ar-SA", "hi", "zh-Hant", "th", "ta"]) {
        const list = systems(tag);
        if (list[0] !== new Intl.NumberFormat(tag).resolvedOptions().numberingSystem)
            throw new Error(tag + " default numbering system is not first");
        for (const numberingSystem of list) {
            if (new Intl.NumberFormat(tag, { numberingSystem }).resolvedOptions().numberingSystem !== numberingSystem)
                throw new Error(tag + " cannot format " + numberingSystem);
        }
    }
    if (!systems("ar").includes("arab") || !systems("hi").includes("deva"))
        throw new Error("native numbering systems missing");
    if (systems("en").join() !== "latn" || systems("ar-SA").join() !== "arab")
        throw new Error("unexpected regional alternatives");
    for (const preference of ["deva", "latn", "unknown"]) {
        if (systems("hi-u-nu-" + preference).join() !== preference)
            throw new Error("explicit preference " + preference);
    }
    if (systems("zxx-XY").join() !== "latn")
        throw new Error("unsupported locale fallback");
})();
