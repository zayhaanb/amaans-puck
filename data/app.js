// Amaan's Puck settings page (subway clock). Served by the device (and the simulator) from LittleFS.
// Talks to the JSON API in src/web/api.cpp. Every change is saved immediately and
// applies live on the Puck.
'use strict';

const $ = (id) => document.getElementById(id);
const VIEW_NAMES = { big: 'Big Bullet', ring: 'Countdown Ring', board: 'Departure Board' };

let settings = null;
let stations = [];
let routes = {};
let editing = null; // { index, fav }

// Public repo with the firmware + the Claude skill for building apps (Customize > Build your own apps).
const REPO_URL = 'https://github.com/zayhaanb/amaans-puck';

// The three Subway views (src/app/favorites.cpp); each favorite shows one of them.
const VIEWS = ['big', 'ring', 'board'];
const APP_INFO = {
  subway: { name: 'Subway', desc: 'Live train times for your favorites' },
  flighty: { name: 'Flighty', desc: 'Your upcoming flights (and friends\u2019)' },
  weather: { name: 'Weather', desc: 'Current conditions, hourly and 3-day forecast' },
};

// ---------------------------------------------------------------- helpers

async function api(path, body) {
  const opts = body === undefined ? {} : {
    method: 'POST', headers: { 'Content-Type': 'application/json' },
    body: typeof body === 'string' ? body : JSON.stringify(body),
  };
  if (closed) throw new Error('Customize has closed');
  const r = await fetch(path, opts);
  if (r.status === 403) {  // Customize session ended (Done on the Puck, or 10 min idle)
    ended('Customize has closed', 'Press and hold the Puck\'s screen, tap Customize, and scan the new code.');
    throw new Error('Customize has closed');
  }
  const data = await r.json().catch(() => ({}));
  if (!r.ok) throw new Error(data.error || ('HTTP ' + r.status));
  return data;
}

// Set once the session is over (Done here, or the Puck said so): later status polls
// must not replace the "All set!" message with "Customize has closed".
let closed = false;
function ended(title, sub) {
  if (closed) return;
  closed = true;
  document.body.innerHTML = '<main><div class="hero"><h1></h1><p class="sub"></p></div></main>';
  document.querySelector('.hero h1').textContent = title;
  document.querySelector('.hero p').textContent = sub;
}

// In-page yes/no prompt. window.confirm is silently "no" in the iPhone captive-portal
// browser (the one that opens when you join the Puck's hotspot), so never use it.
function ask(msg, sub, yesLabel, danger) {
  return new Promise((resolve) => {
    $('askMsg').textContent = msg;
    $('askSub').textContent = sub || '';
    $('askSub').style.display = sub ? '' : 'none';
    const yes = $('askYes'), no = $('askNo'), bg = $('askSheet');
    yes.textContent = yesLabel || 'OK';
    yes.className = danger ? 'primary danger-fill' : 'primary';
    const done = (v) => { bg.classList.remove('open'); yes.onclick = no.onclick = bg.onclick = null; resolve(v); };
    yes.onclick = () => done(true);
    no.onclick = () => done(false);
    bg.onclick = (e) => { if (e.target === bg) done(false); };
    bg.classList.add('open');
  });
}

let toastTimer;
function toast(msg, err) {
  const t = $('toast');
  t.textContent = msg;
  t.className = 'toast show' + (err ? ' err' : '');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => (t.className = 'toast'), 1800);
}

function bullet(routeId, small) {
  const r = routes[routeId] || { label: routeId, color: '#808183', text: '#FFFFFF' };
  const el = document.createElement('span');
  el.className = 'bullet' + (small ? ' sm' : '');
  el.style.background = r.color;
  el.style.color = r.text;
  el.textContent = r.label;
  return el;
}

function station(id) { return stations.find((s) => s.id === id); }

function dirLabel(st, d) { return d === 'N' ? st.n : d === 'S' ? st.s : 'Both directions'; }

function describe(f) {
  const st = station(f.station);
  if (!st) return f.station;
  const parts = [f.route ? f.route + ' train' : 'All lines', dirLabel(st, f.dir), VIEW_NAMES[f.view || 'big']];
  if (f.walk) parts.push(f.walk + ' min walk');
  return parts.join(' · ');
}

