/*
 * Summit's procedural cosmetic filters (issues #318 and #321). MIT licence.
 * Summit's own code, written from the documented filter syntax
 * (https://github.com/gorhill/uBlock/wiki/Procedural-cosmetic-filters).
 *
 * This file is one function expression. The engine runs
 *     (<this file>)(["div.post:has-text(/promoted/i):upward(2)", ...]);
 * at document start, in an isolated world, in every frame whose host has
 * procedural filters: each string is what follows "##" (or "#?#"). The
 * document may have no element yet. It never throws: a filter it cannot read
 * is skipped and the others work.
 *
 * Supported: :has() :not() (procedural arguments; plain CSS ones stay native)
 * :has-text() :min-text-length() :upward() :nth-ancestor() :matches-attr()
 * :matches-css() :matches-css-before() :matches-css-after() :matches-media()
 * :matches-path() :matches-prop() :xpath() :others() :shadow() :watch-attr()
 * :spath(), CSS after an operator ("div:has-text(x) > span"), the actions
 * :remove() :style() :remove-attr() :remove-class(), and the aliases :if()
 * :if-not() :-abp-has() :-abp-contains() :contains() and AdGuard's :-ext-*.
 *
 * Matching elements are hidden with an inline "display: none !important"
 * (put back when the page resets it, taken off when they stop matching).
 * After the first pass, one MutationObserver queues what changed and a pass
 * per frame looks again only where that can make a difference.
 */
