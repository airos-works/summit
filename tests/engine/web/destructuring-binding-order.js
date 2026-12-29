// A non-strict with environment makes ResolveBinding observable.
(function () {
    function same(actual, expected, label) {
        if (actual !== expected)
            throw new Error(label + " got " + actual + " expected " + expected);
    }
    var target = 0;
    const environment = {};
    const log = [];
    const scope = new Proxy(environment, {
        has(object, name) {
            if (name === "target")
                log.push("resolve");
            return Reflect.has(object, name);
        }
    });
    const key = { toString() { log.push("key"); return "x"; } };
    const source = {
        get x() {
            log.push("get");
            environment.target = 99;
            return undefined;
        }
    };
    function initial() { log.push("default"); return 7; }
    with (scope) {
        var { [key]: target = initial() } = source;
    }
    same(log.join(), "key,resolve,get,default", "computed key");
    same(target, 7, "original binding");
    same(environment.target, 99, "new binding");

    delete environment.target;
    log.length = 0;
    with (scope) {
        ({ x: target = 8 } = source);
    }
    same(log.join(), "resolve,get", "named property");
    same(target, 8, "assignment");
    delete environment.target;
    log.length = 0;
    with (scope) {
        var { ...target } = source;
    }
    same(log.join(), "resolve,get", "rest object");
    same(Object.hasOwn(target, "x"), true, "copied property");

    const iterable = {
        [Symbol.iterator]() {
            let count = 0;
            return {
                next() {
                    log.push("next");
                    environment.target = -1;
                    return { value: 42, done: !!count++ };
                },
                return() { log.push("close"); return {}; }
            };
        }
    };
    delete environment.target;
    log.length = 0;
    with (scope) {
        [target] = iterable;
    }
    same(log.join(), "resolve,next,close", "array assignment");
    same(target, 42, "array binding");
    delete environment.target;
    log.length = 0;
    with (scope) {
        var [...target] = iterable;
    }
    same(log.join(), "resolve,next,next", "rest array");
    same(target.join(), "42", "rest binding");

    const sentinel = {};
    const throwing = new Proxy({}, {
        has(object, name) {
            if (name === "target")
                throw sentinel;
            return false;
        }
    });
    log.length = 0;
    try {
        with (throwing) {
            var [target] = iterable;
        }
        throw new Error("missing exception");
    } catch (error) {
        same(error, sentinel, "lookup error");
    }
    same(log.join(), "close", "close before first step");
})();
