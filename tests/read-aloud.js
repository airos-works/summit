// Run the actual bytes handed to WebKit, including the shared selection helper.
const { execFileSync } = require('node:child_process');
const { runInNewContext } = require('node:vm');
const script = execFileSync(process.argv[2], ['--read-aloud'], { encoding: 'utf8' });
function element(localName, lang, hidden = false) {
    return {
        nodeType: 1, localName, lang,
        getClientRects: () => hidden ? [] : [{}],
        getAttribute: key => key === 'lang' ? lang : '',
        closest(selector) {
            if (selector === '[lang]') return lang ? this : null;
            return selector.split(',').includes(localName) ? this : null;
        },
    };
}
const body = element('body'), article = element('article', 'fr-CA');
const doc = {
    documentElement: element('html', 'en'), body,
    querySelectorAll: selector => selector === 'iframe,frame' ? [] : [element('main', '', true), article],
    createTreeWalker: root => {
        const nodes = root === article ? [
            { data: 'Bonjour ', parentElement: article },
            { data: 'secret', parentElement: element('textarea') },
            { data: 'hidden', parentElement: element('p', '', true) },
            { data: 'le monde', parentElement: article },
        ] : [{ data: 'Elsewhere', parentElement: body }];
        return { nextNode: () => nodes.shift() };
    },
};
let selection = null;
const window = { document: doc, getSelection: () => selection,
    getComputedStyle: node => ({ visibility: 'visible', webkitTextSecurity: node.security || 'none' }) };
function check(text, language = '', selected = false) {
    const actual = runInNewContext(script, { window, document: doc });
    if (actual.text !== text || actual.language !== language || actual.selected !== selected)
        throw Error('Wrong speech result, length=' + actual.text.length + ' language=' + actual.language);
}
check('Bonjour le monde', 'fr-CA');
doc.querySelectorAll = () => [];
check('Elsewhere', 'en');
const select = (text, node) => ({ rangeCount: 1, isCollapsed: false, toString: () => text, anchorNode: node });
selection = select('   Guten Morgen ', element('span', 'de'));
check('Guten Morgen', 'de', true);
selection = select('a'.repeat(99999) + '😀end', body);
check('a'.repeat(99999), 'en', true);
const input = Object.assign(element('input'), { type: 'password', selectionStart: 1, selectionEnd: 4, value: '12345' });
doc.activeElement = input;
check('');
input.type = 'text';
input.getAttribute = key => key === 'autocomplete' ? 'one-time-code' : '';
check('');
input.getAttribute = () => '';
input.security = 'disc';
check('');
input.security = 'none';
check('234', 'en', true);
selection = null;
input.selectionEnd = 1;
check('');
doc.activeElement = element('iframe');
check('');
const sub = { documentElement: element('html', 'es') };
doc.activeElement.contentDocument = sub;
doc.activeElement.contentWindow = { ...window, document: sub, getSelection: () => select('Hola', body) };
check('Hola', 'es', true);
console.log('Read Aloud selection and page tests passed');
