(() => {
    const checks = [
        [/^[\q{ab|ab}--\q{ab}]$/v, "ab", false],
        [/^[\q{ab|AB}--\q{Ab}]$/iv, "AB", false],
        [/^[\q{ab|AB}--\q{Ab}]$/v, "AB", true],
        [/^[\q{ſK}--\q{sk}]$/iv, "SK", false],
        [/^[\q{sk}&&\q{ſK}]$/iv, "SK", true],
        [/^[\q{sk}&&\q{ſK}]$/v, "sk", false],
        [/^[\q{XY|ab|Σς}&&[\q{ςσ|AB}]]$/iv, "aB", true],
        [/^[\q{XY|ab|Σς}&&[\q{ςσ|AB}]]$/iv, "σΣ", true],
        [/^[\q{XY|ab|Σς}&&[\q{ςσ|AB}]]$/iv, "XY", false],
        [/^[\q{\u{10400}z}&&\q{\u{10428}Z}]$/iv, "\u{10400}Z", true],
        [/^[\q{ßx}&&\q{ssx}]$/iv, "ssx", false],
        [/^[\q{|a|a|ab|ab}--\q{|AB}]$/iv, "", false],
        [/^[\q{|a|a|ab|ab}--\q{|AB}]$/iv, "A", true],
        [/^[\q{K|other}&&\q{K|OTHER}]$/iv, "k", true],
        [/^[\q{K|other}&&\q{K|OTHER}]$/iv, "OTHER", true],
    ];
    for (const [pattern, text, expected] of checks) {
        if (pattern.test(text) !== expected)
            throw new Error(pattern + " on " + JSON.stringify(text) + " expected " + expected);
    }
})();
