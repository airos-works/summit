// Summit's profile-training pages (tools/pgo, docs/pgo.md): what every page
// shares. The pages drive themselves, so any browser on any platform runs
// them from one URL; a driver may add real wheel and key input on top.
//
// index.html?runs=N starts a sequence of the pages below in one tab. Each
// page does its work and navigates to the next. After the last one the tab
// goes back through the history (same-document entries, then pages restored
// from the back/forward cache or loaded again) and forward again, then starts
// the next run or reports the segment finished (/__pgo/finished/pages).
// index.html?measure=1&runs=N only loads each page and reports its load
// timings, for comparing builds (the "pageload" segment).
"use strict";
const PGO = (() => {
    const SEQUENCE = ["article", "grid", "table", "form", "canvas", "app"];
    const KEY = "summit-pgo";
    const load = () => JSON.parse(sessionStorage.getItem(KEY) || "null");
    const save = (state) => sessionStorage.setItem(KEY, JSON.stringify(state));
    const page = location.pathname.replace(/^.*\//, "").replace(/\.html$/, "");
    const frame = () => new Promise((resolve) => requestAnimationFrame(() => resolve()));
    const frames = async (count) => { for (let i = 0; i < count; i++) await frame(); };
    const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

    // The same pseudo-random sequence in every browser (mulberry32).
    function random(seed) {
        return () => {
            seed = (seed + 0x6D2B79F5) | 0;
            let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
            t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
            return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
        };
    }

    function post(path, data) {
        return fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(data) })
            .catch(() => {});
    }
    function log(message) {
        console.log(`[pgo] ${page}: ${message}`);
        document.title = `pgo ${page}: ${message}`;
    }

    // Scroll the way a wheel does: steps of about three lines, one per frame,
    // reading layout and hit-testing on the way (as the page's own scripts would).
    async function scroll(element, steps, step = 120) {
        const scroller = element || document.scrollingElement;
        for (let i = 0; i < steps; i++) {
            const down = i % 40 < 30;
            scroller.scrollBy(0, down ? step : -step);
            if (i % 5 == 0)
                document.elementFromPoint(innerWidth / 2, innerHeight / 2);
            await frame();
        }
    }

    // Typing through the editing commands, one character at a time, as an
    // input method or the keyboard would (beforeinput, input, selection).
    async function type(element, text, perFrame = 4) {
        element.focus();
        let n = 0;
        for (const character of text) {
            if (character == "\n")
                document.execCommand("insertParagraph");
            else
                document.execCommand("insertText", false, character);
            if (++n % perFrame == 0)
                await frame();
        }
    }

    function finishRun(state) {
        if (state.run < state.runs) {
            state.run++;
            state.index = 0;
            save(state);
            location.assign(`${SEQUENCE[0]}.html?run=${state.run}`);
        } else {
            sessionStorage.removeItem(KEY);
            location.assign(`/__pgo/finished/${state.measure ? "pageload" : "pages"}`);
        }
    }

    // Back through the history, then forward: pageshow (cached) or a new load
    // with navigation type back_forward lands here on each page.
    async function traverse(state) {
        await frames(3);
        await scroll(null, 4);
        if (state.phase == "back" && state.moves > 0) {
            state.moves--;
            save(state);
            history.back();
            return true;
        }
        if (state.phase == "back") {
            state.phase = "forward";
            state.moves = 2;
        }
        if (state.phase == "forward" && state.moves > 0) {
            state.moves--;
            save(state);
            history.forward();
            return true;
        }
        state.phase = null;
        save(state);
        finishRun(state);
        return true;
    }

    // A page in history traversal: true when the traversal handled it.
    function traversing() {
        const state = load();
        if (!state || !state.phase)
            return false;
        traverse(state);
        return true;
    }

    function next(extra = {}) {
        const state = load();
        if (!state) {
            log("done (no sequence)");
            return;
        }
        state.index++;
        if (state.index < SEQUENCE.length && !state.measure) {
            save(state);
            location.assign(`${SEQUENCE[state.index]}.html?run=${state.run}`);
            return;
        }
        if (state.measure) {
            if (state.index < SEQUENCE.length) {
                save(state);
                location.assign(`${SEQUENCE[state.index]}.html?measure=1&run=${state.run}`);
            } else
                finishRun(state);
            return;
        }
        // The last page: go back through its own entries and two pages.
        state.phase = "back";
        state.moves = (extra.ownEntries || 0) + 2;
        save(state);
        history.back();
    }

    async function measure() {
        await frames(2);
        await sleep(50);
        const navigation = performance.getEntriesByType("navigation")[0];
        const paints = Object.fromEntries(performance.getEntriesByType("paint").map((entry) => [entry.name, entry.startTime]));
        const state = load();
        await post("/__pgo/report", {
            segment: "pageload", page, run: state ? state.run : 0,
            responseEnd: navigation.responseEnd, domInteractive: navigation.domInteractive,
            domContentLoaded: navigation.domContentLoadedEventEnd, load: navigation.loadEventEnd,
            firstContentfulPaint: paints["first-contentful-paint"], nodes: document.getElementsByTagName("*").length,
        });
        next();
    }

    // Each page calls PGO.run(work) once: it runs after load, unless the page
    // is part of the history traversal or only measured.
    function run(work) {
        addEventListener("pageshow", (event) => {
            if (event.persisted)
                traversing();
        });
        addEventListener("load", async () => {
            const navigation = performance.getEntriesByType("navigation")[0];
            if (navigation && navigation.type == "back_forward" && traversing())
                return;
            const state = load();
            if (state && state.measure) {
                measure();
                return;
            }
            const started = performance.now();
            try {
                const extra = await work();
                const elapsed = Math.round(performance.now() - started);
                log(`done in ${elapsed} ms`);
                await post("/__pgo/report", { segment: "pages", page, run: state ? state.run : 0, ms: elapsed });
                // A page that navigated itself (a form submission) continues from there.
                if (!(extra && extra.navigated))
                    next(extra || {});
            } catch (error) {
                log(`failed: ${error}`);
                await post("/__pgo/report", { segment: "pages", page, error: String(error && error.stack || error) });
                next();
            }
        });
    }

    function start() {
        const params = new URLSearchParams(location.search);
        const state = { index: 0, run: 1, runs: Math.max(1, Number(params.get("runs") || 1)), measure: params.has("measure"), phase: null };
        save(state);
        location.assign(`${SEQUENCE[0]}.html?${state.measure ? "measure=1&" : ""}run=1`);
    }

    return { run, start, next, scroll, type, frame, frames, sleep, random, post, log, traversing, load };
})();
