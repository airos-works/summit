// Keep this in an external UTF-8 file. Non-ASCII text (π) needs a decoded buffer.
function cachedScriptTerm(x) {
    return ((x * 19 + 1) & 255) ^ ((x >> 2) & 15);
}

function exerciseCachedScript(n) {
    let sum = 0;
    for (let i = 0; i < n; ++i)
        sum += cachedScriptTerm(i);
    results.push(sum);
    statusLine.textContent = JSON.stringify(results);
}
