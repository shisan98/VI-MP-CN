// The page that draws presentCard's cards (client/joincard.html), in a real browser without the game: what it sends
// back, and that nothing a server writes in a card becomes HTML or script. Needs Chrome or Chromium (CHROME names it).
//
//   node --test tools/test-joincard-page.mjs
import assert from 'node:assert/strict';
import { execFileSync, spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import test from 'node:test';

const chrome = [process.env.CHROME, 'google-chrome', 'chromium', 'chromium-browser', '/opt/pw-browsers/chromium']
    .find(c => c && spawnSync(c, ['--version']).status === 0);
const page = readFileSync(new URL('../client/joincard.html', import.meta.url), 'utf8');

// Runs `steps` in the page after it loaded; it gets the calls the page made and gives back what to look at.
function run(steps) {
    const dir = mkdtempSync(join(tmpdir(), 'vimp-joincard-'));
    const before = `<script>const calls=[],opened=[];window.GetParentResourceName=()=>'vimp-join-card';
        window.invokeNative=(what,url)=>opened.push([what,url]);
        window.fetch=(url,o)=>{calls.push([url,o.body]);return Promise.resolve()};</script>`;
    const after = `<script>(async()=>{
        const send=async m=>{window.postMessage(m,'*');await new Promise(r=>setTimeout(r,20))};
        const card=(c,id=1)=>send({type:'card',id,card:typeof c==='string'?c:JSON.stringify(c),server:'My server'});
        const all=s=>[...document.querySelectorAll('#card '+s)];
        const press=text=>all('button').find(b=>b.textContent===text).click();
        let out;try{out={ok:await(${steps})({send,card,all,press,calls,opened})}}catch(e){out={error:String(e.stack||e)}}
        document.documentElement.replaceChildren();const p=document.createElement('pre');
        p.textContent='RESULT'+btoa(unescape(encodeURIComponent(JSON.stringify(out))))+'END';document.documentElement.append(p)})()</script>`;
    try {
        const file = join(dir, 'page.html');
        writeFileSync(file, page.replace('<head>', () => '<head>' + before).replace('</body>', () => after + '</body>'));
        const dom = execFileSync(chrome, ['--headless', '--no-sandbox', '--disable-gpu', `--user-data-dir=${join(dir, 'profile')}`,
            '--virtual-time-budget=6000', '--dump-dom', `file://${file}`], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'], timeout: 30_000 });
        const out = JSON.parse(Buffer.from(/<pre>RESULT(.*?)END/s.exec(dom)?.[1] ?? assert.fail('the page did not finish'), 'base64').toString());
        assert.equal(out.error, undefined);
        return out.ok;
    } finally {
        rmSync(dir, { recursive: true, force: true, maxRetries: 5 });
    }
}
const options = { skip: chrome ? false : 'no Chrome or Chromium here (set CHROME)' };

test('the answer is what FiveM gives the callback', options, () => {
    const got = run(async ({ card, all, press, calls }) => {
        await card({ type: 'AdaptiveCard', body: [
            { type: 'Input.Text', id: 'name', value: 'Ana' },
            { type: 'Input.Text', id: 'password', style: 'password' },
            { type: 'Input.Number', id: 'age', value: 20 },
            { type: 'Input.Toggle', id: 'rules', title: 'Rules', valueOn: 'yes', valueOff: 'no' },
            { type: 'Input.ChoiceSet', id: 'job', value: 'b', choices: [{ title: 'A', value: 'a' }, { title: 'B', value: 'b' }] },
            { type: 'Input.ChoiceSet', id: 'tags', isMultiSelect: true, value: 'x,z', choices: ['x', 'y', 'z'].map(v => ({ title: v, value: v })) },
            { type: 'Input.ChoiceSet', id: 'none', choices: [{ title: 'A', value: 'a' }] },
        ], actions: [{ type: 'Action.Submit', id: 'go', title: 'Join', data: { from: 'form', name: 'overridden' } }] }, 42);
        all('input')[1].value = 'pässword';
        press('Join');
        press('Join');
        return { calls, disabled: all('button').at(-1).disabled };
    });
    assert.equal(got.calls.length, 1, 'one press, one answer');
    assert.equal(got.calls[0][0], 'https://vimp-join-card/submit');
    const [id, ...rest] = got.calls[0][1].split(' ');
    assert.equal(id, '42');
    assert.deepEqual(JSON.parse(rest.join(' ')), { from: 'form', name: 'Ana', password: 'pässword', age: '20', rules: 'no', job: 'b', tags: 'x,z', submitId: 'go' });
    assert.ok(got.disabled);
});

test('a form that is not right does not leave, and one that stays up can be sent again', options, () => {
    const got = run(async ({ send, card, all, press, calls }) => {
        await card({ body: [
            { type: 'Input.Text', id: 'code', isRequired: true, regex: '^\\d{4}$', errorMessage: 'Four digits' },
            { type: 'Input.Number', id: 'n', max: 5, value: 9 },
            { type: 'Input.Toggle', id: 'ok', title: 'I accept', isRequired: true },
            { type: 'Input.Text', id: 'hidden', isRequired: true, isVisible: false },
        ], actions: [{ type: 'Action.Submit', title: 'Go' }] });
        press('Go');
        const why = all('.why').map(e => e.hidden ? '' : e.textContent), before = calls.length;
        const [code, n, ok] = all('input');
        code.value = '1234'; n.value = '5'; ok.checked = true;
        press('Go');
        await send({ type: 'sent' });
        await new Promise(r => setTimeout(r, 1700));
        press('Go');
        return { why, before, after: calls.length };
    });
    assert.deepEqual(got.why, ['Four digits', 'At most 5.', 'This is needed.', '']);
    assert.equal(got.before, 0);
    assert.equal(got.after, 2);
});

test('ShowCard, ToggleVisibility and the list of choices', options, () => {
    const got = run(async ({ card, all, press, calls }) => {
        await card({ body: [
            { type: 'Input.Text', id: 'outer', value: '1' },
            { type: 'TextBlock', id: 'more', text: 'More', isVisible: false },
            { type: 'Input.ChoiceSet', id: 'pick', placeholder: 'Pick one', choices: [{ title: 'Red', value: 'r' }] },
        ], actions: [
            { type: 'Action.ToggleVisibility', title: 'Toggle', targetElements: ['more'] },
            { type: 'Action.ShowCard', title: 'Reason', card: { body: [{ type: 'Input.Text', id: 'inner', value: '2' }], actions: [{ type: 'Action.Submit', title: 'Send' }] } },
            { type: 'Action.Submit', title: 'Plain' },
        ] });
        const more = () => all('p').find(p => p.textContent === 'More').hidden, was = more();
        press('Toggle');
        const now = more();
        press('Pick one');
        press('Red');
        press('Reason');
        press('Send');
        return { was, now, calls };
    });
    assert.deepEqual([got.was, got.now], [true, false]);
    assert.deepEqual(JSON.parse(got.calls[0][1].slice(2)), { outer: '1', pick: 'r', inner: '2' });
});

test('a card brings no HTML, no script and no address of its own', options, () => {
    const got = run(async ({ send, card, all, press, opened }) => {
        window.hit = 0;
        const bad = '<img src=x onerror="hit=1"><script>hit=1<\/script>';
        await card({ backgroundImage: 'https://x/");}*{display:none', body: [
            { type: 'TextBlock', text: bad + ' [click](javascript:hit=1) **bold**', color: bad, size: bad },
            { type: 'Image', url: 'javascript:hit=1' }, { type: 'Image', url: 'file:///c:/x.png' }, { type: 'Image', url: 'http://plain/x.png' },
            { type: 'constructor' }, { type: '__proto__', fallback: { type: 'TextBlock', text: 'fallback' } },
            { type: 'FactSet', facts: [{ title: bad, value: bad }, null, 7] }, null, 5, 'x', [[]],
            { type: 'Input.ChoiceSet', id: '__proto__', choices: [{ title: bad, value: bad }] },
        ], actions: [
            { type: 'Action.OpenUrl', title: 'Script', url: 'javascript:hit=1' }, { type: 'Action.OpenUrl', title: 'File', url: 'file:///c:/' },
            { type: 'Action.OpenUrl', title: 'Rules', url: 'https://example.org/rules' }, { type: 'constructor', title: 'No' },
        ] });
        const seen = { tags: all(':is(img, script, iframe, a)').length, bold: all('b').length, text: all('p').map(p => p.textContent), buttons: all('.act').map(b => b.textContent) };
        press('Script');
        press('File');
        const asked = !document.getElementById('ask').hidden;
        press('Rules');
        const before = opened.length, where = document.getElementById('where').textContent;
        document.getElementById('open').click();
        let deep = { type: 'TextBlock', text: 'deep' };
        for (let i = 0; i < 500; ++i) deep = { type: 'Container', items: [deep] };
        await card({ body: [deep, ...Array(20000).fill({ type: 'TextBlock', text: 'x' })] }, 2);
        const many = all('*').length;
        await card('not json', 3);
        const broken = all('p')[0].textContent;
        await send({ type: 'hide' });
        return { ...seen, asked, before, where, opened, many, broken, left: all('*').length, hit: window.hit };
    });
    assert.equal(got.hit, 0);
    assert.equal(got.tags, 0);
    assert.equal(got.bold, 1);
    assert.ok(got.text[0].startsWith('<img src=x') && got.text.includes('fallback'));
    assert.deepEqual(got.buttons, ['Script', 'File', 'Rules']);
    assert.equal(got.asked, false);
    assert.equal(got.before, 0, 'a link opens only once the player says so');
    assert.equal(got.where, 'https://example.org/rules');
    assert.deepEqual(got.opened, [['openUrl', 'https://example.org/rules']]);
    assert.ok(got.many < 3100, `${got.many} elements`);
    assert.match(got.broken, /cannot show/);
    assert.equal(got.left, 0);
});
