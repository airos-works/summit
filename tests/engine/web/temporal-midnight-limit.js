(() => {
    const first = new Temporal.PlainDate(-271821, 4, 19);
    let optionsRead = 0;
    let error;
    try {
        Temporal.PlainDateTime.from(first, { get overflow() { ++optionsRead; return "constrain"; } });
    } catch (e) {
        error = e;
    }
    if (!(error instanceof RangeError) || optionsRead !== 1)
        throw new Error("minimum midnight should fail after reading options");
    const start = first.toPlainDateTime({ nanosecond: 1 });
    if (start.nanosecond !== 1 || !start.toPlainDate().equals(first))
        throw new Error("minimum date plus one nanosecond");
    const last = new Temporal.PlainDate(275760, 9, 13);
    const end = Temporal.PlainDateTime.from(last);
    if (!end.toPlainDate().equals(last) || end.hour !== 0)
        throw new Error("maximum date at midnight");
    const gregorian = new Temporal.PlainDate(2024, 2, 29, "gregory");
    if (Temporal.PlainDateTime.from(gregorian).calendarId !== "gregory")
        throw new Error("calendar changed");
})();
