(() => {
    function same(actual, expected, label) {
        if (actual !== expected)
            throw new Error(label + " got " + actual + " expected " + expected);
    }
    const input = "abc";
    for (const pattern of [/./y, /./uy, /./vy]) {
        pattern.lastIndex = 1;
        same(input.replace(pattern, "X"), "aXc", "string");
        same(pattern.lastIndex, 2, "index");
        same(input.replace(pattern, ""), "ab", "delete");
        same(pattern.lastIndex, 3, "deletion index");
        same(input.replace(pattern, "X"), input, "miss");
        same(pattern.lastIndex, 0, "reset");
        pattern.lastIndex = 7;
        same(input.replace(pattern, () => { throw new Error("past end"); }), input, "past end");
        same(pattern.lastIndex, 0, "reset past end");
        pattern.lastIndex = 1;
        same(input.replace(pattern, (text, index) => {
            same(pattern.lastIndex, 2, "before callback");
            pattern.lastIndex = 5;
            return text + index;
        }), "ab1c", "callback");
        same(pattern.lastIndex, 5, "callback write");
    }
    const sticky = /./uy;
    sticky.lastIndex = 2;
    same("a😀b".replace(sticky, "X"), "aXb", "mid-surrogate");
    same(sticky.lastIndex, 3, "unicode index");
    const captures = /(?<letter>b)/y;
    let calls = 0;
    same(input.replace(captures, { toString() {
        ++calls;
        captures.lastIndex = 1;
        return "$<letter>$&";
    }}), "abbc", "coercion");
    same(calls, 1, "one conversion");
    const readOnly = /./y;
    Object.defineProperty(readOnly, "lastIndex", { value: 1, writable: false });
    let threw = false;
    try {
        input.replace(readOnly, "X");
    } catch (error) {
        threw = error instanceof TypeError;
    }
    same(threw, true, "read only");
    const global = /./gy;
    global.lastIndex = 1;
    same(input.replace(global, "X"), "XXX", "global");
    same(global.lastIndex, 0, "global index");
    function replaceAtIndex() {
        const pattern = /./y;
        pattern.lastIndex = 1;
        return "abc".replace(pattern, "X") === "aXc" && pattern.lastIndex === 2
            && "abc".replace(pattern, "") === "ab" && pattern.lastIndex === 3;
    }
    for (let i = 0; i < 10000; ++i)
        same(replaceAtIndex(), true, "constant replacement");
})();
