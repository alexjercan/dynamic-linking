// Drive the Clanker Review extension in headless Chromium. The Python test owns Clanker and answers each
// "STEP name" line on stdout with a line on stdin before the driver continues.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {createInterface} from 'node:readline';
import {inflateSync} from 'node:zlib';

const [port, pageUrl, extensionId] = process.argv.slice(2);
const lines = createInterface({input: process.stdin})[Symbol.asyncIterator]();
async function step(name, detail = '') {
    console.log(`STEP ${name} ${detail}`.trim());
    const {value, done} = await lines.next();
    assert(!done, 'The test stopped answering');
    return value;
}

async function targets() {
    return (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
}
// Open the popup as a page for the review tab. A real popup is not a DevTools target in headless mode.
async function openPopup(ready = "document.querySelectorAll('.agent').length === 2") {
    const {targetId} = await page.cdp('Target.createTarget', {url: 'about:blank', newWindow: true, background: true});
    const popup = await session(await find(t => t.id === targetId));
    await popup.cdp('Page.enable');
    await popup.cdp('Emulation.setDeviceMetricsOverride', {width: 300, height: 220, deviceScaleFactor: 2, mobile: false});
    await popup.cdp('Page.addScriptToEvaluateOnNewDocument', {source: `if (globalThis.chrome?.tabs) {
        chrome.tabs.query = async () => [{id: ${tabId}}];
        window.close = () => { window.finished = true; };
    }`});
    await popup.cdp('Page.navigate', {url: `chrome-extension://${extensionId}/popup.html`});
    await until(() => popup.evaluate(ready), 'popup content');
    return {
        ...popup,
        async press(id) {
            await popup.evaluate(`document.getElementById('${id}').click()`);
            await until(() => popup.evaluate('window.finished === true'), `popup closes after ${id}`);
            await page.cdp('Target.closeTarget', {targetId});
            popup.close();
        },
        async dismiss() {
            await page.cdp('Target.closeTarget', {targetId});
            popup.close();
        },
    };
}
async function screenshot(target, name) {
    if (!process.env.CLANKER_REVIEW_SHOTS) return;
    const {data} = await target.cdp('Page.captureScreenshot');
    fs.writeFileSync(`${process.env.CLANKER_REVIEW_SHOTS}/${name}.png`, Buffer.from(data, 'base64'));
}
async function find(test) {
    for (let i = 0; i < 80; ++i) {
        const target = (await targets()).find(test);
        if (target) return target;
        await new Promise(resolve => setTimeout(resolve, 125));
    }
    assert.fail('Target did not appear');
}

async function session(target) {
    const socket = new WebSocket(target.webSocketDebuggerUrl);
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
        if (message.error) task.reject(new Error(JSON.stringify(message.error)));
        else task.resolve(message.result);
    };
    const cdp = (method, params = {}) => new Promise((resolve, reject) => {
        const id = ++next;
        pending.set(id, {resolve, reject});
        socket.send(JSON.stringify({id, method, params}));
    });
    const evaluate = async expression => {
        const response = await cdp('Runtime.evaluate', {expression, awaitPromise: true, returnByValue: true});
        if (response.exceptionDetails) throw new Error(response.exceptionDetails.exception?.description ?? 'evaluate failed');
        return response.result.value;
    };
    return {cdp, evaluate, close: () => socket.close()};
}

async function until(check, label) {
    for (let i = 0; i < 160; ++i) {
        const value = await check();
        if (value) return value;
        await new Promise(resolve => setTimeout(resolve, 100));
    }
    const status = await text('#status').catch(() => 'none');
    assert.fail(`Timed out: ${label} (composer status: ${status})`);
}

const worker = await session(await find(t => t.type === 'service_worker' && t.url.includes(extensionId)));
const page = await session(await find(t => t.type === 'page' && t.url === pageUrl));
await page.cdp('Page.enable');
await page.cdp('DOM.enable');

