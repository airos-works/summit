import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';
import { strictEqual } from 'node:assert';

const header = readFileSync(new URL('../src/core/PrintPaper.h', import.meta.url), 'utf8');
const script = header.split('R"JS(')[1].split(')JS"')[0];
class CSSPageRule {
    constructor(size, strong = false, selectorText = '') {
        this.style = { getPropertyValue: () => size, getPropertyPriority: () => strong ? 'important' : '' };
        this.selectorText = selectorText;
    }
}
class CSSImportRule {}
class CSSSupportsRule {}
class CSSMediaRule {
    constructor(mediaText, ...cssRules) {
        this.media = { mediaText };
        this.cssRules = cssRules;
    }
}
const page = (...args) => new CSSPageRule(...args);
const media = (...args) => new CSSMediaRule(...args);
function hint(...cssRules) {
    const document = { styleSheets: [{ get cssRules() { throw Error(); } }, { cssRules }] };
    return runInNewContext(script, { document, CSSPageRule, CSSMediaRule, CSSImportRule, CSSSupportsRule,
        matchMedia: media => ({ matches: media === 'all' }) });
}
strictEqual(hint(), '');
strictEqual(hint(page('landscape')), 'landscape');
strictEqual(hint(page('A5')), '41953,59528');
strictEqual(hint(media('print', page('A5 landscape')), media('screen', page('portrait'))), '59528,41953');
strictEqual(hint(page('landscape', true), page('auto')), 'landscape');
strictEqual(hint(page('landscape'), page('auto')), '');
strictEqual(hint(page('letter landscape'), page('a5', true, ':left')), '79200,61200');
strictEqual(hint(page('4in 6in')), '28800,43200');
strictEqual(hint(page('12pt')), '');
strictEqual(hint(page('999999in 6in')), '');
