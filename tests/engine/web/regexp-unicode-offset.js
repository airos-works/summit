(() => {
    function same(actual, expected, name) {
        if (actual !== expected)
            throw new Error(name + " got " + actual + " expected " + expected);
    }
    const pair = "\ud83d\ude00";
    const input = "a" + pair + "b";
    for (const flags of ["uy", "vy", "ug", "vg", "ugy", "vgy"]) {
        const pattern = new RegExp("(.)", "d" + flags);
        pattern.lastIndex = 2;
        const result = pattern.exec(input);
        same(result[0], pair, flags);
        same(result.index, 1, flags + " index");
        same(result.indices[1].join(), "1,3", flags + " indices");
        same(pattern.lastIndex, 3, flags + " next");
        same(pattern.exec(input)[0], "b", flags + " following");
        pattern.lastIndex = { valueOf() { return 2.5; } };
        same(pattern.test(input), true, flags + " test");
        same(pattern.lastIndex, 3, flags + " test index");
        pattern.lastIndex = 2;
        same(pattern.exec("ab\ude00")[0], "\ude00", flags + " isolated trail");
        pattern.lastIndex = 1;
        same(pattern.exec("\ud83da")[0], "a", flags + " isolated lead");
        pattern.lastIndex = 9;
        same(pattern.exec(pair), null, flags + " past end");
        same(pattern.lastIndex, 0, flags + " reset");
    }
    const single = /./y;
    single.lastIndex = 2;
    same(single.exec(input)[0], "\ude00", "non-Unicode");
    // Give constant folding the same text and offsets as the interpreter.
    function constantMatches() {
        const sticky = /./uy;
        sticky.lastIndex = 2;
        const match = sticky.exec("a😀b");
        const global = /😀/ug;
        global.lastIndex = 2;
        return match && match.index === 1 && match[0] === pair && sticky.lastIndex === 3
            && global.test("a😀b") && global.lastIndex === 3;
    }
    for (let i = 0; i < 10000; ++i)
        same(constantMatches(), true, "constant matches");
    const all = /./ug;
    all.lastIndex = 2;
    same([...input.matchAll(all)].map(match => match.index).join(), "1,3", "matchAll");
    same(all.lastIndex, 2, "matchAll leaves original index intact");
})();
