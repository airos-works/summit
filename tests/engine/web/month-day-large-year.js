// A PlainMonthDay uses the supplied ISO year for overflow, then stores 1972.
for (const year of [1000000000000004, -1000000000000005, 1000000000000100,
    -1000000000000400, 2147483648, -2147483649, 0, -400, 2024, 2025, 1e100]) {
    const leap = year % 4 === 0 && (year % 100 !== 0 || year % 400 === 0);
    for (const month of [{ month: 2 }, { monthCode: "M02" }]) {
        const fields = { year, ...month, day: 29 };
        const result = Temporal.PlainMonthDay.from(fields);
        const day = leap ? 29 : 28;
        if (result.day !== day || result.toString({ calendarName: "always" }) !== "1972-02-" + day + "[u-ca=iso8601]")
            throw new Error("Wrong number of days in February of " + year);
        try {
            const strict = Temporal.PlainMonthDay.from(fields, { overflow: "reject" });
            if (!leap || strict.day !== 29)
                throw new Error("Invalid leap day was accepted for " + year);
        } catch (error) {
            if (leap || !(error instanceof RangeError))
                throw error;
        }
    }
}
try {
    Temporal.PlainDate.from({year: 1000000000000004, month: 2, day: 29});
    throw new Error("Full date lost its range check");
} catch (error) {
    if (!(error instanceof RangeError))
        throw error;
}
