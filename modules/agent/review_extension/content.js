// Point-and-send review UI. It runs in the extension's isolated world, so page scripts cannot call it.
// The page can still change its own DOM, so every value read from the page is treated as evidence only.
(() => {
    if (globalThis.ClankerReview) return;
    const {MESSAGE, STATUS, SEND_PORT, TARGET} = ClankerProtocol;
    const LABEL_LIMIT = 300;
    const TEXT_LIMIT = 4000;
    const CONTEXT_LIMIT = 600;
    const PROMPT_LIMIT = 8000;
    const COMPOSER_WIDTH = 360;
    const MARGIN = 8;
    const SENT_NOTICE_MS = 2000;
    // At most this many window scroll positions per screenshot. Tall elements lose their bottom rows first.
    const TILE_LIMIT = 12;
    const TRUNCATED_NOTE = `The screenshot shows only the first ${TILE_LIMIT} screens of the element.`;
    const OVERLAY_POSITIONS = ['fixed', 'sticky'];
    const BLOCKED_EVENTS = ['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'dblclick', 'auxclick', 'contextmenu'];

    const host = document.createElement('clanker-review');
    const root = host.attachShadow({mode: 'closed'});
    root.innerHTML = `<style>
        :host { all: initial; }
        * { box-sizing: border-box; font: 13px/1.4 system-ui, sans-serif; }
        #outline { position: fixed; pointer-events: none; border: 2px solid #ffdd33; background: #ffdd3322;
                   z-index: 2147483646; display: none; }
        #toast { position: fixed; right: 16px; bottom: 16px; z-index: 2147483647; max-width: 360px; padding: 6px 12px;
                 border-left: 3px solid #ffdd33; border-radius: 4px; background: #181818; color: #e4e4e4;
                 box-shadow: 0 2px 8px #0008; pointer-events: none; display: none; }
        button { cursor: pointer; color: #e4e4e4; background: #282828; border: 1px solid #555; border-radius: 3px;
                 padding: 2px 8px; }
        #composer { position: fixed; z-index: 2147483647; width: ${COMPOSER_WIDTH}px; padding: 10px;
                    border-radius: 6px; background: #181818; color: #e4e4e4; box-shadow: 0 4px 16px #000a;
                    display: none; }
        #target { color: #a0a0a0; margin-bottom: 6px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
        #shot { display: flex; gap: 8px; align-items: flex-start; margin-bottom: 6px; }
        #shot[hidden] { display: none; }
        #shot img { max-width: 160px; max-height: 90px; border: 1px solid #444; background: #fff; }
        textarea { width: 100%; min-height: 64px; resize: vertical; color: #e4e4e4; background: #282828;
                   border: 1px solid #555; border-radius: 3px; padding: 6px; }
        textarea:focus { outline: 1px solid #ffdd33; }
        #status { margin-top: 6px; color: #a0a0a0; }
        #status.error { color: #f43841; }
    </style>
    <div id="outline"></div>
    <div id="toast" role="status"></div>
    <div id="composer" role="dialog" aria-label="Send feedback to Clanker">
        <div id="target"></div>
        <div id="shot"><img id="thumb" alt="Screenshot of the target"><button id="remove" type="button">Remove</button></div>
        <textarea id="prompt" maxlength="${PROMPT_LIMIT}" placeholder="Feedback"></textarea>
        <div id="status">Enter sends. Shift+Enter adds a line. Esc cancels.</div>
    </div>`;
    const $ = id => root.getElementById(id);
    const outline = $('outline'), composer = $('composer'), toast = $('toast'), prompt = $('prompt'), status = $('status');

    let active = false; // Pinned and not paused. Only then does the page lose its clicks.
    let agentName = '';
    let hovered = null;
    let draft = null;

    const isOurs = event => event.composedPath().includes(host);
    const collapse = text => text.replace(/\s+/g, ' ').trim();
    const clip = (text, limit) => text.length > limit ? text.slice(0, limit - 3) + '...' : text;

    function selectorFor(element) {
        const unique = node => node.id && document.querySelectorAll('#' + CSS.escape(node.id)).length === 1;
        const parts = [];
        for (let node = element; node && node.nodeType === Node.ELEMENT_NODE; node = node.parentElement) {
            if (unique(node)) {
                parts.unshift('#' + CSS.escape(node.id));
                break;
            }
            let part = node.localName;
            const siblings = node.parentElement ? [...node.parentElement.children].filter(n => n.localName === node.localName) : [];
            if (siblings.length > 1) part += `:nth-of-type(${siblings.indexOf(node) + 1})`;
            parts.unshift(part);
            if (node === document.documentElement) break;
        }
        return parts.join(' > ');
    }

    function labelFor(element) {
        for (const name of ['aria-label', 'alt', 'title', 'placeholder']) {
            const value = collapse(element.getAttribute(name) ?? '');
            if (value) return clip(value, LABEL_LIMIT);
        }
        const text = collapse(element.innerText ?? element.textContent ?? '');
        return text ? clip(text, LABEL_LIMIT) : '<' + element.localName + '>';
    }

    function contextFor(range, text) {
        let block = range.commonAncestorContainer;
        if (block.nodeType !== Node.ELEMENT_NODE) block = block.parentElement;
        while (block.parentElement && getComputedStyle(block).display.startsWith('inline')) block = block.parentElement;
        const whole = collapse(block.innerText ?? '');
        const at = Math.max(0, whole.indexOf(collapse(text)));
        const start = Math.max(0, at - CONTEXT_LIMIT / 2);
        return {element: block, context: clip(whole.slice(start, start + CONTEXT_LIMIT), CONTEXT_LIMIT)};
    }

    function place(element, rect) {
        element.style.left = rect.x + 'px';
        element.style.top = rect.y + 'px';
        element.style.width = rect.width + 'px';
        element.style.height = rect.height + 'px';
    }

    function placeComposer(rect) {
        const height = composer.offsetHeight;
        let top = rect.bottom + MARGIN;
        if (top + height > innerHeight - MARGIN) top = rect.top - height - MARGIN;
        top = Math.min(Math.max(MARGIN, top), Math.max(MARGIN, innerHeight - height - MARGIN));
        const left = Math.min(Math.max(MARGIN, rect.left), Math.max(MARGIN, innerWidth - COMPOSER_WIDTH - MARGIN));
        composer.style.left = left + 'px';
        composer.style.top = top + 'px';
    }

    // Show a short result after the composer has closed.
    function notice(text) {
        toast.textContent = text;
        toast.style.display = 'block';
        clearTimeout(notice.timer);
        notice.timer = setTimeout(() => {
            toast.style.display = 'none';
        }, SENT_NOTICE_MS);
    }

    function setStatus(text, error = false) {
        status.textContent = text;
        status.className = error ? 'error' : '';
    }

    // A random ID in UUID form, as Clanker expects. crypto.randomUUID needs a secure context,
    // and plain http pages are not one.
    function newNonce() {
        const hex = Array.from(crypto.getRandomValues(new Uint8Array(16)), byte => byte.toString(16).padStart(2, '0')).join('');
        return [hex.slice(0, 8), hex.slice(8, 12), hex.slice(12, 16), hex.slice(16, 20), hex.slice(20)].join('-');
    }

    function nextFrame() {
        return new Promise(resolve => requestAnimationFrame(() => resolve()));
    }

    async function ask(message) {
        const response = await chrome.runtime.sendMessage(message);
        if (!response) throw new Error(ClankerProtocol.ERROR.lost);
        if (!response.ok) throw new Error(response.error);
        return response.value;
    }

    function fixedIn(element) {
        for (let node = element; node; node = node.parentElement)
            if (getComputedStyle(node).position === 'fixed') return true;
        return false;
    }

    // Hide fixed and sticky elements that are not the target or around it, so they do not repeat on each tile.
    function hideOverlays(element) {
        const keep = new Set([host]);
        for (let node = element; node; node = node.parentElement) keep.add(node);
        const hidden = [];
        for (const node of document.querySelectorAll('*')) {
            if (keep.has(node) || !OVERLAY_POSITIONS.includes(getComputedStyle(node).position)) continue;
            hidden.push([node, node.style.getPropertyValue('visibility'), node.style.getPropertyPriority('visibility')]);
            node.style.setProperty('visibility', 'hidden', 'important');
        }
        return hidden;
    }

    function restoreOverlays(hidden) {
        for (const [node, value, priority] of hidden) {
            if (value) node.style.setProperty('visibility', value, priority);
            else node.style.removeProperty('visibility');
        }
    }

    // Plan the window scroll positions that show the element. Each tile is in document CSS pixels.
    // A fixed element, or one that fits in the window, is one tile of its visible part at the current scroll.
    function planTiles(element) {
        const rect = element.getBoundingClientRect();
        const view = {width: document.documentElement.clientWidth, height: document.documentElement.clientHeight};
        const fits = rect.left >= 0 && rect.top >= 0 && rect.right <= view.width && rect.bottom <= view.height;
        if (fits || fixedIn(element)) {
            const left = Math.max(0, rect.left), top = Math.max(0, rect.top);
            const width = Math.min(view.width, rect.right) - left, height = Math.min(view.height, rect.bottom) - top;
            return {size: {width, height}, tiles: [{x: left + scrollX, y: top + scrollY, width, height}], scroll: false, truncated: false};
        }
        const page = {width: document.documentElement.scrollWidth, height: document.documentElement.scrollHeight};
        const left = Math.max(0, rect.left + scrollX), top = Math.max(0, rect.top + scrollY);
        let width = Math.min(page.width, rect.right + scrollX) - left, height = Math.min(page.height, rect.bottom + scrollY) - top;
        const columns = Math.ceil(width / view.width), rows = Math.ceil(height / view.height);
        const keptColumns = Math.min(columns, TILE_LIMIT), keptRows = Math.min(rows, Math.max(1, Math.floor(TILE_LIMIT / keptColumns)));
        width = Math.min(width, keptColumns * view.width);
        height = Math.min(height, keptRows * view.height);
        const tiles = [];
        for (let row = 0; row < keptRows; ++row) {
            for (let column = 0; column < keptColumns; ++column) {
                const x = left + column * view.width, y = top + row * view.height;
                tiles.push({x, y, width: Math.min(view.width, left + width - x), height: Math.min(view.height, top + height - y)});
            }
        }
        return {size: {width, height}, tiles, scroll: true, truncated: keptColumns < columns || keptRows < rows};
    }

    // Scroll the window to each tile and let the background script stitch them into one PNG.
    // Hide the review UI so the screenshot shows only the page. Returns {shot, truncated} or {error};
    // both are empty when nothing of the element can be shown.
    async function captureElement(element) {
        const {size, tiles, scroll, truncated} = planTiles(element);
        if (size.width < 1 || size.height < 1) return {};
        const viewport = {width: innerWidth, height: innerHeight};
        const origin = {left: scrollX, top: scrollY};
        let hidden = [];
        host.style.visibility = 'hidden';
        try {
            await ask({type: MESSAGE.captureStart, size, viewport});
            for (const [index, tile] of tiles.entries()) {
                if (index === 1) hidden = hideOverlays(element);
                if (scroll) window.scrollTo({left: tile.x, top: tile.y, behavior: 'instant'});
                await nextFrame();
                await nextFrame();
                const rect = {x: tile.x - scrollX, y: tile.y - scrollY, width: tile.width, height: tile.height};
                const view = document.documentElement;
                if (rect.x < -1 || rect.y < -1 || rect.x + rect.width > view.clientWidth + 1 || rect.y + rect.height > view.clientHeight + 1)
                    throw new Error(ClankerProtocol.ERROR.captureScroll);
                await ask({type: MESSAGE.captureTile, rect, at: {x: tile.x - tiles[0].x, y: tile.y - tiles[0].y}});
            }
            const shot = await ask({type: MESSAGE.captureFinish});
            return shot ? {shot, truncated} : {};
        } catch (error) {
            // Drop any tiles the background script still holds for this tab.
            await ask({type: MESSAGE.captureFinish}).catch(() => {});
            return {error: error.message};
        } finally {
            restoreOverlays(hidden);
            if (scroll) window.scrollTo({left: origin.left, top: origin.top, behavior: 'instant'});
            host.style.visibility = '';
        }
    }

    async function openComposer(target, rect, element = null) {
        outline.style.display = 'none';
        draft = {target, rect, image: null, nonce: newNonce(), sending: false};
        const own = draft;
        $('target').textContent = target.kind === TARGET.text ? '"' + clip(target.text, 80) + '"' : target.selector;
        $('target').title = target.kind === TARGET.text ? target.text : target.label;
        $('shot').hidden = true;
        prompt.value = '';
        prompt.disabled = false;
        setStatus('Enter sends. Shift+Enter adds a line. Esc cancels.');
        if (element) {
            const {shot, error, truncated} = await captureElement(element);
            if (draft !== own) return;
            if (error) setStatus(error, true);
            if (truncated) setStatus(TRUNCATED_NOTE);
            if (shot) {
                draft.image = shot.image;
                $('thumb').src = shot.image;
                $('shot').hidden = false;
            }
        }
        composer.style.display = 'block';
        placeComposer(rect);
        prompt.focus();
    }

    function closeComposer() {
        draft = null;
        composer.style.display = 'none';
        getSelection()?.removeAllRanges();
    }

    function send() {
        if (!draft || draft.sending) return;
        const text = prompt.value.trim();
        if (!text) return setStatus('Type feedback first.', true);
        const own = draft;
        own.sending = true;
        prompt.disabled = true;
        setStatus('Sending to ' + agentName + '...');
        const port = chrome.runtime.connect({name: SEND_PORT});
        let finished = false;
        const fail = (error, settled) => {
            finished = true;
            own.sending = false;
            // Clanker rejected this nonce. A retry is a new message.
            if (settled) own.nonce = newNonce();
            if (draft !== own) return notice(`Not sent to ${agentName}: ${error}`);
            prompt.disabled = false;
            prompt.focus();
            setStatus(error, true);
        };
        port.onMessage.addListener(({status: state, error, settled}) => {
            // Clanker queued the message. Esc can now close the composer without losing it.
            own.queued = state !== STATUS.failed;
            if (state === STATUS.sent) {
                finished = true;
                port.disconnect();
                if (draft === own) closeComposer();
                notice('Sent to ' + agentName);
            } else if (state === STATUS.failed) {
                port.disconnect();
                fail(error, settled);
            } else if (draft !== own) {
                return;
            } else if (state === STATUS.waiting) {
                setStatus(`Queued. Clanker sends it when ${agentName} is free. Esc closes this box.`);
            } else if (state === STATUS.question) {
                setStatus(`${agentName} is waiting for your answer in Clanker. Esc closes this box.`);
            } else if (state === STATUS.sending) {
                setStatus('Sending to ' + agentName + '...');
            }
        });
        port.onDisconnect.addListener(() => {
            if (!finished) fail(ClankerProtocol.ERROR.lost, false);
        });
        port.postMessage({
            nonce: own.nonce,
            prompt: text,
            title: document.title,
            target: own.target,
            image: own.image,
        });
    }

    function elementTarget(element) {
        return {kind: TARGET.element, selector: selectorFor(element), label: labelFor(element)};
    }

    function selectionTarget() {
        const selection = getSelection();
        if (!selection || selection.isCollapsed || !selection.rangeCount) return null;
        const text = selection.toString().trim();
        if (!text) return null;
        const range = selection.getRangeAt(0);
        const {element, context} = contextFor(range, text);
        return {
            target: {kind: TARGET.text, selector: selectorFor(element), text: clip(text, TEXT_LIMIT), context},
            rect: range.getBoundingClientRect(),
        };
    }

    function onMove(event) {
        if (!active || draft || isOurs(event)) return;
        const element = event.target instanceof Element ? event.target : null;
        if (!element || element === document.documentElement) {
            outline.style.display = 'none';
            hovered = null;
            return;
        }
        hovered = element;
        place(outline, element.getBoundingClientRect());
        outline.style.display = 'block';
    }

    // Keep page handlers from acting on review clicks. Mouse down stays default so text selection works.
    function onBlocked(event) {
        if (!active || isOurs(event)) return;
        event.stopImmediatePropagation();
        if (event.type === 'contextmenu' || event.type === 'auxclick') event.preventDefault();
    }

    function onClick(event) {
        if (!active || isOurs(event)) return;
        event.preventDefault();
        event.stopImmediatePropagation();
        // An open draft stays until the user sends it or presses Esc.
        if (draft || !event.isTrusted) return;
        const selected = selectionTarget();
        if (selected) return openComposer(selected.target, selected.rect);
        const element = event.target instanceof Element ? event.target : null;
        if (element && element !== document.documentElement) openComposer(elementTarget(element), element.getBoundingClientRect(), element);
    }

    // Listen on the textarea. Outside the closed shadow root, the event path stops at the host.
    function onKey(event) {
        event.stopPropagation();
        if (!active || !draft || event.type !== 'keydown' || event.isComposing || !event.isTrusted) return;
        if (event.key === 'Escape') {
            event.preventDefault();
            if (!draft.sending || draft.queued) closeComposer();
        } else if (event.key === 'Enter' && !event.shiftKey) {
            event.preventDefault();
            send();
        }
    }

    function onViewport() {
        if (!active) return;
        if (hovered && !draft) place(outline, hovered.getBoundingClientRect());
    }

    function activate(name) {
        agentName = name;
        document.documentElement.append(host);
        resume();
    }

    function resume() {
        if (active) return;
        active = true;
        addEventListener('mousemove', onMove, true);
        addEventListener('click', onClick, true);
        for (const type of BLOCKED_EVENTS) addEventListener(type, onBlocked, true);
        addEventListener('scroll', onViewport, true);
        addEventListener('resize', onViewport, true);
    }

    // The page gets its clicks back. The host stays for the result of a message that is still on its way.
    function pause() {
        if (!active) return;
        active = false;
        if (draft) closeComposer();
        outline.style.display = 'none';
        hovered = null;
        removeEventListener('mousemove', onMove, true);
        removeEventListener('click', onClick, true);
        for (const type of BLOCKED_EVENTS) removeEventListener(type, onBlocked, true);
        removeEventListener('scroll', onViewport, true);
        removeEventListener('resize', onViewport, true);
    }

    function deactivate() {
        pause();
        host.remove();
    }

    for (const type of ['keydown', 'keyup', 'keypress']) prompt.addEventListener(type, onKey);
    $('remove').addEventListener('click', () => {
        if (!draft || draft.sending) return;
        draft.image = null;
        $('shot').hidden = true;
        prompt.focus();
    });

    chrome.runtime.onMessage.addListener(message => {
        if (message?.type === MESSAGE.activate) activate(String(message.agent));
        else if (message?.type === MESSAGE.pause) pause();
        else if (message?.type === MESSAGE.deactivate) deactivate();
    });
    globalThis.ClankerReview = {activate, pause, deactivate};
})();
