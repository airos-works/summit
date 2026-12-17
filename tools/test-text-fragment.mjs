// Tests resources/text-fragment/selection-link.js (#644) without a page: the
// text directive it makes for a flattened text and a selection, and that
// WebKit's matching algorithm (as the script runs it) finds the selection
// first. node tools/test-text-fragment.mjs [script]
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';
import { fileURLToPath } from 'node:url';

const path = process.argv[2] || fileURLToPath(new URL('../resources/text-fragment/selection-link.js', import.meta.url));
const { generate, find, lower } = runInNewContext(readFileSync(path, 'utf8'), {});
let failures = 0;
const expect = (condition, what) => {
    if (!condition) {
        console.error('FAIL: ' + what);
        ++failures;
    }
};
// The terms of a directive, decoded and lowered, as the browser parses them.
const parse = (directive) => {
    const parts = directive.replace(/^text=/, '').split(',');
    const terms = { prefix: '', start: '', end: '', suffix: '' };
    if (parts[0].endsWith('-')) terms.prefix = decodeURIComponent(parts.shift().slice(0, -1));
    if (parts.length && parts[parts.length - 1].startsWith('-')) terms.suffix = decodeURIComponent(parts.pop().slice(1));
    terms.start = decodeURIComponent(parts[0]);
    if (parts.length > 1) terms.end = decodeURIComponent(parts[1]);
    for (const key of Object.keys(terms)) terms[key] = lower(terms[key]);
    return terms;
};
// Selects `selected` (its nth occurrence) in text and checks the directive.
const check = (text, selected, expected, nth = 0, label = selected) => {
    let start = -1;
    for (let i = 0; i <= nth; ++i) start = text.indexOf(selected, start + 1);
    if (start < 0) throw new Error('no ' + selected);
    const end = start + selected.length;
    const directive = generate(text, start, end);
    if (expected !== undefined) expect(directive === expected, `${label}: ${directive} (expected ${expected})`);
    if (directive) {
        const match = find(lower(text), parse(directive));
        expect(match && match[0] === start && match[1] === end, `${label}: ${directive} matches ${JSON.stringify(match)}, not [${start}, ${end}]`);
    }
    return directive;
};

const page = [
    'Mount Everest',
    'Mount Everest is Earth\u2019s highest mountain above sea level, located in the Mahalangur Himal sub-range of the Himalayas.',
    'The China\u2013Nepal border runs across its summit point. Its elevation of 8,848.86 m was most recently established in 2020.',
    'Mount Everest attracts many climbers, including highly experienced mountaineers.',
].join('\n');

// Inside one paragraph: a few words, exactly.
check(page, 'highest mountain above sea level', 'text=highest%20mountain%20above%20sea%20level');
// A word that is elsewhere first: context until it is the first match.
check(page, 'Mount Everest', 'text=Mount%20Everest,-is', 1, 'second Mount Everest');
check(page, 'Mount Everest', 'text=Mount%20Everest,-attracts', 2, 'third Mount Everest');
check(page, 'Mount Everest', 'text=Mount%20Everest', 0, 'first Mount Everest');
// A long passage in one paragraph: a start and an end.
check(page, 'The China\u2013Nepal border runs across its summit point. Its elevation of 8,848.86 m was most recently',
    'text=The%20China%E2%80%93Nepal%20border,was%20most%20recently');
// Across two paragraphs.
check(page, 'Mahalangur Himal sub-range of the Himalayas.\nThe China\u2013Nepal border runs',
    'text=Mahalangur%20Himal%20sub%2Drange,China%E2%80%93Nepal%20border%20runs');
// Hyphens, commas and ampersands are escaped.
const symbols = 'Salt & pepper, well-known.\nOther text here.';
check(symbols, 'Salt & pepper, well-known.', 'text=Salt%20%26%20pepper%2C%20well%2Dknown.');
// Case and curly quotes do not tell matches apart (WebKit's finder folds them).
const cased = 'It\'s here.\nIT\u2019S HERE.';
check(cased, 'IT\u2019S HERE.', 'text=here.-,IT%E2%80%99S%20HERE.', 0, 'case-folded second');
// The same paragraph twice: context from the paragraph before.
const twice = 'Hello world\nHello world';
check(twice, 'Hello world', 'text=world-,Hello%20world', 1, 'repeated paragraph');
check(twice, 'Hello world', 'text=Hello%20world', 0, 'repeated paragraph, first');
// Nothing tells it apart: no directive.
expect(generate('a b a b', 4, 7) === null || find(lower('a b a b'), parse(generate('a b a b', 4, 7)))[0] === 4, 'ambiguous');
expect(generate('x\nx\nx', 2, 3) === 'text=x-,x', 'the paragraph before tells the middle one apart');
expect(generate('x\nx\nx', 4, 5) === null, 'nothing tells the last of three identical paragraphs apart');
// A start that recurs before the end: the end search goes on (WebKit's loop).
const long = 'one two three four five six seven eight nine ten eleven twelve one two three';
check(long, long, undefined, 0, 'long repeated words');
// Word boundaries: "cat" in "concatenate" is not a match.
check('concatenate the cat', 'cat', 'text=cat', 1);
// Prefix and suffix never come from past a block's edge, start and end never span one.
const directive = check(page, 'Its elevation of 8,848.86 m was most recently established in 2020.\nMount Everest attracts', undefined);
expect(directive && !decodeURIComponent(directive).includes('\n'), 'no term spans blocks');

if (failures) {
    console.error(`${failures} failure(s)`);
    process.exit(1);
}
console.log('text fragments: ok');
