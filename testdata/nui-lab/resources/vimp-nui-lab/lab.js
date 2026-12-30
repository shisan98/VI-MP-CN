'use strict';

const expectedResource = 'vimp-nui-lab';
const byId = (id) => document.getElementById(id);
const result = byId('result');
const timing = byId('timing');
const workload = byId('workload');
const tiles = byId('tiles');
let requestId = 0;
let frameId = null;
let tilesShown = [];
let samples = [];
let previous = 0;
let frames = 0;
let started = 0;

const parentName = typeof GetParentResourceName === 'function' ? GetParentResourceName() : null;
const callbackOrigin = parentName === expectedResource ? 'https://vimp-nui-lab' : null;

async function lua(name, data) {
  if (!callbackOrigin) throw new Error('Open this fixture inside the VI:MP resource, not a standalone browser.');
  // The current callback bridge only checks AbortSignal before forwarding.
  // Bound the fixture's wait independently so a missing reply is visible.
  let timer;
  try {
    const timeout = new Promise((_, reject) => {
      timer = setTimeout(() => reject(new Error('callback timed out after 3 seconds')), 3000);
    });
    const response = await Promise.race([fetch(callbackOrigin + '/' + name, {
      method: 'POST',
      headers: {'Content-Type': 'application/json'},
      body: JSON.stringify(data),
    }), timeout]);
    if (!response.ok) throw new Error('HTTP ' + response.status);
    return await response.json();
  } finally {
    clearTimeout(timer);
  }
}

async function showResult(action, fn) {
  result.textContent = action + '…';
  try { result.textContent = await fn(); }
  catch (error) { result.textContent = action + ' failed: ' + error.message; }
}

window.addEventListener('message', ({data}) => {
  if (data?.kind !== 'nui-lab:state' || data.resource !== expectedResource) return;
  if (!['off', 'focus', 'keep', 'cursor'].includes(data.mode) ||
      !Number.isSafeInteger(data.sequence) || !Number.isSafeInteger(data.keyCount)) return;
  byId('state').textContent = 'Focus: ' + data.mode + ' · Game message #' + data.sequence + ' · F7 probes: ' + data.keyCount;
  document.body.classList.toggle('passive', data.mode === 'off');
});

function describeFrames() {
  const ordered = samples.slice().sort((a, b) => a - b);
  if (!ordered.length) return frames + ' frames';
  const median = ordered[Math.floor((ordered.length - 1) * .5)];
  const p95 = ordered[Math.floor((ordered.length - 1) * .95)];
  return frames + ' UI frames · last ' + ordered.length + ' gaps: median ' + median.toFixed(1) +
    ' ms, p95 ' + p95.toFixed(1) + ' ms (not game FPS)';
}

function paint(now) {
  frames++;
  if (previous) {
    samples.push(now - previous);
    if (samples.length > 180) samples.shift();
  }
  previous = now;
  for (let i = 0; i < tilesShown.length; i++) {
    const phase = (frames + i) % 40;
    tilesShown[i].style.opacity = String((phase + 8) / 48);
    tilesShown[i].style.transform = 'translateY(' + phase % 5 + 'px)';
  }
  if (frames % 30 === 0) timing.textContent = describeFrames();
  if (now - started >= 60000) stopWork();
  else frameId = requestAnimationFrame(paint);
}

function stopWork() {
  if (frameId === null) return;
  cancelAnimationFrame(frameId);
  frameId = null;
  tiles.replaceChildren();
  tilesShown = [];
  workload.textContent = 'Start workload';
  workload.setAttribute('aria-pressed', 'false');
  timing.textContent = 'Stopped · ' + describeFrames();
}

workload.addEventListener('click', () => {
  if (frameId !== null) { stopWork(); return; }
  samples = [];
  previous = 0;
  frames = 0;
  started = performance.now();
  tilesShown = Array.from({length: 120}, () => document.createElement('i'));
  tiles.replaceChildren(...tilesShown);
  workload.textContent = 'Stop workload';
  workload.setAttribute('aria-pressed', 'true');
  timing.textContent = 'Running a 120-node workload (60 s limit).';
  frameId = requestAnimationFrame(paint);
});

byId('ping').addEventListener('click', () => void showResult('Ping Lua', async () => {
  const id = ++requestId;
  const now = performance.now();
  const answer = await lua('ping', {id});
  if (answer.ok !== true || answer.id !== id || answer.resource !== expectedResource) throw new Error('wrong reply');
  return 'Callback #' + id + ' round-trip: ' + (performance.now() - now).toFixed(1) + ' ms';
}));

byId('network').addEventListener('click', () => void showResult('Fetch local asset', async () => {
  if (!callbackOrigin) throw new Error('VI:MP resource required');
  const response = await fetch('/assets/sample.txt', {cache: 'no-store', signal: AbortSignal.timeout(3000)});
  if (response.status !== 200 || !(await response.text()).startsWith('VI:MP NUI lab')) throw new Error('wrong full asset');
  const partial = await fetch('/assets/sample.txt', {
    headers: {'Range': 'bytes=0-4'}, cache: 'no-store', signal: AbortSignal.timeout(3000),
  });
  if (partial.status !== 206 || !(partial.headers.get('content-range') || '').startsWith('bytes 0-4/') ||
      await partial.text() !== 'VI:MP') throw new Error('wrong range response');
  return 'Local fixture: HTTP 200 and 206 with expected bytes.';
}));

function release() {
  stopWork();
  return showResult('Release focus', async () => {
    if ((await lua('release', {})).ok !== true) throw new Error('not acknowledged');
    return 'Focus released.';
  });
}

byId('release').addEventListener('click', () => void release());
window.addEventListener('keydown', (event) => {
  if (event.key === 'Escape' && !event.isComposing && !event.repeat) void release();
});
const pointer = byId('pointer');
for (const type of ['pointerdown', 'dblclick', 'wheel']) {
  document.querySelector('main').addEventListener(type, (e) => {
    pointer.textContent = type === 'wheel' ? type + ' ' + Math.sign(e.deltaY) : type + ' ' + e.button;
  }, {passive: true});
}
window.addEventListener('pagehide', stopWork);
void showResult('Ready check', async () => {
  const answer = await lua('ready', {});
  if (answer.ok !== true || answer.resource !== expectedResource) throw new Error('wrong reply');
  return 'Lua bridge ready.';
});
