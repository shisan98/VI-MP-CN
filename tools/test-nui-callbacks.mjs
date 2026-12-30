// Run the actual first-party ROOT and SHIM in isolated JS contexts, with only the browser/IPC edges stubbed.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { webcrypto } from 'node:crypto';
import test from 'node:test';
import vm from 'node:vm';

const source = readFileSync(new URL('../cli/src/nui.rs', import.meta.url), 'utf8');
const embedded = name => source.match(new RegExp(`const ${name}: &str = r#"([\\s\\S]+?)"#;`))[1];
const rootSource = embedded('ROOT').split('<script>')[1].split('</script>')[0];
const shimSource = embedded('SHIM');
const ROOT = 'http://nui.localhost';
const url = 'https://shop/buy';
const flush = () => new Promise(resolve => setImmediate(resolve));

function fixture() {
    const timers = new Map(), calls = [], frames = new Map(), browser = [];
    let clock = 0, nextTimer = 1;
    const timer = {
        setTimeout(fn, delay) {
            const id = nextTimer++;
            timers.set(id, { fn, at: clock + delay });
            return id;
        },
        clearTimeout(id) { timers.delete(id); },
    };
    function tick(ms) {
        const end = clock + ms;
        for (;;) {
            const next = [...timers].filter(([, t]) => t.at <= end).sort((a, b) => a[1].at - b[1].at)[0];
            if (!next) break;
            timers.delete(next[0]);
            clock = next[1].at;
            next[1].fn();
        }
        clock = end;
    }
    const root = { URL, TextEncoder, location: new URL(ROOT), ...timer };
    function trigger(ctx, name, data) {
        ctx.listeners.get(name)?.forEach(fn => fn(data));
    }
    function events(ctx) {
        ctx.listeners = new Map();
        ctx.addEventListener = (name, fn) => {
            if (!ctx.listeners.has(name)) ctx.listeners.set(name, []);
            ctx.listeners.get(name).push(fn);
        };
    }
    const message = (ctx, from, origin, data) => trigger(ctx, 'message', {
        source: from, origin, data, stopImmediatePropagation() {},
    });
    events(root);
    const webview = {};
    events(webview);
    root.chrome = { webview };
    root.document = {
        createElement() {
            const classes = new Set();
            const frame = { style: {}, classList: {
                toggle(name, on) { if (on) classes.add(name); else classes.delete(name); },
                contains(name) { return classes.has(name); },
            }, setAttribute() {}, remove() {}, focus() {} };
            frame.contentWindow = {
                postMessage(payload, to) {
                    if (to === frame.origin) queueMicrotask(() => {
                        if (frame.child) message(frame.child, frame.child.parent, ROOT, payload);
                    });
                },
            };
            return frame;
        },
        body: {
            appendChild(frame) {
                frame.origin = new URL(frame.src).origin;
                frames.set(frame.origin, frame);
            },
        },
    };
    root.ipc = { postMessage(json) {
        const item = JSON.parse(json);
        if (item.t === 'call') {
            if (root.failIpc) throw new Error('IPC closed');
            calls.push(item);
        }
    } };
    root.window = root;
    vm.runInNewContext(rootSource, root);
    const outstanding = () => vm.runInNewContext('calls.size', root);

    // A script can navigate within an iframe and get a fresh document with the same WindowProxy.
    function makeDocument(name, reuseFrame = false) {
        const origin = `https://cfx-nui-${name}`;
        if (!reuseFrame) root.__vimpPage(name, `${origin}/index.html`, origin);
        const frame = frames.get(origin);
        class Xhr extends EventTarget {
            constructor() {
                super();
                this.timeout = 0;
                this.responseType = '';
                this.nativeState = 0;
            }
            get readyState() { return this.nativeState; }
            get status() { return 0; }
            open(method, url) {
                browser.push(['open', method, url]);
                this.nativeState = 1;
                this.dispatchEvent(new Event('readystatechange'));
            }
            send(body) { browser.push(['send', body]); }
            abort() { this.nativeState = 0; browser.push(['abort']); }
            setRequestHeader(...args) { browser.push(['header', ...args]); }
        }
        class Element { setAttribute() {} }
        class MutationObserver {
            constructor(fn) { this.fn = fn; }
            observe(target, options) { child.styles = { mutate: this.fn, target, options }; }
        }
        const child = {
            URL, URLSearchParams, FormData, Request, Response, Headers, Blob, AbortController, DOMException, Event, ProgressEvent: Event, TextDecoder, TextEncoder, btoa, atob, Element, MutationObserver,
            crypto: webcrypto, console: {}, XMLHttpRequest: Xhr,
            document: { readyState: 'complete' }, location: new URL(`${origin}/index.html`), ...timer,
            fetch(...args) { browser.push(['fetch', ...args]); return Promise.resolve(new Response('network')); },
        };
        events(child);
        child.window = child;
        child.parent = {
            postMessage(payload, to) {
                if (to === ROOT) queueMicrotask(() => message(root, frame.contentWindow, origin, payload));
            },
        };
        frame.child = child;
        vm.runInNewContext(shimSource.replace('__RES__', JSON.stringify(name)), child);
        tick(0);
        return child;
    }
    function sendCancel(fromName, id, gen, origin, source) {
        const frame = frames.get(`https://cfx-nui-${fromName}`);
        message(root, source || frame.contentWindow, origin || frame.origin, { __vimpCancel: 1, id, gen });
    }
    return { root, webview, timers, calls, browser, frames, makeDocument, outstanding, sendCancel, tick, trigger };
}

