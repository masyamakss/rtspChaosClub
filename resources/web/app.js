'use strict';

const $ = (selector, root = document) => root.querySelector(selector);
const monitor = location.pathname === '/monitor';
const cards = new Map();
const labels = { live: 'Live', ready: 'Ready', stopped: 'Stopped', fault: 'Fault active' };
const link = $('#link');
const dialog = $('#dialog');
const form = $('#create');
let online = false;
let noticeTimer;

if (monitor) {
  document.body.classList.add('readonly');
  $('#heading').textContent = 'Stream monitor';
  $('#mode').textContent = 'Open controls ↗';
  $('#mode').href = '/';
}

function notify(text) {
  clearTimeout(noticeTimer);
  const el = $('#notice');
  el.textContent = text;
  el.hidden = false;
  noticeTimer = setTimeout(() => { el.hidden = true; }, 3500);
}

async function post(path, body) {
  const response = await fetch('/api/' + path, {
    method: 'POST', headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body)
  });
  const result = await response.json();
  if (!response.ok) throw new Error(result.error || 'Request failed');
  return result;
}

$('#new').onclick = () => {
  $('#form-error').textContent = '';
  dialog.showModal();
};
$('#cancel').onclick = () => dialog.close();
$('#demo').onclick = async function () {
  this.disabled = true;
  try { await post('sources', { start: true }); }
  catch (error) { notify(error.message); }
  finally { this.disabled = false; }
};
form.onsubmit = async event => {
  event.preventDefault();
  const data = new FormData(form);
  const button = $('button[type=submit]', form);
  button.disabled = true;
  try {
    await post('sources', {
      resolution: data.get('resolution'), cubeSpeed: Number(data.get('cubeSpeed')),
      backgroundSpeed: Number(data.get('backgroundSpeed')), start: data.has('start')
    });
    dialog.close();
  } catch (error) { $('#form-error').textContent = error.message; }
  finally { button.disabled = false; }
};

function draw(canvas, samples, now) {
  const scale = window.devicePixelRatio || 1;
  const w = canvas.clientWidth, h = canvas.clientHeight;
  if (w < 80 || h < 60) return;
  canvas.width = Math.round(w * scale);
  canvas.height = Math.round(h * scale);
  const ctx = canvas.getContext('2d');
  ctx.scale(scale, scale);
  const x = t => w - 12 - (now - t) * (w - 43) / 30000;
  const y = fps => h - 24 - (h - 32) * Math.min(fps, 35) / 35;
  ctx.font = '11px system-ui, sans-serif';
  ctx.fillStyle = '#9cacc1';
  ctx.strokeStyle = '#2c3a4e';
  for (const tick of [0, 10, 20, 30]) {
    const row = Math.round(y(tick)) + 0.5;
    ctx.fillText(tick, 1, row + 4);
    ctx.beginPath();
    ctx.moveTo(31, row);
    ctx.lineTo(w - 12, row);
    ctx.stroke();
    ctx.textAlign = 'center';
    ctx.fillText(tick ? '−' + tick + 's' : 'now', x(now - tick * 1000), h - 4);
    ctx.textAlign = 'left';
  }
  ctx.beginPath();
  ctx.rect(30, 0, w - 40, h - 21);
  ctx.clip();
  const gradient = ctx.createLinearGradient(0, 0, 0, h);
  gradient.addColorStop(0, 'rgba(88,239,195,.21)');
  gradient.addColorStop(1, 'rgba(88,239,195,.01)');
  for (const [field, color, dashed] of [['out', '#58efc3', false], ['in', '#92acff', true]]) {
    ctx.beginPath();
    ctx.setLineDash(dashed ? [5, 5] : []);
    ctx.strokeStyle = color;
    ctx.lineWidth = dashed ? 1.6 : 2.3;
    let last;
    for (const point of samples) {
      if (!last || point.time - last.time > 1600) ctx.moveTo(x(point.time), y(point[field]));
      else ctx.lineTo(x(point.time), y(point[field]));
      last = point;
    }
    ctx.stroke();
    if (last && !dashed) {
      ctx.lineTo(x(last.time), y(0));
      ctx.lineTo(x(samples[0].time), y(0));
      ctx.fillStyle = gradient;
      ctx.fill();
    }
  }
}