let saveTimer;
function save(immediate) {
  clearTimeout(saveTimer);
  const run = async () => {
    try {
      settings = await api('/api/settings', settings);
      toast('Saved');
    } catch (e) {
      toast(e.message, true);
      load();
    }
  };
  if (immediate) run(); else saveTimer = setTimeout(run, 350);
}

// ---------------------------------------------------------------- favorites list

function renderFavs() {
  const list = $('favList');
  list.innerHTML = '';
  if (!settings.favorites.length) list.innerHTML = '<div class="empty">No favorites yet</div>';
  settings.favorites.forEach((f, i) => {
    const st = station(f.station);
    const row = document.createElement('div');
    row.className = 'fav';
    row.dataset.index = i;
    const handle = document.createElement('span');
    handle.className = 'handle';
    handle.textContent = '☰';
    handle.setAttribute('aria-label', 'Drag to reorder');
    row.appendChild(handle);
    if (f.route) row.appendChild(bullet(f.route));
    const info = document.createElement('div');
    info.className = 'info';
    info.innerHTML = '<div class="title"></div><div class="sub"></div>';
    info.firstChild.textContent = st ? st.name : f.station;
    info.lastChild.textContent = describe(f);
    row.appendChild(info);
    const star = document.createElement('button');
    star.className = 'star' + (settings.startup === i ? ' on' : '');
    star.textContent = settings.startup === i ? '★' : '☆';
    star.title = 'Show at startup';
    star.onclick = () => { settings.startup = i; renderFavs(); save(true); };
    row.appendChild(star);
    const edit = document.createElement('button');
    edit.className = 'ghost';
    edit.textContent = 'Edit';
    edit.onclick = () => openFavSheet(i);
    row.appendChild(edit);
    const del = document.createElement('button');
    del.className = 'ghost';
    del.textContent = '✕';
    del.title = 'Delete';
    del.onclick = async () => {
      if (settings.favorites.length === 1) return toast('Keep at least one favorite', true);
      if (!await ask('Delete this favorite?', (st ? st.name : f.station) + ' — ' + describe(f), 'Delete', true)) return;
      settings.favorites.splice(i, 1);
      if (settings.startup >= settings.favorites.length) settings.startup = 0;
      else if (settings.startup > i) settings.startup--;
      renderFavs();
      save(true);
    };
    row.appendChild(del);
    enableDrag(handle, row);
    list.appendChild(row);
  });
}

// Pointer-based drag to reorder (works with touch, unlike HTML5 drag-and-drop on iOS).
function enableDrag(handle, row) {
  handle.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    const list = $('favList');
    const rows = [...list.children];
    const from = rows.indexOf(row);
    const h = row.getBoundingClientRect().height + 8;
    const startY = e.clientY;
    let to = from;
    row.classList.add('dragging');
    handle.setPointerCapture(e.pointerId);
    const move = (ev) => {
      const dy = ev.clientY - startY;
      row.style.transform = `translateY(${dy}px)`;
      to = Math.max(0, Math.min(rows.length - 1, from + Math.round(dy / h)));
    };
    const up = () => {
      handle.removeEventListener('pointermove', move);
      handle.removeEventListener('pointerup', up);
      handle.removeEventListener('pointercancel', up);
      row.classList.remove('dragging');
      row.style.transform = '';
      if (to === from) return;
      const startFav = settings.favorites[settings.startup];
      const [f] = settings.favorites.splice(from, 1);
      settings.favorites.splice(to, 0, f);
      settings.startup = settings.favorites.indexOf(startFav);
      renderFavs();
      save(true);
    };
    handle.addEventListener('pointermove', move);
    handle.addEventListener('pointerup', up);
    handle.addEventListener('pointercancel', up);
  });
}

// ---------------------------------------------------------------- add / edit sheet

