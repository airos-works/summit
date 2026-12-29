(() => {
    function check(condition, message) {
        if (!condition)
            throw new Error(message);
    }

    function* delegate(iterator, cleanup) {
        try {
            yield "before";
            const value = yield* iterator;
            yield "after";
            return value;
        } finally {
            cleanup();
        }
    }

    for (const method of ["next", "return", "throw"]) {
        let calls = 0, reads = 0, cleaned = 0;
        const first = { get value() { throw new Error("premature read"); } };
        const unfinished = Object.freeze({ done: 0, get value() { return ++reads; } });
        const finished = { done: true, get value() { ++reads; return 123; } };
        const iterator = {
            [Symbol.iterator]() { return this; },
            next(argument) {
                ++calls;
                if (calls === 1)
                    return first;
                check(argument === 42, "forwarded argument");
                return calls === 2 ? unfinished : finished;
            }
        };
        iterator[method] = iterator.next;
        const outer = delegate(iterator, () => ++cleaned);
        check(outer.next().value === "before", "ordinary yield before delegation");
        check(outer.next() === first, "preserve a missing done property");
        const result = outer[method](42);
        check(result === unfinished && !reads, method + " identity and lazy value");
        check(result.value === 1 && result.value === 2, method + " retains accessors");
        check(outer.next(42).value === "after" && reads === 3, "read only the completed value");
        const end = outer.next();
        check(end.value === 123 && end.done && cleaned === 1, "finish delegation once");
    }

    const result = { value: 7, done: false };
    const inner = { [Symbol.iterator]() { return this; }, next() { return result; },
        return(value) { return { value: value + 1, done: true }; } };
    function* wrap(it) { return yield* it; }
    const outer = wrap(wrap(inner));
    check(outer.next() === result, "identity across nested delegation");
    const end = outer.return(8);
    check(end.done && end.value === 9, "return completes both generators");
    check(outer.next().done, "completed generator stays closed");
})();
