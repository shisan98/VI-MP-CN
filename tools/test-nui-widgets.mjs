// The <select> lists and the drag and drop of resource pages (cli/src/nui_widgets.js), in a real browser without the game.
// The mouse and keys go in through the DevTools protocol, as `vimp nui` sends the game's. Needs Chrome or Chromium (CHROME names it).
//
//   node --test tools/test-nui-widgets.mjs
import assert from 'node:assert/strict';
import { spawn, spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import test, { after, before } from 'node:test';

const chrome = [process.env.CHROME, 'google-chrome', 'chromium', 'chromium-browser', '/opt/pw-browsers/chromium']
    .find(c => c && spawnSync(c, ['--version']).status === 0);
const options = { skip: chrome ? false : 'no Chrome or Chromium here (set CHROME)' };
const widgets = readFileSync(new URL('../cli/src/nui_widgets.js', import.meta.url), 'utf8');
const EVENTS = 'mousedown mouseup click input change keydown keyup dragstart drag dragenter dragover dragleave drop dragend pointercancel';
const sleep = ms => new Promise(r => setTimeout(r, ms));

const dir = mkdtempSync(join(tmpdir(), 'vimp-widgets-'));
let browser, socket, next = 1;
const waiting = new Map();
const cdp = (method, params = {}) => new Promise((ok, fail) => {
    waiting.set(next, { ok, fail });
    socket.send(JSON.stringify({ id: next++, method, params }));
});

before(async () => {
    if (!chrome) return;
    browser = spawn(chrome, ['--headless', '--no-sandbox', '--disable-gpu', '--no-first-run', '--window-size=800,600', '--remote-debugging-port=0',
        `--user-data-dir=${join(dir, 'profile')}`, 'about:blank'], { stdio: 'ignore' });
    let port;
    for (let i = 0; i < 150 && !port; ++i) {
        await sleep(100);
        try { port = readFileSync(join(dir, 'profile', 'DevToolsActivePort'), 'utf8').split('\n')[0]; } catch { /* not yet */ }
    }
    const pages = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
    socket = new WebSocket(pages.find(p => p.type === 'page').webSocketDebuggerUrl);
    await new Promise((ok, fail) => { socket.onopen = ok; socket.onerror = fail; });
    socket.onmessage = m => {
        const { id, result, error } = JSON.parse(m.data);
        if (!waiting.has(id)) return;
        const { ok, fail } = waiting.get(id);
        waiting.delete(id);
        if (error) fail(new Error(error.message)); else ok(result);
    };
});
after(async () => {
    if (browser) { const gone = new Promise(r => browser.once('exit', r)); cdp('Browser.close').catch(() => {}); await gone; }
    rmSync(dir, { recursive: true, force: true, maxRetries: 10, retryDelay: 200 });
});

const run = async expression => {
    const r = await cdp('Runtime.evaluate', { expression: `(async()=>JSON.stringify(await(${expression})))()`, awaitPromise: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description);
    return r.result.value === undefined ? undefined : JSON.parse(r.result.value);
};
let pageNo = 0;
async function open(body) {
    const file = join(dir, `page${++pageNo}.html`);
    // attachShadow is watched only to look into the closed layers from here.
    writeFileSync(file, `<!doctype html><html><head><script>window.layers=[];{const a=Element.prototype.attachShadow;
        Element.prototype.attachShadow=function(o){const r=a.call(this,o);if(o.mode==='closed')layers.push({host:this,root:r});return r}}</script>
        <script>${widgets}</script><script>window.log=[];for(const t of '${EVENTS}'.split(' '))addEventListener(t,e=>log.push(t));
        window.layer=()=>layers.filter(l=>l.host.isConnected)[0];
        window.rows=()=>layer()?[...layer().root.firstChild.children]:null;
        window.rowBox=text=>{const r=rows().find(x=>x.textContent===text).getBoundingClientRect();return[r.left+r.width/2,r.top+r.height/2]}</script>
        <style>body{margin:0;background:#223;font:16px sans-serif}</style></head><body>${body}</body></html>`);
    await cdp('Page.navigate', { url: `file://${file}` });
    for (let i = 0; i < 100; ++i) {
        if (await run(`location.href.endsWith('page${pageNo}.html')&&document.readyState==='complete'`).catch(() => false)) break;
        await sleep(30);
    }
    await sleep(150); // drawn once: the browser finds what is under the mouse by that
}
const mouse = (type, x, y, buttons = 0, button = 'none') =>
    cdp('Input.dispatchMouseEvent', { type, x, y, buttons, button, clickCount: type === 'mouseMoved' ? 0 : 1 });
const press = async (x, y) => { await mouse('mouseMoved', x, y); await mouse('mousePressed', x, y, 1, 'left'); };
const release = (x, y) => mouse('mouseReleased', x, y, 0, 'left');
const click = async (x, y) => { await press(x, y); await release(x, y); };
const key = async (k, vk, modifiers = 0) => {
    const e = { key: k, code: k === ' ' ? 'Space' : k.length === 1 ? 'Key' + k.toUpperCase() : k, windowsVirtualKeyCode: vk, modifiers };
    await cdp('Input.dispatchKeyEvent', { type: 'rawKeyDown', ...e });
    if (k.length === 1) await cdp('Input.dispatchKeyEvent', { type: 'char', text: k, key: k, modifiers });
    await cdp('Input.dispatchKeyEvent', { type: 'keyUp', ...e });
};
async function dragTo(x, y, X, Y) {
    await press(x, y);
    for (let i = 1; i <= 6; ++i) await mouse('mouseMoved', x + (X - x) * i / 6, y + (Y - y) * i / 6, 1, 'left');
}

const SELECT = `<select id=s style="position:absolute;left:40px;top:40px;width:160px;height:30px;background:rgba(255,255,255,.08);color:#fff">
    <option>Shirts<option>Hats<option disabled>Masks<optgroup label="Legs"><option value=t>Trousers<option hidden>Secret</optgroup><option>Shoes</select>`;

test('a list opens in the page and a click chooses', options, async () => {
    await open(SELECT);
    await click(100, 55);
    assert.deepEqual(await run('rows().map(r=>r.textContent)'), ['Shirts', 'Hats', 'Masks', 'Legs', 'Trousers', 'Shoes']);
    const [box, host] = await run(`[s.getBoundingClientRect(),layer().host.getBoundingClientRect()].map(r=>[r.left,r.bottom,r.top])`);
    assert.deepEqual([host[0], host[2]], [box[0], box[1]], 'right under the select');
    assert.equal(await run('document.activeElement.id'), 's');
    await run('log.length=0');
    await click(...await run(`rowBox('Masks')`));
    assert.equal(await run('s.value+!!layer()'), 'Shirtstrue', 'one that is disabled is not chosen');
    await click(...await run(`rowBox('Trousers')`));
    assert.deepEqual(await run('[s.value,!!layer(),log]'), ['t', false, ['input', 'change']], 'the page sees the change and no click on the list');
    await run('log.length=0');
    await click(500, 400);
    assert.deepEqual(await run('log'), ['mousedown', 'mouseup', 'click'], 'the next click is the page\'s');
});

test('press, move to a row and release, as in Windows', options, async () => {
    await open(SELECT);
    await press(100, 55);
    const [x, y] = await run(`rowBox('Hats')`);
    await mouse('mouseMoved', x, y, 1, 'left');
    await release(x, y);
    assert.deepEqual(await run('[s.value,!!layer()]'), ['Hats', false]);
});

test('a second click, one elsewhere and a menu that closes all close the list', options, async () => {
    await open(`<div id=menu>${SELECT}</div>`);
    await click(100, 55);
    await click(100, 55);
    assert.equal(await run('!!layer()'), false);
    await click(100, 55);
    await run('log.length=0');
    await click(500, 400);
    assert.deepEqual(await run('[!!layer(),s.value,log]'), [false, 'Shirts', ['mousedown', 'mouseup', 'click']]);
    await click(100, 55);
    await run(`(menu.style.opacity=0,new Promise(r=>setTimeout(r,100)))`);
    assert.equal(await run('!!layer()'), false);
});

test('the keyboard', options, async () => {
    await open(SELECT);
    await run('s.focus()');
    await key(' ', 32);
    assert.equal(await run('!!layer()'), true);
    await run('log.length=0');
    await key('ArrowDown', 40);
    await key('ArrowDown', 40);
    await key('Enter', 13);
    assert.deepEqual(await run('[s.value,!!layer(),log]'), ['t', false, ['input', 'change']], 'disabled rows are passed over');
    await key('F4', 115);
    await key('s', 83);
    await key('s', 83);
    await key('Enter', 13);
    assert.equal(await run('s.value'), 'Shirts', 's goes to Shoes, again to Shirts');
    await key('F4', 115);
    await run('log.length=0');
    await key('Escape', 27);
    assert.deepEqual(await run('[!!layer(),log]'), [false, []], 'Escape closes the list, not the menu it is in');
    await key('Escape', 27);
    assert.deepEqual(await run('log'), ['keydown', 'keyup']);
});

test('at the bottom of the screen it opens upwards; in a scaled page and in a modal dialog it still works', options, async () => {
    await open(`<div style="position:fixed;left:20px;bottom:10px;transform:scale(1.5);transform-origin:0 100%"><select id=s><option>one<option>two<option>three</select></div>`);
    const at = () => run(`(r=>[r.left+r.width/2,r.top+r.height/2])(s.getBoundingClientRect())`);
    await click(...await at());
    assert.ok(await run(`layer().host.getBoundingClientRect().bottom<=s.getBoundingClientRect().top+1`));
    assert.ok(await run(`parseFloat(getComputedStyle(layer().root.firstChild).fontSize)>19`));
    await click(...await run(`rowBox('two')`));
    assert.equal(await run('s.value'), 'two');
    await open(`<dialog id=d><select id=s><option>one<option>two</select></dialog><script>d.showModal()</script>`);
    await click(...await at());
    await click(...await run(`rowBox('two')`));
    assert.equal(await run('s.value'), 'two');
});

test('a long list scrolls with the wheel and stays in the page', options, async () => {
    await open(`<select id=s style="position:absolute;left:40px;top:100px">${Array.from({ length: 200 }, (_, i) => `<option>Item ${i}`).join('')}</select>`);
    await click(60, 108);
    assert.ok(await run('layer().host.getBoundingClientRect().bottom<=innerHeight'));
    const [x, y] = await run(`rowBox('Item 3')`);
    await cdp('Input.dispatchMouseEvent', { type: 'mouseWheel', x, y, deltaX: 0, deltaY: 300 });
    await sleep(400);
    assert.ok(await run('layer().root.firstChild.scrollTop>100'));
});

const ITEMS = `<div id=a draggable=true style="position:absolute;left:40px;top:200px;width:60px;height:60px;background:#a33">bread</div>
    <div id=b style="position:absolute;left:400px;top:200px;width:90px;height:90px;background:#3a3"></div>
    <script>window.seen={};a.addEventListener('dragstart',e=>{e.dataTransfer.setData('text/plain','bread');e.dataTransfer.effectAllowed='move'});
    b.addEventListener('dragover',e=>{e.preventDefault();e.dataTransfer.dropEffect='move'});
    b.addEventListener('drop',e=>{seen.drop=[e.dataTransfer.getData('text/plain'),e.clientX,e.clientY]});
    a.addEventListener('dragend',e=>seen.end=e.dataTransfer.dropEffect)</script>`;
const once = 'log.filter((t,i)=>t!==log[i-1]&&t!=="drag")';

test('an item is dragged and dropped', options, async () => {
    await open(ITEMS);
    await dragTo(60, 230, 440, 240);
    const ghost = await run('(r=>[r.left,r.top,r.width])(layer().root.firstChild.getBoundingClientRect())');
    assert.deepEqual(ghost.map(Math.round), [420, 210, 60], 'its picture follows the mouse where it was held');
    await release(440, 240);
    assert.deepEqual(await run('seen'), { drop: ['bread', 440, 240], end: 'move' });
    const log = await run(once);
    assert.deepEqual(log.slice(0, 3), ['mousedown', 'dragstart', 'pointercancel']);
    assert.deepEqual(log.slice(-3), ['dragover', 'drop', 'dragend'], 'no mouseup and no click after it');
    assert.equal(await run('!!layer()'), false);
});

test('a drop where nothing takes it, Escape and a lost release', options, async () => {
    await open(ITEMS);
    await dragTo(60, 230, 300, 450);
    await release(300, 450);
    assert.deepEqual(await run('seen'), { end: 'none' });
    await open(ITEMS);
    await dragTo(60, 230, 440, 240);
    await key('Escape', 27);
    await release(440, 240);
    assert.deepEqual(await run('[seen,!!layer(),log.includes("keydown")||log.includes("keyup")]'), [{ end: 'none' }, false, false]);
    await open(ITEMS);
    await dragTo(60, 230, 440, 240);
    await mouse('mouseMoved', 445, 240);
    assert.deepEqual(await run('[seen,!!layer()]'), [{ end: 'none' }, false]);
});

test('a page that refuses the drag keeps its mouse', options, async () => {
    await open(`<div id=a draggable=true style="position:absolute;left:40px;top:200px;width:60px;height:60px;background:#a33"></div>
        <script>a.addEventListener('dragstart',e=>e.preventDefault())</script>`);
    await dragTo(60, 230, 440, 240);
    await release(440, 240);
    assert.deepEqual((await run('log')).filter(t => t !== 'click'), ['mousedown', 'dragstart', 'mouseup']);
});