function openFavSheet(index) {
  const f = index === undefined ? { station: '', route: '', dir: '', walk: 0, view: 'big' }
                                : { ...settings.favorites[index] };
  editing = { index, fav: f };
  $('favSheetTitle').textContent = index === undefined ? 'Add favorite' : 'Edit favorite';
  $('stationSearch').value = '';
  showStationPicker(!f.station);
  renderFavDetails();
  $('favSheet').classList.add('open');
  if (!f.station) setTimeout(() => $('stationSearch').focus(), 50);
}

function closeFavSheet() { $('favSheet').classList.remove('open'); editing = null; }

function showStationPicker(show) {
  $('stationField').hidden = !show;
  $('favDetails').hidden = show;
  if (show) searchStations();
}

function norm(s) { return s.toLowerCase().replace(/[^a-z0-9]/g, ''); }

function searchStations() {
  const q = norm($('stationSearch').value);
  const box = $('stationResults');
  box.innerHTML = '';
  if (!q) { box.innerHTML = '<div class="empty">Type a station name</div>'; return; }
  const hits = stations.filter((s) => norm(s.name).includes(q))
    .sort((a, b) => (norm(a.name).startsWith(q) ? 0 : 1) - (norm(b.name).startsWith(q) ? 0 : 1) || a.name.localeCompare(b.name))
    .slice(0, 40);
  if (!hits.length) box.innerHTML = '<div class="empty">No matching stations</div>';
  for (const s of hits) {
    const el = document.createElement('div');
    el.className = 'result';
    el.tabIndex = 0;
    const name = document.createElement('span');
    name.className = 'name';
    name.textContent = s.name;
    const b = document.createElement('span');
    b.className = 'sub';
    b.textContent = s.borough;
    el.append(name);
    s.routes.forEach((r) => el.append(bullet(r, true)));
    el.append(b);
    el.onclick = el.onkeydown = (ev) => {
      if (ev.type === 'keydown' && ev.key !== 'Enter') return;
      editing.fav.station = s.id;
      editing.fav.route = '';
      editing.fav.dir = '';
      showStationPicker(false);
      renderFavDetails();
    };
    box.appendChild(el);
  }
}

function chip(label, on, onclick, el) {
  const c = document.createElement('span');
  c.className = 'chip' + (on ? ' on' : '');
  if (el) c.appendChild(el);
  c.appendChild(document.createTextNode(label));
  c.onclick = onclick;
  return c;
}

function renderFavDetails() {
  const f = editing.fav;
  const st = station(f.station);
  $('favSave').disabled = !st;
  if (!st) return;
  $('pickedStation').textContent = st.name;
  const lines = $('lineChips');
  lines.innerHTML = '';
  lines.appendChild(chip('All lines', !f.route, () => { f.route = ''; renderFavDetails(); }));
  st.routes.forEach((r) => lines.appendChild(chip('', f.route === r, () => { f.route = r; renderFavDetails(); }, bullet(r, true))));
  const dirs = $('dirChips');
  dirs.innerHTML = '';
  dirs.appendChild(chip('Both', !f.dir, () => { f.dir = ''; renderFavDetails(); }));
  dirs.appendChild(chip(st.s, f.dir === 'S', () => { f.dir = 'S'; renderFavDetails(); }));
  dirs.appendChild(chip(st.n, f.dir === 'N', () => { f.dir = 'N'; renderFavDetails(); }));
  $('walkVal').textContent = f.walk ? f.walk + ' min' : 'Off';
  if (!VIEWS.includes(f.view)) f.view = 'big';
  const views = $('viewChips');
  views.innerHTML = '';
  VIEWS.forEach((v) => views.appendChild(chip(VIEW_NAMES[v], f.view === v, () => { f.view = v; renderFavDetails(); })));
}

// ---------------------------------------------------------------- apps

