/* WiNDS Lab HaLow dashboard - website version
 * This file replaces the EKH19 gateway with a small simulator that runs in the
 * browser, so the dashboard can be shown on GitHub Pages without any hardware.
 * Every number on the page is simulated. Nothing is sent anywhere.
 */
(function () {
  'use strict';
  try { if (!sessionStorage.getItem('winds_sid')) sessionStorage.setItem('winds_sid', 'f'.repeat(32)); } catch (e) {}
  const T0 = Date.now() / 1000;
  const now = () => Date.now() / 1000;
  const el = () => now() - T0;
  const rnd = (a, b) => a + Math.random() * (b - a);
  const wave = (period, phase) => Math.sin((now() / period + (phase || 0)) * 2 * Math.PI);

  // ---- the simulated testbed -------------------------------------------------
  const RELAY = { mac: 'ea:1c:f8:5f:31:de' };
  const NODE_R = { mac: 'c0:bf:be:b3:6f:02', ip: '192.168.12.105', name: 'node-6f02' };   // via relay
  const NODE_D = { mac: 'c0:bf:be:b3:a3:c1', ip: '192.168.12.106', name: 'node-a3c1' };   // direct to gateway

  const keep = (k, v) => { try { localStorage.setItem('winds_site_' + k, JSON.stringify(v)); } catch (e) {} };
  const restore = (k, d) => { try { const v = localStorage.getItem('winds_site_' + k); return v ? JSON.parse(v) : d; } catch (e) { return d; } };

  const map = restore('map4', {
    view: { lat: 23.8156, lon: 86.4414, zoom: 16.75 },
    devices: [
      { id: 'gateway', type: 'gateway', lat: 23.81497, lon: 86.43988, name: 'Gateway (EKH19)' },
      { id: 'relay-1', type: 'relay', lat: 23.81640, lon: 86.44230, name: 'Relay 1 (EKH01)' },
      { id: NODE_R.mac, type: 'node', lat: 23.81830, lon: 86.44520, name: NODE_R.name },
      { id: NODE_D.mac, type: 'node', lat: 23.81330, lon: 86.43760, name: NODE_D.name }]
  });
  const rt = { cfg: restore('rtcfg', { interval: 200, size: 200, run: 1, epoch: 3, label: 'relay ON 40 m' }), start: T0, sent0: 0 };
  const led = { sent: 4, acked: 4, failed: 0, retries: 0, mode: 0, rtt_ms: 14, tries: 1, last_ts: Math.round(T0 - 300), lit: 0 };

  const temp = (ip) => +((ip === NODE_D.ip ? 24.8 + 0.8 * wave(900, 0.3) : 26.4 + 1.1 * wave(1200)) + rnd(-0.1, 0.1)).toFixed(1);
  const hum = (ip) => +((ip === NODE_D.ip ? 58 : 54) + 2 * wave(1500, 0.5) + rnd(-0.3, 0.3)).toFixed(1);

  function mesh() {
    const t = el();
    return [{ mac: RELAY.mac, plink: 'ESTAB', inactive: Math.round(rnd(40, 400)), signal: Math.round(-48 + 3 * wave(97)), signal_avg: -48,
      txp: Math.round(48100 + t * 6.2), rxp: Math.round(53210 + t * 6.8), txf: Math.round(12 + t * 0.01), txr: Math.round(330 + t * 0.05),
      txb: null, rxb: null, tx: '130.0 MBit/s MCS 3 160MHz short GI', rx: '97.5 MBit/s MCS 2 160MHz', connected: Math.round(8120 + t) }];
  }
  function station() {
    const t = el();
    return { mac: NODE_D.mac, inactive: Math.round(rnd(30, 900)), signal: Math.round(-61 + 4 * wave(73, 0.2)), signal_avg: -61,
      txp: Math.round(21400 + t * 3.1), rxp: Math.round(24900 + t * 3.4), txf: Math.round(6 + t * 0.006), txr: Math.round(120 + t * 0.02),
      txb: Math.round(2.8e6 + t * 900), rxb: Math.round(3.4e6 + t * 1100), tx: '65.0 MBit/s MCS 6 160MHz', rx: '58.5 MBit/s MCS 5 160MHz',
      connected: Math.round(5400 + t) };
  }
  function udp() {
    const n = Math.floor(el() / 10), ts = Math.round(now() - (el() % 10));
    return {
      [NODE_R.ip]: { id: NODE_R.name, received: 1180 + n, lost: 3, last_seq: 1183 + n, last_ts: ts },
      [NODE_D.ip]: { id: NODE_D.name, received: 2406 + n, lost: 1, last_seq: 2407 + n, last_ts: ts } };
  }
  function cam() {
    const n = Math.floor(el() / 5);
    return { [NODE_R.ip]: { frames_ok: 310 + n, frames_bad: 1, frames_missed: 0, chunks_rx: 2480 + n * 8, chunks_lost: 3,
      last_frame: 311 + n, last_size: 7600 + (n % 7) * 37, last_ts: Math.round(now() - (el() % 5)), last_ms: 18 + (n % 5), last_chunks: 8 } };
  }
  function rtNodes() {
    const c = rt.cfg;
    if (!c.run && !rt.stopped) return {};
    const dur = Math.max(1, (rt.stopped || now()) - rt.start), rate = 1000 / c.interval;
    const sent = Math.round(dur * rate), lost = Math.round(sent * 0.004), rx = sent - lost, echo = rx - Math.round(sent * 0.002);
    return { [NODE_R.ip]: { epoch: c.epoch, sent, rx, lost, pdr: 100 * rx / Math.max(1, sent), rt_pdr: 100 * echo / Math.max(1, sent), echo,
      rtt_avg: 9.5 + wave(60), rtt_min: 5, rtt_max: 31, rtt_last: Math.round(rnd(6, 14)), jitter: 2.1 + 0.4 * wave(45),
      thr_kbps: c.run ? c.size * 8 * rate / 1000 : 0, rssi: Math.round(-66 + 2 * wave(80)), rssi_avg: -67, rssi_min: -73, size: c.size,
      running: c.run, dur: Math.round(dur), last_ts: Math.round(c.run ? now() - 0.5 : rt.stopped) } };
  }
  function sensors() {
    const ts = Math.round(now() - (el() % 10));
    return [{ ts, ip: NODE_R.ip, id: NODE_R.name, temp: temp(NODE_R.ip), hum: hum(NODE_R.ip) },
            { ts, ip: NODE_D.ip, id: NODE_D.name, temp: temp(NODE_D.ip), hum: hum(NODE_D.ip) }];
  }
  function trend(range, ip) {
    const pts = [], step = Math.max(10, range / 90), t1 = now();
    for (let t = t1 - range; t <= t1; t += step)
      pts.push([Math.round(t), +(26.4 + 1.1 * Math.sin((t / 1200) * 2 * Math.PI) + 0.08 * Math.sin(t / 7)).toFixed(2)]);
    return { ip: ip || NODE_R.ip, points: pts };
  }
  function history(direct) {
    const h = [], t1 = now();
    for (let i = 60; i >= 0; i--) {
      const t = t1 - i * 30;
      h.push({ ts: Math.round(t), txp: Math.round((direct ? 21400 : 48100) + (60 - i) * 30 * (direct ? 3.1 : 6.2) + rnd(0, 20)),
        txf: Math.round((direct ? 6 : 12) + (60 - i) * 0.25 + (Math.random() < 0.15 ? 2 : 0)),
        sig: Math.round((direct ? -61 : -48) + 3 * Math.sin(t / 97) + rnd(-1, 1)),
        rate: Math.random() < 0.7 ? (direct ? '65.0' : '130.0') : (direct ? '58.5' : '97.5') });
    }
    return h;
  }
  function leases() { return [{ mac: NODE_R.mac, ip: NODE_R.ip, name: NODE_R.name }, { mac: NODE_D.mac, ip: NODE_D.ip, name: NODE_D.name }]; }
  const halow = { ssid: 'MorseMicro', channel: '28', enc: 'sae', iface: 'wlan0', mesh_id: 'winds-mesh' };

  // ---- endpoints -------------------------------------------------------------
  function status(q) {
    return { now: Math.round(now()), hostname: 'winds-gateway', model: 'Morse Micro MM8108-EKH19', fw: 'Morse Micro OpenWrt 2.9.3',
      lan: '192.168.12.1', uptime: Math.round(86400 * 3 + 5230 + el()), halow, stations: [station()], mesh: mesh(), leases: leases(),
      sensors: sensors(), app: { udp: udp(), cam: cam(), rtest: { cfg: rt.cfg, nodes: rtNodes() } },
      trend: trend(+(q.get('range') || 900)) };
  }
  function node(q) {
    const mac = (q.get('mac') || '').toLowerCase(), direct = mac === NODE_D.mac, n = direct ? NODE_D : mac === NODE_R.mac ? NODE_R : null;
    if (!n) return { error: 'unknown node' };
    const sens = []; const t1 = now();
    for (let i = 90; i >= 0; i--) { const t = t1 - i * 20; sens.push([Math.round(t), +((direct ? 24.8 : 26.4) + (direct ? 0.8 : 1.1) * Math.sin((t / (direct ? 900 : 1200)) * 2 * Math.PI)).toFixed(2)]); }
    return { now: Math.round(now()), mac: n.mac, id: n.name, station: direct ? station() : null, mesh: mesh(), lease: { ip: n.ip, name: n.name },
      udp: udp(), cam: direct ? {} : cam(), rtest: { cfg: rt.cfg, nodes: direct ? {} : rtNodes() }, bell: null,
      led: direct ? null : led, halow, history: history(direct), sensor: sens };
  }
  function ledCmd(q) {
    const cmd = q.get('cmd');
    led.sent++; led.acked++; led.tries = 1; led.rtt_ms = Math.round(rnd(9, 22)); led.last_ts = Math.round(now());
    if (cmd === 'on') { led.mode = 0; led.lit = 1; } else if (cmd === 'off') { led.mode = 0; led.lit = 0; } else if (cmd === 'blink') { led.mode = 2; led.lit = 1; }
    return Object.assign({ ok: true, cmd }, led);
  }
  function rtest(q) {
    if (q.get('cmd') === 'set') {
      const c = Object.assign({}, rt.cfg);
      if (q.has('interval')) c.interval = +q.get('interval') || c.interval;
      if (q.has('size')) c.size = +q.get('size') || c.size;
      if (q.has('label')) c.label = q.get('label');
      if (q.has('run')) { c.run = +q.get('run'); if (c.run) { c.epoch++; rt.start = now(); rt.stopped = 0; } else rt.stopped = now(); }
      rt.cfg = c; keep('rtcfg', c);
      return { ok: true };
    }
    return { ok: true, cfg: rt.cfg, live: { cfg: rt.cfg, nodes: rtNodes() } };
  }
  function mapCgi(q) {
    const cmd = q.get('cmd') || 'get';
    if (cmd === 'set') {
      const id = q.get('id'), d = { id, type: q.get('type') || 'node', lat: +q.get('lat'), lon: +q.get('lon'), name: q.get('name') || id };
      const i = map.devices.findIndex(x => x.id === id); if (i >= 0) map.devices[i] = d; else map.devices.push(d);
      keep('map4', map);
    } else if (cmd === 'del') { map.devices = map.devices.filter(x => x.id !== q.get('id')); keep('map4', map); }
    else if (cmd === 'view') { map.view = { lat: +q.get('lat'), lon: +q.get('lon'), zoom: +q.get('zoom') }; keep('map4', map); }
    return { ok: true, view: map.view, devices: map.devices };
  }

  // ---- fake fetch ------------------------------------------------------------
  const realFetch = window.fetch.bind(window);
  const reply = (obj) => new Promise(r => setTimeout(() => r(new Response(JSON.stringify(obj),
    { status: 200, headers: { 'Content-Type': 'application/json' } })), 60 + Math.random() * 120));
  window.fetch = function (input, init) {
    const url = typeof input === 'string' ? input : input.url;
    if (/\/ubus$/.test(url)) {
      const body = JSON.parse((init && init.body) || '{}'), method = body.params && body.params[2];
      return reply({ jsonrpc: '2.0', id: 1, result: method === 'login'
        ? [0, { ubus_rpc_session: Array.from({ length: 32 }, () => '0123456789abcdef'[Math.floor(Math.random() * 16)]).join('') }] : [0, {}] });
    }
    const m = url.match(/\/cgi-bin\/(\w+)(\?.*)?$/);
    if (m) {
      const q = new URLSearchParams((m[2] || '').slice(1));
      const h = { status, node, led: ledCmd, rtest, map: mapCgi }[m[1]];
      if (h) return reply(h(q));
    }
    return realFetch(input, init);
  };

  // ---- simulated camera picture ---------------------------------------------
  window.SITE_CAM = function (frame) {
    const c = document.createElement('canvas'); c.width = 640; c.height = 480;
    const g = c.getContext('2d');
    const sky = g.createLinearGradient(0, 0, 0, 480); sky.addColorStop(0, '#8EC5E8'); sky.addColorStop(0.55, '#D9EEF7'); sky.addColorStop(0.56, '#7FA46A'); sky.addColorStop(1, '#4E7A42');
    g.fillStyle = sky; g.fillRect(0, 0, 640, 480);
    g.fillStyle = '#B9A38A'; g.fillRect(120, 150, 400, 120); g.fillStyle = '#8E7A64';
    for (let i = 0; i < 8; i++) g.fillRect(140 + i * 48, 175, 26, 34);
    g.fillStyle = '#6B5A48'; g.fillRect(300, 220, 40, 50);
    g.fillStyle = 'rgba(0,0,0,0.55)'; g.fillRect(0, 430, 640, 50);
    g.fillStyle = '#fff'; g.font = 'bold 20px Arial'; g.fillText('Camera frame #' + frame, 16, 462);
    g.font = '16px Arial'; g.fillText(new Date().toLocaleTimeString(), 520, 462);
    return c.toDataURL('image/jpeg', 0.8);
  };
})();
