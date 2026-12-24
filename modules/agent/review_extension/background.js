// The background script owns the recipient pin and every connection to Clanker.
// Content scripts supply only the user's draft and the target they selected.
// Chromium runs this as a service worker. Firefox loads protocol.js from the manifest instead.
if (typeof importScripts === 'function') importScripts('protocol.js');
const {HOST, NATIVE, STATUS, MESSAGE, SEND_PORT, CONTENT_SCRIPTS, DEFAULT_APP, ERROR} = ClankerProtocol;
const PIN_PREFIX = 'pin:';
// Toolbar badge of a tab. The browser clears it when the tab opens another page, which also ends the review there.
const BADGE = Object.freeze({
    off: {text: '', color: '#606060'},
    on: {text: 'ON', color: '#ffdd33'},
    paused: {text: '||', color: '#606060'},
});
const CAPTURE_TYPE = 'image/png';
// Stitched screenshots shrink to fit all three limits. A tall element stays readable along its short edge.
const CAPTURE_SHORT_EDGE_LIMIT = 2000;
const CAPTURE_LONG_EDGE_LIMIT = 8000;
const CAPTURE_PIXEL_LIMIT = 8_000_000;
// Matches IMAGE_LIMIT in modules/agent/agent_browser.c. Clanker rejects a larger data URL.
const CAPTURE_URL_LIMIT = 8 * 1024 * 1024;
// Chromium allows a fixed number of visible tab captures per second. The margin absorbs timer jitter.
const CAPTURE_WINDOW_MS = 1050;

const pinKey = tabId => PIN_PREFIX + tabId;

async function readPin(tabId) {
    const key = pinKey(tabId);
    return (await chrome.storage.session.get(key))[key] ?? null;
}

// Start one native host for one exchange. finish returns a result to end it, or undefined to keep reading.
function exchange(message, finish, update = () => {}) {
    return new Promise((resolve, reject) => {
        let settled = false;
        let port;
        const settle = (action, value) => {
            if (settled) return;
            settled = true;
            port.disconnect();
            action(value);
        };
        try {
            port = chrome.runtime.connectNative(HOST);
        } catch {
            reject(new Error(ERROR.unavailable));
            return;
        }
        port.onMessage.addListener(frame => {
            if (frame?.type === NATIVE.error) return settle(reject, new Error(String(frame.error)));
            const result = finish(frame);
            if (result !== undefined) settle(resolve, result);
            else update(frame);
        });
        port.onDisconnect.addListener(closed => {
            if (settled) return;
            settled = true;
            // A missing host and a host that exits before it answers both mean Clanker is unreachable.
            // Firefox reports the reason on the port. Chromium reports it in lastError.
            const reason = closed.error?.message ?? chrome.runtime.lastError?.message ?? '';
            const missing = /not found|forbidden|no such native application/i.test(reason);
            reject(new Error(missing ? ERROR.unavailable : ERROR.lost));
        });
        port.postMessage(message);
    });
}

function listAgents() {
    return exchange({type: NATIVE.agents}, frame => frame?.type === NATIVE.agents
        ? {app: String(frame.app ?? DEFAULT_APP), workspaces: frame.workspaces} : undefined);
}

async function setBadge(tabId, {text, color}) {
    await chrome.action.setBadgeBackgroundColor({tabId, color});
    await chrome.action.setBadgeText({tabId, text});
}

async function pin(tabId, recipient) {
    await chrome.storage.session.set({[pinKey(tabId)]: {...recipient, paused: false}});
    // The page can be new since the last pin or pause. The content script ignores a second load.
    await chrome.scripting.executeScript({target: {tabId}, files: CONTENT_SCRIPTS});
    await chrome.tabs.sendMessage(tabId, {type: MESSAGE.activate, agent: recipient.agent.name});
    await setBadge(tabId, BADGE.on);
}

async function pause(tabId) {
    const recipient = await readPin(tabId);
    if (!recipient) throw new Error(ERROR.unpinned);
    await chrome.storage.session.set({[pinKey(tabId)]: {...recipient, paused: true}});
    await chrome.tabs.sendMessage(tabId, {type: MESSAGE.pause});
    await setBadge(tabId, BADGE.paused);
}

