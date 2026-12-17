// WhenUserStarts (#614): the helpers for the user's saved data start with the user's first trusted input, a sign-in
// field's focus, a frame message of theirs, the top frame's blur or a return from the back-forward cache with the
// focus; a page's own synthetic events never start them.
const assert = require('assert').strict;
const {execFileSync} = require('child_process');
const vm = require('vm');

class HTMLInputElement {
    constructor(attributes = {}, form = null) {
        this.attributes = attributes;
        this.form = form;
    }
    getAttribute(name) { return name in this.attributes ? this.attributes[name] : null; }
    getRootNode() { return this.root; }
}

function page(source, {passwordInDocument = false, top = true} = {}) {
    const listeners = {};
    const window = {
        started: [], forwarded: [],
        addEventListener(type, listener, options) {
            // On the window, before the page's own listeners; the window's own blur only, not every field's.
            assert.equal(options.capture, type !== 'blur');
            assert.ok(type !== 'blur' || top, 'the top frame\'s blur only');
            (listeners[type] || (listeners[type] = [])).push(listener);
        },
        removeEventListener(type, listener, capture) {
            assert.equal(capture, type !== 'blur');
            listeners[type] = (listeners[type] || []).filter(other => other !== listener);
        },
    };
    window.top = top ? window : {};
    const document = {
        hasFocus: () => true,
        querySelector: selector => selector === 'input[type=password]' && passwordInDocument ? {} : null,
    };
    vm.runInNewContext(source, {window, document, HTMLInputElement});
    const fire = (type, event = {}) => {
        const target = event.target || window;
        for (const listener of [...(listeners[type] || [])])
            listener({type, isTrusted: true, target, composedPath: () => [target], ...event});
    };
    const field = (attributes, form) => {
        const input = new HTMLInputElement(attributes, form);
        input.root = document;
        return input;
    };
    return {window, fire, field, listening: () => Object.values(listeners).reduce((sum, list) => sum + list.length, 0)};
}

const stub = JSON.parse(execFileSync(process.argv[2], ['--scripts'], {encoding: 'utf8'}))[3];
const startedBy = (test, expected) => {
    // (Arrays of the script's own context: compared as JSON.)
    assert.equal(JSON.stringify(test.window.started), JSON.stringify(expected ? [['a', expected], ['b', expected]] : []));
    if (expected) assert.equal(test.listening(), 0, 'its listeners go once it started');
};

// What a benchmark sends: synthetic input, a script's focus on a plain field, messages of other kinds, a frame's blur.
let test = page(stub, {top: false});
for (const type of ['pointerdown', 'mousedown', 'touchstart', 'keydown', 'beforeinput'])
    test.fire(type, {isTrusted: false});
test.fire('focusin', {target: test.field({})});
test.fire('focusin', {target: test.field({type: 'checkbox'})});
test.fire('message', {isTrusted: false, data: {type: 'state'}});
test.fire('message', {data: 'text'});
test.fire('blur');
test.fire('pageshow', {persisted: false});
assert.ok(test.listening() > 0);
startedBy(test, null);

// The user's own key or pointer press.
for (const type of ['pointerdown', 'mousedown', 'touchstart', 'keydown', 'beforeinput']) {
    test = page(stub);
    test.fire(type);
    startedBy(test, type);
    test.fire(type);
    startedBy(test, type);
}

// A sign-in field's focus, even from the page's script (trusted, as autofocus is).
for (const attributes of [{type: 'password'}, {type: 'EMAIL'}, {autocomplete: 'username webauthn'},
    {autocomplete: 'one-time-code'}]) {
    test = page(stub);
    test.fire('focusin', {target: test.field(attributes)});
    startedBy(test, 'focusin');
}
test = page(stub);
test.fire('focusin', {target: test.field({type: 'text'}, {querySelector: () => ({})})});
startedBy(test, 'focusin');
test = page(stub, {passwordInDocument: true});
test.fire('focusin', {target: test.field({})});
startedBy(test, 'focusin');

// A child frame's question: the helpers start and get the message, which a page could send too (it only asks
// where a frame is).
test = page(stub);
const question = {__summitPasskeyFrame: 'where', id: '1'};
test.fire('message', {isTrusted: false, data: question});
startedBy(test, 'message');
assert.equal(JSON.stringify(test.window.forwarded), JSON.stringify([question]));
test = page(stub);
test.fire('message', {data: {__summitAutoFillFrame: 'where', id: '2'}});
startedBy(test, 'message');

// The top frame losing the focus (to a frame), and a page back from the cache with the focus.
test = page(stub);
test.fire('blur');
startedBy(test, 'blur');
test = page(stub);
test.fire('pageshow', {persisted: true});
startedBy(test, 'pageshow');