// The review UI lives in a closed shadow root. DevTools can still read it.
async function shadow(selector) {
    const {root} = await page.cdp('DOM.getDocument', {depth: -1, pierce: true});
    const host = (function search(node) {
        if (node.nodeName === 'CLANKER-REVIEW') return node;
        for (const child of node.children ?? []) {
            const found = search(child);
            if (found) return found;
        }
        return null;
    })(root);
    if (!host?.shadowRoots?.length) return null;
    const {nodeId} = await page.cdp('DOM.querySelector', {nodeId: host.shadowRoots[0].nodeId, selector});
    return nodeId || null;
}
async function visible(selector) {
    const node = await shadow(selector);
    if (!node) return false;
    try {
        const {model} = await page.cdp('DOM.getBoxModel', {nodeId: node});
        return model.width > 0 && model.height > 0 ? model : false;
    } catch {
        return false;
    }
}
async function attribute(selector, name) {
    const node = await shadow(selector);
    const {attributes} = await page.cdp('DOM.getAttributes', {nodeId: node});
    const at = attributes.indexOf(name);
    return at < 0 ? null : attributes[at + 1];
}
async function text(selector) {
    const node = await shadow(selector);
    const {object} = await page.cdp('DOM.resolveNode', {nodeId: node});
    const {result} = await page.cdp('Runtime.callFunctionOn', {
        objectId: object.objectId, functionDeclaration: 'function () { return this.value ?? this.textContent; }', returnByValue: true,
    });
    return result.value;
}
async function rect(selector) {
    return page.evaluate(`(() => {
        const r = document.querySelector(${JSON.stringify(selector)}).getBoundingClientRect();
        return {x: r.x, y: r.y, width: r.width, height: r.height};
    })()`);
}
const center = r => ({x: r.x + r.width / 2, y: r.y + r.height / 2});
async function mouse(type, point, buttons = 0, clickCount = 1) {
    await page.cdp('Input.dispatchMouseEvent', {type, ...point, buttons, clickCount,
        button: type === 'mouseMoved' && !buttons ? 'none' : 'left'});
}
async function click(point) {
    await mouse('mouseMoved', point);
    await mouse('mousePressed', point, 1);
    await mouse('mouseReleased', point);
}
async function key(name, code, modifiers = 0) {
    const text = name === 'Enter' ? '\r' : '';
    await page.cdp('Input.dispatchKeyEvent', {type: 'keyDown', key: name, code: name, text, windowsVirtualKeyCode: code, modifiers});
    await page.cdp('Input.dispatchKeyEvent', {type: 'keyUp', key: name, code: name, windowsVirtualKeyCode: code, modifiers});
}
const ENTER = 13, ESCAPE = 27, SHIFT = 8;
const TALL_SCROLL = 50;
const typeText = value => page.cdp('Input.insertText', {text: value});

// Decode an RGBA or RGB PNG without filters other than those zlib output uses.
function png(dataUrl) {
    const bytes = Buffer.from(dataUrl.split(',')[1], 'base64');
    const width = bytes.readUInt32BE(16), height = bytes.readUInt32BE(20), type = bytes[25];
    const channels = type === 6 ? 4 : 3;
    const chunks = [];
    for (let at = 8; at < bytes.length;) {
        const length = bytes.readUInt32BE(at), kind = bytes.toString('ascii', at + 4, at + 8);
        if (kind === 'IDAT') chunks.push(bytes.subarray(at + 8, at + 8 + length));
        at += 12 + length;
    }
    const raw = inflateSync(Buffer.concat(chunks));
    const stride = width * channels, pixels = Buffer.alloc(height * stride);
    for (let y = 0; y < height; ++y) {
        const filter = raw[y * (stride + 1)];
        for (let x = 0; x < stride; ++x) {
            const value = raw[y * (stride + 1) + 1 + x];
            const left = x >= channels ? pixels[y * stride + x - channels] : 0;
            const up = y ? pixels[(y - 1) * stride + x] : 0;
            const corner = y && x >= channels ? pixels[(y - 1) * stride + x - channels] : 0;
            const paeth = (() => {
                const p = left + up - corner, a = Math.abs(p - left), b = Math.abs(p - up), c = Math.abs(p - corner);
                return a <= b && a <= c ? left : b <= c ? up : corner;
            })();
            const predictor = [0, left, up, (left + up) >> 1, paeth][filter];
            pixels[y * stride + x] = (value + predictor) & 255;
        }
    }
    return {width, height, at: (x, y) => [...pixels.subarray(y * stride + x * channels, y * stride + x * channels + 3)]};
}

