// Drive the Clanker Review extension in Firefox through WebDriver BiDi.
// Prints "STEP name" and waits for "ok" on stdin so the Python test can check Clanker between steps.
import assert from 'node:assert/strict';
import readline from 'node:readline';

const [port, url, extensionPath, extensionId] = process.argv.slice(2);
const input = readline.createInterface({input: process.stdin});
const replies = input[Symbol.asyncIterator]();
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

async function step(name) {
    console.log(`STEP ${name}`);
    const {value, done} = await replies.next();
    assert(!done && value === 'ok', `step ${name}: ${value}`);
}

const socket = new WebSocket(`ws://127.0.0.1:${port}/session`);
const pending = new Map();
let nextId = 0;
socket.onmessage = event => {
    const message = JSON.parse(event.data);
    const waiter = pending.get(message.id);
    if (!waiter) return;
    pending.delete(message.id);
    if (message.type === 'error') waiter.reject(new Error(`${message.error}: ${message.message}`));
    else waiter.resolve(message.result);
};
await new Promise((resolve, reject) => {
    socket.onopen = resolve;
    socket.onerror = reject;
});
const send = (method, params) => new Promise((resolve, reject) => {
    const id = ++nextId;
    pending.set(id, {resolve, reject});
    socket.send(JSON.stringify({id, method, params}));
});

// Evaluate an expression that returns JSON text, so results need no BiDi deserializing.
async function evaluate(context, expression) {
    const result = await send('script.evaluate', {
        expression: `(async () => JSON.stringify(await (async () => ${expression})()))()`,
        target: {context}, awaitPromise: true,
    });
    if (result.type !== 'success') throw new Error(`${expression}: ${JSON.stringify(result.exceptionDetails)}`);
    return result.result.value === undefined ? undefined : JSON.parse(result.result.value);
}

async function until(check, label, timeout = 10000) {
    for (const end = Date.now() + timeout; Date.now() < end; await sleep(100)) {
        const value = await check().catch(() => false);
        if (value) return value;
    }
    throw new Error(`timed out waiting for ${label}`);
}

const pointer = actions => ({type: 'pointer', id: 'mouse', parameters: {pointerType: 'mouse'}, actions});
const keys = actions => ({type: 'key', id: 'keyboard', actions});
const KEY = {enter: '', shift: '', escape: ''};
const typed = text => [...text].flatMap(value => [{type: 'keyDown', value}, {type: 'keyUp', value}]);
const press = (value, modifier) => modifier
    ? [{type: 'keyDown', value: modifier}, {type: 'keyDown', value}, {type: 'keyUp', value}, {type: 'keyUp', value: modifier}]
    : [{type: 'keyDown', value}, {type: 'keyUp', value}];
// Set CLANKER_REVIEW_SHOTS to a folder to save page screenshots for debugging.
import fs from 'node:fs';
async function shot(name) {
    if (!process.env.CLANKER_REVIEW_SHOTS) return;
    const {data} = await send('browsingContext.captureScreenshot', {context: page});
    fs.writeFileSync(`${process.env.CLANKER_REVIEW_SHOTS}/${name}.png`, Buffer.from(data, 'base64'));
}
const center = r => ({x: Math.round(r.x + r.width / 2), y: Math.round(r.y + r.height / 2)});

await send('session.new', {capabilities: {}});
const installed = await send('webExtension.install', {extensionData: {type: 'path', path: extensionPath}});
assert.equal(installed.extension, extensionId);
const page = (await send('browsingContext.getTree', {})).contexts[0].context;
await send('browsingContext.navigate', {context: page, url, wait: 'complete'});

// The test copy pins this tab to First when it loads. Its review host element shows the pin took effect.
await until(() => evaluate(page, `document.querySelector('clanker-review') !== null`), 'pinned review mode');
await step('pinned');

// The review UI is in a closed shadow root. BiDi can still serialize it.
async function reviewDisplay(id) {
    const {result} = await send('script.evaluate', {expression: `document.querySelector('clanker-review')`,
        target: {context: page}, awaitPromise: false, serializationOptions: {includeShadowTree: 'all', maxDomDepth: 5}});
    const node = (function search(item) {
        if (item?.value?.attributes?.id === id) return item;
        for (const child of [...item?.value?.children ?? [], item?.value?.shadowRoot].filter(Boolean)) {
            const found = search(child);
            if (found) return found;
        }
        return null;
    })(result);
    if (!node) return null;
    const answer = await send('script.callFunction', {functionDeclaration: 'node => getComputedStyle(node).display',
        arguments: [{sharedId: node.sharedId}], target: {context: page}, awaitPromise: false});
    return answer.result.value;
}
// The test copy of the extension does what the popup would, and reports the toolbar badge.
async function control(command, badge) {
    await evaluate(page, `(document.title = 'clanker:${command}')`);
    await until(() => evaluate(page, `document.documentElement.dataset.badge === '${badge}'`), `${command} badge`);
}
assert.equal(await reviewDisplay('badge'), null);
for (const id of ['toast', 'outline', 'composer']) assert.equal(await reviewDisplay(id), 'none', id);