function renderApps() {
  const list = $('appList');
  list.innerHTML = '';
  settings.apps.forEach((a, i) => {
    const info = APP_INFO[a.id] || { name: a.id, desc: '' };
    const row = document.createElement('div');
    row.className = 'fav';
    const text = document.createElement('div');
    text.className = 'info';
    text.innerHTML = '<div class="title"></div><div class="sub"></div>';
    text.firstChild.textContent = (i + 1) + '. ' + info.name;
    text.lastChild.textContent = info.desc;
    row.appendChild(text);
    const up = document.createElement('button');
    up.className = 'ghost';
    up.textContent = '\u2191';
    up.title = 'Move up';
    up.disabled = i === 0;
    up.onclick = () => moveApp(i, -1);
    const down = document.createElement('button');
    down.className = 'ghost';
    down.textContent = '\u2193';
    down.title = 'Move down';
    down.disabled = i === settings.apps.length - 1;
    down.onclick = () => moveApp(i, 1);
    const on = document.createElement('input');
    on.type = 'checkbox';
    on.checked = a.on;
    on.setAttribute('aria-label', 'Show ' + info.name);
    on.onchange = () => {
      if (!on.checked && settings.apps.filter((x) => x.on).length === 1) {
        on.checked = true;
        return toast('Keep at least one app on', true);
      }
      settings.apps[i].on = on.checked;  // by index: save() replaces `settings`
      renderApps();
      renderRotate();
      save(true);
    };
    row.append(up, down, on);
    list.appendChild(row);
  });
  $('subwaySection').style.opacity = appOn('subway') ? 1 : 0.5;
  $('weatherSection').style.opacity = appOn('weather') ? 1 : 0.5;
  $('flightySection').style.opacity = appOn('flighty') ? 1 : 0.5;
}

function appOn(id) { return (settings.apps.find((a) => a.id === id) || {}).on; }

// ---------------------------------------------------------------- auto rotate

const ROTATE_STEPS = [5, 10, 15, 20, 30, 45, 60, 90, 120, 180, 300];

function renderRotate() {
  const r = settings.rotate || { on: false, seconds: 10 };
  settings.rotate = r;
  $('rotateOn').checked = r.on;
  $('rotateFields').hidden = !r.on;
  if (document.activeElement !== $('rotVal')) $('rotVal').value = r.seconds;
  const box = $('rotateApps');
  box.innerHTML = '';
  settings.apps.forEach((a, i) => {
    if (!a.on) return;
    const info = APP_INFO[a.id] || { name: a.id };
    // Most screens worth offering: every favorite for Subway; up to 20 flights.
    const max = a.id === 'subway' ? Math.max(1, settings.favorites.length) : a.id === 'weather' ? 3 : 20;
    const n = a.screens || 0;
    const row = document.createElement('div');
    row.className = 'row';
    row.innerHTML = '<span class="grow"></span><div class="stepper"><button>−</button>' +
      '<input type="number" inputmode="numeric" min="0" step="1" placeholder="All"><button>+</button></div>';
    row.firstChild.textContent = info.name + ' screens';
    const [minus, plus] = row.querySelectorAll('button');
    const input = row.querySelector('input');
    input.max = max;
    input.value = n === 0 ? '' : n;
    input.setAttribute('aria-label', info.name + ' screens in rotation (empty = all)');
    // Typed value: empty or 0 = all; otherwise 1..max.
    input.onchange = () => {
      const v = parseInt(input.value, 10);
      settings.apps[i].screens = !v || v < 0 ? 0 : Math.min(v, max);
      renderRotate();
      save(true);
    };
    input.onkeydown = (e) => { if (e.key === 'Enter') { e.preventDefault(); input.blur(); } };
    minus.setAttribute('aria-label', 'Fewer ' + info.name + ' screens');
    plus.setAttribute('aria-label', 'More ' + info.name + ' screens');
    // Order: 1, 2, … max, All (0).
    minus.disabled = n === 1;
    plus.disabled = n === 0;
    minus.onclick = () => { const v = settings.apps[i].screens || 0; settings.apps[i].screens = v === 0 ? max : Math.max(1, v - 1); renderRotate(); save(); };
    plus.onclick = () => { const v = settings.apps[i].screens || 0; settings.apps[i].screens = v >= max ? 0 : v + 1; renderRotate(); save(); };
    box.appendChild(row);
  });
}

function moveApp(i, d) {
  const [a] = settings.apps.splice(i, 1);
  settings.apps.splice(i + d, 0, a);
  renderApps();
  renderRotate();
  save(true);
}

// ---------------------------------------------------------------- weather