test('resource z-index controls drawing independently of focus and is removed on restart', () => {
    const f = fixture();
    f.makeDocument('hud');
    f.makeDocument('menu');
    const hud = f.frames.get('https://cfx-nui-hud');
    const menu = f.frames.get('https://cfx-nui-menu');
    f.root.__vimpFocus('hud', true, true);
    assert.equal(hud.style.zIndex, '1000000', 'legacy focus ordering without an explicit layer');
    f.trigger(f.webview, 'message', { data: { t: 'zindex', res: 'menu', index: 5 } });
    assert.ok(Number(menu.style.zIndex) > Number(hud.style.zIndex));
    assert.equal(hud.classList.contains('focus'), true, 'the focused page retains input');
    f.root.__vimpFocus('menu', true, true);
    assert.ok(Number(menu.style.zIndex) > Number(hud.style.zIndex));
    f.root.__vimpZindex('hud', 5);
    assert.ok(Number(menu.style.zIndex) > Number(hud.style.zIndex), 'ties keep page creation order');
    f.root.__vimpZindex('hud', 2147483647);
    assert.ok(Number(hud.style.zIndex) > Number(menu.style.zIndex));
    f.root.__vimpZindex('hud', -2147483648);
    assert.ok(Number(hud.style.zIndex) < Number(menu.style.zIndex));
    f.root.__vimpZindex('hud', 2147483648);
    assert.ok(Number(hud.style.zIndex) < Number(menu.style.zIndex), 'invalid layers are ignored');
    f.root.__vimpZindex('missing', 2147483647);
    assert.ok(Number(hud.style.zIndex) < Number(menu.style.zIndex), 'missing pages do not alter layers');
    f.root.__vimpDrop('menu');
    f.root.__vimpDrop('hud');
    f.makeDocument('hud');
    f.makeDocument('menu');
    f.root.__vimpFocus('hud', true, true);
    f.root.__vimpZindex('menu', 5);
    f.root.__vimpDrop('menu');
    assert.equal(f.frames.get('https://cfx-nui-hud').style.zIndex, '1000000', 'legacy focus ordering resumes');
    f.root.__vimpDrop('hud');
    f.makeDocument('hud');
    f.root.__vimpFocus('hud', true, true);
    assert.equal(f.frames.get('https://cfx-nui-hud').style.zIndex, '1000000', 'restart clears explicit ordering');
});

function observe(xhr) {
    const record = [];
    for (const event of ['readystatechange', 'load', 'error', 'abort', 'timeout', 'loadend']) {
        xhr.addEventListener(event, () => record.push([event, xhr.readyState, xhr.status]));
    }
    return record;
}

