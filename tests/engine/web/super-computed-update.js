(() => {
    const effects = [];
    function key() { effects.push("key"); return "amount"; }
    function value() { effects.push("value"); return 5; }
    class Parent {
        constructor() { effects.push("parent"); }
        get amount() { effects.push("get"); return 2; }
        set amount(n) { effects.push("set " + n); }
    }
    function early(operation) {
        try {
            operation();
        } catch (error) {
            if (error instanceof ReferenceError && !effects.length)
                return;
            throw new Error("early effects " + effects + " error " + error);
        }
        throw new Error("uninitialized super access succeeded");
    }
    class Child extends Parent {
        constructor() {
            early(() => super[key()] = value());
            early(() => super[key()] += value());
            early(() => super[key()] ||= value());
            early(() => ++super[key()]);
            early(() => super[key()]--);
            early(() => super[super()]++);
            super();
            super[key()] = value();
            super[key()] += value();
            if (super[key()]++ !== 2 || ++super[key()] !== 3)
                throw new Error("update value");
        }
    }
    new Child();
    if (effects.join() !== "parent,key,value,set 5,key,get,value,set 7,key,get,set 3,key,get,set 3")
        throw new Error("wrong update order " + effects);
})();
