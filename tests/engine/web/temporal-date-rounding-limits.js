(() => {
    const first = new Temporal.PlainDate(-271821, 4, 19);
    const next = first.add({ months: 1 });
    const between = next.subtract({ days: 18 });
    for (const method of ["until", "since"]) {
        const direction = method === "until" ? 1 : -1;
        const options = { smallestUnit: "month" };
        if (!next[method](between, options).blank)
            throw new Error(method + " should truncate the partial month");
        if (next[method](between, { ...options, roundingMode: "expand" }).months !== -direction)
            throw new Error(method + " should expand the partial month");
        if (first[method](next, options).months !== direction)
            throw new Error(method + " should retain the full month");
    }
    let error;
    try {
        first.subtract({ days: 1 });
    } catch (e) {
        error = e;
    }
    if (!(error instanceof RangeError))
        throw new Error("accepted a date below the minimum");
})();