test('fetch preserves JSON, callback addressing, response headers and empty replies', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    const p = page.fetch(new Request(url, { method: 'POST', body: '{"selected":4}' }));
    await flush();
    assert.deepEqual({ ...f.calls[0], metadata: undefined }, { t: 'call', id: 1, res: 'shop', name: 'buy', body: '{"selected":4}', metadata: undefined });
    assert.equal(f.calls[0].metadata, undefined);
    f.root.__vimpReply(1, '{"ok":true}');
    const answer = await p;
    assert.equal(answer.status, 200);
    assert.equal(answer.headers.get('content-type'), 'application/json; charset=UTF-8');
    assert.deepEqual(await answer.json(), { ok: true });
    assert.equal(f.outstanding(), 0);
    assert.equal(f.timers.size, 0);

    const empty = page.fetch('https://cfx-nui-other/nested%2Fname', { method: 'POST', body: 'input' });
    await flush();
    assert.deepEqual({ ...f.calls[1], metadata: undefined }, { t: 'call', id: 2, res: 'other', name: 'nested/name', body: 'input', metadata: undefined });
    f.root.__vimpReply(2, '');
    assert.deepEqual(await (await empty).json(), {});
});

test('raw fetch and XHR carry HTTP metadata and receive status, headers and body', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    f.root.__vimpRawRoute('shop', 'api', true);
    const response = page.fetch('https://shop/api/item?x=1', {
        method: 'PUT', headers: { 'X-Example': 'alpha' }, body: 'payload',
    });
    await flush();
    assert.equal(f.calls[0].name, 'api/item');
    assert.equal(f.calls[0].body, 'payload');
    assert.deepEqual(JSON.parse(f.calls[0].metadata), {
        method: 'PUT', query: '?x=1', headers: { 'x-example': 'alpha', 'content-type': 'text/plain;charset=UTF-8' },
        rawHeaders: [{ key: 'x-example', value: 'alpha' }, { key: 'content-type', value: 'text/plain;charset=UTF-8' }], emptyBody: false,
        body64: 'cGF5bG9hZA==', resource: 'shop',
    });
    f.root.__vimpReply(1, 'Y3JlYXRlZA==', JSON.stringify({ status: 201, headers: { 'x-result': 'yes' } }), true);
    const r = await response;
    assert.equal(r.status, 201);
    assert.equal(r.headers.get('x-result'), 'yes');
    assert.equal(await r.text(), 'created');

    const xhr = new page.XMLHttpRequest();
    xhr.open('POST', 'https://shop/api?x=2');
    xhr.setRequestHeader('X-Example', 'beta');
    xhr.send('body');
    await flush();
    const m = JSON.parse(f.calls[1].metadata);
    assert.equal(m.method, 'POST');
    assert.equal(m.query, '?x=2');
    assert.equal(m.headers['x-example'], 'beta');
    f.root.__vimpReply(2, '', JSON.stringify({ status: 204, headers: { 'x-result': 'empty' } }), true);
    await flush();
    assert.equal(xhr.status, 204);
    assert.equal(xhr.responseText, '');
    assert.equal(xhr.getResponseHeader('x-result'), 'empty');

    const asset = await page.fetch('https://cfx-nui-shop/style.css');
    assert.equal(await asset.text(), 'network');
    assert.equal(f.calls.length, 2);
});

test('raw binary bodies survive fetch and XHR without UTF-8 conversion', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    f.root.__vimpRawRoute('shop', 'buy', true);
    const payload = new Uint8Array([0, 255, 128, 65]);
    const response = page.fetch(url, { method: 'POST', body: payload });
    await flush();
    assert.equal(JSON.parse(f.calls[0].metadata).body64, 'AP+AQQ==');
    f.root.__vimpReply(1, 'AP+AQQ==', JSON.stringify({ status: 200, headers: {} }), true);
    assert.deepEqual([...new Uint8Array(await (await response).arrayBuffer())], [...payload]);
    const xhr = new page.XMLHttpRequest();
    xhr.open('POST', url);
    xhr.responseType = 'arraybuffer';
    xhr.setRequestHeader('X-Test', 'one');
    xhr.setRequestHeader('X-Test', 'two');
    xhr.send(payload);
    await flush();
    const metadata = JSON.parse(f.calls[1].metadata);
    assert.equal(metadata.body64, 'AP+AQQ==');
    assert.deepEqual(metadata.rawHeaders, [{ key: 'x-test', value: 'one' }, { key: 'x-test', value: 'two' }]);
    f.root.__vimpReply(2, 'AP+AQQ==', JSON.stringify({ status: 200, headers: {} }), true);
    await flush();
    assert.deepEqual([...new Uint8Array(xhr.response)], [...payload]);
});

