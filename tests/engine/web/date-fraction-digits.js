// Date's extended ISO syntax keeps complete milliseconds within each second.
for (const [fraction, milliseconds] of [
    ["6", 600], ["07", 70], ["495", 495], ["0079999999999999999", 7],
    ["999" + "9".repeat(64), 999], ["00000001", 0],
]) {
    for (const [base, zone, start] of [
        ["1969-12-31T23:59:59", "Z", -1000],
        ["1970-01-01T02:30:00", "+02:30", 0],
        ["2021-06-26T07:24:40", "Z", 1624692280000],
    ]) {
        const text = base + "." + fraction + zone;
        if (Date.parse(text) !== start + milliseconds || new Date(text).getTime() !== start + milliseconds)
            throw new Error(text + " parsed as " + Date.parse(text));
    }
}
for (const invalid of [".Z", ".+12:00", ".3456xZ", ".999999+26:00"]) {
    if (!Number.isNaN(Date.parse("2020-02-01T12:00:00" + invalid)))
        throw new Error("Accepted invalid time " + invalid);
}