// Pin the first agent to the page tab, as the popup does.
// DevTools can attach before the service worker script has run.
await until(() => worker.evaluate("typeof listAgents === 'function'"), 'service worker script');
const {app, workspaces} = await worker.evaluate('listAgents()');
assert.equal(app, 'Clanker');
const agents = workspaces.flatMap(workspace => workspace.agents.map(agent => ({workspace, agent})));
const first = agents.find(({agent}) => agent.name === 'First');
assert(first && agents.some(({agent}) => agent.name === 'Second'), JSON.stringify(workspaces));
const tabId = await worker.evaluate(`chrome.tabs.query({}).then(tabs => tabs.find(tab => tab.url === ${JSON.stringify(pageUrl)}).id)`);
await worker.evaluate(`pin(${tabId}, ${JSON.stringify({
    workspace: {id: first.workspace.id, path: first.workspace.path},
    agent: {id: first.agent.id, name: first.agent.name},
})})`);
const badge = () => worker.evaluate(`chrome.action.getBadgeText({tabId: ${tabId}})`);
await until(() => shadow('#toast'), 'review mode');
await until(async () => await badge() === 'ON', 'toolbar badge');

// Nothing covers the page until the user points at something.
assert.equal(await shadow('#badge'), null);
for (const part of ['#toast', '#outline', '#composer']) assert.equal(await visible(part), false, part);
await screenshot(page, '1-page-active');

// Hover outlines the element under the pointer.
const red = await rect('#red');
await mouse('mouseMoved', center(red));
const outline = await until(() => visible('#outline'), 'hover outline');
assert(Math.abs(outline.border[0] - red.x) <= 1 && Math.abs(outline.border[1] - red.y) <= 1, JSON.stringify(outline.border));

// Clicking an element opens the composer with a screenshot of exactly that element.
await mouse('mousePressed', center(red), 1);
await mouse('mouseReleased', center(red));
await until(() => visible('#composer'), 'element composer');
assert.equal(await page.evaluate('window.clicks'), 0, 'the page must not see review clicks');
assert.equal(await text('#target'), '#red');
await until(() => visible('#thumb'), 'screenshot thumbnail');
const shot = png(await attribute('#thumb', 'src'));
const scale = await page.evaluate('devicePixelRatio');
assert.equal(shot.width, Math.round(red.width * scale));
assert.equal(shot.height, Math.round(red.height * scale));
for (const [x, y] of [[1, 1], [shot.width - 2, 1], [1, shot.height - 2], [shot.width - 2, shot.height - 2]])
    assert.deepEqual(shot.at(x, y), [255, 0, 0], `crop pixel ${x},${y}`);

// Shift+Enter adds a line. Before sending, the user switches agents in Clanker.
await typeText('Make this box blue');
await key('Enter', ENTER, SHIFT);
await typeText('and round its corners');
assert.equal(await text('#prompt'), 'Make this box blue\nand round its corners');
await step('switch-agent');
await key('Enter', ENTER);
await until(async () => !(await visible('#composer')), 'composer closes after sending');
await until(() => visible('#toast'), 'sent toast');
assert.equal(await text('#toast'), 'Sent to First');
await screenshot(page, '2-toast');
await until(async () => !(await visible('#toast')), 'the toast goes away');
await step('element-sent');

// Esc discards a draft.
const blue = await rect('#blue');
await click(center(blue));
await until(() => visible('#composer'), 'second composer');
await typeText('Discarded draft');
await key('Escape', ESCAPE);
await until(async () => !(await visible('#composer')), 'Esc closes the composer');