test('raw body metadata preserves empty, UTF-8 and multipart requests', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    f.root.__vimpRawRoute('shop', 'buy', true);
    const empty = page.fetch(url, { method: 'POST', body: '' });
    await flush();
    assert.equal(JSON.parse(f.calls[0].metadata).body64, '');
    f.root.__vimpReply(1, '{}');
    await empty;
    const unicode = page.fetch(url, { method: 'POST', body: 'é' });
    await flush();
    assert.equal(JSON.parse(f.calls[1].metadata).body64, 'w6k=');
    f.root.__vimpReply(2, '{}');
    await unicode;
    const form = new FormData();
    form.append('field', 'value');
    const multipart = page.fetch(url, { method: 'POST', body: form });
    await flush();
    const meta = JSON.parse(f.calls[2].metadata);
    assert.match(meta.headers['content-type'], /^multipart\/form-data; boundary=/);
    assert.match(Buffer.from(meta.body64, 'base64').toString('utf8'), /name="field"\r\n\r\nvalue/);
    f.root.__vimpReply(3, '{}');
    await multipart;
});

test('invalid raw response metadata rejects fetch and fails XHR', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    const response = page.fetch(url, { method: 'POST' });
    await flush();
    f.root.__vimpReply(1, '', 'not json', true);
    await assert.rejects(response);
    const xhr = new page.XMLHttpRequest(), events = observe(xhr);
    xhr.open('POST', url);
    xhr.send();
    await flush();
    f.root.__vimpReply(2, '', 'not json', true);
    await flush();
    assert.equal(xhr.status, 0);
    assert.ok(events.some(([name]) => name === 'error'));
});

test('aborted fetch is never posted, including while reading a body', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    const controller = new AbortController();
    const failed = new Error('caller canceled');
    controller.abort(failed);
    await assert.rejects(page.fetch(url, { signal: controller.signal }), reason => reason === failed);

    const active = new AbortController();
    let finishBody;
    const request = { url, method: 'POST', signal: active.signal, clone: () => ({
        text: () => new Promise(ok => { finishBody = ok; }),
    }) };
    const pending = assert.rejects(page.fetch(request), { name: 'AbortError' });
    await flush();
    active.abort();
    await pending;
    assert.equal(typeof finishBody, 'function');
    finishBody('{"didNotSend":true}');
    await flush();
    assert.equal(f.calls.length, 0);
    assert.equal(f.timers.size, 0);
});

test('in-flight abort, timeout and IPC errors settle and remove root slots', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    const controller = new AbortController();
    const a = assert.rejects(page.fetch(url, { signal: controller.signal }), { name: 'AbortError' });
    await flush();
    assert.equal(f.outstanding(), 1);
    controller.abort();
    await a;
    await flush();
    assert.equal(f.outstanding(), 0);
    assert.equal(f.timers.size, 0);
    f.root.__vimpReply(1, '{"late":true}');

    const timeout = assert.rejects(page.fetch(url), { name: 'TimeoutError' });
    await flush();
    f.tick(29999);
    assert.equal(f.outstanding(), 1);
    f.tick(1);
    await timeout;
    await flush();
    assert.equal(f.outstanding(), 0);

    f.root.failIpc = true;
    await assert.rejects(page.fetch(url), { name: 'TypeError' });
    assert.equal(f.outstanding(), 0);
    assert.equal(f.timers.size, 0);
});