function renderWeather() {
  const w = settings.weather;
  $('wxPlace').textContent = w.place || 'Not set';
  document.querySelectorAll('[data-units]').forEach((c) => c.classList.toggle('on', c.dataset.units === w.units));
}

function renderWxStatus(x, now) {
  const el = $('wxStatus');
  if (!x) { el.textContent = ''; return; }
  if (!x.lastSuccess) { el.textContent = x.error ? '\u26a0\ufe0f ' + x.error : 'Loading forecast\u2026'; return; }
  el.textContent = Math.round(x.temp) + '\u00b0' + settings.weather.units.toUpperCase() + ' now \u00b7 updated ' +
    fmtAgo(x.lastSuccess, now) + (x.error ? ' (last refresh failed)' : '');
}

async function searchPlaces() {
  const q = $('wxSearch').value.trim();
  const box = $('wxResults');
  if (q.length < 2) { box.innerHTML = ''; return; }
  box.innerHTML = '<div class="empty">Searching\u2026</div>';
  try {
    const { results } = await api('/api/geocode', { q });
    box.innerHTML = '';
    if (!results.length) box.innerHTML = '<div class="empty">No places found</div>';
    for (const r of results) {
      const el = document.createElement('div');
      el.className = 'result';
      el.tabIndex = 0;
      const name = document.createElement('span');
      name.className = 'name';
      name.textContent = r.name;
      const where = document.createElement('span');
      where.className = 'sub';
      where.textContent = [r.region, r.country].filter(Boolean).join(', ');
      el.append(name, where);
      el.onclick = el.onkeydown = (ev) => {
        if (ev.type === 'keydown' && ev.key !== 'Enter') return;
        settings.weather.place = r.name;
        settings.weather.lat = r.lat;
        settings.weather.lon = r.lon;
        $('wxSearch').value = '';
        box.innerHTML = '';
        renderWeather();
        save(true);
        setTimeout(refreshStatus, 1500);
      };
      box.appendChild(el);
    }
  } catch (e) {
    box.innerHTML = '';
    toast(e.message, true);
  }
}

// ---------------------------------------------------------------- flighty

function renderFlighty() {
  if (document.activeElement !== $('calUrl')) $('calUrl').value = settings.flighty.url || '';
  $('calFriends').checked = settings.flighty.friends;
}

function renderCalStatus(c, now) {
  const el = $('calStatus');
  if (!c || !c.configured) { el.textContent = 'No calendar linked yet'; return; }
  if (c.error && !c.lastSuccess) { el.textContent = '\u26a0\ufe0f ' + c.error; return; }
  if (!c.lastSuccess) { el.textContent = 'Loading calendar\u2026'; return; }
  const n = c.upcoming;
  el.textContent = (n === 0 ? 'No upcoming flights' : n + ' upcoming flight' + (n === 1 ? '' : 's')) +
    ' \u00b7 updated ' + fmtAgo(c.lastSuccess, now) + (c.error ? ' (last refresh failed)' : '');
}

// ---------------------------------------------------------------- display

function renderDisplay() {
  const d = settings.display;
  $('brightness').value = d.brightness;
  $('brightnessVal').textContent = d.brightness + '%';
  $('clock24').checked = d.clock24;
  $('nightOn').checked = d.night.enabled;
  $('nightFields').hidden = !d.night.enabled;
  $('nightStart').value = d.night.start;
  $('nightEnd').value = d.night.end;
  document.querySelectorAll('[data-night]').forEach((c) => c.classList.toggle('on', c.dataset.night === d.night.mode));
  $('dimRow').hidden = d.night.mode !== 'dim';
  $('dimLevel').value = d.night.dimLevel;
  $('dimVal').textContent = d.night.dimLevel + '%';
}

// ---------------------------------------------------------------- status

function fmtAgo(epoch, now) {
  if (!epoch) return 'never';
  const s = Math.max(0, now - epoch);
  if (s < 60) return s + ' s ago';
  if (s < 3600) return Math.floor(s / 60) + ' min ago';
  return Math.floor(s / 3600) + ' h ago';
}

