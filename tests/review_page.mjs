import assert from 'node:assert/strict';

const [port] = process.argv.slice(2);
const tabs = await (await fetch('http://127.0.0.1:' + port + '/json/list')).json();
const socket = new WebSocket(tabs.find(tab => tab.type === 'page').webSocketDebuggerUrl);
await new Promise((resolve, reject) => {
    socket.onopen = resolve;
    socket.onerror = reject;
});
const pending = new Map();
let next = 0;
let contexts = [];
socket.onmessage = ({data}) => {
    const message = JSON.parse(data);
    if (message.method === 'Runtime.executionContextCreated') contexts.push(message.params.context);
    if (message.method === 'Runtime.executionContextDestroyed')
        contexts = contexts.filter(context => context.id !== message.params.executionContextId);
    if (message.method === 'Runtime.executionContextsCleared') contexts = [];
    const task = pending.get(message.id);
    if (!task) return;
    pending.delete(message.id);
    if (message.error) task.reject(message.error);
    else task.resolve(message.result);
};
export function cdp(method, params = {}) {
    return new Promise((resolve, reject) => {
        const id = ++next;
        pending.set(id, {resolve, reject});
        socket.send(JSON.stringify({id, method, params}));
    });
}
export async function evaluate(expression, contextId) {
    const response = await cdp('Runtime.evaluate', {expression, contextId, awaitPromise: true, returnByValue: true});
    if (response.exceptionDetails) throw new Error(response.exceptionDetails.exception?.description);
    return response.result.value;
}
export async function wait(expression, run = evaluate) {
    for (let i = 0; i < 80; ++i) {
        if (await run(expression)) return;
        await new Promise(resolve => setTimeout(resolve, 125));
    }
    assert.fail('Timed out: ' + expression);
}
// Page scripts run on another origin, so the shell cannot evaluate there.
export async function inside(expression) {
    const page = new URL(await evaluate('location.href')).origin;
    const context = contexts.findLast(({origin, auxData}) => auxData.isDefault && origin.startsWith('http') && origin !== page);
    if (!context) return undefined;
    try {
        return await evaluate(expression, context.id);
    } catch (error) {
        if (error?.message?.includes('context')) return undefined;  // The frame just reloaded.
        throw error;
    }
}
export function close() {
    socket.close();
}

export async function mouse(type, point, buttons = 0) {
    await cdp('Input.dispatchMouseEvent', {type, ...point, buttons,
        button: type === 'mouseMoved' && !buttons ? 'none' : 'left', clickCount: 1});
}
// Find an element in the reviewed page and return its position in the shell's viewport.
export async function point(expression, position = 'middle') {
    const x = position === 'start' ? 'rect.left + 1' : position === 'end' ? 'rect.right - 1' : '(rect.left + rect.right) / 2';
    const inner = await inside(`(() => {
        const rect = (${expression}).getBoundingClientRect();
        return {x: ${x}, y: (rect.top + rect.bottom) / 2};
    })()`);
    const outer = await evaluate(`(({left, top}) => ({left, top}))(document.querySelector('iframe').getBoundingClientRect())`);
    return {x: inner.x + outer.left, y: inner.y + outer.top};
}
export async function click(expression) {
    const where = await point(expression);
    await mouse('mouseMoved', where);
    await mouse('mousePressed', where, 1);
    await mouse('mouseReleased', where);
}
export async function key(key, code, modifiers = 0) {
    const text = key === 'Enter' ? '\r' : '';
    await cdp('Input.dispatchKeyEvent', {type: 'keyDown', key, code: key, text, windowsVirtualKeyCode: code, modifiers});
    await cdp('Input.dispatchKeyEvent', {type: 'keyUp', key, code: key, windowsVirtualKeyCode: code, modifiers});
}
export async function type(text) {
    await cdp('Input.insertText', {text});
}

await cdp('Runtime.enable');
await cdp('Page.enable');