(function summitProcedural(filterTexts, testHooks) {
    'use strict';

    const DEBUG = false;         // one console.debug with counts after the DOMContentLoaded pass
    const MAX_QUEUE = 1000;      // changed nodes queued before a pass re-checks everything
    const MAX_DIRTY = 4000;      // changed elements and their ancestors, likewise
    const MAX_FIGHTS = 32;       // times a style is put back on one element after the page resets it
    const RECHECK_MS = 1000;     // delay of the complete re-check that undoes stale hiding

    const doc = document;
    const win = window;
    const now = () => (win.performance ? win.performance.now() : Date.now());
    const scratch = doc.createDocumentFragment();
    const ORDERED_SNAPSHOT = 7; // XPathResult.ORDERED_NODE_SNAPSHOT_TYPE

    function validCss(selector) {
        if (!selector) return false;
        try {
            scratch.querySelector(selector);
            return true;
        } catch (e) {
            return false;
        }
    }

    // ---- Reading filters ------------------------------------------------

    const OPS = {
        'has': 'has', 'if': 'has', '-abp-has': 'has', '-ext-has': 'has',
        'not': 'not', 'if-not': 'not',
        'has-text': 'has-text', 'contains': 'has-text', '-abp-contains': 'has-text',
        '-ext-contains': 'has-text', '-ext-has-text': 'has-text',
        'upward': 'upward', '-ext-upward': 'upward',
        'nth-ancestor': 'nth-ancestor', '-ext-nth-ancestor': 'nth-ancestor',
        'min-text-length': 'min-text-length',
        'matches-css': 'matches-css', '-ext-matches-css': 'matches-css',
        'matches-css-before': 'matches-css-before', '-ext-matches-css-before': 'matches-css-before',
        'matches-css-after': 'matches-css-after', '-ext-matches-css-after': 'matches-css-after',
        'matches-attr': 'matches-attr', '-ext-matches-attr': 'matches-attr',
        'matches-prop': 'matches-prop', 'matches-property': 'matches-prop', '-ext-matches-property': 'matches-prop',
        'matches-media': 'matches-media', 'matches-path': 'matches-path',
        'xpath': 'xpath', '-ext-xpath': 'xpath',
        'others': 'others', 'shadow': 'shadow', 'watch-attr': 'watch-attr', 'spath': 'spath',
        'remove': 'remove', 'style': 'style', 'remove-attr': 'remove-attr', 'remove-class': 'remove-class',
    };
    // Operators that only let the whole set through or not.
    const GATES = new Set(['path', 'media', 'watch']);
    // Operators that keep or drop each element itself, by what is in or on it.
    const SELF = new Set(['has', 'not', 'text', 'minlen', 'mcss', 'attr', 'prop', 'media', 'path', 'watch']);
    // CSS whose matches can change without a change in or above the element.
    const STRUCTURAL = /[+~]|:(?:nth-|first-|last-|only-|empty)/i;

    // End (exclusive) of the regular expression literal at s[i] === "/", or -1.
    function regexEnd(s, i) {
        let inClass = false;
        for (let j = i + 1; j < s.length; j++) {
            const c = s[j];
            if (c === '\\') j++;
            else if (inClass) inClass = c !== ']';
            else if (c === '[') inClass = true;
            else if (c === '/') return j + 1;
        }
        return -1;
    }

    // Index after the ")" that closes the "(" at s[open], or -1. A quote opens
    // a string only where a value can start, so that the apostrophe in
    // ":has-text(Don't)" is text.
    function closeParen(s, open) {
        if (s[open + 1] === '/') {
            let j = regexEnd(s, open + 1);
            if (j > 0) {
                while (/[a-z]/i.test(s[j] || '')) j++;
                while (s[j] === ' ') j++;
                if (s[j] === ')') return j + 1;
            }
        }
        let depth = 0, quote = '';
        for (let i = open; i < s.length; i++) {
            const c = s[i];
            if (c === '\\') i++;
            else if (quote) { if (c === quote) quote = ''; }
            else if ((c === '"' || c === "'") && /[\s(=,:[]/.test(s[i - 1])) quote = c;
            else if (c === '(') depth++;
            else if (c === ')' && --depth === 0) return i + 1;
        }
        return -1;
    }

    // The selector without what is inside brackets, parentheses and strings,
    // to look for top-level combinators and commas.
    function flatten(s) {
        let out = '', depth = 0, quote = '';
        for (let i = 0; i < s.length; i++) {
            const c = s[i];
            if (c === '\\') { i++; if (!depth && !quote) out += 'x'; }
            else if (quote) { if (c === quote) quote = ''; }
            else if (c === '"' || c === "'") quote = c;
            else if (c === '(' || c === '[') depth++;
            else if (c === ')' || c === ']') depth--;
            else if (!depth) out += c;
        }
        return out;
    }

    // "a; b" outside strings and parentheses.
    function splitTop(s, separator) {
        const out = [];
        let depth = 0, quote = '', from = 0;
        for (let i = 0; i < s.length; i++) {
            const c = s[i];
            if (c === '\\') i++;
            else if (quote) { if (c === quote) quote = ''; }
            else if (c === '"' || c === "'") quote = c;
            else if (c === '(') depth++;
            else if (c === ')') depth--;
            else if (c === separator && !depth) { out.push(s.slice(from, i)); from = i + 1; }
        }
        out.push(s.slice(from));
        return out;
    }

    function unquote(s) {
        const q = s[0];
        if (s.length > 1 && (q === '"' || q === "'") && s[s.length - 1] === q)
            return s.slice(1, -1).replace(/\\([\\"'])/g, '$1');
        return s;
    }

    // A needle: /regex/flags, or text (quotes optional) found anywhere in
    // the value, or equal to all of it when exact.
    function needle(arg, exact) {
        const text = unquote(arg.trim());
        const m = /^\/([\s\S]+)\/([dgimsuvy]*)$/.exec(text);
        if (m) {
            try {
                return new RegExp(m[1], m[2].replace(/[gy]/g, ''));
            } catch (e) {
                return null;
            }
        }
        return exact ? { literal: text, test: (s) => s === text } : { literal: text, test: (s) => s.includes(text) };
    }

    // Splits a procedural selector into CSS runs and operators: [{css},
    // {op, arg}, {css}, ...]. Native :has()/:not() stay in the CSS.
    function split(s) {
        const parts = [];
        let css = '', quote = '', bracket = 0;
        for (let i = 0; i < s.length;) {
            const c = s[i];
            if (c === '\\') { css += s.slice(i, i + 2); i += 2; continue; }
            if (quote) { if (c === quote) quote = ''; }
            else if (c === '"' || c === "'") quote = c;
            else if (c === '[') bracket++;
            else if (c === ']') bracket--;
            else if (c === ':' && !bracket && s[i + 1] !== ':' && s[i - 1] !== ':') {
                const name = /^[-\w]+/.exec(s.slice(i + 1, i + 48));
                const open = name ? i + 1 + name[0].length : -1;
                if (name && s[open] === '(') {
                    const end = closeParen(s, open);
                    if (end < 0) return null;
                    const op = OPS[name[0].toLowerCase()], arg = s.slice(open + 1, end - 1);
                    if (op && procedural(op, arg)) {
                        // "div :has-text(x)" and "div > :has-text(x)": any element there
                        if (/[\s>+~]$/.test(css) && (css.trim() || parts.length)) css += '*';
                        parts.push({ css }, { op, arg });
                        css = '';
                    } else {
                        css += ':' + (op === 'has' || op === 'not' ? op : name[0]) + '(' + arg + ')';
                    }
                    i = end;
                    continue;
                }
            }
            css += c;
            i++;
        }
        if (quote || bracket) return null;
        parts.push({ css });
        return parts;
    }

    // :has() and :not() are procedural only when CSS cannot take the argument.
    function procedural(op, arg) {
        if (op !== 'has' && op !== 'not') return true;
        const inner = split(arg);
        // :scope is the element tested here, but the root to CSS.
        return !inner || inner.length > 1 || /:scope\b/.test(arg) || !validCss(':' + op + '(' + arg + ')');
    }

    // How CSS that follows an operator is applied to each element: "self"
    // (".ad", ":not(.x)"), "down" (" span", "> span") or "anchor" ("+ div",
    // ".ad > span"), which needs the element's place among its siblings.
    function cssTask(sel) {
        const flat = flatten(sel), lead = sel.trimStart()[0];
        if (flat.includes(',') || !validCss(':scope' + sel)) return null;
        let mode = 'anchor';
        if (lead === '>' || (/^\s/.test(sel) && lead !== '+' && lead !== '~')) mode = 'down';
        else if (!/[\s>+~]/.test(flat)) mode = 'self';
        return { kind: 'spath', sel, mode };
    }

    function attrArg(arg) {
        let i;
        if (arg[0] === '"' || arg[0] === "'") {
            for (i = 1; i < arg.length && arg[i] !== arg[0]; i++) {
                if (arg[i] === '\\') i++;
            }
            i++;
        } else if (arg[0] === '/') {
            i = regexEnd(arg, 0);
            if (i < 0) return null;
            while (/[a-z]/i.test(arg[i] || '')) i++;
        } else {
            i = arg.indexOf('=');
            if (i < 0) i = arg.length;
        }
        const name = needle(arg.slice(0, i), true), rest = arg.slice(i).trim();
        if (!name || (rest && rest[0] !== '=')) return null;
        const value = rest ? needle(rest.slice(1), true) : null;
        return rest && !value ? null : { name, value };
    }

    // :style() declarations, refused when they could load something or hide
    // a script (the limits uBlock Origin documents). Each keeps the longhands
    // it sets, to check that they are still in place and to undo them.
    let probe = null;
    function declarations(text) {
        if (!text || /url\s*\(|image-set\s*\(|expression\s*\(|javascript:|\/\*|\*\/|\\|\/\//i.test(text)) return null;
        probe = probe || doc.createElement('div').style;
        const out = [];
        for (const part of splitTop(text, ';')) {
            const decl = part.trim();
            if (!decl) continue;
            const k = decl.indexOf(':');
            if (k < 1) return null;
            let prop = decl.slice(0, k).trim(), value = decl.slice(k + 1).trim(), prio = '';
            const important = /\s*!\s*important\s*$/i.exec(value);
            if (important) {
                prio = 'important';
                value = value.slice(0, important.index);
            }
            if (!prop.startsWith('--')) prop = prop.toLowerCase();
            probe.cssText = '';
            probe.setProperty(prop, value, prio);
            const longhands = [];
            for (let i = 0; i < probe.length; i++) {
                const name = probe.item(i);
                longhands.push([name, probe.getPropertyValue(name), probe.getPropertyPriority(name)]);
            }
            if (!value || !longhands.length) return null;
            out.push({ prop, value, prio, longhands });
        }
        return out.length ? out : null;
    }

    function task(op, arg, nested) {
        switch (op) {
        case 'has': case 'not': case 'shadow': {
            const sub = arg && compile(arg, true);
            return sub && { kind: op, sub };
        }
        case 'has-text': {
            const re = needle(arg, false);
            return re && { kind: 'text', re };
        }
        case 'min-text-length':
            return /^\d+$/.test(arg) && +arg > 0 && { kind: 'minlen', n: +arg };
        case 'upward': case 'nth-ancestor':
            if (/^\d+$/.test(arg)) return +arg >= 1 && +arg <= 255 && { kind: 'up', n: +arg };
            return op === 'upward' && !/^[>+~]/.test(arg) && validCss(arg) && { kind: 'upsel', sel: arg };
        case 'matches-css': case 'matches-css-before': case 'matches-css-after': {
            let pseudo = op === 'matches-css' ? null : '::' + op.slice(12);
            const m = /^:{0,2}(before|after)\s*,\s*/i.exec(arg);
            if (m) {
                if (pseudo) return null;
                pseudo = '::' + m[1].toLowerCase();
                arg = arg.slice(m[0].length);
            }
            const k = arg.indexOf(':'), prop = arg.slice(0, k).trim();
            if (k < 1 || !/^-{0,2}[a-zA-Z][-\w]*$/.test(prop)) return null;
            const re = needle(arg.slice(k + 1), true);
            return re && { kind: 'mcss', pseudo, prop: prop.startsWith('--') ? prop : prop.toLowerCase(), re };
        }
        case 'matches-attr': {
            const a = arg && attrArg(arg);
            return a && { kind: 'attr', name: a.name, value: a.value };
        }
        case 'matches-prop': {
            const k = arg.indexOf('='), chain = (k < 0 ? arg : arg.slice(0, k)).trim();
            if (!/^[\w$]+(\.[\w$]+)*$/.test(chain)) return null;
            const value = k < 0 ? null : needle(arg.slice(k + 1), true);
            return (k < 0 || value) && { kind: 'prop', chain: chain.split('.'), value };
        }
        case 'matches-media': {
            if (!arg || typeof win.matchMedia !== 'function') return null;
            const mql = win.matchMedia(arg);
            return (mql.media !== 'not all' || /^not all$/i.test(arg)) && { kind: 'media', mql };
        }
        case 'matches-path': {
            const re = needle(arg, false);
            return re && { kind: 'path', re };
        }
        case 'xpath':
            try {
                return arg && { kind: 'xpath', expr: doc.createExpression(arg, null) };
            } catch (e) {
                return null;
            }
        case 'others':
            return !arg && !nested && { kind: 'others' };
        case 'watch-attr': {
            const names = arg ? arg.split(',').map((n) => unquote(n.trim())) : [];
            return names.every((n) => /^[-\w:.]+$/.test(n)) && { kind: 'watch', names };
        }
        case 'spath':
            return arg && cssTask(arg);
        case 'remove':
            return !arg && { action: 'remove' };
        case 'style': {
            const decls = declarations(arg);
            return decls && { action: 'style', decls };
        }
        case 'remove-attr': case 'remove-class': {
            const re = arg && needle(arg, true);
            return re && (!re.literal || /^[-\w:.]+$/.test(re.literal)) && { action: op, re };
        }
        }
        return null;
    }

    // {prefix, tasks, action}: a nested selector (the argument of :has(),
    // :not(), :shadow()) is relative to the element it is tested on.
    function compile(text, nested) {
        const parts = split(text);
        if (!parts) return null;
        const c = { prefix: parts[0].css.trim(), tasks: [], action: null };
        // ":has(:scope + a)" is ":has(+ a)".
        if (nested && /^:scope(?=\s|[>+~]|$)/.test(c.prefix)) c.prefix = c.prefix.slice(6).trim();
        for (let k = 1; k < parts.length; k++) {
            const p = parts[k];
            if (c.action) {
                if (p.op || p.css.trim()) return null; // an action comes last
            } else if (p.op) {
                const t = task(p.op, p.arg.trim(), nested);
                if (!t || (t.action && nested)) return null;
                if (t.action) c.action = t;
                else c.tasks.push(t);
            } else if (p.css.trim()) {
                const t = cssTask(p.css);
                if (!t) return null;
                c.tasks.push(t);
            }
        }
        if (!nested && !c.prefix) {
            // ":matches-path(/x/) .ad": the gates hold for the whole document,
            // so the CSS after them is where the search starts.
            const k = c.tasks.findIndex((t) => !GATES.has(t.kind));
            if (k >= 0 && c.tasks[k].kind === 'spath' && !/^[>+~]/.test(c.tasks[k].sel.trim())) {
                c.prefix = c.tasks[k].sel.trim();
                c.tasks.splice(k, 1);
            }
        }
        if (c.prefix) {
            const relative = /^[>+~]/.test(c.prefix);
            if (relative && !nested) return null;
            if (!validCss(relative ? ':scope ' + c.prefix : c.prefix)) return null;
            if (c.tasks.length && flatten(c.prefix).includes(',')) return null;
            if (nested) {
                c.sel = ' ' + c.prefix;
                c.mode = /^[+~]/.test(c.prefix) ? 'anchor' : 'down';
            }
        }
        return c;
    }

    function survey(c, info) {
        if (STRUCTURAL.test(c.prefix)) info.global = true;
        for (const t of c.tasks) {
            switch (t.kind) {
            case 'has': case 'not': survey(t.sub, info); break;
            case 'shadow': info.global = true; survey(t.sub, info); break;
            case 'xpath': info.global = true; break;
            case 'others': info.global = info.ready = true; break;
            case 'text': case 'minlen': info.text = true; break;
            case 'mcss': info.mcss = true; break;
            case 'path': info.path = true; break;
            case 'media': info.mqls.push(t.mql); break;
            case 'watch': info.watch.push(t.names); break;
            case 'spath': if (STRUCTURAL.test(t.sel)) info.global = true; break;
            }
        }
    }

    const HIDE = { action: 'style', decls: [{ prop: 'display', value: 'none', prio: 'important',
        longhands: [['display', 'none', 'important']] }] };

    function compileFilter(text) {
        const c = text && compile(text, false);
        if (!c || (!c.prefix && !c.tasks.length)) return null;
        const info = { global: !c.prefix, ready: false, text: false, mcss: false, path: false, mqls: [], watch: [] };
        survey(c, info);
        return {
            text, prefix: c.prefix, tasks: c.tasks, action: c.action || HIDE,
            global: info.global, ready: info.ready, info,
            self: c.tasks.every((t) => SELF.has(t.kind) || (t.kind === 'spath' && t.mode === 'self')),
            owned: new Set(), hits: 0, dead: false,
        };
    }

    // ---- Matching -------------------------------------------------------

    function unique(nodes) {
        const seen = new Set();
        for (const n of nodes) if (n) seen.add(n);
        return Array.from(seen);
    }

    function flat(nodes, fn) {
        const out = [];
        for (const n of nodes) {
            const list = fn(n);
            for (let i = 0; i < list.length; i++) out.push(list[i]);
        }
        return unique(out);
    }

    function position(el) {
        let k = 1;
        for (let p = el.previousElementSibling; p; p = p.previousElementSibling) k++;
        return k;
    }

    // CSS applied from one node: see cssTask() for the modes. The document
    // or a shadow root (no element to scope to) only takes "down".
    function relQuery(node, sel, mode) {
        if (node.nodeType !== 1) {
            if (mode !== 'down') return [];
            const inner = sel.trim(), child = inner[0] === '>';
            const list = Array.from(node.querySelectorAll(child ? inner.slice(1) : inner));
            return child ? list.filter((e) => e.parentNode === node) : list;
        }
        if (mode === 'self') return node.matches(sel) ? [node] : [];
        if (mode === 'down') return Array.from(node.querySelectorAll(':scope' + sel));
        const parent = node.parentElement;
        if (parent) return Array.from(parent.querySelectorAll(':scope > :nth-child(' + position(node) + ')' + sel));
        return node === doc.documentElement ? Array.from(doc.querySelectorAll(':root' + sel)) : [];
    }

    function start(c, context) {
        return c.prefix ? relQuery(context, c.sel, c.mode) : [context];
    }

    function exists(sub, node) {
        return run(sub, start(sub, node)).length > 0;
    }

    function xpath(expr, node) {
        const result = expr.evaluate(node, ORDERED_SNAPSHOT, null), out = [];
        for (let i = 0; i < result.snapshotLength; i++) {
            const n = result.snapshotItem(i);
            if (n.nodeType === 1) out.push(n);
        }
        return out;
    }

    function propMatches(node, t) {
        let v = node;
        for (const key of t.chain) {
            if (v === null || v === undefined) return false;
            v = v[key];
        }
        return v !== undefined && (!t.value || t.value.test(String(v)));
    }

    // Everything but the subjects, their ancestors and their descendants:
    // the topmost such elements, which hides the rest with them.
    const UNSEEN = /^(?:head|script|style|link|meta|title|base|noscript|template)$/;
    function others(nodes) {
        const subjects = new Set(nodes.filter((n) => n.nodeType === 1)), above = new Set(), out = [];
        if (!subjects.size || !doc.documentElement) return out;
        for (const s of subjects) {
            for (let p = s.parentElement; p && !above.has(p); p = p.parentElement) above.add(p);
        }
        (function walk(el) {
            for (let c = el.firstElementChild; c; c = c.nextElementSibling) {
                if (subjects.has(c)) continue;
                if (above.has(c)) walk(c);
                else if (!UNSEEN.test(c.localName)) out.push(c);
            }
        })(doc.documentElement);
        return out;
    }

    function step(t, nodes) {
        switch (t.kind) {
        case 'has': return nodes.filter((n) => exists(t.sub, n));
        case 'not': return nodes.filter((n) => !exists(t.sub, n));
        case 'text': return nodes.filter((n) => t.re.test(n.textContent || ''));
        case 'minlen': return nodes.filter((n) => (n.textContent || '').length >= t.n);
        case 'up':
            return unique(nodes.map((n) => {
                for (let i = 0; n && i < t.n; i++) n = n.parentElement;
                return n;
            }));
        case 'upsel': return unique(nodes.map((n) => n.parentElement && n.parentElement.closest(t.sel)));
        case 'mcss':
            return nodes.filter((n) => n.nodeType === 1
                && t.re.test(win.getComputedStyle(n, t.pseudo).getPropertyValue(t.prop)));
        case 'attr':
            return nodes.filter((n) => n.nodeType === 1 && Array.prototype.some.call(n.attributes,
                (a) => t.name.test(a.name) && (!t.value || t.value.test(a.value))));
        case 'prop': return nodes.filter((n) => propMatches(n, t));
        case 'media': return t.mql.matches ? nodes : [];
        case 'path': return t.re.test(win.location.pathname + win.location.search) ? nodes : [];
        case 'watch': return nodes;
        case 'xpath': return flat(nodes, (n) => xpath(t.expr, n));
        case 'others': return others(nodes);
        case 'shadow':
            return flat(nodes, (n) => {
                const root = n.shadowRoot; // open roots only
                if (!root) return [];
                watchShadow(root);
                return run(t.sub, start(t.sub, root));
            });
        case 'spath':
            if (t.mode === 'self') return nodes.filter((n) => n.nodeType === 1 && n.matches(t.sel));
            return flat(nodes, (n) => relQuery(n, t.sel, t.mode));
        }
        return [];
    }

    function run(c, nodes) {
        for (const t of c.tasks) {
            if (!nodes.length) break;
            nodes = step(t, nodes);
        }
        return nodes;
    }

    // The filter over the whole document, or from the given candidates.
    function evaluate(f, candidates) {
        const nodes = candidates || (f.prefix ? Array.from(doc.querySelectorAll(f.prefix)) : [doc]);
        return run(f, nodes);
    }

    // ---- Actions --------------------------------------------------------

    // element -> {attr: it had a style attribute, props: Map(longhand -> {decl,
    // value, prio, prev, prevPrio, owners: Set of filters, fights})}
    const styles = new WeakMap();
    let styling = false;
    let own = null, gone = null; // what the running pass changed itself

    function sameLonghand(el, rec, name) {
        return el.style.getPropertyValue(name) === rec.value && el.style.getPropertyPriority(name) === rec.prio;
    }

    function styleOn(f, el) {
        let entry = styles.get(el);
        if (!entry) {
            entry = { attr: el.hasAttribute('style'), props: new Map() };
            styles.set(el, entry);
        }
        for (const decl of f.action.decls) {
            let differs = false;
            for (const [name, value, prio] of decl.longhands) {
                let rec = entry.props.get(name);
                if (!rec) {
                    rec = { prev: el.style.getPropertyValue(name), prevPrio: el.style.getPropertyPriority(name),
                        owners: new Set(), fights: 0 };
                    entry.props.set(name, rec);
                }
                Object.assign(rec, { decl, value, prio });
                rec.owners.add(f);
                differs = differs || !sameLonghand(el, rec, name);
            }
            if (differs) {
                el.style.setProperty(decl.prop, decl.value, decl.prio);
                own.add(el);
            }
        }
        if (!f.owned.has(el)) {
            f.owned.add(el);
            f.hits++;
        }
        styling = true;
    }

    function styleOff(f, el) {
        f.owned.delete(el);
        const entry = styles.get(el);
        if (!entry) return;
        for (const [name, rec] of Array.from(entry.props)) {
            if (!rec.owners.delete(f) || rec.owners.size) continue;
            entry.props.delete(name);
            if (!sameLonghand(el, rec, name)) continue; // the page has its own value there now
            if (rec.prev) el.style.setProperty(name, rec.prev, rec.prevPrio);
            else el.style.removeProperty(name);
            own.add(el);
        }
        if (!entry.props.size) {
            styles.delete(el);
            if (!entry.attr && !el.style.length) el.removeAttribute('style');
        }
    }

    // The page changed the style attribute of an element we style.
    function reassert(el) {
        const entry = styles.get(el);
        if (!entry) return;
        const decls = new Set();
        for (const [name, rec] of entry.props) {
            if (sameLonghand(el, rec, name) || rec.fights >= MAX_FIGHTS) continue;
            rec.fights++;
            rec.prev = el.style.getPropertyValue(name); // what to give back later
            rec.prevPrio = el.style.getPropertyPriority(name);
            decls.add(rec.decl);
        }
        for (const decl of decls) el.style.setProperty(decl.prop, decl.value, decl.prio);
        if (decls.size) own.add(el);
    }

    // Applies a filter's action to what it matched. A complete result also
    // undoes styling of elements that no longer match; so does a partial one
    // for candidates that a SELF filter re-checked.
    function settle(f, nodes, complete, scope) {
        const act = f.action;
        if (act.action === 'style') {
            const hit = new Set();
            for (const n of nodes) {
                if (n.nodeType !== 1) continue;
                hit.add(n);
                styleOn(f, n);
            }
            if (complete) {
                for (const el of Array.from(f.owned)) if (!hit.has(el)) styleOff(f, el);
            } else if (scope) {
                for (const el of scope) if (f.owned.has(el) && !hit.has(el)) styleOff(f, el);
            }
            return;
        }
        for (const n of nodes) {
            if (n.nodeType !== 1) continue;
            if (act.action === 'remove') {
                if (n === doc.documentElement || !n.parentNode) continue;
                gone.add(n);
                n.remove();
                f.hits++;
                continue;
            }
            let names;
            if (act.action === 'remove-attr') {
                names = act.re.literal !== undefined ? (n.hasAttribute(act.re.literal) ? [act.re.literal] : [])
                    : Array.prototype.map.call(n.attributes, (a) => a.name).filter((a) => act.re.test(a));
                for (const name of names) n.removeAttribute(name);
            } else {
                names = Array.prototype.filter.call(n.classList, (c) => act.re.test(c));
                if (names.length) n.classList.remove(...names);
            }
            if (names.length) {
                own.add(n);
                f.hits++;
            }
        }
    }

    // ---- Compiling the list ---------------------------------------------

    const filters = [], invalid = [], seen = new Set();
    for (const text of Array.isArray(filterTexts) ? filterTexts : []) {
        if (typeof text !== 'string' || seen.has(text)) continue;
        seen.add(text);
        let f = null;
        try {
            f = compileFilter(text.trim());
        } catch (e) {
            f = null;
        }
        if (f) filters.push(f);
        else invalid.push(text);
    }

    let usesText = false, usesCss = false, usesPath = false, watchAll = false;
    const watchNames = new Set(), mqls = [];
    for (const f of filters) {
        usesText = usesText || f.info.text;
        usesCss = usesCss || f.info.mcss;
        usesPath = usesPath || f.info.path;
        mqls.push(...f.info.mqls);
        for (const names of f.info.watch) {
            if (!names.length) watchAll = true;
            for (const n of names) watchNames.add(n);
        }
    }

    // ---- Keeping up with the page ---------------------------------------

    let observer = null, options = null, optionsKey = '';
    const shadowRoots = new Set();
    let pending = false, frame = 0, timer = 0, nextAt = 0;
    let full = true;                     // the next pass re-checks everything
    let added = [], touched = [], restyle = [];
    let recheck = new Set();             // filters to re-check completely in the next pass
    const recheckSoon = new Set();
    let recheckTimer = 0;
    let lastPath = win.location.pathname + win.location.search;
    let reported = false;
    const OVERFLOW = {};

    function watch() {
        const opts = { childList: true, subtree: true };
        if (usesText) opts.characterData = true;
        if (watchAll) opts.attributes = true;
        else if (styling || watchNames.size) {
            opts.attributes = true;
            opts.attributeFilter = (styling ? ['style'] : []).concat(Array.from(watchNames));
        }
        const key = JSON.stringify(opts);
        if (key === optionsKey) return;
        options = opts;
        optionsKey = key;
        observer.observe(doc, opts);
        for (const root of shadowRoots) observer.observe(root, opts);
    }

    function watchShadow(root) {
        if (shadowRoots.has(root)) return;
        shadowRoots.add(root);
        observer.observe(root, options);
    }

    // The MutationObserver callback: only queues.
    function queue(records) {
        let any = false;
        for (const r of records) {
            if (r.type === 'attributes') {
                const el = r.target, name = r.attributeName;
                if (name === 'style' && styles.has(el)) {
                    restyle.push(el);
                    any = true;
                }
                if (watchAll || watchNames.has(name)) {
                    if (!full) added.push(el);
                    any = true;
                }
            } else if (r.type === 'childList') {
                const list = r.addedNodes;
                any = any || list.length > 0 || r.removedNodes.length > 0;
                if (full) continue;
                for (let i = 0; i < list.length; i++) {
                    const n = list[i];
                    if (n.nodeType === 1) {
                        added.push(n);
                        if (usesCss && (n.localName === 'style' || n.localName === 'link')) full = true;
                    } else if (usesText && n.nodeType === 3) {
                        touched.push(r.target);
                    }
                }
                if (r.removedNodes.length) touched.push(r.target);
            } else {
                any = true;
                if (!full) touched.push(r.target);
            }
        }
        if (added.length + touched.length > MAX_QUEUE) full = true;
        if (full) {
            added = [];
            touched = [];
        }
        if (any) schedule();
    }

    // One pass per frame at most, before it is painted; a pass that took
    // long holds the next one back (at most a fifth of the time in passes).
    function schedule() {
        if (pending) return;
        pending = true;
        const wait = nextAt - now();
        if (wait > 1) {
            timer = setTimeout(kick, wait);
            return;
        }
        if (typeof win.requestAnimationFrame === 'function') frame = win.requestAnimationFrame(kick);
        timer = setTimeout(kick, frame ? 200 : 0); // frames do not come in hidden pages
    }

    function kick() {
        if (!pending) return;
        pending = false;
        if (frame) win.cancelAnimationFrame(frame);
        clearTimeout(timer);
        frame = timer = 0;
        pass();
    }

    function runNow() {
        pending = true;
        kick();
    }

    // Changed elements and all their ancestors (in the document, not in a
    // shadow tree), and the topmost added ones, whose insides are searched.
    function collect() {
        const roots = added, changed = touched;
        added = [];
        touched = [];
        const set = new Set(), top = [];
        const mark = (el) => {
            const chain = [];
            for (; el && !set.has(el); el = el.parentElement) {
                chain.push(el);
                if (!el.parentElement && el.parentNode !== doc) return false;
            }
            for (const e of chain) set.add(e);
            return true;
        };
        if (roots.length) {
            const all = new Set();
            for (const n of roots) if (n.isConnected) all.add(n);
            for (const n of all) {
                let p = n.parentElement;
                while (p && !all.has(p)) p = p.parentElement;
                if (!p && mark(n)) top.push(n);
            }
        }
        for (const n of changed) {
            const el = n.nodeType === 1 ? n : n.parentElement;
            if (el && el.isConnected) mark(el);
        }
        if (set.size > MAX_DIRTY) return OVERFLOW;
        return { set, roots: top, any: roots.length + changed.length > 0 };
    }

    function candidates(f, dirty) {
        const out = new Set();
        for (const el of dirty.set) if (el.matches(f.prefix)) out.add(el);
        for (const root of dirty.roots) {
            const list = root.querySelectorAll(f.prefix);
            for (let i = 0; i < list.length; i++) out.add(list[i]);
        }
        return Array.from(out);
    }

    // Filters whose matches the partial passes cannot take back.
    function recheckLater(f) {
        recheckSoon.add(f);
        if (recheckTimer) return;
        recheckTimer = setTimeout(() => {
            recheckTimer = 0;
            for (const g of recheckSoon) recheck.add(g);
            recheckSoon.clear();
            schedule();
        }, RECHECK_MS);
    }

    let passes = 0;
    function pass() {
        const began = now();
        passes++;
        own = new Set();
        gone = new Set();
        try {
            if (restyle.length) {
                const list = restyle;
                restyle = [];
                for (const el of list) reassert(el);
            }
            let everything = full;
            full = false;
            const path = win.location.pathname + win.location.search;
            if (path !== lastPath) {
                lastPath = path;
                everything = everything || usesPath;
            }
            let dirty = null;
            if (!everything) {
                dirty = collect();
                if (dirty === OVERFLOW) everything = true;
            }
            if (everything) {
                added = [];
                touched = [];
            }
            const changed = everything || dirty.any;
            const again = recheck;
            recheck = new Set();
            const ready = doc.readyState !== 'loading';
            for (const f of filters) {
                if (f.dead || (f.ready && !ready)) continue;
                try {
                    if (everything || again.has(f) || (changed && f.global)) {
                        settle(f, evaluate(f, null), true, null);
                    } else if (changed && dirty.set.size) {
                        const found = candidates(f, dirty);
                        if (!found.length) continue;
                        settle(f, evaluate(f, found), false, f.self ? found : null);
                        if (f.action.action === 'style' && f.owned.size && (!f.self || f.owned.size > 256))
                            recheckLater(f);
                    }
                } catch (e) {
                    f.dead = true; // never again for this document
                }
            }
            if (DEBUG && ready && !reported) {
                reported = true;
                console.debug('Summit procedural filters:', filters.length, 'in use,', invalid.length, 'skipped,',
                    filters.reduce((n, f) => n + f.hits, 0), 'elements');
            }
        } catch (e) {
            // a pass never throws into the page
        } finally {
            // Drop the records of our own changes, keep the page's.
            const records = observer ? observer.takeRecords() : [];
            const mine = own, removed = gone;
            own = gone = null;
            if (observer && styling) watch();
            const theirs = records.filter((r) => !(r.type === 'attributes' ? mine.has(r.target)
                : r.type === 'childList' && !r.addedNodes.length
                    && Array.prototype.every.call(r.removedNodes, (n) => removed.has(n))));
            const ended = now(), took = ended - began;
            nextAt = took > 2 ? ended + 4 * took : 0;
            if (theirs.length) queue(theirs);
        }
    }

    function everythingSoon() {
        full = true;
        schedule();
    }

    try {
        if (filters.length) {
            observer = new MutationObserver(queue);
            watch();
            for (const mql of mqls) {
                if (mql.addEventListener) mql.addEventListener('change', everythingSoon);
                else if (mql.addListener) mql.addListener(everythingSoon);
            }
            if (usesPath) win.addEventListener('popstate', everythingSoon, true);
            if (doc.readyState === 'loading') {
                doc.addEventListener('DOMContentLoaded', () => {
                    full = true;
                    runNow();
                }, { capture: true, once: true });
            }
            if (doc.documentElement) runNow();
        }
    } catch (e) {
        // never throw into the engine
    }

    if (testHooks && typeof testHooks === 'object') {
        testHooks.filters = filters.map((f) => f.text);
        testHooks.invalid = invalid;
        testHooks.describe = (text) => {
            const f = compileFilter(text);
            if (!f) return null;
            const kinds = (c) => c.tasks.map((t) => (t.sub ? t.kind + '(' + (t.sub.prefix || '') + kinds(t.sub) + ')'
                : t.kind === 'spath' ? 'spath[' + t.mode + ']' + t.sel : t.kind)).join(',');
            return { prefix: f.prefix, tasks: kinds(f), action: f.action === HIDE ? 'hide' : f.action.action,
                global: f.global, self: f.self };
        };
        testHooks.flush = () => {
            if (observer) queue(observer.takeRecords());
            if (pending) kick();
        };
        testHooks.everything = () => {
            full = true;
            runNow();
        };
        testHooks.recheck = () => {
            for (const f of filters) recheck.add(f);
            runNow();
        };
        testHooks.hits = () => filters.reduce((n, f) => n + f.hits, 0);
        testHooks.passes = () => passes;
        testHooks.pending = () => pending;
    }
})
