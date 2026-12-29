(() => {
    function rejects(Type, operation, label) {
        try {
            operation();
        } catch (error) {
            if (error instanceof Type)
                return;
            throw new Error(label + " got " + error);
        }
        throw new Error(label + " accepted");
    }
    for (const Constructor of [Temporal.PlainDate, Temporal.PlainDateTime,
        Temporal.PlainYearMonth, Temporal.ZonedDateTime]) {
        for (const year of [1e9, -1e9]) {
            const fields = { year, day: 1, timeZone: "UTC" };
            rejects(TypeError, () => Constructor.from(fields), Constructor.name + " missing month");
            rejects(RangeError, () => Constructor.from({ ...fields, month: 1 }), Constructor.name + " excessive year");
        }
    }
    rejects(TypeError, () => Temporal.PlainDate.from({ calendar: "gregory", year: 1e9, day: 1 }), "non-ISO");
    rejects(TypeError, () => Temporal.PlainDate.from({ year: 1e9, monthCode: "M02" }), "missing day");
    const leap = Temporal.PlainMonthDay.from({ year: 1e9, month: 2, day: 29 });
    if (leap.day !== 29)
        throw new Error("month-day lost its reference year");
})();