// Removing the screenshot sends the element without it.
await click(center(blue));
await until(() => visible('#thumb'), 'blue thumbnail');
const remove = await visible('#remove');
assert.equal(await page.evaluate('window.clicks'), 0, 'the page must not see review clicks');
await click({x: (remove.border[0] + remove.border[2]) / 2, y: (remove.border[1] + remove.border[5]) / 2});
await until(async () => !(await visible('#thumb')), 'thumbnail removed');
// A click on the composer itself bubbles to the page, as a click on the review host element.
const clicks = await page.evaluate('window.clicks');
assert.equal(clicks, 1);
await typeText('No screenshot here');
await key('Enter', ENTER);
await until(async () => !(await visible('#composer')), 'composer closes without screenshot');
await step('no-screenshot-sent');

// Dragging across text sends the selection with nearby context and no screenshot.
const words = await page.evaluate(`(() => {
    const node = document.querySelector('#copy').firstChild;
    const range = document.createRange();
    const start = node.textContent.indexOf('quick brown');
    range.setStart(node, start);
    range.setEnd(node, start + 'quick brown'.length);
    const r = range.getBoundingClientRect();
    return {x: r.x, y: r.y, width: r.width, height: r.height};
})()`);
const from = {x: words.x + 1, y: words.y + words.height / 2}, to = {x: words.x + words.width - 1, y: from.y};
await mouse('mouseMoved', from);
await mouse('mousePressed', from, 1);
await mouse('mouseMoved', to, 1);
await mouse('mouseReleased', to);
await until(() => visible('#composer'), 'text composer');
assert.equal(await text('#target'), '"quick brown"');
assert.equal(await visible('#thumb'), false);
await typeText('Use a calmer tone');
await key('Enter', ENTER);
await until(async () => !(await visible('#composer')), 'text composer closes');
await step('text-sent');

// With Clanker stopped, the draft stays open with an error. It sends once Clanker is back.
await step('stop-clanker');
await click(center(red));
await until(() => visible('#composer'), 'composer while Clanker is stopped');
await typeText('Sent after reconnecting');
await key('Enter', ENTER);
await until(async () => /not running/.test(await text('#status')), 'disconnected error');
assert.equal(await text('#prompt'), 'Sent after reconnecting');
// The popup can still end the review.
const offline = await openPopup("document.getElementById('status').className === 'error'");
assert.equal(await offline.evaluate("document.getElementById('stop').checkVisibility()"), true, 'Stop without Clanker');
assert.equal(await offline.evaluate("document.getElementById('toggle').textContent"), 'Pause');
await offline.dismiss();
await page.cdp('Page.bringToFront');
await step('start-clanker');
await key('Enter', ENTER);
await until(async () => !(await visible('#composer')), 'composer closes after reconnecting');
await step('reconnected-sent');

// An element taller than the window is captured by scrolling the window and stitching the tiles.
await page.evaluate(`new Promise(resolve => {
    scrollTo(0, ${TALL_SCROLL});
    requestAnimationFrame(() => requestAnimationFrame(() => resolve(window.scrolls = 0)));
})`);
const tall = await rect('#tall');
const viewHeight = await page.evaluate('innerHeight');
await click({x: tall.x + tall.width / 2, y: tall.y + 100});
await until(() => visible('#thumb'), 'stitched thumbnail');
assert.equal(await text('#target'), '#tall');
const stitched = png(await attribute('#thumb', 'src'));
assert.equal(stitched.width, Math.round(tall.width * scale));
assert.equal(stitched.height, Math.round(tall.height * scale));
assert(stitched.height > Math.round(viewHeight * scale), 'the screenshot must be taller than the window');
assert.equal(await text('#status'), 'Enter sends. Shift+Enter adds a line. Esc cancels.');
assert(await page.evaluate('window.scrolls') > 0, 'the capture must scroll the window');
assert.equal(await page.evaluate('scrollY'), TALL_SCROLL, 'the capture must restore the scroll position');
assert.equal(await page.evaluate("document.getElementById('banner').style.visibility"), '', 'the banner must be visible again');
await typeText('Stitch this tall card');
await key('Enter', ENTER);
await until(async () => !(await visible('#composer')), 'tall composer closes');
await step('tall-sent');