async function command(card, action) {
  const { streamId, mounted, url, remainingMs } = card.source;
  if (action === 'url' || action === 'ffplay') {
    const text = action === 'url' ? url : 'ffplay -rtsp_transport tcp ' + url;
    try {
      await navigator.clipboard.writeText(text);
      notify(action === 'url' ? 'URL copied' : 'FFplay command copied');
    } catch { window.prompt('Copy this text', text); }
    return;
  }
  if (!online || card.pending) return;
  if (action === 'delete' && !confirm('Delete stream ' + streamId + ' and disconnect its players?')) return;
  if (action === 'toggle') action = mounted ? 'stop' : 'start';
  const data = { streamId };
  if (action === 'fault') {
    data.durationMs = remainingMs ? 0 : Number($('.duration', card.el).value);
    data.every = Number($('.kind', card.el).value);
  }
  card.pending = true;
  buttons(card);
  try { await post('source/' + action, data); }
  catch (error) { notify(error.message); }
  finally { card.pending = false; buttons(card); }
}

function buttons(card) {
  const { el, source: s } = card;
  const locked = !online || card.pending;
  const fault = $('[data-action=fault]', el);
  $('[data-action=toggle]', el).disabled = locked;
  $('[data-action=delete]', el).disabled = locked;
  fault.disabled = locked || !['fault', 'live'].includes(s.state) || !s.pushed;
  fault.textContent = s.remainingMs ? 'Recover now · ' + (s.remainingMs / 1000).toFixed(1) + 's' : 'Inject fault';
  for (const select of el.querySelectorAll('select')) select.disabled = locked || !!s.remainingMs;
}

function makeCard(source) {
  const el = $('#source').content.firstElementChild.cloneNode(true);
  const card = { el, source, samples: [], pending: false, lastPreview: -1 };
  $('h2', el).textContent = 'Stream ' + String(source.streamId).padStart(2, '0');
  $('.meta', el).textContent = source.resolution.replace('x', ' × ') + '   ·   H.264   ·   30 FPS';
  $('code', el).textContent = source.url;
  el.onclick = event => {
    const button = event.target.closest('button');
    if (button) command(card, button.dataset.action);
  };
  $('#list').append(el);
  cards.set(source.streamId, card);
  return card;
}

function update(source, now) {
  const card = cards.get(source.streamId) || makeCard(source);
  const { el, samples } = card;
  card.source = source;
  const state = $('.state', el);
  state.textContent = labels[source.state];
  state.className = 'pill state ' + source.state;
  const hint = $('.hint', el);
  const tips = {
    ready: 'Waiting for a player. Open this URL in VLC or run the FFplay command to start encoding.',
    stopped: 'Source unmounted. Start the stream and reconnect the player to resume.',
    fault: source.every === 1 ? 'All input frames are paused.' : 'Skipping one in every ' + source.every + ' input frames.'
  };
  hint.hidden = !tips[source.state] && !source.failed;
  hint.textContent = (tips[source.state] || '') + (source.failed ? ' Rejected pushes: ' + source.failed : '');
  $('[data-action=toggle]', el).textContent = source.mounted ? '■  Stop' : '▶  Start';
  buttons(card);
  if (source.pushed !== card.lastPreview) {
    $('img', el).src = '/api/preview/' + source.streamId + '?frame=' + source.pushed;
    card.lastPreview = source.pushed;
  }
  const age = source.lastPushMs;
  const values = {
    input: source.generatedFps.toFixed(1), output: source.pushedFps.toFixed(1),
    raw: source.rawMiBps.toFixed(1), drop: source.skipped.toLocaleString('en-US'),
    age: age < 0 ? '—' : age < 1000 ? age + ' ms' : (age / 1000).toFixed(1) + ' s'
  };
  for (const item of el.querySelectorAll('[data-value]')) item.textContent = values[item.dataset.value];
  samples.push({ time: now, in: source.generatedFps, out: source.pushedFps });
  while (samples.length > 1 && samples[1].time < now - 30000) samples.shift();
  draw($('canvas', el), samples, now);
}

const events = new EventSource('/api/events');
events.addEventListener('statistics-updated', event => {
  const { streams, limit, rtspPort } = JSON.parse(event.data);
  const now = performance.now();
  online = true;
  link.className = 'pill live';
  link.textContent = 'Connected';
  $('#address').textContent = '127.0.0.1:' + rtspPort;
  $('#new').disabled = streams.length >= limit;
  $('#empty').hidden = !!streams.length;
  $('#count').textContent = streams.length + ' / ' + limit + ' sources';
  const ids = new Set(streams.map(s => s.streamId));
  for (const [id, card] of cards) {
    if (!ids.has(id)) { card.el.remove(); cards.delete(id); }
  }
  for (const source of streams) update(source, now);
});
events.onerror = () => {
  online = false;
  link.className = 'pill fault';
  link.textContent = 'Reconnecting';
  $('#new').disabled = true;
  for (const card of cards.values()) buttons(card);
};
