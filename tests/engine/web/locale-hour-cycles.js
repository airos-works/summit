// Run with Summit's jsc. Compare regional preferences using the installed ICU data.
function check(tag, reference) {
    const locale = new Intl.Locale(tag);
    const before = locale.toString();
    const expected = new Intl.Locale(reference).getHourCycles().join();
    const actual = locale.getHourCycles().join();
    if (actual !== expected || locale.toString() !== before)
        throw new Error(tag + " expected " + expected + ", got " + actual);
}
check("en-u-sd-gbeng", "en-GB");
check("en-Latn-u-sd-gbsct", "en-Latn-GB");
check("fr-u-sd-caqc", "fr-CA");
check("en-US-u-sd-gbeng", "en-US");
check("en-u-rg-uszzzz-sd-gbeng", "en-US");
check("en-u-hc-h11-sd-gbeng", "en-u-hc-h11");
check("en-u-sd-gb12345", "en");
check("en-u-sd-gb1-abc", "en");
check("en-u-sd-123", "en");
