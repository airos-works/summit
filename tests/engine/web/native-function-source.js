(() => {
    const source = Function.call.bind(Function.prototype.toString);
    const nativeBody = "() {\n    [native code]\n}";
    function check(actual, expected) {
        if (actual !== expected)
            throw new Error(JSON.stringify(actual) + " expected " + JSON.stringify(expected));
    }

    for (const alias of ["$*", "$&", "$+", "$`", "$'"]) {
        const descriptor = Object.getOwnPropertyDescriptor(RegExp, alias);
        for (const kind of alias === "$*" ? ["get", "set"] : ["get"]) {
            const fn = descriptor[kind];
            check(fn.name, kind + " " + alias);
            check(source(fn), 'function ["' + alias + '"]' + nativeBody);
            check(fn.toString(), source(fn));
        }
    }
    check(source(Object.getOwnPropertyDescriptor(RegExp, "$1").get), "function $1" + nativeBody);
    check(source(Array.isArray), "function isArray" + nativeBody);

    function target() { return 7; }
    for (const name of ["a b", "[", "\n", "x() {}", "plain"]) {
        Object.defineProperty(target, "name", { value: name });
        const bound = target.bind(null);
        check(source(bound), "function " + nativeBody);
        check(source(bound.bind(null)), "function " + nativeBody);
        check(bound.name, "bound " + name);
        check(bound(), 7);
    }
    check(source(target), "function target() { return 7; }");
})();
