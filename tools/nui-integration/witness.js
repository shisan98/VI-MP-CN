'use strict';

const own = GetParentResourceName();
if (!['vimp-nui-integration', 'vimp-nui-integration-peer'].includes(own)) throw new Error('unexpected resource');
const entry = document.getElementById('entry');
let inputWitness = null;

function gatherInput() {
  if (!inputWitness || inputWitness.clicks < 1 || entry.value !== 'ñ') return;
  const {token, clicks} = inputWitness;
  inputWitness = null;
  void call('input-ack', {token, clicks, text: entry.value});
}
entry.addEventListener('mousemove', () => {
  if (!inputWitness || inputWitness.hovered) return;
  inputWitness.hovered = true;
  void call('input-hover', {token: inputWitness.token});
});
entry.addEventListener('click', () => {
  if (!inputWitness) return;
  const {token} = inputWitness;
  const clicks = ++inputWitness.clicks;
  void call('input-click', {token, clicks, focused: document.hasFocus() && document.activeElement === entry});
});
entry.addEventListener('input', gatherInput);
const marker = 'VI:MP synthetic asset';
const storageKey = 'synthetic-probe';
async function call(name, body) {
  if (GetParentResourceName() !== own) throw new Error('unexpected resource');
  const response = await fetch('https://' + own + '/' + name, {
    method: 'POST',
    headers: {'Content-Type': 'application/json'},
    body: JSON.stringify(body),
  });
  if (!response.ok) throw new Error('callback failed');
  return response.json();
}

window.addEventListener('message', async ({data}) => {
  if (data?.kind !== 'vimp-integration' || typeof data.token !== 'string') return;
  const {token, phase} = data;
  try {
    const response = await fetch('/asset.txt', {cache: 'no-store'});
    const text = await response.text();
    const partial = await fetch('/asset.txt', {headers: {'Range': 'bytes=0-4'}, cache: 'no-store'});
    const bytes = await partial.text();
    if (response.status !== 200 || text !== marker ||
        partial.status !== 206 || bytes !== 'VI:MP') throw new Error('asset response differed');
    if (phase === 'input') {
      inputWitness = {token, clicks: 0, hovered: false};
      entry.value = '';
      const rect = entry.getBoundingClientRect();
      await call('input-ready', {
        token, x: Math.round((rect.left + rect.width / 2) * devicePixelRatio),
        y: Math.round((rect.top + rect.height / 2) * devicePixelRatio),
      });
      return;
    }
    if (phase === 'peer' && localStorage.getItem(storageKey) !== null) throw new Error('peer unexpectedly shared storage');
    if (phase === 'first' || phase === 'peer') localStorage.setItem(storageKey, token);
    if (localStorage.getItem(storageKey) !== token) throw new Error('storage did not survive resource reload');
    const reply = await call('probe', {token, phase, status: response.status, range: partial.status});
    if (reply.token !== token || reply.phase !== phase) throw new Error('wrong game callback reply');
    await call('ack', {token, phase});
  } catch (error) {
    await call('error', {token, phase, message: String(error).slice(0, 200)});
  }
});

void call('ready', {resource: GetParentResourceName()});