// Agent switches in Clanker must not move the pin.
await step('switch-agent');

const red = await evaluate(page, `document.getElementById('red').getBoundingClientRect().toJSON()`);
const redCenter = center(red);
await send('input.performActions', {context: page, actions: [pointer([
    {type: 'pointerMove', x: redCenter.x, y: redCenter.y},
    {type: 'pause', duration: 100},
    {type: 'pointerDown', button: 0},
    {type: 'pointerUp', button: 0},
])]});
await sleep(1500);
await shot('1-composer');
assert.equal(await evaluate(page, 'window.clicks'), 0, 'review clicks reach the page');
await send('input.performActions', {context: page, actions: [keys([
    ...typed('Make this box blue'), ...press(KEY.enter, KEY.shift), ...typed('and round its corners'), ...press(KEY.enter),
])]});
await until(async () => await reviewDisplay('toast') === 'block', 'sent toast');
await shot('2-toast');
await until(async () => await reviewDisplay('toast') === 'none', 'the toast goes away');
await step('element-sent');

// Esc drops a draft without sending it.
const blue = center(await evaluate(page, `document.getElementById('blue').getBoundingClientRect().toJSON()`));
await send('input.performActions', {context: page, actions: [pointer([
    {type: 'pointerMove', x: blue.x, y: blue.y}, {type: 'pointerDown', button: 0}, {type: 'pointerUp', button: 0},
])]});
await sleep(1500);
await send('input.performActions', {context: page, actions: [keys([...typed('Discarded draft'), ...press(KEY.escape)])]});


// Drag across two words to send a text selection.
const words = await evaluate(page, `(() => {
    const node = document.getElementById('copy').firstChild, start = node.textContent.indexOf('quick brown');
    const range = document.createRange();
    range.setStart(node, start);
    range.setEnd(node, start + 'quick brown'.length);
    return range.getBoundingClientRect().toJSON();
})()`);
const y = Math.round(words.y + words.height / 2);
await send('input.performActions', {context: page, actions: [pointer([
    {type: 'pointerMove', x: Math.round(words.x) + 1, y},
    {type: 'pointerDown', button: 0},
    {type: 'pointerMove', x: Math.round(words.x + words.width / 2), y, duration: 100},
    {type: 'pointerMove', x: Math.round(words.x + words.width) - 1, y, duration: 100},
    {type: 'pointerUp', button: 0},
])]});
await sleep(1000);
await send('input.performActions', {context: page, actions: [keys([...typed('Use a calmer tone'), ...press(KEY.enter)])]});
await step('text-sent');

// An element taller than the window is captured by scrolling the window and stitching the tiles.
// The Python test checks the saved screenshot.
const TALL_SCROLL = 50;
await evaluate(page, `new Promise(resolve => {
    scrollTo(0, ${TALL_SCROLL});
    requestAnimationFrame(() => requestAnimationFrame(() => resolve(window.scrolls = 0)));
})`);
const tall = await evaluate(page, `document.getElementById('tall').getBoundingClientRect().toJSON()`);
await send('input.performActions', {context: page, actions: [pointer([
    {type: 'pointerMove', x: Math.round(tall.x + tall.width / 2), y: Math.round(tall.y + 100)},
    {type: 'pointerDown', button: 0}, {type: 'pointerUp', button: 0},
])]});
// The capture scrolls away and back, then restores the hidden banner.
await until(() => evaluate(page, `window.scrolls > 1 && scrollY === ${TALL_SCROLL} &&
    document.getElementById('banner').style.visibility === ''`), 'stitched capture restores the page', 20000);
await sleep(500);
await shot('3-tall-composer');
await send('input.performActions', {context: page, actions: [keys([...typed('Stitch this tall card'), ...press(KEY.enter)])]});
await step('tall-sent');

// While paused, the page gets its clicks. Resume blocks them again.
await evaluate(page, 'scrollTo(0, 0)');
const clickBlue = () => send('input.performActions', {context: page, actions: [pointer([
    {type: 'pointerMove', x: blue.x, y: blue.y}, {type: 'pointerDown', button: 0}, {type: 'pointerUp', button: 0},
])]});
await control('pause', '||');
await clickBlue();
await until(() => evaluate(page, 'window.clicks === 1'), 'the page gets clicks while paused');
for (const id of ['outline', 'composer']) assert.equal(await reviewDisplay(id), 'none', id);
await control('resume', 'ON');
await clickBlue();
await until(async () => await reviewDisplay('composer') === 'block', 'composer after resume');
assert.equal(await evaluate(page, 'window.clicks'), 1, 'review clicks reach the page after resume');
await control('stop', '');
assert.equal(await evaluate(page, `document.querySelector('clanker-review')`), null);

console.log('DONE');
socket.close();
process.exit(0);
