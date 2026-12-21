import assert from 'node:assert/strict';
import fs from 'node:fs/promises';

const [port, url, sheet] = process.argv.slice(2);
const tabs = await (await fetch('http://127.0.0.1:' + port + '/json/list')).json();
const socket = new WebSocket(tabs.find(tab => tab.type === 'page').webSocketDebuggerUrl);
await new Promise((resolve, reject) => {
    socket.onopen = resolve;
    socket.onerror = reject;
});
const pending = new Map();
let next = 0;
socket.onmessage = ({data}) => {
    const message = JSON.parse(data);
    const task = pending.get(message.id);
    if (!task) return;
    pending.delete(message.id);
    if (message.error) task.reject(message.error);
    else task.resolve(message.result);
};
function cdp(method, params = {}) {
    return new Promise((resolve, reject) => {
        const id = ++next;
        pending.set(id, {resolve, reject});
        socket.send(JSON.stringify({id, method, params}));
    });
}
async function evaluate(expression) {
    const response = await cdp('Runtime.evaluate', {expression, awaitPromise: true, returnByValue: true});
    if (response.exceptionDetails) throw new Error(response.exceptionDetails.exception?.description);
    return response.result.value;
}
async function wait(expression) {
    for (let i = 0; i < 80; ++i) {
        if (await evaluate(expression)) return;
        await new Promise(resolve => setTimeout(resolve, 125));
    }
    assert.fail('Timed out: ' + expression);
}
const frame = "document.querySelector('iframe')";
const body = frame + '?.contentDocument';
const pay = body + "?.querySelector('#pay')";
const field = "document.querySelector('#comment')";
const mode = "document.querySelector('#mode')";
const marks = "document.querySelector('#marks')";
const form = "document.querySelector('form')";
const target = "document.querySelector('#target').textContent";
const color = "(() => {const e = " + pay + ";return e && e.ownerDocument.defaultView.getComputedStyle(e).color})()";
const sent = "document.querySelector('#status').textContent === 'Feedback sent.'";
const stateRevision = "(await (await fetch('state')).json()).revision";

async function mouse(type, point, buttons = 0) {
    await cdp('Input.dispatchMouseEvent', {type, ...point, buttons,
        button: type === 'mouseMoved' && !buttons ? 'none' : 'left', clickCount: 1});
}
async function point(expression, position = 'middle') {
    return evaluate(`(() => {
        const rect = (${expression}).getBoundingClientRect();
        const iframe = ${frame}.getBoundingClientRect();
        const x = ${JSON.stringify(position)} === 'start' ? rect.left + 1 :
            ${JSON.stringify(position)} === 'end' ? rect.right - 1 : (rect.left + rect.right) / 2;
        return {x: x + iframe.left, y: (rect.top + rect.bottom) / 2 + iframe.top};
    })()`);
}
async function click(expression) {
    const where = await point(expression);
    await mouse('mouseMoved', where);
    await mouse('mousePressed', where, 1);
    await mouse('mouseReleased', where);
}
async function key(key, code, modifiers = 0) {
    const text = key === 'Enter' ? '\r' : '';
    await cdp('Input.dispatchKeyEvent', {type: 'keyDown', key, code: key, text, windowsVirtualKeyCode: code, modifiers});
    await cdp('Input.dispatchKeyEvent', {type: 'keyUp', key, code: key, windowsVirtualKeyCode: code, modifiers});
}
async function type(text) {
    await cdp('Input.insertText', {text});
}

try {
    await cdp('Page.navigate', {url});
    await wait(color + " === 'rgb(255, 0, 0)'");
    await click(body + ".querySelector('summary')");
    assert.equal(await evaluate(body + ".querySelector('details').open"), true);
    assert.equal(await evaluate(form + '.hidden'), true);

    await evaluate(mode + '.click()');
    await mouse('mouseMoved', await point(pay));
    assert.equal(await evaluate(marks + '.childElementCount'), 1);
    await click(pay);
    assert.match(await evaluate(target), /^button#pay/);
    assert.equal(await evaluate('document.activeElement === ' + field), true);
    assert.equal(await evaluate(marks + ".hasAttribute('data-pinned')"), true);
    assert.equal(await evaluate(`${form}.getBoundingClientRect().top >=
        ${frame}.getBoundingClientRect().top + ${pay}.getBoundingClientRect().bottom`), true);
    await type('First browser comment');
    await key('Enter', 13, 8);
    await type('second line');
    assert.equal(await evaluate(field + '.value'), 'First browser comment\nsecond line');

    await fs.writeFile(sheet, '#pay { color: blue }');
    await wait('(async () => ' + stateRevision + ' === 2)()');
    assert.equal(await evaluate(color), 'rgb(255, 0, 0)');
    await key('Enter', 13);
    await wait(sent + ' && ' + form + '.hidden && ' + color + " === 'rgb(0, 0, 255)'");
    assert.equal(await evaluate(mode + ".getAttribute('aria-pressed')"), 'true');

    const range = `(() => {
        const node = ${body}.querySelector('#copy').firstChild;
        const range = node.ownerDocument.createRange();
        range.setStart(node, 0);
        range.setEnd(node, 13);
        return range;
    })()`;
    const start = await point(range, 'start');
    const end = await point(range, 'end');
    await mouse('mouseMoved', start);
    await mouse('mousePressed', start, 1);
    await mouse('mouseMoved', {x: (start.x + end.x) / 2, y: start.y}, 1);
    await mouse('mouseMoved', end, 1);
    assert.equal(await evaluate(body + '.getSelection().toString()'), 'Selected text');
    await mouse('mouseReleased', end);
    assert.match(await evaluate(target), /^Text "Selected text" at p#copy/);
    assert.equal(await evaluate('document.activeElement === ' + field), true);
    await type('Selected browser comment');
    await key('Enter', 13);
    await wait(sent + ' && ' + form + '.hidden');

    await click(pay);
    await type('Discarded browser comment');
    await fs.writeFile(sheet, '#pay { color: green }');
    await wait('(async () => ' + stateRevision + ' === 3)()');
    assert.equal(await evaluate(color), 'rgb(0, 0, 255)');
    await key('Escape', 27);
    await wait(form + '.hidden && ' + color + " === 'rgb(0, 128, 0)'");
    assert.equal(await evaluate(marks + '.childElementCount'), 0);
    assert.equal(await evaluate(mode + ".getAttribute('aria-pressed')"), 'true');

    await evaluate(mode + '.click()');
    await click(body + ".querySelector('summary')");
    assert.equal(await evaluate(body + ".querySelector('details').open"), true);
    await click(body + ".querySelector('#jump')");
    assert.equal(await evaluate(frame + '.contentWindow.location.hash'), '#copy');
    assert.equal(await evaluate(form + '.hidden'), true);
    assert.equal(await evaluate(marks + '.childElementCount'), 0);
    assert.equal(await evaluate('location.href'), url);
    console.log('PASS: Chromium hover, keyboard comments, text selection, Escape, preview mode, and same-tab CSS reload');
} finally {
    socket.close();
}
