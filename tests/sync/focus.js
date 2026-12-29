// Exercise the actual desktop lists and Windows and Android chooser scripts.
const assert = require('assert').strict;
const {execFileSync} = require('child_process');
const vm = require('vm');

class Input {
    constructor(type, name) {
        this.type = type;
        this.name = name;
        this.isConnected = true;
        this.offsetWidth = 120;
    }
    get value() { return this.text || ''; }
    set value(value) { this.text = value; }
    getAttribute(key) { return this[key] || ''; }
    getBoundingClientRect() { return {width: 120, height: 28}; }
    dispatchEvent() {}
}

const settle = () => new Promise(resolve => setImmediate(resolve));

async function check(source, login, nativeList = false) {
    const field = login ? new Input('text', 'username') : new Input('search', 'q');
    const password = new Input('password', 'password');
    const fields = login ? [field, password] : [field];
    const events = {};
    const document = {
        activeElement: field,
        hasFocus: () => true,
        querySelectorAll: selector => selector === 'input[type=password]' ? [] : fields,
        addEventListener: (type, handler) => (events[type] || (events[type] = [])).push(handler),
    };
    const answers = [], messages = [];
    const handler = {
        postMessage(text) {
            const message = JSON.parse(text);
            messages.push(message);
            if (message.type !== 'field') return Promise.resolve('');
            return new Promise(resolve => answers.push(resolve));
        }
    };
    const window = {
        isSecureContext: true, innerWidth: 1000, origin: 'https://example.org',
        webkit: {messageHandlers: {summitPasswords: handler, summitAutoFill: handler}},
        addEventListener() {}
    };
    window.top = window;
    vm.runInNewContext(source, {
        window, self: window, document, performance: {now: () => 10}, setTimeout() {},
        HTMLInputElement: Input, HTMLSelectElement: class {}, HTMLTextAreaElement: class {},
        getComputedStyle: () => ({visibility: 'visible', opacity: 1}), Event: class {}
    });
    const send = (type, key, isTrusted = true, target = field) => {
        for (const listener of events[type] || []) listener({type, key, isTrusted, target});
    };
    const refocus = () => { send('focusout'); send('focusin'); };
    send('mousedown', null, false);
    send('focusin');
    await settle();
    assert.equal(answers.length, 0);
    send('keydown', 'Tab');
    send('focusin');
    await settle();
    assert.equal(answers.length, 1);
    assert.equal(messages[0].frameOrigin, window.origin);
    assert.equal(messages[0].topFrame, true);
    if (nativeList) {
        answers.shift()(JSON.stringify({historyValue: 'sample'}));
        await settle();
        assert.equal(field.value, 'sample');
        // An embedded page can submit without ever asking for a menu.
        window.top = {};
        window.origin = 'https://frame.example.org';
        field.value = 'edited';
        send('input');
        for (const listener of events.submit) listener({target: document});
        const submission = messages.find(m => m.type === 'submit');
        assert.equal(submission.frameOrigin, window.origin);
        assert.equal(submission.topFrame, false);
        assert.deepEqual(submission.history, [['q', 'edited']]);
        return;
    }
    refocus();
    await settle();
    assert.equal(answers.length, 1);
    answers.shift()(''); // Cancel
    await settle();
    refocus();
    await settle();
    assert.equal(answers.length, 0);
    send('keydown', 'ArrowDown');
    await settle();
    assert.equal(answers.length, 1);
    refocus();
    answers.shift()(JSON.stringify(login ? {username: 'sample', password: 'synthetic'} : {historyValue: 'sample'}));
    await settle();
    assert.equal(field.value, 'sample');
    if (login) assert.equal(password.value, 'synthetic');
    send('keydown', 'Tab');
    refocus();
    await settle();
    assert.equal(answers.length, 0, 'moving through filled fields must not show a new dialog');
    send('mousedown');
    await settle();
    assert.equal(answers.length, 1);
    document.activeElement = null;
    answers.shift()(JSON.stringify({username: 'other', password: 'unused', historyValue: 'other'}));
    await settle();
    assert.equal(field.value, 'sample', 'never fill an abandoned field');
    if (!login) return;
    // A typed name and Tab: the password is typed next, so nothing may ask.
    password.value = '';
    field.value = 'typed';
    send('input');
    send('keydown', 'Tab');
    send('focusin', null, true, password);
    await settle();
    assert.equal(answers.length, 0, 'typing on with Tab must not show a dialog');
    send('keydown', 'ArrowDown', true, password);
    await settle();
    assert.equal(answers.length, 1);
    // A name the page itself put there (a filled one) was not typed.
    answers.shift()('');
    await settle();
    send('input', null, false);
    send('focusout', null, true, password);
    send('keydown', 'Tab');
    send('focusin', null, true, password);
    await settle();
    assert.equal(answers.length, 1);
}

const [login, form, list] = JSON.parse(execFileSync(process.argv[2], ['--scripts'], {encoding: 'utf8'}));
Promise.all([check(login, true), check(form, false), check(list, false, true)]).catch(error => {
    console.error(error);
    process.exitCode = 1;
});
