// Direct, non-strict eval can introduce variables into the current call.
(function () {
    function same(actual, expected, label) {
        if (actual !== expected)
            throw new Error(label + " got " + actual + " expected " + expected);
    }
    var surrounding = "outer";
    function factory(value, init = eval("var surrounding = value"), read = () => surrounding) {
        var surrounding = "body";
        same(surrounding, "body", "body variable");
        return read;
    }
    const a = factory("first");
    const b = factory("second");
    same(a(), "first", "first closure");
    same(b(), "second", "second closure");
    same(surrounding, "outer", "enclosing binding");
    const outerArguments = arguments;
    const arrow = (init = eval("var arguments = 23"), get = () => arguments) => {
        let arguments = 47;
        return [get(), arguments];
    };
    same(arrow().join(), "23,47", "arrow shadow");
    same(arguments, outerArguments, "enclosing arguments");
    function empty({} = eval("var surrounding = 13; ({})")) {
        return surrounding;
    }
    same(empty(), 13, "pattern without binding names");
    same(surrounding, "outer", "empty pattern scope");
    function conflict(p = eval("var p")) { return p; }
    let caught = false;
    try {
        conflict();
    } catch (error) {
        caught = error instanceof SyntaxError;
    }
    same(caught, true, "parameter conflict");
    const strictEval = (p = eval("'use strict'; var surrounding = 31")) => surrounding;
    same(strictEval(), "outer", "strict eval");
    const read = (p = eval("function localHelper() { return 51; }")) => localHelper;
    same(read()(), 51, "eval function declaration");
    same(typeof localHelper, "undefined", "outer helper");
})();
