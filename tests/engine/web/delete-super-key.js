(() => {
    const calls = [];
    const sentinel = {};
    function fails(fn, expected) {
        try {
            fn();
        } catch (error) {
            if (expected === ReferenceError ? error instanceof ReferenceError : error === expected)
                return;
            throw error;
        }
        throw new Error("expected a throw");
    }
    class Parent {
        constructor() { calls.push("parent"); }
    }
    class Child extends Parent {
        constructor() {
            try {
                delete super[(calls.push("early"), "x")];
            } catch (error) {
                if (!(error instanceof ReferenceError))
                    throw error;
            }
            fails(() => delete super[(super(), "x")], ReferenceError);
            super();
            fails(() => delete super[(calls.push("key"), "x")], ReferenceError);
            const fail = () => { throw sentinel; };
            fails(() => delete super[fail()], sentinel);
        }
    }
    new Child();
    if (calls.join() !== "parent,key")
        throw new Error("unexpected order " + calls);
})();
