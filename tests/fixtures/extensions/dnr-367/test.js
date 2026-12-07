'use strict';

// declarativeNetRequest #367 checks. Each result goes to the page (#results),
// to globalThis.dnr367Results and to the console as "[dnr-367] PASS|FAIL|INFO
// name detail"; the title ends as "DNR-367 passed/total" (INFO lines do not count).
const dnr = chrome.declarativeNetRequest;
const results = [];
globalThis.dnr367Results = results;

function record(name, ok, detail) {
    const status = ok === null ? 'INFO' : ok ? 'PASS' : 'FAIL';
    results.push({name, status, detail});
    const line = `${status} ${name}${detail === undefined ? '' : ' ' + JSON.stringify(detail)}`;
    console.log(`[dnr-367] ${line}`);
    document.getElementById('results').textContent += line + '\n';
}

// call: a function making the call. Bindings throw argument errors at once
// (before any promise), which a try around an awaited promise cannot catch.
async function outcome(call) {
    try {
        return {value: await call()};
    } catch (error) {
        return {error: String(error?.message ?? error)};
    }
}

const sleep = milliseconds => new Promise(resolve => setTimeout(resolve, milliseconds));

async function setSessionRules(rules) {
    const existing = await dnr.getSessionRules();
    return dnr.updateSessionRules({removeRuleIds: existing.map(rule => rule.id), addRules: rules});
}

async function matchedIds(request, options) {
    const result = await (options === undefined ? dnr.testMatchOutcome(request) : dnr.testMatchOutcome(request, options));
    return result.matchedRules.map(rule => rule.ruleId).sort((a, b) => a - b);
}

const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

const block = (id, condition) => ({id, priority: 1, action: {type: 'block'}, condition});

// Accepted alone, each.
const acceptedRules = [
    ['excludedRequestMethods', block(101, {urlFilter: '||methods.test^', resourceTypes: ['xmlhttprequest'], excludedRequestMethods: ['post']})],
    ['responseHeaders', block(102, {urlFilter: '||headers.test^', responseHeaders: [{header: 'content-type', values: ['text/html*']}]})],
    ['excludedResponseHeaders', block(103, {urlFilter: '||headers2.test^', excludedResponseHeaders: [{header: 'x-frame-options'}]})],
    ['resourceTypes object', block(104, {urlFilter: '||object.test^', resourceTypes: ['object']})],
    ['resourceTypes webtransport+webbundle', block(105, {urlFilter: '||wt.test^', resourceTypes: ['webtransport', 'webbundle']})],
    ['Firefox resource types', block(106, {urlFilter: '||ff.test^', resourceTypes: ['beacon', 'imageset', 'json', 'web_manifest', 'xml_dtd', 'xslt', 'speculative', 'object_subrequest']})],
    ['initiatorDomains', block(107, {urlFilter: '||res.test^', initiatorDomains: ['init.test'], resourceTypes: ['image']})],
    ['regex (ab|cd)?', block(108, {regexFilter: '^https://alt\\.test/(ab|cd)?x', resourceTypes: ['image']})],
    ['regex (a|b|[0-9])+', block(109, {regexFilter: '^https://cls\\.test/(a|b|[0-9])+/', resourceTypes: ['image']})],
    ['regex a{40}', block(110, {regexFilter: '^https://count\\.test/a{40}', resourceTypes: ['image']})],
    ['regex (ab|c){2}', block(111, {regexFilter: '^https://pair\\.test/(ab|c){2}$', resourceTypes: ['image']})],
];

const rejectedRules = [
    ['regex (ab|cd)+', block(150, {regexFilter: '^https://x\\.test/(ab|cd)+x'})],
    ['regex a{100}', block(151, {regexFilter: '^https://x\\.test/a{100}'})],
    ['regex backreference', block(152, {regexFilter: '^https://x\\.test/(a)\\1'})],
    ['requestMethods overlapping excludedRequestMethods', block(153, {urlFilter: '||x.test^', requestMethods: ['get'], excludedRequestMethods: ['get']})],
    ['unknown request method', block(154, {urlFilter: '||x.test^', excludedRequestMethods: ['propfind']})],
    ['unknown resource type', block(155, {urlFilter: '||x.test^', resourceTypes: ['bogus']})],
    ['responseHeaders without header', block(156, {urlFilter: '||x.test^', responseHeaders: [{values: ['a']}]})],
];