test('XHR reload/abort/timeout emit the right events without applying late replies', async () => {
    const f = fixture(), page = f.makeDocument('shop'), xhr = new page.XMLHttpRequest();
    const events = observe(xhr);
    xhr.open('POST', url);
    xhr.timeout = 90;
    xhr.send('{}');
    assert.throws(() => xhr.send('again'), { name: 'InvalidStateError' });
    await flush();
    f.tick(89);
    assert.deepEqual(events, [['readystatechange', 1, 0]]);
    f.tick(1);
    await flush();
    assert.deepEqual(events, [['readystatechange', 1, 0], ['readystatechange', 4, 0], ['timeout', 4, 0], ['loadend', 4, 0]]);
    assert.equal(xhr.responseText, '');
    assert.equal(xhr.getResponseHeader('content-type'), null);
    assert.equal(f.outstanding(), 0);

    events.length = 0;
    xhr.open('POST', url);
    xhr.send('second');
    await flush();
    xhr.abort();
    await flush();
    assert.deepEqual(events, [['readystatechange', 1, 0], ['readystatechange', 4, 0], ['abort', 4, 0], ['loadend', 4, 0]]);
    assert.equal(xhr.readyState, 0);
    assert.equal(f.outstanding(), 0);

    events.length = 0;
    xhr.open('POST', url);
    xhr.send('retire');
    await flush();
    xhr.open('POST', url);
    xhr.responseType = 'json';
    xhr.send('replace');
    await flush();
    f.root.__vimpReply(1, '{"expired":true}');
    f.root.__vimpReply(2, '{"aborted":true}');
    f.root.__vimpReply(3, '{"old":true}');
    f.root.__vimpReply(4, '{"current":true}');
    await flush();
    assert.deepEqual(events, [['readystatechange', 1, 0], ['readystatechange', 1, 0], ['readystatechange', 4, 200], ['load', 4, 200], ['loadend', 4, 200]]);
    assert.equal(JSON.stringify(xhr.response), '{"current":true}');
    assert.equal(xhr.responseURL, url);
    assert.equal(xhr.getResponseHeader('content-type'), 'application/json; charset=UTF-8');

    xhr.open('GET', 'https://example.test/network');
    xhr.setRequestHeader('x-test', 'kept');
    xhr.send('plain');
    xhr.abort();
    assert.deepEqual(f.browser.slice(-4), [
        ['open', 'GET', 'https://example.test/network'], ['header', 'x-test', 'kept'], ['send', 'plain'], ['abort'],
    ]);
    assert.equal(Object.hasOwn(xhr, 'response'), false);
    assert.equal(Object.hasOwn(xhr, 'getResponseHeader'), false);
});

test('XHR response types and network fallback are unchanged', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    assert.equal(await (await page.fetch('https://example.test/file')).text(), 'network');
    assert.equal(await (await page.fetch('nui://shop/asset.css')).text(), 'network');
    assert.equal(f.browser.at(-1)[1], 'https://cfx-nui-shop/asset.css');
    for (const type of ['text', 'json', 'arraybuffer', 'blob']) {
        const xhr = new page.XMLHttpRequest();
        xhr.open('POST', url);
        xhr.responseType = type;
        xhr.send('{}');
        await flush();
        f.root.__vimpReply(f.calls.at(-1).id, '{"value":123}');
        await flush();
        let body = xhr.response;
        if (type === 'arraybuffer') body = new TextDecoder().decode(body);
        if (type === 'blob') body = await body.text();
        if (type === 'json') body = JSON.stringify(body);
        assert.equal(body, '{"value":123}');
        if (type === 'text') assert.equal(xhr.responseText, body);
    }
});