function fmtUptime(s) {
  const d = Math.floor(s / 86400), h = Math.floor((s % 86400) / 3600), m = Math.floor((s % 3600) / 60);
  return (d ? d + 'd ' : '') + (h ? h + 'h ' : '') + m + 'm';
}

function bars(rssi) {
  if (!rssi) return '';
  const q = rssi > -55 ? 'Excellent' : rssi > -67 ? 'Good' : rssi > -75 ? 'Fair' : 'Weak';
  return q + ' (' + rssi + ' dBm)';
}

async function refreshStatus() {
  try {
    const s = await api('/api/status');
    const w = s.wifi;
    const pill = $('statusPill');
    const fresh = s.lastUpdate && s.now - s.lastUpdate < 120;
    pill.className = 'pill ' + (w.state === 'connected' && fresh ? 'ok' : 'warn');
    pill.textContent = w.state === 'connected' ? 'Updated ' + fmtAgo(s.lastUpdate, s.now) : 'Wi-Fi ' + w.state.replace('_', ' ');
    $('wifiName').textContent = w.ssid || 'Not connected';
    $('wifiSignal').textContent = w.state === 'connected' ? bars(w.rssi) : w.state.replace('_', ' ');
    renderCalStatus(s.calendar, s.now);
    $('tailKey').placeholder = s.calendar.tailKey ? 'Saved on the Puck' : 'Not set: tails won\'t load';
    renderWxStatus(s.weather, s.now);
    const info = [
      ['Firmware', s.firmware + (s.mock ? ' (mock feeds)' : '')],
      ['Last update', fmtAgo(s.lastUpdate, s.now)],
      ['Signal', bars(w.rssi) || '—'],
      ['Uptime', fmtUptime(s.uptimeS)],
      ['IP', w.ip || '—'],
      ['MAC', w.mac || '—'],
    ];
    const dl = $('deviceInfo');
    dl.innerHTML = '';
    for (const [k, v] of info) {
      const dt = document.createElement('dt'); dt.textContent = k;
      const dd = document.createElement('dd'); dd.textContent = v;
      dl.append(dt, dd);
    }
  } catch (e) {
    $('statusPill').textContent = 'Offline';
    $('statusPill').className = 'pill warn';
  }
}

// ---------------------------------------------------------------- wifi

// Network picker: pick from the scan; typing a name is the "Other network…" option.
function pickNet(el, ssid) {
  document.querySelectorAll('#netList .net').forEach((x) => x.classList.remove('on'));
  el.classList.add('on');
  const other = ssid === null;
  $('ssidField').hidden = !other;
  $('ssid').value = other ? '' : ssid;
  (other ? $('ssid') : $('password')).focus();
}

async function openWifiSheet() {
  $('wifiSheet').classList.add('open');
  $('ssid').value = '';
  $('password').value = '';
  $('ssidField').hidden = true;
  const list = $('netList');
  list.innerHTML = '<div class="empty">Scanning…</div>';
  let networks = [];
  try { ({ networks } = await api('/api/wifi/scan')); } catch (e) { /* type it instead */ }
  list.innerHTML = '';
  const seen = new Set();
  networks.sort((a, b) => b.rssi - a.rssi).forEach((n) => {
    if (!n.ssid || seen.has(n.ssid)) return;
    seen.add(n.ssid);
    const el = document.createElement('div');
    el.className = 'net';
    el.innerHTML = '<span class="grow"></span><span class="bars"></span>';
    el.firstChild.textContent = (n.secure ? '🔒 ' : '') + n.ssid;
    el.lastChild.textContent = bars(n.rssi).split(' ')[0];
    el.onclick = () => pickNet(el, n.ssid);
    list.appendChild(el);
  });
  const other = document.createElement('div');
  other.className = 'net other';
  other.textContent = seen.size ? 'Other network…' : 'No networks found — type the name';
  other.onclick = () => pickNet(other, null);
  list.appendChild(other);
  if (!seen.size) pickNet(other, null);
}

// ---------------------------------------------------------------- wiring