// Pause in the popup drops the draft and gives the page its clicks back. The pin stays.
await page.evaluate('scrollTo(0, 0)');
await click(center(blue));
await until(() => visible('#composer'), 'composer before the pause');
let popup = await openPopup();
assert.equal(await popup.evaluate("document.getElementById('pinned').textContent"), 'Sending to First');
assert.equal(await popup.evaluate("document.getElementById('toggle').textContent"), 'Pause');
await screenshot(popup, '3-popup-active');
await popup.press('toggle');
await until(async () => await badge() === '||', 'paused badge');
await page.cdp('Page.bringToFront');
assert.equal(await visible('#composer'), false);
assert.equal(await page.evaluate('window.clicks'), clicks);
await click(center(blue));
assert.equal(await page.evaluate('window.clicks'), clicks + 1, 'the page gets clicks while paused');
assert.equal(await visible('#outline'), false);
assert.equal(await visible('#composer'), false);

// Resume blocks them again.
popup = await openPopup();
assert.equal(await popup.evaluate("document.getElementById('pinned').textContent"), 'Paused: First');
assert.equal(await popup.evaluate("document.getElementById('toggle').textContent"), 'Resume');
await screenshot(popup, '4-popup-paused');
await popup.press('toggle');
await until(async () => await badge() === 'ON', 'badge after resume');
await page.cdp('Page.bringToFront');
await click(center(blue));
await until(() => visible('#composer'), 'composer after resume');
assert.equal(await page.evaluate('window.clicks'), clicks + 1, 'the page must not see clicks after resume');
await key('Escape', ESCAPE);
await until(async () => !(await visible('#composer')), 'Esc after resume');

// A new page has no review UI and no badge. The popup offers Resume, which starts the review there.
await page.cdp('Page.reload');
await until(async () => await badge() === '' && !(await shadow('#toast')), 'reload ends the review on the page');
await until(() => page.evaluate("document.readyState === 'complete' && window.clicks === 0"), 'page reloaded');
popup = await openPopup();
assert.equal(await popup.evaluate("document.getElementById('toggle').textContent"), 'Resume');
await popup.press('toggle');
await until(async () => await badge() === 'ON' && await shadow('#toast'), 'review on the new page');

// The popup says when the pinned agent is not in the connected app, also with the same folder and agent ID.
const saved = JSON.stringify(await worker.evaluate(`readPin(${tabId})`));
const setPin = value => worker.evaluate(`chrome.storage.session.set({[pinKey(${tabId})]: ${value}})`);
const foreign = JSON.parse(saved);
foreign.workspace.id += 0x40000000;
await setPin(JSON.stringify(foreign));
popup = await openPopup();
assert.equal(await popup.evaluate("document.getElementById('title').textContent"), 'Review with Clanker');
assert.equal(await popup.evaluate("document.getElementById('status').checkVisibility()"), true);
assert.equal(await popup.evaluate("document.getElementById('status').textContent"),
    'First is not in Clanker. Choose an agent for this tab.');
assert.equal(await popup.evaluate("document.querySelectorAll('.agent.pinned').length"), 0);
await screenshot(popup, '5-popup-other-app');

// The background script of the version before an update sends only the list.
await worker.evaluate('const listNow = listAgents; listAgents = async () => (await listNow()).workspaces');
popup = await openPopup("document.getElementById('status').className === 'error'");
assert.match(await popup.evaluate("document.getElementById('status').textContent"), /was updated\. Click its reload icon/);
await worker.evaluate('listAgents = listNow');
await popup.dismiss();
await setPin(saved);

// Stop removes the UI, the badge, and the pin.
popup = await openPopup();
await popup.press('stop');
await until(async () => await badge() === '' && !(await shadow('#toast')), 'review stopped');
assert.equal(await worker.evaluate(`readPin(${tabId})`), null);
await page.cdp('Page.bringToFront');
await click(center(blue));
assert.equal(await page.evaluate('window.clicks'), 1, 'the page gets clicks after Stop');

worker.close();
page.close();
console.log('DONE');
process.exit(0);
