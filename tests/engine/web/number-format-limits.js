// String inputs that round to zero or infinity take the corresponding
// numeric path. Other finite values must retain their exact digits.
const scientific = new Intl.NumberFormat("en-US", { notation: "scientific" });
for (const [text, rounded] of [
    ["  -1e-1000000000  ", -0], ["1e-325", 0], ["-1e-324", -0],
    ["-0e-1000000000", -0], ["+1e400", Infinity], ["-1e400", -Infinity],
    ["0x" + "f".repeat(257), Infinity],
    ["0o1" + "0".repeat(342), Infinity],
    ["0b1" + "0".repeat(1024), Infinity],
]) {
    for (const name of ["format", "formatToParts", "formatRange", "formatRangeToParts"]) {
        const convert = value => JSON.stringify(name.startsWith("formatRange")
            ? scientific[name](value, 10) : scientific[name](value));
        if (convert(text) !== convert(rounded))
            throw new Error(name + " failed on " + text.slice(0, 20));
    }
}
if (scientific.format("3e-324") !== "3E-324")
    throw new Error("Lost the original nonzero subnormal");
const exact = new Intl.NumberFormat("en-US", { useGrouping: false });
for (const [value, expected] of [
    ["9007199254740993", "9007199254740993"],
    ["0x20000000000001", "9007199254740993"],
    [10n ** 400n, "1" + "0".repeat(400)],
]) {
    if (exact.format(value) !== expected)
        throw new Error("Lost precision for " + value);
}
