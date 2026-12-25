(() => {
    const resolved = (locale, calendar) => new Intl.DateTimeFormat(locale, { calendar }).resolvedOptions();
    function check(actual, expected) {
        if (actual.calendar !== expected.calendar || actual.locale !== expected.locale)
            throw new Error("Unexpected calendar " + actual.calendar + " for " + actual.locale);
    }
    const fallback = resolved("en");
    check(resolved("en", "islamic-rgsa"), fallback);
    check(resolved("en-u-ca-islamic-rgsa"), fallback);
    check(resolved("en-u-ca-hebrew", "islamic-rgsa"), resolved("en-u-ca-hebrew"));
    check(resolved("fr-u-ca-islamic-rgsa-nu-arab"), resolved("fr-u-nu-arab"));
    if (resolved("en", "islamic").calendar !== "islamic-tbla")
        throw new Error("Lost the supported islamic fallback");
    if (resolved("en", "gregory").calendar !== "gregory")
        throw new Error("Lost the Gregorian calendar");
})();
