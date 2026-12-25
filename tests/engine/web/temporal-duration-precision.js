(() => {
    const duration = Temporal.Duration.from({ hours: 1, minutes: 120, nanoseconds: 17 });
    function check(d, options, expected) {
        const actual = d.toString(options);
        if (actual !== expected)
            throw new Error("got " + actual + " expected " + expected);
    }
    check(duration, {}, "PT1H120M0.000000017S");
    check(duration, { fractionalSecondDigits: 9 }, "PT1H120M0.000000017S");
    check(duration.negated(), { smallestUnit: "nanoseconds" }, "-PT1H120M0.000000017S");
    check(Temporal.Duration.from("PT1H120M"), { smallestUnit: "nanosecond" }, "PT1H120M0.000000000S");
    check(duration, { fractionalSecondDigits: 8 }, "PT3H0.00000001S");
    check(duration, { smallestUnit: "second", fractionalSecondDigits: 9 }, "PT3H0S");
})();