async function checkRules() {
    for (const [name, rule] of acceptedRules) {
        const result = await outcome(() => setSessionRules([rule]));
        record(`accepts ${name}`, !result.error, result.error);
    }
    for (const [name, rule] of rejectedRules) {
        const result = await outcome(() => setSessionRules([rule]));
        record(`rejects ${name}`, !!result.error, result.error);
    }
    const all = await outcome(() => setSessionRules(acceptedRules.map(([, rule]) => rule)));
    record('accepts all together', !all.error, all.error);
    const saved = await dnr.getSessionRules();
    record('getSessionRules keeps the new keys', saved.some(rule => rule.id === 101 && same(rule.condition.excludedRequestMethods, ['post']))
        && saved.some(rule => rule.id === 102 && rule.condition.responseHeaders?.[0]?.header === 'content-type'));
}

async function checkMatching() {
    const cases = [
        ['excludedRequestMethods: GET matches', {url: 'https://methods.test/a', type: 'xmlhttprequest', method: 'get'}, [101]],
        ['excludedRequestMethods: POST does not', {url: 'https://methods.test/a', type: 'xmlhttprequest', method: 'post'}, []],
        ['object matches', {url: 'https://object.test/a', type: 'object'}, [104]],
        ['webtransport never matches', {url: 'https://wt.test/a', type: 'webtransport'}, []],
        ['webbundle never matches', {url: 'https://wt.test/a', type: 'webbundle'}, []],
        ['Firefox beacon/web_manifest/xml_dtd as other', {url: 'https://ff.test/a', type: 'other'}, [106]],
        ['Firefox imageset as image', {url: 'https://ff.test/a', type: 'image'}, [106]],
        ['Firefox json as script', {url: 'https://ff.test/a', type: 'script'}, [106]],
        ['Firefox xslt as stylesheet', {url: 'https://ff.test/a', type: 'stylesheet'}, [106]],
        ['responseHeaders rules do not apply at request time', {url: 'https://headers.test/a', type: 'image'}, []],
        ['initiatorDomains: matching initiator', {url: 'https://res.test/a.png', type: 'image', initiator: 'https://init.test'}, [107]],
        ['initiatorDomains: subdomain initiator', {url: 'https://res.test/a.png', type: 'image', initiator: 'https://www.init.test'}, [107]],
        ['initiatorDomains: other initiator', {url: 'https://res.test/a.png', type: 'image', initiator: 'https://else.test'}, []],
        ['regex (ab|cd)? empty', {url: 'https://alt.test/x', type: 'image'}, [108]],
        ['regex (ab|cd)? ab', {url: 'https://alt.test/abx', type: 'image'}, [108]],
        ['regex (ab|cd)? cd', {url: 'https://alt.test/cdx', type: 'image'}, [108]],
        ['regex (ab|cd)? not twice', {url: 'https://alt.test/abcdx', type: 'image'}, []],
        ['regex class repetition', {url: 'https://cls.test/a1b9/', type: 'image'}, [109]],
        ['regex class repetition rejects others', {url: 'https://cls.test/c/', type: 'image'}, []],
        ['regex a{40}', {url: 'https://count.test/' + 'a'.repeat(40), type: 'image'}, [110]],
        ['regex a{40} needs 40', {url: 'https://count.test/' + 'a'.repeat(39), type: 'image'}, []],
        ['regex (ab|c){2} abc', {url: 'https://pair.test/abc', type: 'image'}, [111]],
        ['regex (ab|c){2} cc', {url: 'https://pair.test/cc', type: 'image'}, [111]],
        ['regex (ab|c){2} not c', {url: 'https://pair.test/c', type: 'image'}, []],
    ];
    for (const [name, request, expected] of cases) {
        const result = await outcome(() => matchedIds(request));
        record(`testMatchOutcome ${name}`, !result.error && same(result.value, expected), result.error ?? result.value);
    }
    const objectAsOther = await outcome(() => matchedIds({url: 'https://object.test/a', type: 'other'}));
    record('object rules also match other loads (WebCore has no object type)', null, objectAsOther.value ?? objectAsOther.error);

    const other = await outcome(() => dnr.testMatchOutcome({url: 'https://methods.test/a', type: 'xmlhttprequest'}, {includeOtherExtensions: true}));
    record('testMatchOutcome includeOtherExtensions', !other.error && other.value.matchedRules.some(rule => rule.ruleId === 101 && rule.extensionId === undefined),
        other.error ?? other.value);
    const othersAll = await outcome(() => dnr.testMatchOutcome({url: 'https://ads.example/ad.js', type: 'script'}, {includeOtherExtensions: true}));
    record('other extensions\' matches carry extensionId', null, othersAll.error ?? othersAll.value);
    const badOptions = await outcome(() => dnr.testMatchOutcome({url: 'https://a.test/', type: 'image'}, {includeOtherExtensions: 'yes'}));
    record('testMatchOutcome rejects a non-boolean includeOtherExtensions', !!badOptions.error, badOptions.error);
}

