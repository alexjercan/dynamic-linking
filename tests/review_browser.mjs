import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import {cdp, click, close, evaluate, inside, key, mouse, point, type, wait} from './review_page.mjs';

const [, url, sheet, screenshot] = process.argv.slice(2);
const find = id => `document.querySelector('#${id}')`;
const mode = find('mode');
const marks = find('marks');
const field = find('comment');
const form = "document.querySelector('form')";
const target = find('target') + '.textContent';
const sent = find('status') + ".textContent === 'Feedback sent.'";
const summary = "document.querySelector('summary')";
const opened = "document.querySelector('details').open";
const clip = find('clip');
const shows = color => `document.readyState === 'complete' && getComputedStyle(${find('pay')}).color === '${color}'`;
const ready = `${mode}?.disabled === false`;
const revision = number => `(async () => (await (await fetch('state')).json()).revision === ${number})()`;

try {
    await cdp('Page.navigate', {url});
    await wait(ready);
    await wait(shows('rgb(255, 0, 0)'), inside);

    // The page works normally with Comment off.
    await click(summary);
    assert.equal(await inside(opened), true);
    assert.equal(await inside(find('rank-2') + '.hidden'), true);
    await click(find('next'));
    assert.equal(await inside(find('rank-2') + '.hidden'), false);
    assert.equal(await evaluate(form + '.hidden'), true);
    await inside(`(async () => { ${clip}.muted = true; await ${clip}.play(); })()`);
    await wait(clip + '.currentTime > 0.3', inside);
    await inside(`new Promise(resolve => {
        ${clip}.pause();
        ${clip}.addEventListener('seeked', resolve, {once: true});
        ${clip}.currentTime = 2.5;
    })`);
    assert.equal(await inside(clip + '.currentTime'), 2.5);

    // Page scripts cannot read the shell, reach its endpoints, or leave the frame.
    const shell = new URL(url);
    assert.deepEqual(await inside(`(async () => {
        const blocked = async action => {
            try { return String(await action()); } catch (error) { return error.name; }
        };
        return [
            await blocked(() => parent.document),
            await blocked(() => parent.location.href),
            await blocked(() => { top.location = 'about:blank'; }),
            await blocked(() => fetch('${shell.href}state')),
            await blocked(() => fetch('${shell.href}comment', {method: 'POST', mode: 'no-cors', body: '{}'})),
            String(document.referrer), String(window.open('${shell.href}')),
            document.querySelectorAll('script').length,
        ];
    })()`), ['SecurityError', 'SecurityError', 'SecurityError', 'TypeError', 'TypeError', '', 'null', 1]);
    // Forged messages on the window are ignored, with Comment off or on.
    const forge = `parent.postMessage({type: 'select', target: 'forged', rects: [[0, 0, 9, 9]]}, '*')`;
    await inside(forge);
    await evaluate(mode + '.click()');
    await inside(forge);
    await inside(find('pay') + '.click()');
    await new Promise(resolve => setTimeout(resolve, 200));
    assert.equal(await evaluate(form + '.hidden'), true);

    await mouse('mouseMoved', await point(find('pay')));
    await wait(marks + '.childElementCount === 1');
    await click(find('pay'));
    await wait(`!${form}.hidden`);
    assert.match(await evaluate(target), /^button#pay/);
    assert.equal(await evaluate('document.hasFocus() && document.activeElement === ' + field), true);
    assert.equal(await evaluate(marks + ".hasAttribute('data-pinned')"), true);
    await type('First browser comment');
    await key('Enter', 13, 8);
    await type('second line');
    assert.equal(await evaluate(field + '.value'), 'First browser comment\nsecond line');

    await fs.writeFile(sheet, '#pay { color: blue }');
    await wait(revision(2));
    assert.equal(await inside(shows('rgb(255, 0, 0)')), true);
    assert.equal(await inside(find('rank-2') + '.hidden'), false);
    await key('Enter', 13);
    await wait(`${sent} && ${form}.hidden && ${ready}`);
    await wait(shows('rgb(0, 0, 255)'), inside);
    assert.equal(await evaluate(mode + ".getAttribute('aria-pressed')"), 'true');

    const range = `(() => {
        const range = document.createRange();
        range.setStart(${find('copy')}.firstChild, 0);
        range.setEnd(${find('copy')}.firstChild, 13);
        return range;
    })()`;
    const start = await point(range, 'start');
    const end = await point(range, 'end');
    await mouse('mouseMoved', start);
    await mouse('mousePressed', start, 1);
    await mouse('mouseMoved', end, 1);
    await mouse('mouseReleased', end);
    await wait(`!${form}.hidden`);
    assert.equal(await evaluate(target), 'Text "Selected text" at p#copy');
    await type('Selected browser comment');
    await key('Enter', 13);
    await wait(`${sent} && ${form}.hidden`);

    await click(find('pay'));
    await wait(`!${form}.hidden`);
    await type('Discarded browser comment');
    await fs.writeFile(sheet, '#pay { color: green }');
    await wait(revision(3));
    assert.equal(await inside(shows('rgb(0, 0, 255)')), true);
    await key('Escape', 27);
    await wait(`${form}.hidden && ${ready}`);
    await wait(shows('rgb(0, 128, 0)'), inside);
    assert.equal(await evaluate(marks + '.childElementCount'), 0);

    // Controls and video become targets while commenting.
    await click(find('next'));
    await wait(`!${form}.hidden`);
    assert.match(await evaluate(target), /^button#next/);
    assert.equal(await inside(find('rank-2') + '.hidden'), true);
    await key('Escape', 27);
    await wait(form + '.hidden');
    await evaluate(mode + '.click()');
    await click(find('next'));
    await inside(`new Promise(resolve => {
        ${clip}.addEventListener('seeked', resolve, {once: true});
        ${clip}.preload = 'auto';
        ${clip}.currentTime = 2.5;
    })`);
    await evaluate(mode + '.click()');
    await click(clip);
    await wait(`!${form}.hidden`);
    assert.equal(await inside(clip + '.paused'), true);
    assert.equal(await evaluate(target), 'video#clip | at 2.50s');
    await type('Clip browser comment');
    if (screenshot) {
        const {data} = await cdp('Page.captureScreenshot');
        await fs.writeFile(screenshot, Buffer.from(data, 'base64'));
    }
    await key('Enter', 13);
    await wait(`${sent} && ${form}.hidden`);

    await evaluate(mode + '.click()');
    await click(summary);
    assert.equal(await inside(opened), true);
    await click(find('away'));
    await click(find('jump'));
    assert.equal(await inside('location.hash'), '#copy');
    assert.equal(await evaluate(form + '.hidden'), true);
    assert.equal(await evaluate(marks + '.childElementCount'), 0);
    assert.equal(await evaluate('location.href'), url);
    console.log('PASS: Chromium page scripts, isolation, video seek, comments, text selection, Escape, and same-tab reload');
} finally {
    close();
}
