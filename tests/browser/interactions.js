// Mount a fresh subtree for each change. A failing case must leave the next
// one with the same document, viewport and focus it would have had alone.
export async function interactions(check, equal, frame) {
    function scenario(name, markup, run) {
        return check(name, async () => {
            const area = document.createElement('section');
            area.style.cssText = 'width:200px; position:relative';
            area.innerHTML = markup;
            document.body.append(area);
            try {
                await run(area, ...area.children);
            } finally {
                area.remove();
            }
        });
    }

    await scenario('aspect ratio', '<div style="aspect-ratio:4/3"></div>', (area, photo) => {
        equal(photo.offsetHeight, 150, 'reserved photo height');
        area.style.width = '120px';
        equal(photo.offsetHeight, 90, 'photo after resize');
        photo.style.maxHeight = '65px';
        equal(photo.offsetHeight, 65, 'height limit');
    });
    await scenario('logical edges', '<div></div>', (area, box) => {
        box.style.cssText = 'inline-size:60px;block-size:30px;border-inline-start:5px solid';
        equal(box.offsetWidth, 65, 'horizontal border box');
        box.style.writingMode = 'vertical-rl';
        equal(box.offsetWidth, 30, 'vertical block size');
        equal(box.offsetHeight, 65, 'vertical inline size');
        equal(Math.round(parseFloat(getComputedStyle(box).borderTopWidth)), 5, 'vertical start');
        box.dir = 'rtl';
        equal(Math.round(parseFloat(getComputedStyle(box).borderBottomWidth)), 5, 'reversed start');
    });
    await scenario('table', '<table style="width:100%;table-layout:fixed;border-spacing:0">' +
        '<tr><td colspan="2"></td></tr><tr><td></td><td></td></tr></table>', (area, table) => {
        const total = table.rows[0].cells[0];
        equal(total.offsetWidth, 200, 'spanning cell');
        equal(table.rows[1].cells[1].offsetWidth, 100, 'equal columns');
        total.colSpan = 1;
        total.style.cssText = 'width:60px;padding:0';
        table.rows[0].insertCell();
        equal(table.rows[1].cells[1].offsetWidth, 140, 'columns after header edit');
    });
    await scenario('float clearance', '<div style="float:left;width:50px;height:40px"></div>' +
        '<div style="clear:both;height:10px"></div>', (area, image, text) => {
        equal(text.offsetTop, 40, 'text clears float');
        image.style.display = 'none';
        equal(text.offsetTop, 0, 'clearance removed');
        equal(area.offsetHeight, 10, 'parent height');
    });
    await scenario('columns', '<div style="height:40px"></div><div style="height:40px"></div>', (area, a, b) => {
        area.style.cssText += ';columns:2;column-gap:20px;height:40px';
        equal(a.offsetWidth, 90, 'column width');
        equal(b.offsetLeft - a.offsetLeft, 110, 'overflow into next column');
        area.style.columns = '1';
        area.style.height = 'auto';
        equal(b.offsetTop - a.offsetTop, 40, 'back to one column');
    });
    await scenario('absolute inset', '<div style="position:absolute;inset:5px 15px 10px 25px"></div>', (area, badge) => {
        area.style.height = '70px';
        equal(badge.offsetWidth, 160, 'inline insets');
        equal(badge.offsetHeight, 55, 'block insets');
        area.style.width = '150px';
        equal(badge.offsetWidth, 110, 'containing block resize');
    });
    await scenario('resize observer', '<div></div>', async (area, box) => {
        const widths = [];
        let observer;
        try {
            await new Promise(resolve => {
                observer = new ResizeObserver(([entry]) => {
                    widths.push(entry.contentRect.width);
                    if (widths.length === 1) frame().then(() => { area.style.width = '80px'; });
                    else resolve();
                });
                observer.observe(box);
            });
            equal(widths.join(), '200,80', 'resize notifications');
        } finally {
            observer.disconnect();
        }
    });
    await scenario('stylesheet', '<style></style><div class="price"></div>', (area, style, price) => {
        const sheet = style.sheet;
        sheet.insertRule('.price {width: 88px}');
        equal(price.offsetWidth, 88, 'inserted rule');
        sheet.cssRules[0].style.width = '72px';
        equal(price.offsetWidth, 72, 'live CSSOM mutation');
        sheet.deleteRule(0);
        equal(price.offsetWidth, 200, 'removed rule');
    });
    await scenario('disclosure', '<details><summary>Shipping</summary><div>Tomorrow</div></details>', async (area, details) => {
        const summary = details.firstElementChild;
        const body = details.lastElementChild;
        const collapsed = details.offsetHeight;
        equal(collapsed, summary.offsetHeight, 'only summary visible');
        summary.click();
        await frame();
        equal(details.open, true, 'open state');
        equal(details.offsetHeight > collapsed && body.offsetHeight > 0, true, 'revealed content');
        summary.click();
        await frame();
        equal(details.offsetHeight, collapsed, 'closed again');
    });
    await scenario('inert focus', '<button>Back</button><section><button>Next</button></section>', (area, back, panel) => {
        const next = panel.firstElementChild;
        back.focus({preventScroll:true});
        panel.inert = true;
        next.focus({preventScroll:true});
        equal(document.activeElement, back, 'hidden step skipped');
        panel.inert = false;
        next.focus({preventScroll:true});
        equal(document.activeElement, next, 'active step reachable');
    });
    await scenario('dialog', '<dialog><button>OK</button></dialog>', (area, dialog) => {
        dialog.showModal();
        equal(dialog.matches(':modal'), true, 'modal top layer');
        dialog.close('accepted');
        equal(dialog.returnValue, 'accepted', 'dialog result');
        equal(dialog.open, false, 'closed');
    });
    await scenario('radio group', '<form><input type="radio" name="ship" value="day" checked>' +
        '<input type="radio" name="ship" value="night"></form>', (area, form) => {
        const group = form.elements.namedItem('ship');
        group[1].click();
        equal(group[0].checked, false, 'exclusive choice');
        equal(new FormData(form).get('ship'), 'night', 'submitted choice');
        form.reset();
        equal(group.value, 'day', 'initial choice restored');
    });
    await scenario('multiple select', '<select multiple><option selected>a</option><option>b</option>' +
        '<option selected>c</option></select>', (area, select) => {
        const selected = select.selectedOptions;
        equal(selected.length, 2, 'initial selection');
        select.remove(0);
        equal(selected.length, 1, 'live selection');
        equal(select.selectedIndex, 1, 'shifted index');
        select.value = 'b';
        equal(selected[0].value, 'b', 'replacement choice');
    });
    await scenario('number step', '<input type="number" min="1" max="9" step="2" value="4">', (area, input) => {
        equal(input.validity.stepMismatch, true, 'between steps');
        input.stepUp();
        equal(input.valueAsNumber, 5, 'next step');
        input.stepUp(5);
        equal(input.valueAsNumber, 9, 'upper limit');
        input.value = '0';
        equal(input.validity.rangeUnderflow, true, 'lower limit');
    });
    await scenario('event delegation', '<button><span>Add</span></button>', (area, button) => {
        const calls = [];
        area.addEventListener('click', () => calls.push('capture'), {capture:true, once:true});
        button.addEventListener('click', () => calls.push('button'));
        area.addEventListener('click', event => calls.push(event.target.localName));
        button.firstElementChild.click();
        button.click();
        equal(calls.join(), 'capture,button,span,button,button', 'capture, bubble and once');
    });
    await scenario('mutation records', '<div></div>', async (area, box) => {
        let observer;
        try {
            const records = await new Promise(resolve => {
                observer = new MutationObserver(resolve);
                observer.observe(area, {subtree:true, childList:true, attributeOldValue:true});
                box.className = 'pending';
                box.append('Ready');
                box.className = 'ready';
            });
            equal(records.map(r => r.type).join(), 'attributes,childList,attributes', 'batch order');
            equal(records[1].addedNodes[0].data, 'Ready', 'inserted text');
            equal(records[2].oldValue, 'pending', 'previous class');
        } finally {
            observer.disconnect();
        }
    });
    await scenario('editable range', '<div contenteditable>red <b>blue</b> sky</div>', (area, editor) => {
        const range = document.createRange();
        range.setStart(editor.firstChild, 2);
        range.setEnd(editor.lastChild, 1);
        const removed = range.extractContents();
        equal(removed.querySelector('b').textContent, 'blue', 'formatting retained');
        equal(editor.textContent, 'resky', 'range removed');
        range.insertNode(removed);
        equal(editor.textContent, 'red blue sky', 'fragment reinserted');
    });
    await check('file upload', async () => {
        const data = new FormData();
        data.append('note', 'first');
        data.append('note', 'second');
        data.append('photo', new Blob([new Uint8Array([0, 255, 65])]), 'tile.bin');
        const response = await fetch('/upload', {method:'POST', body:data});
        equal(response.status, 200, 'multipart fields, filename and binary bytes');
    });
    await check('blob URL', async () => {
        const url = URL.createObjectURL(new Blob(['a₿b'], {type:'text/plain'}));
        try {
            const response = await fetch(url);
            equal(response.headers.get('Content-Type'), 'text/plain', 'blob type');
            equal(await response.text(), 'a₿b', 'UTF-8 text');
        } finally {
            URL.revokeObjectURL(url);
        }
        equal(await fetch(url).then(() => false, () => true), true, 'revoked URL');
    });
    await check('stream', async () => {
        const stream = new ReadableStream({
            start(controller) {
                controller.enqueue(new Uint8Array([65, 226]));
                controller.enqueue(new Uint8Array([130, 172]));
                controller.close();
            }
        });
        const response = new Response(stream);
        const copy = response.clone();
        equal(await response.text(), 'A€', 'split character');
        equal(response.bodyUsed, true, 'consumed body');
        equal((await copy.arrayBuffer()).byteLength, 4, 'independent clone');
    });
    await check('channel', async () => {
        const {port1, port2} = new MessageChannel();
        try {
            const received = new Promise(resolve => { port1.onmessage = event => resolve(event.data); });
            const cart = new Map([['lines', [1, 2]]]);
            port2.postMessage(cart);
            cart.get('lines').pop();
            equal((await received).get('lines').join(), '1,2', 'structured clone at send time');
        } finally {
            port1.close();
            port2.close();
        }
    });
    await check('canvas compositing', async () => {
        const canvas = document.createElement('canvas');
        const ctx = canvas.getContext('2d');
        ctx.fillRect(0, 0, 50, 50);
        ctx.save();
        ctx.globalCompositeOperation = 'destination-out';
        ctx.beginPath();
        ctx.arc(25, 25, 10, 0, Math.PI * 2);
        ctx.fill();
        ctx.restore();
        const alpha = x => ctx.getImageData(x, 25, 1, 1).data[3];
        equal(alpha(25), 0, 'transparent hole');
        equal(alpha(5), 255, 'opaque outside');
        ctx.fillRect(20, 20, 10, 10);
        equal(alpha(25), 255, 'original compositing restored');
    });
}
