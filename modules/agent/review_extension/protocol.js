// Names shared by the popup, the service worker, and the content script.
// Native message keys match modules/agent/agent_browser.c. Classic scripts load this before their own code.
globalThis.ClankerProtocol = Object.freeze({
    HOST: 'com.clanker.review',
    NATIVE: Object.freeze({
        agents: 'agents',
        send: 'send',
        status: 'status',
        error: 'error',
    }),
    STATUS: Object.freeze({
        waiting: 'waiting',
        question: 'question',
        sending: 'sending',
        sent: 'sent',
        failed: 'failed',
    }),
    // Messages between extension pages, the service worker, and the content script.
    MESSAGE: Object.freeze({
        agents: 'clanker-agents',
        pin: 'clanker-pin',
        unpin: 'clanker-unpin',
        pinned: 'clanker-pinned',
        pause: 'clanker-pause',
        resume: 'clanker-resume',
        activate: 'clanker-activate',
        deactivate: 'clanker-deactivate',
        // A screenshot is one start, one tile per scroll position, and one finish.
        captureStart: 'clanker-capture-start',
        captureTile: 'clanker-capture-tile',
        captureFinish: 'clanker-capture-finish',
    }),
    // Kinds of review target in a send request.
    TARGET: Object.freeze({
        element: 'element',
        text: 'text',
    }),
    DEFAULT_APP: 'Clanker', // Apps before the Office connection do not send their name.
    SEND_PORT: 'clanker-send',
    CONTENT_SCRIPTS: ['protocol.js', 'content.js'],
    ERROR: Object.freeze({
        unavailable: 'The browser host is not registered. Start Clanker or the Office and try again.',
        lost: 'Lost the connection. Check that Clanker or the Office is running and try again.',
        unpinned: 'Choose an agent for this tab first.',
        capture: 'The screenshot came back empty. Enter sends the comment without it.',
        captureOrder: 'The screenshot tiles arrived out of order. Click the element again.',
        captureScroll: 'The page did not scroll to the next part of the element. Enter sends the comment without a screenshot.',
        captureSize: 'The screenshot is larger than the app accepts. Enter sends the comment without it.',
    }),
});
