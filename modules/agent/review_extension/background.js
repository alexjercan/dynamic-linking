// The background script owns the recipient pin and every connection to Clanker.
// Content scripts supply only the user's draft and the target they selected.
// Chromium runs this as a service worker. Firefox loads protocol.js from the manifest instead.
if (typeof importScripts === 'function') importScripts('protocol.js');
const {HOST, NATIVE, STATUS, MESSAGE, SEND_PORT, CONTENT_SCRIPTS, ERROR} = ClankerProtocol;
const PIN_PREFIX = 'pin:';
const CAPTURE_TYPE = 'image/png';
const CAPTURE_EDGE_LIMIT = 2000;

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
    return exchange({type: NATIVE.agents}, frame => frame?.type === NATIVE.agents ? frame.workspaces : undefined);
}

async function pin(tabId, recipient) {
    await chrome.storage.session.set({[pinKey(tabId)]: recipient});
    await chrome.scripting.executeScript({target: {tabId}, files: CONTENT_SCRIPTS});
    await chrome.tabs.sendMessage(tabId, {type: MESSAGE.activate, agent: recipient.agent.name});
}

async function unpin(tabId) {
    await chrome.storage.session.remove(pinKey(tabId));
    await chrome.tabs.sendMessage(tabId, {type: MESSAGE.deactivate}).catch(() => {});
}

function bytesToBase64(bytes) {
    let text = '';
    for (let i = 0; i < bytes.length; i += 0x8000) text += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
    return btoa(text);
}

// Crop the visible tab to a CSS pixel rectangle. Large crops are scaled down to keep the message small.
async function capture(windowId, rect, viewport) {
    const shot = await chrome.tabs.captureVisibleTab(windowId, {format: 'png'});
    const bitmap = await createImageBitmap(await (await fetch(shot)).blob());
    const scale = bitmap.width / viewport.width;
    const left = Math.max(0, Math.floor(rect.x * scale));
    const top = Math.max(0, Math.floor(rect.y * scale));
    const right = Math.min(bitmap.width, Math.ceil((rect.x + rect.width) * scale));
    const bottom = Math.min(bitmap.height, Math.ceil((rect.y + rect.height) * scale));
    if (right <= left || bottom <= top) return null;
    const width = right - left, height = bottom - top;
    const shrink = Math.min(1, CAPTURE_EDGE_LIMIT / Math.max(width, height));
    const canvas = new OffscreenCanvas(Math.max(1, Math.round(width * shrink)), Math.max(1, Math.round(height * shrink)));
    // A GPU canvas in the service worker reads back as transparent with ANGLE on Vulkan. Keep it on the CPU.
    const context = canvas.getContext('2d', {willReadFrequently: true});
    context.drawImage(bitmap, left, top, width, height, 0, 0, canvas.width, canvas.height);
    if (transparent(context, canvas)) throw new Error(ERROR.capture);
    const blob = await canvas.convertToBlob({type: CAPTURE_TYPE});
    return {
        image: `data:${CAPTURE_TYPE};base64,` + bytesToBase64(new Uint8Array(await blob.arrayBuffer())),
        width: canvas.width,
        height: canvas.height,
    };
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
        if (message?.type === MESSAGE.capture && sender.tab && !page)
            return capture(sender.tab.windowId, message.rect, message.viewport);
        if (message?.type === MESSAGE.unpin && sender.tab && !page) return unpin(sender.tab.id);
        if (!page) throw new Error('Unsupported request.');
        switch (message?.type) {
        case MESSAGE.agents: return listAgents();
        case MESSAGE.pinned: return readPin(message.tabId);
        case MESSAGE.pin: return pin(message.tabId, message.recipient);
        case MESSAGE.unpin: return unpin(message.tabId);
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

chrome.tabs.onRemoved.addListener(tabId => chrome.storage.session.remove(pinKey(tabId)));
