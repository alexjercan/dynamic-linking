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
    const BLOCKED_EVENTS = ['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'dblclick', 'auxclick', 'contextmenu'];

    const host = document.createElement('clanker-review');
    const root = host.attachShadow({mode: 'closed'});
    root.innerHTML = `<style>
        :host { all: initial; }
        * { box-sizing: border-box; font: 13px/1.4 system-ui, sans-serif; }
        #outline { position: fixed; pointer-events: none; border: 2px solid #ffdd33; background: #ffdd3322;
                   z-index: 2147483646; display: none; }
        #badge { position: fixed; top: 8px; right: 8px; z-index: 2147483647; display: flex; gap: 8px;
                 align-items: center; padding: 4px 6px 4px 10px; border-radius: 4px; background: #181818;
                 color: #e4e4e4; box-shadow: 0 2px 8px #0008; }
        #badge b { color: #ffdd33; font-weight: 600; }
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
    <div id="badge"><span>Reviewing with <b id="agent"></b></span><button id="stop" type="button">Stop</button></div>
    <div id="composer" role="dialog" aria-label="Send feedback to Clanker">
        <div id="target"></div>
        <div id="shot"><img id="thumb" alt="Screenshot of the target"><button id="remove" type="button">Remove</button></div>
        <textarea id="prompt" maxlength="${PROMPT_LIMIT}" placeholder="Feedback"></textarea>
        <div id="status">Enter sends. Shift+Enter adds a line. Esc cancels.</div>
    </div>`;
    const $ = id => root.getElementById(id);
    const outline = $('outline'), composer = $('composer'), prompt = $('prompt'), status = $('status');

    let active = false;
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

    // Show a short result on the badge after the composer has closed.
    function notice(text) {
        $('agent').textContent = `${agentName} (${text})`;
        clearTimeout(notice.timer);
        notice.timer = setTimeout(() => {
            $('agent').textContent = agentName;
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

    // Hide the review UI so the screenshot shows only the page. Returns {shot} or {error}; both are empty off screen.
    async function captureRect(rect) {
        const viewport = {width: innerWidth, height: innerHeight};
        const box = {x: rect.x, y: rect.y, width: rect.width, height: rect.height};
        if (box.width < 1 || box.height < 1 || rect.right <= 0 || rect.bottom <= 0 || rect.x >= innerWidth || rect.y >= innerHeight)
            return {};
        host.style.visibility = 'hidden';
        await nextFrame();
        await nextFrame();
        try {
            const response = await chrome.runtime.sendMessage({type: MESSAGE.capture, rect: box, viewport});
            if (!response) return {error: ClankerProtocol.ERROR.lost};
            return response.ok ? {shot: response.value} : {error: response.error};
        } finally {
            host.style.visibility = '';
        }
    }

    async function openComposer(target, rect, visual) {
        outline.style.display = 'none';
        draft = {target, rect, image: null, nonce: newNonce(), sending: false};
        const own = draft;
        $('target').textContent = target.kind === TARGET.text ? '"' + clip(target.text, 80) + '"' : target.selector;
        $('target').title = target.kind === TARGET.text ? target.text : target.label;
        $('shot').hidden = true;
        prompt.value = '';
        prompt.disabled = false;
        setStatus('Enter sends. Shift+Enter adds a line. Esc cancels.');
        if (visual) {
            const {shot, error} = await captureRect(rect);
            if (draft !== own) return;
            if (error) setStatus(error, true);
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
            if (draft !== own) return notice('not sent: ' + error);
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
                notice('sent');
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
        if (selected) return openComposer(selected.target, selected.rect, false);
        const element = event.target instanceof Element ? event.target : null;
        if (element && element !== document.documentElement) openComposer(elementTarget(element), element.getBoundingClientRect(), true);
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
        $('agent').textContent = name;
        if (active) return;
        active = true;
        document.documentElement.append(host);
        addEventListener('mousemove', onMove, true);
        addEventListener('click', onClick, true);
        for (const type of BLOCKED_EVENTS) addEventListener(type, onBlocked, true);
        addEventListener('scroll', onViewport, true);
        addEventListener('resize', onViewport, true);
    }

    function deactivate() {
        if (!active) return;
        active = false;
        closeComposer();
        host.remove();
        removeEventListener('mousemove', onMove, true);
        removeEventListener('click', onClick, true);
        for (const type of BLOCKED_EVENTS) removeEventListener(type, onBlocked, true);
        removeEventListener('scroll', onViewport, true);
        removeEventListener('resize', onViewport, true);
    }

    for (const type of ['keydown', 'keyup', 'keypress']) prompt.addEventListener(type, onKey);
    $('stop').addEventListener('click', () => {
        deactivate();
        chrome.runtime.sendMessage({type: MESSAGE.unpin});
    });
    $('remove').addEventListener('click', () => {
        if (!draft || draft.sending) return;
        draft.image = null;
        $('shot').hidden = true;
        prompt.focus();
    });

    chrome.runtime.onMessage.addListener(message => {
        if (message?.type === MESSAGE.activate) activate(String(message.agent));
        else if (message?.type === MESSAGE.deactivate) deactivate();
    });
    globalThis.ClankerReview = {activate, deactivate};
})();