test('same-window navigation and iframe replacement cannot receive older replies', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    const old = page.fetch(url);
    await flush();
    // Prove the generation check independently of pagehide traversal/ordering.
    const other = f.makeDocument('shop', true);
    let value;
    const second = other.fetch(url).then(r => r.json()).then(r => { value = r; });
    await flush();
    assert.equal(f.outstanding(), 2);
    f.root.__vimpReply(1, '{"old":true}');
    await flush();
    assert.equal(value, undefined);
    f.root.__vimpReply(2, '{"new":true}');
    await second;
    assert.deepEqual(value, { new: true });

    const pending = assert.rejects(other.fetch(url), { name: 'AbortError' });
    await flush();
    assert.equal(f.outstanding(), 1);
    f.trigger(other, 'pagehide');
    await pending;
    await flush();
    assert.equal(f.outstanding(), 0);
    const willDrop = assert.rejects(other.fetch(url), { name: 'TimeoutError' });
    await flush();
    f.root.__vimpDrop('shop');
    assert.equal(f.outstanding(), 0);
    const third = f.makeDocument('shop');
    const newRequest = third.fetch(url);
    await flush();
    f.root.__vimpReply(4, '{"dropped":true}');
    assert.equal(f.outstanding(), 1);
    f.root.__vimpReply(5, '{"replacement":true}');
    assert.deepEqual(await (await newRequest).json(), { replacement: true });
    f.tick(30000);
    await willDrop;
    await assert.rejects(old, { name: 'TimeoutError' });
});

test('root enforces frame and origin ownership on cancellation and expires unresponsive frames', async () => {
    const f = fixture();
    const shop = f.makeDocument('shop');
    f.makeDocument('other');
    const gen = vm.runInNewContext('Array.from(window.crypto.getRandomValues(new Uint32Array(4)), n => n.toString(16).padStart(8, "0")).join("")', shop);
    const { contentWindow } = f.frames.get('https://cfx-nui-shop');
    f.trigger(f.root, 'message', { source: contentWindow, origin: 'https://cfx-nui-shop',
        data: { __vimpCall: 1, id: 1, gen, name: 'direct' } });
    assert.equal(f.outstanding(), 1);
    f.sendCancel('other', 1, gen);
    f.sendCancel('shop', 1, gen, 'https://elsewhere.test');
    f.sendCancel('shop', 1, gen, undefined, {});
    assert.equal(f.outstanding(), 1);
    f.sendCancel('shop', 1, gen);
    assert.equal(f.outstanding(), 0);

    f.trigger(f.root, 'message', { source: contentWindow, origin: 'https://cfx-nui-shop',
        data: { __vimpCall: 1, id: 2, gen, name: 'unresponsive' } });
    f.tick(30000);
    await flush();
    assert.equal(f.outstanding(), 0);
    assert.equal(f.timers.size, 0);
});

test('nui:// in a directly assigned style is rewritten, on its own element and in inserted ones', () => {
    const { styles, document } = fixture().makeDocument('shop');
    assert.equal(styles.target, document);
    assert.deepEqual({ ...styles.options, attributeFilter: [...styles.options.attributeFilter] },
        { subtree: true, childList: true, attributes: true, attributeFilter: ['style'] });

    function element(css, inside = []) {
        const e = { nodeType: 1, writes: 0, getAttribute: () => css, querySelectorAll: () => inside, style: {} };
        Object.defineProperty(e.style, 'cssText', { get: () => css, set(v) { css = v; e.writes++; } });
        return e;
    }
    const attribute = target => styles.mutate([{ type: 'attributes', target }]);

    const item = element('width: 10px; background-image: url("nui://My_Items/web/images/water.png");');
    attribute(item);
    assert.equal(item.style.cssText, 'width: 10px; background-image: url("https://cfx-nui-my_items/web/images/water.png");');
    attribute(item);
    assert.equal(item.writes, 1, 'its own write is not answered with another one');

    for (const css of [null, '', 'color: red;', 'background: url("https://example.com/a.png");']) {
        const other = element(css);
        attribute(other);
        assert.equal(other.writes, 0, String(css));
    }

    const inner = element('background: url(nui://shop/a.png), url(nui://bag/b.png);');
    const outer = element('background: url(nui://shop/c.png);', [inner]);
    styles.mutate([{ type: 'childList', addedNodes: [{ nodeType: 3 }, outer] }]);
    assert.equal(outer.style.cssText, 'background: url(https://cfx-nui-shop/c.png);');
    assert.equal(inner.style.cssText, 'background: url(https://cfx-nui-shop/a.png), url(https://cfx-nui-bag/b.png);');
});
