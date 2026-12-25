(() => {
    "use strict";
    function expect(error, operation, label) {
        try {
            operation();
        } catch (actual) {
            if (actual instanceof error)
                return;
            throw actual;
        }
        throw new Error(label + " did not throw");
    }

    const name = "summitMissingAssignmentTarget";
    const create = () => { globalThis[name] = 5; return 9; };
    const operations = [
        () => { summitMissingAssignmentTarget = (globalThis.summitMissingAssignmentTarget = 5); },
        () => { summitMissingAssignmentTarget = create(); },
        () => { ({ x: summitMissingAssignmentTarget } = { get x() { return create(); } }); },
        () => { [summitMissingAssignmentTarget = create()] = []; },
        () => { [...summitMissingAssignmentTarget] = { *[Symbol.iterator]() { yield create(); } }; },
        () => { ({ ...summitMissingAssignmentTarget } = { get x() { return create(); } }); }
    ];
    try {
        for (const [index, run] of operations.entries()) {
            delete globalThis[name];
            expect(ReferenceError, run, "assignment " + index);
            if (globalThis[name] !== 5)
                throw new Error("lost the right-hand side or overwrote its value");
            run();
        }
        delete globalThis[name];
        expect(RangeError, () => {
            summitMissingAssignmentTarget = (() => { throw new RangeError(); })();
        }, "right-hand side");

        let written;
        Object.defineProperty(globalThis, name, {
            configurable: true,
            get() { throw new Error("read the target getter"); },
            set(value) { written = value; }
        });
        summitMissingAssignmentTarget = Number("42");
        if (written !== 42)
            throw new Error("missing setter call");
        expect(ReferenceError, () => {
            summitMissingAssignmentTarget = (delete globalThis[name], 20);
        }, "deleted binding");

        Function("summitMissingAssignmentTarget = (globalThis.summitMissingAssignmentTarget = 7) + 1")();
        if (globalThis[name] !== 8)
            throw new Error("sloppy assignment");
    } finally {
        delete globalThis[name];
    }
})();
