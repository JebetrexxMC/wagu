// MP Multiplayer website: live server list + region ping. Read-only, no secrets.
(function () {
  'use strict';
  var REG = ['Asia', 'Europe', 'NA', 'Oceania'];
  var PUBLIC = ['wss://test.mosquitto.org:8081/', 'wss://broker.emqx.io:8084/mqtt', 'wss://broker.hivemq.com:8884/mqtt'];   // 5.00.06: mosquitto first (the 24/7 servers list there; hivemq went deaf)
  var TOPIC = 'thirtyfox/mp5/l/+';   // 3.04.6: lobby of MP 3.04.6+ (mp4 = old versions)
  var FRESH = 15000;
  var $ = function (id) { return document.getElementById(id); };
  var servers = new Map(), regions = [null, null, null, null], ping = [null, null, null, null];
  var filter = -1, client = null, lobbyName = '';

  function esc(x) { return String(x).replace(/[&<>"']/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]; }); }

  // ---- regions.txt (same format the mod reads) ----
  function parseRegions(txt) {
    var cur = -2;
    txt.split(/\r?\n/).forEach(function (raw) {
      var line = raw.replace(/#.*/, '').trim();
      if (!line) return;
      var m = line.match(/^\[(.+)\]$/);
      if (m) {
        var n = m[1].trim().toLowerCase();
        cur = REG.findIndex(function (r) { return r.toLowerCase() === n; });
        if (n === 'north america' || n === 'us') cur = 2;
        if (n === 'eu') cur = 1;
        if (n === 'au' || n === 'oc') cur = 3;
        if (cur >= 0 && !regions[cur]) regions[cur] = {};
        return;
      }
      if (cur < 0) return;
      var eq = line.indexOf('=');
      if (eq < 0) return;
      regions[cur][line.slice(0, eq).trim().toLowerCase()] = line.slice(eq + 1).trim();
    });
    regions = regions.map(function (r) { return r && (r.host || r.web) ? r : null; });
  }

  function okWss(u) { return /^wss:\/\/[^\s/]+/i.test(u || ''); }

  // ---- ping: a real MQTT round trip to the region's broker (4.13.15) ----
  // The WebSocket open alone counts TCP + TLS + HTTP upgrade (3+ round trips), so the old number was 2-4x the
  // real ping. Now, once the socket is open, an MQTT 3.1.1 CONNECT goes out (as HiveMQ's client does) and
  // CONNACK is timed, then 3 PINGREQ -> PINGRESP: the shortest one is the ping. A broker that never answers
  // MQTT falls back to the old open time.
  function mqttConnect() {
    var id = 'mpping' + Math.random().toString(36).slice(2, 10);
    var body = [0, 4, 77, 81, 84, 84, 4, 2, 0, 30, 0, id.length];
    for (var i = 0; i < id.length; i++) body.push(id.charCodeAt(i));
    return new Uint8Array([0x10, body.length].concat(body));
  }
  function wsPing(url) {
    return new Promise(function (res) {
      var t0 = performance.now(), done = false, ws, openMs = -1, best = -1, sentAt = 0, pings = 0, fb = null;
      var fin = function (v) {
        if (done) return; done = true; clearTimeout(fb);
        try { ws.send(new Uint8Array([0xE0, 0x00])); } catch (e) {}   // DISCONNECT
        try { ws.close(); } catch (e) {} res(v);
      };
      var keep = function (ms) { if (best < 0 || ms < best) best = ms; };
      var ping = function () { sentAt = performance.now(); try { ws.send(new Uint8Array([0xC0, 0x00])); } catch (e) { fin(best >= 0 ? best : openMs); } };
      try { ws = new WebSocket(url, 'mqtt'); ws.binaryType = 'arraybuffer'; } catch (e) { return res(-1); }
      ws.onopen = function () {
        openMs = Math.round(performance.now() - t0);
        sentAt = performance.now();
        try { ws.send(mqttConnect()); } catch (e) { return fin(openMs); }
        fb = setTimeout(function () { fin(best >= 0 ? best : openMs); }, 4500);
      };
      ws.onmessage = function (ev) {
        var b = new Uint8Array(ev.data || []); if (!b.length) return;
        var t = b[0] & 0xF0;
        if (t === 0x20 || t === 0xD0) {   // CONNACK / PINGRESP
          keep(Math.round(performance.now() - sentAt));
          if (t === 0x20 && b.length >= 4 && b[3] !== 0) return fin(best);   // refused: the round trip still counts
          if (++pings > 3) return fin(best);
          ping();
        }
      };
      ws.onerror = function () { fin(best >= 0 ? best : -1); };
      ws.onclose = function () { fin(best >= 0 ? best : openMs); };
      setTimeout(function () { fin(best >= 0 ? best : openMs); }, 8000);
    });
  }
  // 4.05.8: a round measured while the phone switches Wi-Fi <-> mobile data (offline, or nothing answers)
  // is thrown away and measured again 3 s later - it no longer marks every region "Not reachable"
  var netGen = 0;
  function measure() {
    var g = netGen, got = ping.slice();
    return Promise.all(regions.map(function (r, i) {
      if (!r || !okWss(r.web)) return Promise.resolve();
      return wsPing(r.web).then(function (a) {
        return wsPing(r.web).then(function (b) {
          var v = [a, b].filter(function (x) { return x >= 0; });
          got[i] = v.length ? Math.min.apply(null, v) : -1;
        });
      });
    })).then(function () {
      var any = got.some(function (p, i) { return regions[i] && okWss(regions[i].web) && p != null && p >= 0; });
      if (g !== netGen || navigator.onLine === false || (!any && Date.now() - netChangedAt < 30000)) {
        setTimeout(measure, 3000);
        return;
      }
      ping = got;
      renderRegions();
    });
  }
  function bestRegion() {
    var b = -1;
    ping.forEach(function (p, i) { if (p != null && p >= 0 && (b < 0 || p < ping[b])) b = i; });
    return b;
  }

  // ---- lobby ----
  function setStatus(cls, html) {
    var el = $('lobby-status');
    el.className = 'status ' + cls;
    el.innerHTML = '<span class="dot"></span>' + html;
  }
  function brokerList() {
    var list = [], b = bestRegion();
    if (b >= 0) list.push({ url: regions[b].web, user: regions[b].web_user, pass: regions[b].web_pass, label: REG[b] + ' server' });
    regions.forEach(function (r, i) {
      if (r && okWss(r.web) && i !== b) list.push({ url: r.web, user: r.web_user, pass: r.web_pass, label: REG[i] + ' server' });
    });
    PUBLIC.forEach(function (u) { list.push({ url: u, label: 'public lobby (' + new URL(u).hostname + ')' }); });
    return list;
  }
  var bi = 0, list = [], curUrl = '', netChangedAt = 0, netTimer = 0;
  // 4.05.8: the network changed (Wi-Fi <-> mobile data, back online, tab back from the background):
  // measure the regions again and reconnect to the best one right away
  function netChanged(why) {
    netGen++; netChangedAt = Date.now();
    clearTimeout(netTimer);
    netTimer = setTimeout(function () {
      if (navigator.onLine === false) return;
      measure().then(function () {
        list = brokerList(); bi = 0;
        var old = client; client = null;
        try { if (old) old.end(true); } catch (e) {}
        connect();
      });
    }, 1200);
  }
  window.addEventListener('online', function () { netChanged('online'); });
  window.addEventListener('offline', function () { netGen++; netChangedAt = Date.now(); setStatus('bad', 'No network - reconnecting when it is back…'); });
  if (navigator.connection && navigator.connection.addEventListener) navigator.connection.addEventListener('change', function () { netChanged('connection'); });
  var hiddenAt = 0;
  document.addEventListener('visibilitychange', function () {
    if (document.hidden) { hiddenAt = Date.now(); return; }
    if (hiddenAt && Date.now() - hiddenAt > 30000) netChanged('visible');   // phones drop sockets in the background
  });
  // 4.05.8: sitting on a fallback while the best region answers again: move back (checked after each ping)
  setInterval(function () {
    var b = bestRegion();
    if (b >= 0 && client && client.connected && regions[b] && curUrl && curUrl !== regions[b].web) netChanged('better');
  }, 65000);
  function onListing(topic, payload) {
    var tok = topic.split('/').pop(), p = payload.toString();
    if (!p) { servers.delete(tok); render(); return; }
    var f = p.split('|');
    if (f[0] !== 'v1' || f.length < 7) return;
    var name = f.slice(6).join('|').slice(0, 64);
    var m5 = /@(\d+)(!d)?/.exec(f[5] || '');   // 4.05.1: start time + 24/7 flag
    servers.set(tok, { port: +f[1] || 0, players: +f[2] || 0, max: +f[3] || 0, region: +f[4], name: name, seen: Date.now(), start: m5 ? +m5[1] : 0, ded: !!(m5 && m5[2]) });
    render();
  }
  // 5.02.93: always read the public lobby too. The featured 24/7 servers, the VICE City LAN server and the
  // MP LAN Server - GTA III list there; a regional broker alone only showed the San Andreas MP LAN Server.
  var pubClient = null, pubIdx = 0;
  function connectPublic() {
    if (typeof mqtt === 'undefined') return;
    if (curUrl && PUBLIC.indexOf(curUrl) === pubIdx % PUBLIC.length && client && client.connected) { setTimeout(connectPublic, 30000); return; }
    var url = PUBLIC[pubIdx % PUBLIC.length], failed = false;
    var c = mqtt.connect(url, { clientId: 'webp' + Math.random().toString(16).slice(2, 12), clean: true, connectTimeout: 8000, reconnectPeriod: 0, protocolVersion: 4, keepalive: 15 });
    pubClient = c;
    c.on('connect', function () { c.subscribe(TOPIC); });
    c.on('message', onListing);
    var fail = function () {
      if (failed) return; failed = true;
      try { c.end(true); } catch (e) {}
      if (c !== pubClient) return;
      pubIdx++;
      setTimeout(connectPublic, navigator.onLine === false ? 5000 : 2000);
    };
    c.on('error', fail);
    c.on('close', fail);
  }
  window.addEventListener('online', function () { try { if (pubClient) pubClient.end(true); } catch (e) {} pubClient = null; connectPublic(); });
  function connect() {
    if (typeof mqtt === 'undefined') { setStatus('bad', 'Live list could not load. Reload the page.'); return; }
    var br = list[bi % list.length];
    setStatus('', 'Connecting to the ' + esc(br.label) + '…');
    var opts = { clientId: 'web' + Math.random().toString(16).slice(2, 12), clean: true, connectTimeout: 8000, reconnectPeriod: 0, protocolVersion: 4, keepalive: 15 };   // 4.05.8: keepalive 15 s (default 60: a dead link after a network switch was seen after 90 s)
    if (br.user) { opts.username = br.user; opts.password = br.pass || ''; }
    var c = mqtt.connect(br.url, opts), failed = false;
    client = c; curUrl = br.url;
    c.on('connect', function () {
      lobbyName = br.label;
      setStatus('ok', 'Live via the ' + esc(br.label));
      c.subscribe(TOPIC);
    });
    c.on('message', onListing);
    var fail = function () {
      if (failed) return;
      failed = true;
      try { c.end(true); } catch (e) {}
      if (c !== client) return;   // 4.05.8: replaced by a fresh connect after a network switch
      // 4.05.8: offline (between Wi-Fi and mobile data): wait for the network instead of walking the list
      // down to the public lobby
      if (navigator.onLine === false) { setStatus('bad', 'No network - reconnecting when it is back…'); return; }
      if (Date.now() - netChangedAt > 20000) bi++;   // a failure right after a switch does not count
      setStatus('bad', 'Lobby unreachable, trying the next one…');
      setTimeout(connect, Date.now() - netChangedAt < 20000 ? 1000 : 2000);
    };
    c.on('error', fail);
    c.on('close', function () { if (c === client) fail(); });
  }

  // ---- render ----
  function isDefault(s) { return s.port === 1922 && s.name.toLowerCase() === 'mp lan server'; }
  function isBcw(s) { return s.port === 1930 && /^brief case war$/i.test(s.name || ''); }
  function isMw3(s) { return /^(call of duty: )?modern warfare 3$|^mw3$/i.test(s.name || ''); }   // 3.23
  function isRp(s) { return /^mega vil futuristic$/i.test((s.name || '').trim()); }   // 3.25: Mega Vil Futuristic - sky blue
  function isDz(s) { return /project day ?z/i.test(s.name || ''); }   // 3.58: Project Day Z Legacy - yellow
  function isLg(s) { return /^(rocket league|san andreas online league|sao league)$/i.test((s.name || '').trim()); }   // 5.02.96: Rocket League 24/7 (cyan)
  function isG3(s) { return s.port === 7779 && /^mp lan server - gta iii$/i.test((s.name || '').trim()); }   // 5.02.93: GTA III 24/7 (gold)
  function isVc(s) { return s.port === 7777 && /^vice city lan server$/i.test((s.name || '').trim()); }   // 4.13.64: GTA Vice City 24/7 (VICE Loader)
  function render() {
    var now = Date.now();
    servers.forEach(function (s, k) { if (now - s.seen > FRESH) servers.delete(k); });
    var all = [], byKey = {};
    servers.forEach(function (s) {   // 4.05.1: a 24/7 server listed by two hosts (shift hand-over) shows once - the newest copy
      if (!s.ded) { all.push(s); return; }
      var k = s.port + '|' + s.name.toLowerCase(), o = byKey[k];
      if (!o) { byKey[k] = s; all.push(s); }
      else if (s.start > o.start) { all[all.indexOf(o)] = s; byKey[k] = s; }
    });
    var players = all.reduce(function (a, s) { return a + s.players; }, 0);
    $('st-servers').textContent = all.length;
    $('st-players').textContent = players;
    var rows = all.filter(function (s) { return filter < 0 || s.region === filter; })
      .sort(function (a, b) { return (isDefault(b) - isDefault(a)) || (isBcw(b) - isBcw(a)) || (isMw3(b) - isMw3(a)) || (isRp(b) - isRp(a)) || (isDz(b) - isDz(a)) || (isLg(b) - isLg(a)) || (isVc(b) - isVc(a)) || (isG3(b) - isG3(a)) || (b.players - a.players) || a.name.localeCompare(b.name); });
    var tb = $('server-rows');
    if (!rows.length) {
      var msg = filter < 0 ? 'No servers online right now. Host one from the game and it shows up here.' : 'No servers in ' + REG[filter] + ' right now.';
      tb.innerHTML = client && client.connected ? '<tr class="empty"><td colspan="4">' + esc(msg) + '</td></tr>' : tb.innerHTML;
    } else {
      tb.innerHTML = rows.map(function (s) {
        var full = s.max && s.players >= s.max;
        var bcw = isBcw(s);   // 3.04: Brief Case War - red banner + briefcase
        var mw3 = !bcw && isMw3(s);   // 3.23: Modern Warfare 3 - green banner + guns
        var rp = !bcw && !mw3 && isRp(s);   // 3.25: Mega Vil Futuristic - sky blue banner + RP icon
        var dz = !bcw && !mw3 && !rp && isDz(s);   // 3.58: Project Day Z Legacy - yellow banner + hand print icon
        var lg = !bcw && !mw3 && !rp && !dz && isLg(s);   // 5.02.96: Rocket League - cyan banner + ball icon
        var vc = !bcw && !mw3 && !rp && !dz && !lg && isVc(s);
        var g3 = !bcw && !mw3 && !rp && !dz && !lg && !vc && isG3(s);   // 5.02.93   // 4.13.64: VICE City LAN server - Vice City pink
        return '<tr' + (bcw ? ' class="bcw"' : mw3 ? ' class="mw3"' : rp ? ' class="rp"' : dz ? ' class="dz"' : lg ? ' class="lg"' : vc ? ' class="vc"' : g3 ? ' class="g3"' : '') + '><td>' + (bcw ? '<img class="bcw-ic" src="bcw_icon.png" alt="">' : mw3 ? '<img class="bcw-ic" src="mw3_icon.png" alt="">' : rp ? '<img class="bcw-ic" src="rp_icon.png" alt="">' : dz ? '<img class="bcw-ic" src="dz_icon.png" alt="">' : lg ? '<img class="bcw-ic" src="lg_icon.png" alt="">' : vc ? '<img class="bcw-ic" src="vc_icon.png" alt="">' : g3 ? '<img class="bcw-ic" src="g3_icon.png" alt="">' : isDefault(s) ? '<img class="bcw-ic" src="mp_icon.png" alt="">' : '') + '<span class="sname">' + esc(s.name || 'Unnamed server') + '</span><span class="ssub">Port ' + s.port + (bcw ? ' &middot; 10 vs 10 &middot; private gamemode' : mw3 ? ' &middot; 8 teams &middot; 24/7 featured' : rp ? ' &middot; Roleplay RP &middot; 24/7 featured' : dz ? ' &middot; Proper DAYZ &middot; 24/7 featured' : lg ? ' &middot; car soccer &middot; ranked MMR &middot; 24/7 featured' : vc ? ' &middot; GTA Vice City &middot; VICE Loader &middot; 24/7 featured' : g3 ? ' &middot; GTA III &middot; Broker bot &middot; 24/7 featured' : '') + '</span></td>' +
          '<td>' + esc(REG[s.region] || 'Unknown') + '</td>' +
          '<td class="num' + (full ? ' full' : '') + '">' + s.players + ' / ' + s.max + '</td>' +
          '<td>' + (bcw ? '<span class="tag bcw">Brief Case War 24/7</span>' : mw3 ? '<span class="tag mw3">MW3 24/7</span>' : rp ? '<span class="tag rp">Roleplay 24/7</span>' : dz ? '<span class="tag dz">Survival 24/7</span>' : lg ? '<span class="tag lg">Rocket League 24/7</span>' : vc ? '<span class="tag vc">Vice City 24/7</span>' : g3 ? '<span class="tag g3">GTA III 24/7</span>' : isDefault(s) ? '<span class="tag def">Default 24/7</span>' : '<span class="tag">Player hosted</span>') + '</td></tr>';
      }).join('');
    }
    renderRegions();
  }
  function renderRegions() {
    var counts = [0, 0, 0, 0];
    servers.forEach(function (s) { if (s.region >= 0 && s.region < 4) counts[s.region]++; });
    var b = bestRegion();
    $('region-cards').innerHTML = REG.map(function (name, i) {
      var r = regions[i], p = ping[i], state, cls, big;
      if (!r) { cls = 'none'; state = 'No server yet, uses the public lobby'; big = '<span class="rping">–</span>'; }
      else if (!okWss(r.web)) { cls = 'ok'; state = 'Set up (no web endpoint for ping)'; big = '<span class="rping">–</span>'; }
      else if (p == null) { cls = ''; state = 'Measuring…'; big = '<span class="rping">…</span>'; }
      else if (p < 0) { cls = 'bad'; state = 'Not reachable'; big = '<span class="rping">–</span>'; }
      else { cls = 'ok'; state = 'Online'; big = '<span class="rping">' + p + '<small>ms</small></span>'; }
      return '<article class="rcard' + (i === b ? ' best' : '') + '">' +
        (i === b ? '<span class="rbest">Best for you</span>' : '') +
        '<span class="rname">' + name + '</span>' +
        // 5.02.99: the broker this card measured (no claimed city: the ping below is a real MQTT round trip from this browser)
        (r && r.web ? '<span class="ssub">' + esc((function () { try { return new URL(r.web).hostname; } catch (e) { return ''; } })()) + ' &middot; measured from here</span>' : '') +
        '<span class="rstate ' + cls + '"><span class="dot"></span>' + esc(state) + '</span>' +
        '<span class="ssub">' + counts[i] + ' server' + (counts[i] === 1 ? '' : 's') + ' listed</span>' + big + '</article>';
    }).join('');
  }

  // ---- filters ----
  document.querySelectorAll('.chip').forEach(function (btn) {
    btn.addEventListener('click', function () {
      filter = +btn.getAttribute('data-r');
      document.querySelectorAll('.chip').forEach(function (x) { x.classList.toggle('on', x === btn); x.setAttribute('aria-pressed', x === btn); });
      render();
    });
  });

  // ---- latest release ----
  fetch('release.json', { cache: 'no-cache' })   // 3.35: openmpsa.com - the release info lives on this site
    .then(function (r) { return r.ok ? r.json() : null; })
    .then(function (j) {
      if (!j || !/^v?\d/i.test(j.tag_name || '')) return;
      var v = String(j.tag_name).replace(/^v/i, '').slice(0, 12);
      $('st-version').textContent = v;
      if ($('dl-ver')) $('dl-ver').textContent = v;
    }).catch(function () {});

  // ---- start ----
  renderRegions();
  fetch('regions.txt', { cache: 'no-cache' })
    .then(function (r) { return r.ok ? r.text() : ''; })
    .catch(function () { return ''; })
    .then(function (t) { parseRegions(t || ''); renderRegions(); return measure(); })
    .then(function () { list = brokerList(); connect(); connectPublic(); });
  setInterval(render, 3000);
  setInterval(measure, 60000);

  // 3.04.6: version history (versions.json is made from the README changelog).
  // 3.10 / 3.11: every version in "supported" (3.11 + 3.10 + 3.04.6, they play together) gets a download button;
  // older ones allowed cheats and every server refuses them.
  function md(t) {
    return esc(t).replace(/\*\*([^*]+)\*\*/g, '<strong>$1</strong>').replace(/`([^`]+)`/g, '<code>$1</code>');
  }
  function loadVersions() {
    var box = $('v-list'); if (!box) return;
    fetch('versions.json', { cache: 'no-cache' }).then(function (r) { return r.json(); }).then(function (j) {
      var latest = j.latest; if ($('v-latest')) $('v-latest').textContent = latest;
      var SHOW = 12;
      box.innerHTML = j.versions.map(function (v, i) {
        var top = i === 0;
        var ok = top || (j.supported || []).indexOf(v.v) >= 0;
        var full = v.summary || '';
        var m = full.match(/^(.{20,160}?[.!?])(\s|$)/);   // collapsed line: first sentence only
        var short = m ? m[1] : (full.length > 160 ? full.slice(0, 157) + '...' : full);
        var rest = full.length > short.length ? '<p>' + md(full) + '</p>' : '';
        var items = rest + (v.items.length ? '<ul>' + v.items.map(function (x) { return '<li>' + md(x) + '</li>'; }).join('') + '</ul>' : '');
        var dl = ok
          ? (top ? '<p class="vdl"><a class="btn btn-main" href="downloads/MP-client.zip">Download MP ' + esc(v.v) + '</a></p>'
                 : '<p class="vnodl">Plays with ' + esc(latest) + '. Only the latest version is downloadable: <a class="link" href="#download">download MP ' + esc(latest) + '</a>.</p>')
          : '<p class="vnodl">No download: this version is shut out of every server. Download MP ' + esc(latest) + ' instead.</p>';
        return '<details class="vcard' + (top ? ' latest' : '') + (i >= SHOW ? ' vmore' : '') + '"' + (top ? ' open' : '') + (i >= SHOW ? ' hidden' : '') + '><summary><span class="vnum">' + esc(v.v) + '</span>' +
          '<span class="vsum">' + md(short) + '</span>' +
          (top ? '<span class="vtag ok">Latest</span>' : ok ? '<span class="vtag ok">Supported - plays with ' + esc(latest) + '</span>' : '<span class="vtag no">Blocked</span>') +
          '</summary><div class="vbody">' + (ok ? dl + items : items + dl) + '</div></details>';
      }).join('') + (j.versions.length > SHOW ? '<button type="button" class="btn btn-ghost vall" id="v-all">Show all ' + j.versions.length + ' versions</button>' : '');
      var all = $('v-all');
      if (all) all.addEventListener('click', function () {
        Array.prototype.forEach.call(box.querySelectorAll('.vmore'), function (d) { d.hidden = false; });
        all.remove();
      });
    }).catch(function () { box.innerHTML = '<p class="status">Could not load the version history.</p>'; });
  }
  loadVersions();
})();

// 4.02: Cloud Storage - the Day Z model pack, grouped by folder (same list the game reads)
(function cloudStorage(){
  var rows = document.getElementById('cloud-rows'); if(!rows) return;
  var base = 'Host/DayZ/models/';
  function mb(b){ return b >= 1048576 ? (b / 1048576).toFixed(1) + ' MB' : Math.ceil(b / 1024) + ' KB'; }
  fetch(base + 'manifest.txt', { cache: 'no-store' }).then(function(r){ if(!r.ok) throw new Error(r.status); return r.text(); }).then(function(t){
    var g = {}, order = [], total = 0;
    t.split('\n').forEach(function(l){
      if(!l || l[0] === '#') return; var f = l.trim().split(/\s+/); if(f.length < 6) return;
      var dir = f[2].split('/')[0];
      if(!g[dir]){ g[dir] = { models: 0, bytes: 0, files: [] }; order.push(dir); }
      g[dir].models++; g[dir].bytes += (+f[4]) + (+f[5]); g[dir].files.push(f[2], f[3]); total += (+f[4]) + (+f[5]);
    });
    rows.innerHTML = '';
    order.forEach(function(d){
      var tr = document.createElement('tr'), x = g[d];
      var links = x.files.map(function(p){ return '<a class="link" href="' + base + p + '">' + p.split('/').pop() + '</a>'; }).join(' ');
      tr.innerHTML = '<td><strong>' + d.charAt(0).toUpperCase() + d.slice(1) + '</strong></td><td>' + x.models + '</td><td>' + mb(x.bytes) + '</td><td><details><summary>' + x.files.length + ' files</summary>' + links + '</details></td>';
      rows.appendChild(tr);
    });
    var st = document.getElementById('cloud-status'); if(st) st.textContent = 'Project Day Z Legacy model pack: ' + mb(total) + ' in ' + order.length + ' groups. In the game: MP launcher > STORAGE > Cloud Storage to download or delete them.';
  }).catch(function(){ rows.innerHTML = '<tr><td colspan="4" class="muted">Could not load the list right now.</td></tr>'; });
})();

// 4.05.3: CLIENT / FULL pills pick what the big INSTALL button downloads
(function () {
  var pills = document.querySelectorAll('.pill'), b = document.getElementById('dl-btn');
  Array.prototype.forEach.call(pills, function (p) {
    p.addEventListener('click', function () {
      Array.prototype.forEach.call(pills, function (q) { q.classList.toggle('on', q === p); });
      if (b) b.href = p.getAttribute('data-dl');
    });
  });
})();
