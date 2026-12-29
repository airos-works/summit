// A retained undefined is converted only when the result is written.
for (const ArrayType of [BigInt64Array, BigUint64Array]) {
    for (const keepMissing of [false, true]) {
        const buffer = new ArrayBuffer(24, { maxByteLength: 24 });
        const array = new ArrayType(buffer);
        array.set([11n, 12n, 13n]);
        const seen = [];
        const output = new ArrayType([1n, 2n, 3n]);
        array.constructor = {
            [Symbol.species]: function(length) {
                if (seen.length !== 3 || length !== (keepMissing ? 3 : 2))
                    throw new Error("Unexpected filter allocation");
                return output;
            },
        };
        let threw = false;
        try {
            array.filter((value, index) => {
                seen.push(value);
                if (index === 0)
                    buffer.resize(8);
                if (index === 1) {
                    buffer.resize(24);
                    array[2] = 42n;
                }
                return keepMissing || value !== undefined;
            });
        } catch (error) {
            if (!(error instanceof TypeError))
                throw error;
            threw = true;
        }
        if (threw !== keepMissing || seen.join() !== "11,,42"
            || output.join() !== (keepMissing ? "11,2,3" : "11,42,3"))
            throw new Error("Unexpected BigInt filter result " + output);
    }
}
for (const Source of [Int32Array, Uint8ClampedArray, Float32Array]) {
    const buffer = new ArrayBuffer(4 * Source.BYTES_PER_ELEMENT, {maxByteLength: 4 * Source.BYTES_PER_ELEMENT});
    const values = new Source(buffer);
    values[0] = 1;
    values.constructor = { [Symbol.species]: Float64Array };
    const result = values.filter((value, index) => {
        if (!index)
            buffer.resize(0);
        return index !== 1;
    });
    if (result.join() !== "1,NaN,NaN")
        throw new Error("Lost undefined during species conversion " + result);
}
