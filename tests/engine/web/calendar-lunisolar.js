// The same lunar month must be used for display, arithmetic and conversion.
function checkMonth(calendar, date, year, month, code, previousLength) {
    const first = Temporal.PlainDate.from(date).withCalendar(calendar);
    const expectedMonth = Number(code.slice(1, 3));
    const fields = { calendar, year, day: 1 };
    const byNumber = Temporal.PlainDate.from({ ...fields, month });
    const byCode = Temporal.PlainDate.from({ ...fields, monthCode: code });
    if (first.year !== year || first.month !== month || first.monthCode !== code ||
        first.day !== 1 || !first.equals(byNumber) || !first.equals(byCode))
        throw new Error(calendar + " month mismatch at " + date + " " + first.monthCode + " " + first.day);

    const previous = first.subtract({ days: 1 });
    const before = first.subtract({ months: 1 });
    const after = first.add({ months: 1 });
    if (previous.day !== previousLength || previous.daysInMonth !== previousLength ||
        before.day !== 1 || !before.add({ months: 1 }).equals(first) ||
        !after.subtract({ months: 1 }).equals(first) ||
        first.until(after, { largestUnit: "month" }).months !== 1 ||
        first.until(after).days !== first.daysInMonth)
        throw new Error(calendar + " month arithmetic at " + date + " " + previous.day);

    const format = new Intl.DateTimeFormat("en", { calendar, year: "numeric",
        month: "numeric", day: "numeric", timeZone: "UTC" });
    const midnight = Date.parse(date + "T00:00:00Z");
    const parts = format.formatToParts(midnight);
    const get = type => parts.find(part => part.type === type)?.value;
    if (+get("relatedYear") !== year || parseInt(get("month"), 10) !== expectedMonth ||
        +get("day") !== 1 || format.format(midnight) !== parts.map(part => part.value).join(""))
        throw new Error(calendar + " unexpected date " + format.format(midnight));
    if (format.format(midnight) === format.format(midnight - 1))
        throw new Error(calendar + " did not change at midnight");
}
checkMonth("chinese", "2027-02-06", 2027, 1, "M01", 29);
checkMonth("chinese", "2030-02-03", 2030, 1, "M01", 30);
checkMonth("chinese", "1987-07-26", 1987, 7, "M06L", 30);
checkMonth("chinese", "1987-08-24", 1987, 8, "M07", 29);
checkMonth("dangi", "2027-02-07", 2027, 1, "M01", 30);
checkMonth("dangi", "2017-02-26", 2017, 2, "M02", 29);
const newYear = Temporal.PlainDate.from("2027-02-06[u-ca=chinese]");
if (newYear.dayOfYear !== 1 || newYear.daysInYear !== 354 ||
    newYear.subtract({ years: 1 }).daysInYear !== 354)
    throw new Error("Wrong year length near the 2027 lunar new year");
const last = Temporal.PlainDate.from({ calendar: "chinese", year: 2022, monthCode: "M12", day: 30 });
const constrained = last.subtract({ years: 1 });
if (constrained.year !== 2021 || constrained.monthCode !== "M12" || constrained.day !== 29)
    throw new Error("The last day rolled into the next lunar year");
try {
    last.subtract({ years: 1 }, { overflow: "reject" });
    throw new Error("Accepted a missing day");
} catch (error) {
    if (!(error instanceof RangeError))
        throw error;
}

// 2027 lunar New Year starts eight hours earlier in Shanghai than in UTC.
for (const [timeZone, midnight] of [
    ["UTC", Date.parse("2027-02-06T00:00:00Z")],
    ["Asia/Shanghai", Date.parse("2027-02-05T16:00:00Z")],
    ["America/New_York", Date.parse("2027-02-06T05:00:00Z")],
]) {
    const format = new Intl.DateTimeFormat("en", { calendar: "chinese",
        year: "numeric", month: "numeric", day: "numeric", timeZone });
    const parts = format.formatRangeToParts(midnight - 1, midnight);
    const endpoint = source => parts.filter(part => part.source === source).map(part => part.value).join("");
    if (endpoint("startRange") !== format.format(midnight - 1) ||
        endpoint("endRange") !== format.format(midnight) ||
        +parts.find(part => part.source === "endRange" && part.type === "day")?.value !== 1 ||
        parts.map(part => part.value).join("") !== format.formatRange(midnight - 1, midnight))
        throw new Error("Incorrect new year interval in " + timeZone);
}
for (const calendar of ["chinese", "dangi"]) {
    for (const year of [1, 1800, 1900, 2101, 2200]) {
        const date = new Temporal.PlainDate(year, 1, 1, calendar);
        const roundTrip = Temporal.PlainDate.from({ calendar, year: date.year, month: date.month, day: date.day });
        if (!date.equals(roundTrip) || date.daysInYear < date.dayOfYear)
            throw new Error(calendar + " conversion failed for ISO year " + year);
    }
}
