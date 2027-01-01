// Evaluate on https://webglsamples.org/aquarium/aquarium.html after loading.
// Call startAquariumRun(10000), then read aquariumResult when it is non-null.
// Change only the number of fish. Leave the page visible throughout the run.
window.startAquariumRun = function (fish, warmupMs = 5000, durationMs = 10000) {
    if (!Number.isInteger(fish) || !Number.isFinite(warmupMs) || warmupMs < 0 || !Number.isFinite(durationMs) || durationMs <= 0)
        throw new Error("Choose an integer fish count, nonnegative warmup and positive duration");
    const button = [...document.querySelectorAll("#topUI .clickable")].find(node => node.textContent === String(fish));
    const canvas = document.getElementById("canvas");
    const counter = document.getElementById("fps");
    if (!button || !canvas || !counter || !(Number(counter.textContent) > 0))
        throw new Error("Wait for Aquarium to render and choose an available fish count");
    if (window.aquariumResult === null)
        throw new Error("A measurement is already running");

    button.click();
    window.aquariumResult = null;
    const ready = performance.now() + warmupMs;
    const intervals = [];
    const readings = [];
    let start, previous, nextReading;
    function sample() {
        const now = performance.now();
        if (document.hidden || !canvas.isConnected || window.gl?.isContextLost()) {
            window.aquariumResult = { error: "Aquarium stopped or was hidden" };
            return;
        }
        if (window.g_numFish?.[window.g?.globals?.fishSetting] !== fish) {
            window.aquariumResult = { error: "Unexpected fish count" };
            return;
        }
        if (now < ready) {
            requestAnimationFrame(sample);
            return;
        }
        if (start === undefined) {
            start = now;
            nextReading = now + 1000;
        } else
            intervals.push(now - previous);
        previous = now;
        if (now >= nextReading) {
            readings.push(Number(counter.textContent));
            nextReading += 1000;
        }
        const elapsedMs = now - start;
        if (elapsedMs < durationMs) {
            requestAnimationFrame(sample);
            return;
        }
        intervals.sort((a, b) => a - b);
        window.aquariumResult = {
            fish, width: canvas.width, height: canvas.height,
            frames: intervals.length, elapsedMs, fps: 1000 * intervals.length / elapsedMs,
            p95Ms: intervals[Math.ceil(0.95 * intervals.length) - 1], readings
        };
    }
    requestAnimationFrame(sample);
};
