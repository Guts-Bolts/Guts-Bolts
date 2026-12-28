// Seasonal looks for every Guts&Bolts page: the logo and theme change by themselves
// with the date, and go back to the normal red and white look the rest of the year.
//
//   halloween ("Gutstober"): all of October. The Halloween logo (orange, purple, bats);
//     the site (app/) also turns on its Gutstober colours, pumpkins and bats.
//   autumn: all of November. The autumn logo (orange BOLTS, brown gear, falling leaves).
//   christmas ("Tinsel Town"): 1 to 30 December. The Christmas logo (Santa hat,
//     holly, green gear), twinkling lights under the top bar, a "Merry Christmas"
//     ribbon with Santa waving, light snowfall behind the page, snow and holly on the page box (christmas.css).
//   newyear ("Auld Lang Shine"): 31 December to 6 January. The normal logo, a gold and red
//     ribbon that counts down to midnight on the 31st (in the visitor's own time) and then
//     says Happy New Year, gold confetti on the page box, and a few fireworks behind the
//     page (newyear.js + newyear.css, brought in only then).
//
// Everything is drawn with CSS, SVG and a small <canvas>: the only pictures are
// Script's own seasonal logos (img/logo-halloween.png, logo-autumn.png, logo-christmas.png)
// and Santa on the ribbon (img/santa-wave.png, a real render of the Santa Claus 2026 bundle).
//
// SWITCHES
//   FORCE below: '' = follow the calendar (normal), or 'halloween' / 'autumn' / 'christmas' /
//     'newyear' / 'none' to force one season (or none) for everybody.
//   ?theme=halloween / autumn / christmas / newyear / none / auto on any page forces it for that browser
//     tab only (handy for testing; 'auto' goes back to the calendar).
//   Visitors: the Santa hat button in the top bar turns Christmas off for their
//     browser (localStorage 'gb.christmas'), and the party popper does the same for New Year
//     ('gb.newyear'); Gutstober has its switch in Settings (localStorage 'gb.gutstober').
//
// Load it in <head> right after theme.js. It brings in a season's stylesheet (from
// the same folder) only while that season is on, so the rest of the year costs nothing.
(function () {
  var FORCE = '';
  var SEASONS = {
    halloween: { from: [10, 1], to: [10, 31], logo: 'logo-halloween.png', key: 'gb.gutstober', css: '' },
    autumn: { from: [11, 1], to: [11, 30], logo: 'logo-autumn.png', key: 'gb.autumn', css: '' },
    christmas: { from: [12, 1], to: [12, 30], logo: 'logo-christmas.png', key: 'gb.christmas', css: 'christmas.css' },
    newyear: { from: [12, 31], to: [1, 6], logo: 'logo.png', key: 'gb.newyear', css: 'newyear.css', js: 'newyear.js' },
  };
  var root = document.documentElement;
  var LOGO = /(^|\/)logo(-halloween|-autumn|-christmas)?\.png(\?.*)?$/;

  // Which season the calendar says it is ('' for none). Months count from 1 here.
  function byDate(d) {
    d = d || new Date();
    var md = (d.getMonth() + 1) * 100 + d.getDate();
    for (var name in SEASONS) {
      var a = SEASONS[name].from[0] * 100 + SEASONS[name].from[1], b = SEASONS[name].to[0] * 100 + SEASONS[name].to[1];
      if (a <= b ? md >= a && md <= b : md >= a || md <= b) return name;   // a window can wrap past New Year
    }
    return '';
  }
  function forced() {
    var q = /[?&]theme=([a-z]+)/.exec(location.search || '');
    try {
      if (q) { if (q[1] === 'auto') sessionStorage.removeItem('gb.season'); else sessionStorage.setItem('gb.season', q[1]); }
      var t = sessionStorage.getItem('gb.season');
      if (t) return t;
    } catch (e) { if (q && q[1] !== 'auto') return q[1]; }
    return FORCE;
  }
  // The season that's on right now, before any visitor's own switch ('' = the normal look).
  function season() { var f = forced(); if (f === 'none') return ''; if (SEASONS[f]) return f; return byDate(); }
  var current = season();
  function wanted(name) { try { return localStorage.getItem(SEASONS[name].key) !== 'off'; } catch (e) { return true; } }
  function save(on) { try { if (on) localStorage.removeItem(SEASONS.christmas.key); else localStorage.setItem(SEASONS.christmas.key, 'off'); } catch (e) { /* private window */ } }
  function available() { return current === 'christmas'; }
  function isOn() { return available() && wanted('christmas'); }

  // --- The logo: swap logo.png for the season's logo (and back), wherever it is.
  function swapLogos(file) {
    var imgs = document.getElementsByTagName('img');
    for (var i = 0; i < imgs.length; i++) {
      var src = imgs[i].getAttribute('src') || '';
      if (!LOGO.test(src)) continue;
      var want = src.replace(/logo(-halloween|-autumn|-christmas)?\.png/, file);
      if (want !== src) imgs[i].setAttribute('src', want);
    }
  }
  function logoFile() { return current && wanted(current) ? SEASONS[current].logo : 'logo.png'; }
  function watchLogos() {
    // The site (app/) redraws parts of the page; put the seasonal logo back if a new one shows up.
    var header = document.querySelector('header');
    if (header && window.MutationObserver) new MutationObserver(function () { swapLogos(logoFile()); }).observe(header, { childList: true, subtree: true });
  }

  window.gbSeasons = { season: season, byDate: byDate, logo: logoFile, refresh: function () { swapLogos(logoFile()); } };
  var me = document.currentScript && document.currentScript.src;
  // New Year: its own stylesheet and script (newyear.js does the ribbon, fireworks and switch).
  if (current === 'newyear') {
    window.gbChristmas = { isOn: isOn, available: available, set: function () {} };
    root.classList.add('gb-ny-season');
    try { if (localStorage.getItem(SEASONS.newyear.key) !== 'off') root.classList.add('gb-ny'); } catch (e) { root.classList.add('gb-ny'); }
    addSeasonFiles('newyear');
    var nyGo = function () { swapLogos(logoFile()); watchLogos(); };
    if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', nyGo); else nyGo();
    return;
  }
  if (current !== 'christmas') {
    window.gbChristmas = { isOn: isOn, available: available, set: function () {} };
    if (current) {
      var go = function () { swapLogos(logoFile()); watchLogos(); };
      if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', go); else go();
    }
    return;
  }

  if (me && !document.querySelector('link[data-gb-season]')) {
    var link = document.createElement('link');
    link.rel = 'stylesheet';
    link.href = me.replace(/seasons\.js(\?.*)?$/, SEASONS.christmas.css);
    link.setAttribute('data-gb-season', 'christmas');
    document.head.appendChild(link);
  }
  root.classList.add('gb-xmas-season');   // the Santa hat button is there all season
  var reduce = window.matchMedia ? window.matchMedia('(prefers-reduced-motion: reduce)') : null;
  function calm() { return !!(reduce && reduce.matches); }

  // --- The string of lights under the top bar.
  function topBar() { return document.querySelector('.topbar') || document.querySelector('.co-top') || document.querySelector('body > header'); }
  function addLights() {
    var bar = topBar();
    if (!bar || bar.querySelector('.xm-lights')) return;
    var row = document.createElement('div');
    row.className = 'xm-lights';
    row.setAttribute('aria-hidden', 'true');
    var bulbs = '';
    for (var i = 0; i < 64; i++) bulbs += '<i></i>';
    row.innerHTML = bulbs;
    bar.appendChild(row);
  }

  // --- The ribbon under the menu.
  function addRibbon() {
    if (document.getElementById('xm-ribbon')) return;
    var bar = topBar();
    if (!bar) return;
    var after = bar;
    // The site (app/) keeps its menus inside <header id="nav">; the other pages have a <nav> right after the top bar.
    if (bar.parentElement && bar.parentElement.id === 'nav') after = bar.parentElement;
    else if (bar.nextElementSibling && bar.nextElementSibling.tagName === 'NAV') after = bar.nextElementSibling;
    var r = document.createElement('div');
    r.id = 'xm-ribbon';
    r.className = 'xm-ribbon';
    // Santa waving: a real render of the Santa Claus 2026 bundle (img/santa-wave.png), his top half.
    var santa = me ? '<img class="xm-santa" alt="" aria-hidden="true" width="56" height="60" src="' + me.replace(/seasons\.js(\?.*)?$/, 'img/santa-wave.png') + '">' : '';
    r.innerHTML = '<div class="wrap">' + santa + '<span class="xm-star" aria-hidden="true"></span><b>Merry Christmas from Guts&amp;Bolts!</b>' +
      ' <span class="xm-more">Happy holidays, and thanks for building and playing with us this year.</span></div>';
    after.parentNode.insertBefore(r, after.nextSibling);
  }

  // --- The visitor's on/off button: a little Santa hat.
  var HAT = '<svg viewBox="0 0 32 32" aria-hidden="true">' +
    '<path class="hat" d="M5 22 C7 13 12 6.5 19.5 6 C24 5.8 26.5 8.6 27.2 12.6 L24.2 13.4 C23.6 11.4 22.3 10.4 20.8 10.6 C18.4 11 16.9 16 16.6 22 Z"/>' +
    '<rect class="trim" x="3" y="20.5" width="16.8" height="5.6" rx="2.8"/>' +
    '<circle class="trim" cx="26" cy="14.4" r="3.2"/></svg>';
  function label() { return isOn() ? 'Turn the Christmas theme off' : 'Turn the Christmas theme on'; }
  function addButton() {
    var wrap = document.querySelector('.topbar .wrap') || document.querySelector('.co-top .wrap') || document.querySelector('body > header .wrap');
    if (!wrap || wrap.querySelector('.xmas-toggle')) return;
    var btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'xmas-toggle';
    btn.innerHTML = HAT;
    btn.addEventListener('click', function () { set(!isOn()); });
    wrap.appendChild(btn);
    refreshButton();
  }
  function refreshButton() {
    var btn = document.querySelector('.xmas-toggle');
    if (!btn) return;
    btn.setAttribute('aria-pressed', isOn() ? 'true' : 'false');
    btn.setAttribute('aria-label', label());
    btn.title = label();
  }

  // --- Snowfall: a few soft flakes on one <canvas> that never catches clicks.
  // Fewer flakes on phones, paused while the tab is hidden, and none at all when the
  // device asks for less motion.
  var snow = null;
  function startSnow() {
    if (snow || calm() || !document.body) return;
    var c = document.createElement('canvas');
    c.className = 'xm-snow';
    c.setAttribute('aria-hidden', 'true');
    document.body.appendChild(c);
    var ctx = c.getContext('2d');
    if (!ctx) { c.remove(); return; }
    var flakes = [], w = 0, h = 0, dpr = 1, raf = 0, last = 0;
    function size() {
      dpr = Math.min(window.devicePixelRatio || 1, 1.5);
      w = window.innerWidth; h = window.innerHeight;
      c.width = Math.round(w * dpr); c.height = Math.round(h * dpr);
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      var want = Math.round(Math.min(90, Math.max(28, w * h / 16000)));
      while (flakes.length < want) flakes.push(flake(true));
      flakes.length = want;
    }
    function flake(anywhere) {
      var r = 0.8 + Math.random() * 2.2;
      return { x: Math.random() * w, y: anywhere ? Math.random() * h : -6, r: r,
        vy: 14 + r * 11 + Math.random() * 10, sway: 8 + Math.random() * 18, ph: Math.random() * 6.28,
        sp: 0.4 + Math.random() * 0.8, a: 0.45 + Math.random() * 0.45 };
    }
    function frame(t) {
      raf = requestAnimationFrame(frame);
      var dt = last ? Math.min((t - last) / 1000, 0.05) : 0.016;
      last = t;
      ctx.clearRect(0, 0, w, h);
      ctx.fillStyle = '#fff';
      // (a soft blue edge, so flakes still show against the light page background)
      ctx.shadowColor = 'rgba(70, 100, 140, .55)'; ctx.shadowBlur = 2;
      for (var i = 0; i < flakes.length; i++) {
        var f = flakes[i];
        f.y += f.vy * dt; f.ph += f.sp * dt;
        if (f.y > h + 6) { flakes[i] = f = flake(false); }
        var x = f.x + Math.sin(f.ph) * f.sway;
        ctx.globalAlpha = f.a;
        ctx.beginPath(); ctx.arc(x, f.y, f.r, 0, 6.2832); ctx.fill();
      }
    }
    function vis() {
      if (document.hidden) { cancelAnimationFrame(raf); raf = 0; }
      else if (!raf) { last = 0; raf = requestAnimationFrame(frame); }
    }
    size();
    window.addEventListener('resize', size);
    document.addEventListener('visibilitychange', vis);
    raf = requestAnimationFrame(frame);
    snow = { stop: function () {
      cancelAnimationFrame(raf);
      window.removeEventListener('resize', size);
      document.removeEventListener('visibilitychange', vis);
      c.remove(); snow = null;
    } };
  }
  function stopSnow() { if (snow) snow.stop(); }

  // --- Putting it together.
  function dress() {
    var on = isOn();
    root.classList.toggle('gb-xmas', on);
    swapLogos(logoFile());
    if (on) { addLights(); addRibbon(); startSnow(); }
    else {
      stopSnow();
      var bits = document.querySelectorAll('.xm-lights, #xm-ribbon');
      for (var i = 0; i < bits.length; i++) bits[i].remove();
    }
    addButton();
    refreshButton();
  }
  function set(on) { save(on); dress(); }

  if (isOn()) root.classList.add('gb-xmas');   // before the first paint, so the colours are right straight away
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', dress); else dress();
  if (reduce) {
    var onMotion = function () { if (calm()) stopSnow(); else if (isOn()) startSnow(); };
    if (reduce.addEventListener) reduce.addEventListener('change', onMotion); else if (reduce.addListener) reduce.addListener(onMotion);
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', watchLogos); else watchLogos();
  window.gbChristmas = { isOn: isOn, available: available, set: set };

  // A season's own stylesheet (and script, if it has one), from the same folder as this file.
  function addSeasonFiles(name) {
    if (!me || document.querySelector('link[data-gb-season]')) return;
    var css = document.createElement('link');
    css.rel = 'stylesheet';
    css.href = me.replace(/seasons\.js(\?.*)?$/, SEASONS[name].css);
    css.setAttribute('data-gb-season', name);
    document.head.appendChild(css);
    if (!SEASONS[name].js) return;
    var js = document.createElement('script');
    js.src = me.replace(/seasons\.js(\?.*)?$/, SEASONS[name].js);
    js.defer = true;
    document.head.appendChild(js);
  }
})();