async function checkRegexSupport() {
    const cases = [
        [{regex: '^https://x\\.test/(ab|cd)?x'}, {isSupported: true}],
        [{regex: '[a-z]{3}\\d+'}, {isSupported: true}],
        [{regex: '(ab|cd)+x'}, {isSupported: false, reason: 'syntaxError'}],
        [{regex: 'a{100}'}, {isSupported: false, reason: 'memoryLimitExceeded'}],
        [{regex: '(ab|cd|ef){8}'}, {isSupported: false, reason: 'memoryLimitExceeded'}],
        [{regex: '(a)\\1'}, {isSupported: false, reason: 'syntaxError'}],
        [{regex: '(a'}, {isSupported: false, reason: 'syntaxError'}],
        [{regex: '^https://x\\.test/(\\d+)', requireCapturing: true}, {isSupported: true}],
    ];
    for (const [options, expected] of cases) {
        const result = await outcome(() => dnr.isRegexSupported(options));
        record(`isRegexSupported ${JSON.stringify(options)}`, !result.error && same(result.value, expected), result.error ?? result.value);
    }
}

async function checkStaticRules() {
    const before = await outcome(() => dnr.getDisabledRuleIds({rulesetId: 'static_a'}));
    // The last run leaves rule 3 disabled: after a restart this shows it persisted.
    record('disabled static rules from the last run (expect [3] after the first run)', null, before.error ?? before.value);
    await dnr.updateStaticRules({rulesetId: 'static_a', enableRuleIds: [1, 2, 3]});
    let ids = await dnr.getDisabledRuleIds({rulesetId: 'static_a'});
    record('getDisabledRuleIds empty after enabling', same(ids, []), ids);
    record('static rule 2 matches', same(await matchedIds({url: 'https://static-two.test/a.png', type: 'image'}), [2]));

    await dnr.updateStaticRules({rulesetId: 'static_a', disableRuleIds: [2]});
    ids = await dnr.getDisabledRuleIds({rulesetId: 'static_a'});
    record('getDisabledRuleIds after disabling 2', same(ids, [2]), ids);
    record('disabled static rule 2 no longer matches', same(await matchedIds({url: 'https://static-two.test/a.png', type: 'image'}), []));
    record('static rule 1 still matches', same(await matchedIds({url: 'https://static-one.test/a.png', type: 'image'}), [1]));

    await dnr.updateStaticRules({rulesetId: 'static_a', disableRuleIds: [1], enableRuleIds: [1, 2]});
    ids = await dnr.getDisabledRuleIds({rulesetId: 'static_a'});
    record('enable wins over disable', same(ids, []), ids);
    record('static rule 2 matches again', same(await matchedIds({url: 'https://static-two.test/a.png', type: 'image'}), [2]));

    const badRuleset = await outcome(() => dnr.updateStaticRules({rulesetId: 'nope', disableRuleIds: [1]}));
    record('updateStaticRules rejects an unknown ruleset', !!badRuleset.error, badRuleset.error);
    const badIds = await outcome(() => dnr.updateStaticRules({rulesetId: 'static_a', disableRuleIds: ['x']}));
    record('updateStaticRules rejects non-integer ids', !!badIds.error, badIds.error);
    const tooMany = await outcome(() => dnr.updateStaticRules({rulesetId: 'static_a', disableRuleIds: Array.from({length: 5001}, (_, index) => index + 1000)}));
    record('updateStaticRules enforces 5000 disabled rules', !!tooMany.error, tooMany.error);

    await dnr.updateStaticRules({rulesetId: 'static_a', disableRuleIds: [3]});
}

async function checkActionCount() {
    const tab = await chrome.tabs.getCurrent();
    await dnr.setExtensionActionOptions({displayActionCountAsBadgeText: false});
    const refused = await outcome(() => dnr.setExtensionActionOptions({tabUpdate: {tabId: tab.id, increment: 1}}));
    record('tabUpdate needs displayActionCountAsBadgeText', !!refused.error, refused.error);

    const enabled = await outcome(() => dnr.setExtensionActionOptions({displayActionCountAsBadgeText: true, tabUpdate: {tabId: tab.id, increment: 2}}));
    record('displayActionCountAsBadgeText + tabUpdate in one call', !enabled.error, enabled.error);
    let text = await chrome.action.getBadgeText({tabId: tab.id});
    record('badge shows the count', text === '2', text);
    await dnr.setExtensionActionOptions({tabUpdate: {tabId: tab.id, increment: -1}});
    text = await chrome.action.getBadgeText({tabId: tab.id});
    record('negative increment', text === '1', text);

    const badTab = await outcome(() => dnr.setExtensionActionOptions({tabUpdate: {tabId: 987654, increment: 1}}));
    record('tabUpdate rejects an unknown tab', !!badTab.error, badTab.error);
    const badIncrement = await outcome(() => dnr.setExtensionActionOptions({tabUpdate: {tabId: tab.id, increment: 1.5}}));
    record('tabUpdate rejects a fractional increment', !!badIncrement.error, badIncrement.error);

    await dnr.setExtensionActionOptions({displayActionCountAsBadgeText: false});
    text = await chrome.action.getBadgeText({tabId: tab.id});
    record('turning the option off clears the count', text === '', text);
}

