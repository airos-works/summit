(() => {
    function same(actual, expected, where) {
        if (!Object.is(actual, expected))
            throw new Error(where + " got " + actual + " expected " + expected);
    }
    const format = new Intl.NumberFormat("en", { useGrouping: false }).format;
    const limit = (BigInt(Number.MAX_VALUE) + (1n << 1024n)) / 2n;
    for (const radix of [2, 4, 8, 16, 32]) {
        const prefix = ({ 2: "0b", 8: "0o", 16: "0x" })[radix];
        for (const value of [limit - 1n, limit, limit + 1n]) {
            const digits = value.toString(radix);
            const expected = value < limit ? Number.MAX_VALUE : Infinity;
            same(parseInt(digits, radix), expected, "parseInt " + radix);
            same(parseInt("\u3000-" + digits + "!", radix), -expected, "wide parseInt " + radix);
            if (prefix) {
                same(Number(prefix + digits), expected, "Number " + radix);
                same(Number("\u3000" + prefix + digits), expected, "wide Number " + radix);
                same(eval(prefix + digits), expected, "literal " + radix);
                same(format(prefix + digits), value < limit ? value.toString() : format(Infinity), "Intl " + radix);
            }
        }
        for (const shift of [1n, 7n, 42n, 100n, 971n]) {
            for (const low of [0n, 1n]) {
                const lower = ((1n << 52n) + low) << shift;
                const halfway = lower + (1n << (shift - 1n));
                for (const value of [halfway - 1n, halfway, halfway + 1n])
                    same(parseInt(value.toString(radix), radix), Number(value), "even rounding " + radix);
            }
        }
    }
    same(parseInt("0".repeat(5000) + "ff", 16), 255, "leading zeroes");
    same(parseInt("1" + "0".repeat(5000), 2), Infinity, "large exponent");
    same(format(limit.toString()), format(Infinity), "decimal boundary");
    same(format(limit), limit.toString(), "BigInt");
})();
