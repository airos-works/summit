// Run with Summit's jsc.
function mustReject(decode) {
    try {
        decode();
    } catch (error) {
        if (error instanceof SyntaxError)
            return;
        throw error;
    }
    throw new Error("Expected SyntaxError");
}

for (const lastChunkHandling of ["loose", "strict", "stop-before-partial"]) {
    const options = { lastChunkHandling };
    for (const prefix of ["YWJj", " YW\tJj", "YWJj\nYWJj"]) {
        for (const suffix of ["#", "a#", "   ", " \u0100", "YQ==", "=", "  YWJj"]) {
            const output = new Uint8Array(prefix.startsWith("YWJj\n") ? 6 : 3);
            const { read, written } = output.setFromBase64(prefix + suffix, options);
            if (read !== prefix.length || written !== output.length || !output.every((v, i) => v === 97 + i % 3))
                throw new Error(JSON.stringify({ prefix, suffix, read, written, output }));
        }
    }
    mustReject(() => new Uint8Array(3).setFromBase64("YW#j", options));
    mustReject(() => new Uint8Array(6).setFromBase64("YWJj#", options));
    mustReject(() => new Uint8Array(1).setFromBase64("YQ==#", options));
    mustReject(() => Uint8Array.fromBase64("YWJj#", options));
}