async function waitForTab(tabId) {
    for (let i = 0; i < 100; ++i) {
        const tab = await chrome.tabs.get(tabId);
        if (tab.status === 'complete')
            return tab;
        await sleep(100);
    }
    return chrome.tabs.get(tabId);
}

// Real loads of site/ (needs ?site=http://127.0.0.1:8367/).
async function checkLiveLoads(site) {
    const other = site.replace('127.0.0.1', 'localhost');
    await dnr.getMatchedRules(); // Start recording before changing the rules.
    await dnr.setExtensionActionOptions({displayActionCountAsBadgeText: true});
    await setSessionRules([
        block(201, {urlFilter: `|${site}m367/`, resourceTypes: ['xmlhttprequest'], excludedRequestMethods: ['post']}),
        block(202, {urlFilter: `|${other}i367/y.png`, resourceTypes: ['image'], initiatorDomains: ['127.0.0.1']}),
        block(203, {urlFilter: `|${other}f367/`, resourceTypes: ['sub_frame'], initiatorDomains: ['127.0.0.1']}),
        block(204, {urlFilter: `|${other}i367/x.png?srcdoc`, resourceTypes: ['image'], initiatorDomains: ['127.0.0.1']}),
        // Never matches: the frame's images are initiated by localhost.
        block(205, {urlFilter: `|${other}`, resourceTypes: ['image'], excludedInitiatorDomains: ['127.0.0.1', 'localhost']}),
    ]);
    // Exercise the first parser loads as soon as updateSessionRules resolves.
    const start = Date.now();
    const tab = await chrome.tabs.create({url: site, active: false});
    await waitForTab(tab.id);
    await sleep(1500);
    const counts = {};
    for (const rule of (await dnr.getMatchedRules({tabId: tab.id, minTimeStamp: start})).rulesMatchedInfo)
        counts[rule.rule.ruleId] = (counts[rule.rule.ruleId] ?? 0) + 1;
    record('live: GET fetch blocked once, POST not (load method)', counts[201] === 1, counts);
    record('live: image initiated by the page (202)', counts[202] >= 1, counts);
    record('live: sub_frame initiated by the page (203)', counts[203] >= 1, counts);
    record('live: image from a srcdoc frame has the page\'s origin as initiator (204)', counts[204] >= 1, counts);
    record('live: excludedInitiatorDomains (205) never matched', !counts[205], counts);
    const title = (await chrome.tabs.get(tab.id)).title;
    record('live: page saw GET blocked, POST reach the server', /GET blocked/.test(title) && /POST reached/.test(title), title);
    let text = await chrome.action.getBadgeText({tabId: tab.id});
    record('live: badge counts the blocked loads', Number(text) >= 4, text);

    await chrome.tabs.update(tab.id, {url: site});
    await waitForTab(tab.id);
    await sleep(1500);
    const again = await chrome.action.getBadgeText({tabId: tab.id});
    record('live: navigation resets the count (same count, not doubled)', again === text, {before: text, after: again});

    await chrome.tabs.remove(tab.id);
    await dnr.setExtensionActionOptions({displayActionCountAsBadgeText: false});
}

(async () => {
    const site = new URL(location.href).searchParams.get('site');
    for (const check of [checkRules, checkMatching, checkRegexSupport, checkStaticRules, checkActionCount]) {
        try {
            await check();
        } catch (error) {
            record(`${check.name} threw`, false, String(error?.message ?? error));
        }
    }
    if (site) {
        try {
            await checkLiveLoads(site.endsWith('/') ? site : site + '/');
        } catch (error) {
            record('checkLiveLoads threw', false, String(error?.message ?? error));
        }
    }
    await setSessionRules([]);
    const counted = results.filter(result => result.status !== 'INFO');
    document.title = `DNR-367 ${counted.filter(result => result.status === 'PASS').length}/${counted.length}`;
    globalThis.dnr367Done = true;
})();
