(() => {
    const calls = [];
    const symbol = Symbol("property");
    const key = {
        [Symbol.toPrimitive](hint) {
            calls.push(hint);
            return symbol;
        }
    };
    const object = { [key]: calls.push("value"), [3]: 9, ["x"]: "ok" };
    if (calls.join() !== "string,value" || object[symbol] !== 2 || object[3] !== 9 || object.x !== "ok")
        throw new Error("conversion order " + calls);
    const fn = { [key]: function () {} };
    if (fn[symbol].name !== "[property]" || calls.join() !== "string,value,string")
        throw new Error("function name");
    const sentinel = {};
    try {
        const fail = { toString() { throw sentinel; } };
        void { [fail]: calls.push("unreachable") };
        throw new Error("conversion did not throw");
    } catch (error) {
        if (error !== sentinel || calls.includes("unreachable"))
            throw new Error("throwing conversion");
    }
})();
