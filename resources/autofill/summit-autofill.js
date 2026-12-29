// Summit's autofill helper (#487), for Android (wpeview's PageAutofill.java) and Linux (linux/common/Passwords.cpp).
// It runs in every frame, in a script world of its own ("summit-autofill"), so the page's scripts neither see it, nor
// the values it fills, nor its message handler. It tells the browser of the login fields that get the focus, the values
// typed in them and when the form is sent; the browser fills them with what the person picked in its own interface
// (Android's autofill service, Linux's saved-password menu). A fill comes only as the answer to this frame's own message
// about the fields it described: never to another frame or a later document.
(() => {
    'use strict';
    const handler = window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.summitAutofill;
    if (!handler || window.summitAutofillHelper)
        return;
    window.summitAutofillHelper = true;

    const TEXT_TYPES = new Set(['text', 'email', 'tel', 'password', 'number']);
    const LOGIN_TOKENS = /\b(username|email|current-password|new-password|one-time-code|webauthn)\b/;
    const MAX_FIELDS = 20;
    const token = (crypto.randomUUID ? crypto.randomUUID() : String(Math.random()).slice(2)) + '';
    const isTop = window === window.top;
    const valueSetter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set;

    // The fields of the last description, by index, and its number: a fill names both.
    let fields = [];
    let generation = 0;
    // Whether the person clicked or pressed Enter in the described form after a password was typed or filled.
    let submitPending = false;
    let submitTimer = 0;

    function inputOf(node) {
        return node instanceof HTMLInputElement && TEXT_TYPES.has(node.type) ? node : null;
    }

    function shown(el) {
        if (!el.isConnected || el.disabled || el.type === 'hidden')
            return false;
        const rect = el.getBoundingClientRect();
        if (rect.width < 2 || rect.height < 2)
            return false;
        const style = getComputedStyle(el);
        return style.visibility !== 'hidden' && style.display !== 'none';
    }

    function scopeFields(el) {
        let list;
        if (el.form)
            list = Array.from(el.form.elements);
        else
            list = Array.from(el.getRootNode().querySelectorAll('input')).filter(input => !input.form);
        list = list.map(inputOf).filter(input => input && (input === el || shown(input)));
        if (list.length > MAX_FIELDS) {
            const at = list.indexOf(el);
            const start = Math.max(0, Math.min(at - MAX_FIELDS / 2, list.length - MAX_FIELDS));
            list = list.slice(start, start + MAX_FIELDS);
        }
        return list;
    }

    function autocompleteOf(el) {
        return (el.getAttribute('autocomplete') || '').toLowerCase().trim().slice(0, 100);
    }

    function isLoginScope(el, list) {
        return el.type === 'password' || el.type === 'email' || LOGIN_TOKENS.test(autocompleteOf(el))
            || list.some(input => input.type === 'password');
    }

    function labelOf(el) {
        const label = (el.labels && el.labels[0] && el.labels[0].textContent) || el.getAttribute('aria-label') || '';
        return label.replace(/\s+/g, ' ').trim().slice(0, 100);
    }

    // Rectangles in the frame's visual viewport, in CSS pixels scaled by the pinch zoom of the top frame.
    function rectOf(el) {
        const r = el.getBoundingClientRect();
        const vv = window.visualViewport;
        const scale = vv ? vv.scale : 1;
        const x = vv ? vv.offsetLeft : 0, y = vv ? vv.offsetTop : 0;
        return [(r.left - x) * scale, (r.top - y) * scale, r.width * scale, r.height * scale];
    }

    function hasPasswordValue() {
        return fields.some(el => el.type === 'password' && el.isConnected && el.value);
    }

    function send(message) {
        message.token = token;
        message.origin = self.origin;
        message.top = isTop;
        return handler.postMessage(JSON.stringify(message));
    }

    function describe(focused, entered) {
        const list = scopeFields(focused);
        if (!isLoginScope(focused, list))
            return false;
        fields = list;
        const gen = ++generation;
        const form = focused.form;
        send({
            t: 'focus', entered, gen,
            scale: isTop && window.visualViewport ? window.visualViewport.scale : 1,
            form: form ? (form.getAttribute('name') || form.id || '').slice(0, 100) : '',
            fields: list.map((el, i) => ({
                i, type: el.type, name: (el.name || '').slice(0, 100), id: (el.id || '').slice(0, 100),
                ac: autocompleteOf(el), label: labelOf(el), ph: (el.placeholder || '').slice(0, 100),
                max: el.maxLength > 0 ? el.maxLength : 0, min: el.minLength > 0 ? el.minLength : 0,
                rules: el.type === 'password' ? (el.getAttribute('passwordrules') || '').slice(0, 500) : '', value: el.value.slice(0, 1000), focused: el === focused,
                rect: rectOf(el),
            })),
        }).then(answer => fill(answer, gen), () => {});
        return true;
    }

    function setValue(el, value) {
        valueSetter.call(el, value);
        el.dispatchEvent(new Event('input', { bubbles: true, composed: true }));
        el.dispatchEvent(new Event('change', { bubbles: true }));
    }

    function fill(answer, gen) {
        if (!answer || gen !== generation)
            return;
        let data;
        try {
            data = JSON.parse(answer);
        } catch (e) {
            return;
        }
        if (!data || data.gen !== gen || !data.fill)
            return;
        for (const [key, value] of Object.entries(data.fill)) {
            const el = fields[Number(key)];
            if (el && el.isConnected && !el.disabled && !el.readOnly && typeof value === 'string')
                setValue(el, value);
        }
        // Ready for another pick of the person, as long as the field keeps the focus.
        const active = focusedInput();
        if (active && fields.includes(active))
            describe(active, false);
    }

    function focusedInput() {
        let el = document.activeElement;
        while (el && el.shadowRoot && el.shadowRoot.activeElement)
            el = el.shadowRoot.activeElement;
        return inputOf(el);
    }

    function indexOfEvent(event) {
        const el = inputOf(event.composedPath()[0]);
        return el ? fields.indexOf(el) : -1;
    }

    function submitted() {
        if (!submitPending && !hasPasswordValue())
            return;
        submitPending = false;
        clearInterval(submitTimer);
        submitTimer = 0;
        send({ t: 'submit' }).catch(() => {});
        fields = [];
    }

    // A form sent without a submit event (a script's fetch): the password field goes, or is hidden, soon after the
    // person clicked or pressed Enter.
    function watchSubmit() {
        submitPending = true;
        clearInterval(submitTimer);
        let checks = 0;
        submitTimer = setInterval(() => {
            const password = fields.find(el => el.type === 'password');
            if (!password || !password.isConnected || !shown(password)) {
                submitted();
            } else if (++checks >= 10) {
                clearInterval(submitTimer);
                submitTimer = 0;
                submitPending = false;
            }
        }, 500);
    }

    window.addEventListener('focusin', event => {
        const el = inputOf(event.composedPath()[0]);
        if (el)
            describe(el, true);
    }, true);

    // The focus went into a frame: the top frame tells where that frame is, so the view can place its fields.
    const frameFocused = () => setTimeout(() => {
            const frame = document.activeElement;
            if (frame instanceof HTMLIFrameElement || frame instanceof HTMLFrameElement) {
                const rect = rectOf(frame);
                // The content box: the frame's border and padding are not part of its document.
                const style = getComputedStyle(frame);
                const scale = window.visualViewport ? window.visualViewport.scale : 1;
                rect[0] += (parseFloat(style.borderLeftWidth) + parseFloat(style.paddingLeft)) * scale;
                rect[1] += (parseFloat(style.borderTopWidth) + parseFloat(style.paddingTop)) * scale;
                send({ t: 'frame', rect, scale }).catch(() => {});
            }
        }, 0);
    if (isTop)
        window.addEventListener('blur', frameFocused);

    // A field the person leaves. The window losing the focus (to the autofill service's own list, the keyboard or
    // another app) blurs the field too, but it keeps its place as the document's active element.
    window.addEventListener('focusout', event => {
        const i = indexOfEvent(event);
        if (i < 0)
            return;
        const el = fields[i];
        setTimeout(() => {
            if (fields[i] === el && focusedInput() !== el)
                send({ t: 'blur', i }).catch(() => {});
        }, 0);
    }, true);

    window.addEventListener('input', event => {
        const i = indexOfEvent(event);
        if (i >= 0)
            send({ t: 'value', i, value: fields[i].value.slice(0, 1000) }).catch(() => {});
    }, true);

    window.addEventListener('submit', event => {
        const form = event.target;
        if (fields.some(el => el.form === form) && hasPasswordValue()) {
            submitPending = true;
            submitted();
        }
    }, true);

    window.addEventListener('click', event => {
        if (hasPasswordValue() && fields.length && event.composedPath().some(node =>
            node instanceof HTMLButtonElement || (node instanceof HTMLInputElement && node.type === 'submit')
            || (node instanceof Element && node.getAttribute('role') === 'button')))
            watchSubmit();
    }, true);

    window.addEventListener('keydown', event => {
        if (event.key === 'Enter' && indexOfEvent(event) >= 0 && hasPasswordValue())
            watchSubmit();
    }, true);

    // A subframe can leave without a top-level navigation. Withdraw its
    // offer after reporting any submission, even if the frame had focus.
    window.addEventListener('pagehide', () => {
        if (submitPending)
            submitted();
        if (fields.length) {
            ++generation;
            fields = [];
            send({ t: 'hide' }).catch(() => {});
        }
    }, true);
    window.addEventListener('pageshow', event => {
        if (event.persisted && document.hasFocus()) {
            const active = focusedInput();
            if (active)
                describe(active, true);
        }
    }, true);

    // On Linux the helper starts with the person (summit::WhenUserStarts, #614), during the event that started it,
    // which its listeners on the window do not hear: the field that has the focus, or the frame that took it.
    if (typeof summitStart === 'object' && summitStart && summitStart.event) {
        const start = summitStart.event;
        const active = focusedInput();
        if (active && (start.type === 'focusin' || start.type === 'pageshow' || start.composedPath()[0] === active))
            describe(active, true);
        if (isTop && start.type === 'blur')
            frameFocused();
    }
})();