function wire() {
  $('addFav').onclick = () => {
    if (settings.favorites.length >= 12) return toast('Up to 12 favorites', true);
    openFavSheet();
  };
  $('favCancel').onclick = closeFavSheet;
  $('favSheet').onclick = (e) => { if (e.target === $('favSheet')) closeFavSheet(); };
  $('stationSearch').oninput = searchStations;
  $('changeStation').onclick = () => showStationPicker(true);
  $('walkMinus').onclick = () => { editing.fav.walk = Math.max(0, (editing.fav.walk || 0) - 1); renderFavDetails(); };
  $('walkPlus').onclick = () => { editing.fav.walk = Math.min(30, (editing.fav.walk || 0) + 1); renderFavDetails(); };
  const saveUrl = () => {
    const v = $('calUrl').value.trim();
    if (v === (settings.flighty.url || '')) return;
    if (v && !/^(https?|webcals?):\/\//i.test(v)) return toast('Paste the full link (webcal:// or https://)', true);
    settings.flighty.url = v;
    save(true);
    setTimeout(refreshStatus, 1500);
  };
  $('calUrl').onchange = saveUrl;
  $('calUrl').onkeydown = (e) => { if (e.key === 'Enter') { e.preventDefault(); $('calUrl').blur(); saveUrl(); } };
  $('calFriends').onchange = (e) => { settings.flighty.friends = e.target.checked; save(true); };
  $('wxGo').onclick = searchPlaces;
  $('wxSearch').onkeydown = (e) => { if (e.key === 'Enter') { e.preventDefault(); searchPlaces(); } };
  document.querySelectorAll('[data-units]').forEach((c) => {
    c.onclick = () => { settings.weather.units = c.dataset.units; renderWeather(); save(true); setTimeout(refreshStatus, 1500); };
  });
  $('rotateOn').onchange = (e) => { settings.rotate.on = e.target.checked; renderRotate(); save(true); };
  // Buttons move to the next common value above / below (also from a typed in-between value).
  const stepRot = (d) => {
    const cur = settings.rotate.seconds;
    const up = ROTATE_STEPS.find((x) => x > cur), down = [...ROTATE_STEPS].reverse().find((x) => x < cur);
    settings.rotate.seconds = d > 0 ? (up || ROTATE_STEPS[ROTATE_STEPS.length - 1]) : (down || ROTATE_STEPS[0]);
    renderRotate();
    save();
  };
  $('rotMinus').onclick = () => stepRot(-1);
  $('rotPlus').onclick = () => stepRot(1);
  // Typed seconds: any whole number in range (the buttons snap to common values).
  $('rotVal').onchange = () => {
    const v = parseInt($('rotVal').value, 10);
    if (!isNaN(v)) settings.rotate.seconds = Math.max(5, Math.min(300, v));
    $('rotVal').value = settings.rotate.seconds;
    save(true);
  };
  $('rotVal').onkeydown = (e) => { if (e.key === 'Enter') { e.preventDefault(); $('rotVal').blur(); } };
  $('favSave').onclick = () => {
    const f = editing.fav;
    if (editing.index === undefined) settings.favorites.push(f);
    else settings.favorites[editing.index] = f;
    closeFavSheet();
    renderFavs();
    save(true);
  };

  const d = () => settings.display;
  $('brightness').oninput = (e) => { d().brightness = +e.target.value; renderDisplay(); save(); };
  $('clock24').onchange = (e) => { d().clock24 = e.target.checked; save(true); };
  $('nightOn').onchange = (e) => { d().night.enabled = e.target.checked; renderDisplay(); save(true); };
  $('nightStart').onchange = (e) => { if (e.target.value) { d().night.start = e.target.value; save(true); } };
  $('nightEnd').onchange = (e) => { if (e.target.value) { d().night.end = e.target.value; save(true); } };
  document.querySelectorAll('[data-night]').forEach((c) => {
    c.onclick = () => { d().night.mode = c.dataset.night; renderDisplay(); save(true); };
  });
  $('dimLevel').oninput = (e) => { d().night.dimLevel = +e.target.value; renderDisplay(); save(); };

  $('changeWifi').onclick = openWifiSheet;
  $('wifiCancel').onclick = () => $('wifiSheet').classList.remove('open');
  $('wifiConnect').onclick = async () => {
    const ssid = $('ssid').value.trim(), password = $('password').value;
    if (!ssid) return toast($('ssidField').hidden ? 'Pick a network' : 'Type the network name', true);
    try {
      await api('/api/wifi/connect', { ssid, password });
      $('wifiSheet').classList.remove('open');
      toast('Connecting… check the Puck');
    } catch (e) { toast(e.message, true); }
  };
  $('forgetWifi').onclick = async () => {
    if (!await ask('Forget this Wi-Fi network?', 'The Puck will restart into setup mode and stop showing trains until you connect it again.', 'Forget', true)) return;
    await api('/api/wifi/forget', {}).catch(() => {});
    document.body.innerHTML = '<main><div class="hero"><h1>Wi-Fi forgotten</h1><p class="sub">The Puck is restarting into setup mode. Join “Amaan\'s Puck Setup” to connect it again.</p></div></main>';
  };

  $('restoreBtn').onclick = () => $('restoreFile').click();
  $('restoreFile').onchange = async (e) => {
    const file = e.target.files[0];
    if (!file) return;
    try {
      settings = await api('/api/restore', await file.text());
      renderAll();
      toast('Settings restored');
    } catch (err) { toast('Restore failed: ' + err.message, true); }
    e.target.value = '';
  };
  $('restart').onclick = async () => {
    if (!await ask('Restart the Puck?', '', 'Restart')) return;
    await api('/api/restart', {}).catch(() => {});
    toast('Restarting…');
  };
  $('factoryReset').onclick = async () => {
    if (!await ask('Factory reset?', 'This erases all favorites, settings and the saved Wi-Fi network, then restarts into setup. It cannot be undone.', 'Erase everything', true)) return;
    await api('/api/factory-reset', {}).catch(() => {});
    document.body.innerHTML = '<main><div class="hero"><h1>Reset</h1><p class="sub">The Puck is restarting with factory settings.</p></div></main>';
  };
  $('repoLink').href = REPO_URL;
  $('repoLink').textContent = REPO_URL.replace(/^https:\/\//, '');
  $('repoCopy').onclick = async () => {
    try { await navigator.clipboard.writeText(REPO_URL); toast('Link copied'); }
    catch (e) { toast('Press and hold the link to copy it', true); }
  };
  // The share sheet offers AirDrop / Messages / Mail: the easy way to get it to a computer.
  if (!navigator.share) $('repoShare').hidden = true;
  $('repoShare').onclick = () => navigator.share({ title: "Amaan's Puck code", url: REPO_URL }).catch(() => {});
  $('tailKeySave').onclick = async () => {
    const key = $('tailKey').value.trim();
    if (!key) return toast('Paste the key first', true);
    try {
      await api('/api/tail-key', { key });
      $('tailKey').value = '';
      toast('Key saved');
      refreshStatus();
    } catch (e) { toast(e.message, true); }
  };
  $('done').onclick = async () => {
    const r = await api('/api/session/done', {}).catch(() => ({ hotspot: true }));
    if (!r.hotspot) {  // opened over the home Wi-Fi: just a browser tab
      ended('All set!', 'Your changes are saved. You can close this tab.');
      return;
    }
    ended('All set!', 'Disconnecting from the Puck. Your phone will rejoin its usual Wi-Fi.');
    // On the hotspot: the Puck now answers the iPhone's "is this network online?" check
    // with Success; loading that page makes the captive-portal sheet notice and close.
    // The hotspot shuts off a few seconds later either way.
    setTimeout(() => location.replace('http://captive.apple.com/hotspot-detect.html'), 600);
  };
}

function renderAll() { renderApps(); renderRotate(); renderFavs(); renderWeather(); renderFlighty(); renderDisplay(); }

async function load() {
  settings = await api('/api/settings');
  renderAll();
}

(async function init() {
  wire();
  try {
    const data = await (await fetch('/stations.json')).json();
    stations = data.stations;
    data.routes.forEach((r) => (routes[r.id] = r));
    await load();
  } catch (e) {
    toast('Could not load settings: ' + e.message, true);
  }
  refreshStatus();
  setInterval(refreshStatus, 5000);
})();
