// The script that looks for the words and the price in a watched page (#1376),
// run in a small stand-in for a document. page-watch.mjs TESTPROGRAM
import { execFileSync } from 'node:child_process';
import assert from 'node:assert/strict';
import vm from 'node:vm';

// The Windows CRT converts argv to the local code page. Keep the words in UTF-8.
const script = (kind, words = '') => execFileSync(process.argv[2], ['script', String(kind), '--stdin'], { encoding: 'utf8', input: words });
const [CHANGE, APPEARS, , BELOW] = [0, 1, 2, 3];

function run(source, { text = '', ld = [], meta = null, prices = [], password = false } = {}) {
  const element = ({ text, size, struck = false, hidden = false }) => ({
    childElementCount: 0, textContent: text, parentElement: null, getClientRects: () => hidden ? [] : [1], style: { fontSize: size + 'px', textDecorationLine: struck ? 'line-through' : 'none' } });
  const document = {
    title: 'A title', body: { innerText: text, querySelectorAll: () => prices.map(element) },
    querySelectorAll: selector => selector.includes('password') ? (password ? [element({ text: '', size: 1 })] : [])
      : selector.startsWith('script') ? ld.map(item => ({ textContent: typeof item === 'string' ? item : JSON.stringify(item) })) : meta === null ? [] : [{ content: meta }],
  };
  // What Track Changes finds is tested with a page of its own.
  const tracked = /const seen = JSON\.parse\(([\s\S]*?\}\)\(\))\);\r?\nconst words/;
  assert.match(source, tracked);
  source = source.replace(tracked, () => "const seen = { url: 'https://a.test/', hashes: [1] };\nconst words");
  return JSON.parse(vm.runInNewContext(source, { document, getComputedStyle: element => element.style }));
}

for (const kind of [0, 1, 2, 3]) new vm.Script(script(kind, 'x'));

const plain = run(script(CHANGE), { text: 'Secret text' });
assert.deepEqual(plain, { url: 'https://a.test/', hashes: [1], title: 'A title', password: false });
assert.equal(run(script(CHANGE), { password: true }).password, true);

const words = script(APPEARS, 'In  "Stock"');
assert.equal(run(words, { text: 'now IN\n "stock" again' }).has, true);
assert.equal(run(words, { text: 'in stock' }).has, false);
assert.ok(!JSON.stringify(run(words, { text: 'Secret "stock"' })).includes('Secret'));
assert.equal(run(script(APPEARS, 'ÉTÉ </script> \' ${x}'), { text: "l'été </SCRIPT> ' ${X}" }).has, true);

const price = script(BELOW);
assert.equal(run(price).price, null);
assert.equal(run(price, { ld: ['{broken', { '@graph': [{ '@type': 'Product', offers: { '@type': 'Offer', price: '1299.000' } }] }] }).price, 1299);
assert.equal(run(price, { ld: [{ '@type': 'Product', offers: [{ '@type': 'AggregateOffer', lowPrice: 12.5 }] }] }).price, 12.5);
assert.equal(run(price, { ld: [{ '@type': 'Article' }], meta: '49.90' }).price, 49.9);
assert.equal(run(price, { meta: '49,90', prices: [{ text: 'was € 99,00', size: 30, struck: true }, { text: 'Shipping $5', size: 12 }, { text: 'Now € 79,00!', size: 28 }, { text: '€ 1', size: 60, hidden: true }] }).price, '€ 79,00');
assert.equal(run(price, { prices: [{ text: '1 299,00 kr', size: 20 }] }).price, '1 299,00 kr');
assert.equal(run(price, { prices: [{ text: '5 stars', size: 20 }, { text: '2027', size: 40 }] }).price, null);
console.log('page watch script: all passed');