async function resume(tabId) {
    const recipient = await readPin(tabId);
    if (!recipient) throw new Error(ERROR.unpinned);
    await pin(tabId, recipient);
}

// The pin for the popup. A tab without a badge has opened another page, so Resume must start the review there.
async function pinned(tabId) {
    const recipient = await readPin(tabId);
    if (!recipient) return null;
    return {...recipient, paused: recipient.paused || await chrome.action.getBadgeText({tabId}) !== BADGE.on.text};
}

async function unpin(tabId) {
    await chrome.storage.session.remove(pinKey(tabId));
    await setBadge(tabId, BADGE.off);
    await chrome.tabs.sendMessage(tabId, {type: MESSAGE.deactivate}).catch(() => {});
}

function bytesToBase64(bytes) {
    let text = '';
    for (let i = 0; i < bytes.length; i += 0x8000) text += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
    return btoa(text);
}

const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

// Captures run one at a time. Where the browser limits the rate, wait for a free slot instead of failing.
const captureTimes = [];
let captureQueue = Promise.resolve();
function captureVisible(windowId) {
    const run = captureQueue.then(async () => {
        const limit = chrome.tabs.MAX_CAPTURE_VISIBLE_TAB_CALLS_PER_SECOND;
        if (limit) {
            while (captureTimes.length && Date.now() - captureTimes[0] >= CAPTURE_WINDOW_MS) captureTimes.shift();
            if (captureTimes.length >= limit) await sleep(captureTimes.shift() + CAPTURE_WINDOW_MS - Date.now());
            captureTimes.push(Date.now());
        }
        return chrome.tabs.captureVisibleTab(windowId, {format: 'png'});
    });
    captureQueue = run.catch(() => {});
    return run;
}

// One screenshot in progress per tab, keyed by tab ID.
const stitches = new Map();

// size is the element area in CSS pixels. viewport is the window size that captureVisibleTab covers.
function captureStart(tabId, size, viewport) {
    stitches.set(tabId, {size, viewport, canvas: null, context: null, scale: 0, shrink: 0});
}

// Copy a CSS pixel rectangle of the visible tab to offset at (CSS pixels) in the element.
async function captureTile(tabId, windowId, rect, at) {
    const stitch = stitches.get(tabId);
    if (!stitch) throw new Error(ERROR.captureOrder);
    const shot = await captureVisible(windowId);
    const bitmap = await createImageBitmap(await (await fetch(shot)).blob());
    if (!stitch.canvas) {
        stitch.scale = bitmap.width / stitch.viewport.width;
        const width = stitch.size.width * stitch.scale, height = stitch.size.height * stitch.scale;
        stitch.shrink = Math.min(1, CAPTURE_SHORT_EDGE_LIMIT / Math.min(width, height),
            CAPTURE_LONG_EDGE_LIMIT / Math.max(width, height), Math.sqrt(CAPTURE_PIXEL_LIMIT / (width * height)));
        stitch.canvas = new OffscreenCanvas(Math.max(1, Math.round(width * stitch.shrink)),
            Math.max(1, Math.round(height * stitch.shrink)));
        // A GPU canvas in the service worker reads back as transparent with ANGLE on Vulkan. Keep it on the CPU.
        stitch.context = stitch.canvas.getContext('2d', {willReadFrequently: true});
    }
    const {scale, shrink} = stitch;
    const left = Math.max(0, Math.round(rect.x * scale));
    const top = Math.max(0, Math.round(rect.y * scale));
    const right = Math.min(bitmap.width, Math.round((rect.x + rect.width) * scale));
    const bottom = Math.min(bitmap.height, Math.round((rect.y + rect.height) * scale));
    if (right <= left || bottom <= top) return;
    const x = Math.round(at.x * scale * shrink), y = Math.round(at.y * scale * shrink);
    stitch.context.drawImage(bitmap, left, top, right - left, bottom - top, x, y,
        Math.round((at.x * scale + right - left) * shrink) - x, Math.round((at.y * scale + bottom - top) * shrink) - y);
}

