(() => {
    for (const Constructor of [Temporal.PlainDate, Temporal.PlainDateTime, Temporal.PlainYearMonth,
        Temporal.PlainMonthDay, Temporal.ZonedDateTime]) {
        for (const [calendar, era, eraYear] of [["gregory", "Ad", 2000], ["japanese", "Reiwa", 4],
            ["buddhist", "BE", 2567], ["gregory", "Bc", 7]]) {
            const fields = { calendar, era, eraYear, month: 1, day: 1, timeZone: "UTC" };
            let error;
            try {
                Constructor.from(fields);
            } catch (e) {
                error = e;
            }
            if (!(error instanceof RangeError))
                throw new Error(Constructor.name + " accepted " + era);
            Constructor.from({ ...fields, era: era.toLowerCase() });
        }
    }
})();
