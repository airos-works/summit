(() => {
    for (const calendar of ["iso8601", "gregory", "japanese", "hebrew"]) {
        const date = new Temporal.PlainDateTime(2024, 6, 14, 12, 30, 45, 120, 0, 7, calendar);
        const suffix = calendar === "iso8601" ? "" : "[u-ca=" + calendar + "]";
        const expected = "2024-06-14T12:30:45.120000007" + suffix;
        date.toString = () => { throw new Error("User toString should not run"); };
        if (date.toJSON() !== expected || JSON.parse(JSON.stringify(date)) !== expected)
            throw new Error("Incorrect JSON for " + calendar);
        if (!Temporal.PlainDateTime.from(expected).equals(date))
            throw new Error("Lost calendar " + calendar);
    }
})();