async function captureFinish(tabId) {
    const stitch = stitches.get(tabId);
    stitches.delete(tabId);
    if (!stitch) throw new Error(ERROR.captureOrder);
    if (!stitch.canvas) return null;
    const {canvas, context} = stitch;
    if (transparent(context, canvas)) throw new Error(ERROR.capture);
    const blob = await canvas.convertToBlob({type: CAPTURE_TYPE});
    const image = `data:${CAPTURE_TYPE};base64,` + bytesToBase64(new Uint8Array(await blob.arrayBuffer()));
    if (image.length > CAPTURE_URL_LIMIT) throw new Error(ERROR.captureSize);
    return {image, width: canvas.width, height: canvas.height};
}

function transparent(context, canvas) {
    const pixels = context.getImageData(0, 0, canvas.width, canvas.height).data;
    for (let i = 3; i < pixels.length; i += 4) if (pixels[i]) return false;
    return true;
}

chrome.runtime.onMessage.addListener((message, sender, reply) => {
    const run = async () => {
        // Extension pages manage pins. Content scripts can only ask for a capture of their own tab.
        const page = sender.url?.startsWith(chrome.runtime.getURL(''));
        if (sender.tab && !page) {
            const tab = sender.tab;
            switch (message?.type) {
            case MESSAGE.captureStart: return captureStart(tab.id, message.size, message.viewport);
            case MESSAGE.captureTile: return captureTile(tab.id, tab.windowId, message.rect, message.at);
            case MESSAGE.captureFinish: return captureFinish(tab.id);
            }
        }
        if (!page) throw new Error('Unsupported request.');
        switch (message?.type) {
        case MESSAGE.agents: return listAgents();
        case MESSAGE.pinned: return pinned(message.tabId);
        case MESSAGE.pin: return pin(message.tabId, message.recipient);
        case MESSAGE.unpin: return unpin(message.tabId);
        case MESSAGE.pause: return pause(message.tabId);
        case MESSAGE.resume: return resume(message.tabId);
        }
        throw new Error('Unsupported request.');
    };
    run().then(value => reply({ok: true, value}), error => reply({ok: false, error: error.message}));
    return true;
});

chrome.runtime.onConnect.addListener(port => {
    if (port.name !== SEND_PORT || !port.sender?.tab) return port.disconnect();
    const tabId = port.sender.tab.id;
    const url = port.sender.url;
    port.onMessage.addListener(async draft => {
        // settled means Clanker decided the outcome. Otherwise it may not have received the message.
        const report = (status, error, settled = true) => {
            try {
                port.postMessage({status, error, settled});
            } catch {
                // The tab closed or navigated. Clanker still delivers an accepted message.
            }
        };
        const recipient = await readPin(tabId);
        if (!recipient) return report(STATUS.failed, ERROR.unpinned);
        const message = {
            type: NATIVE.send,
            nonce: String(draft.nonce),
            workspace: recipient.workspace.id,
            path: recipient.workspace.path,
            agent: recipient.agent.id,
            prompt: String(draft.prompt),
            url,
            title: String(draft.title ?? ''),
            target: draft.target,
        };
        if (!message.title) delete message.title;
        if (draft.image) message.image = String(draft.image);
        const done = frame => frame?.type === NATIVE.status && frame.nonce === message.nonce &&
            (frame.status === STATUS.sent || frame.status === STATUS.failed) ? frame : undefined;
        const progress = frame => {
            if (frame?.type === NATIVE.status && frame.nonce === message.nonce) report(frame.status);
        };
        try {
            const frame = await exchange(message, done, progress);
            report(frame.status, frame.error);
        } catch (error) {
            report(STATUS.failed, error.message, false);
        }
    });
});

chrome.tabs.onRemoved.addListener(tabId => {
    stitches.delete(tabId);
    chrome.storage.session.remove(pinKey(tabId));
});
