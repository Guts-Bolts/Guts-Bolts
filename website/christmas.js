// The Christmas theme for every Guts&Bolts page ("Tinsel Town").
//
// What it adds: the Christmas logo (Santa hat, holly, green gear), a string of
// twinkling lights under the top bar, a "Merry Christmas" ribbon, light snowfall,
// snow and holly on the page box, and a few green and gold touches. Everything is
// drawn with CSS, SVG and a small <canvas>: no pictures except Script's own logo.
//
// TURNING IT OFF: change MODE below.
//   'season' = on by itself from 1 December to 6 January, off the rest of the year
//   'on'     = always on (handy for testing)
//   'off'    = never on
// Visitors can also switch it off for themselves with the Santa hat button in the
// top bar (remembered in this browser only, localStorage 'gb.christmas').
// To remove it for good, delete christmas.js, christmas.css and img/logo-christmas.png
// and the one <script src=".../christmas.js"> line in each page's <head>.
//
// Load it in <head> right after theme.js. It brings in christmas.css (from the same
// folder) by itself, and only during the season, so the rest of the year costs nothing.
(function () {
  var MODE = 'season';
  var KEY = 'gb.christmas';
  var root = document.documentElement;
  var LOGO = /(^|\/)logo(-christmas)?\.png(\?.*)?$/;

  function inSeason(d) { d = d || new Date(); var m = d.getMonth(); return m === 11 || (m === 0 && d.getDate() <= 6); }
  function available() { return MODE === 'on' || (MODE === 'season' && inSeason()); }
  function wanted() { try { return localStorage.getItem(KEY) !== 'off'; } catch (e) { return true; } }
  function save(on) { try { if (on) localStorage.removeItem(KEY); else localStorage.setItem(KEY, 'off'); } catch (e) { /* private window */ } }
  function isOn() { return available() && wanted(); }

  if (!available()) { window.gbChristmas = { isOn: isOn, available: available, set: function () {} }; return; }

  var me = document.currentScript && document.currentScript.src;
  if (me && !document.querySelector('link[data-gb-christmas]')) {
    var link = document.createElement('link');
    link.rel = 'stylesheet';
    link.href = me.replace(/christmas\.js(\?.*)?$/, 'christmas.css');
    link.setAttribute('data-gb-christmas', '');
    document.head.appendChild(link);
  }
  root.classList.add('gb-xmas-season');   // the Santa hat button is there all season
  var reduce = window.matchMedia ? window.matchMedia('(prefers-reduced-motion: reduce)') : null;
  function calm() { return !!(reduce && reduce.matches); }

  // --- The logo: swap logo.png for logo-christmas.png (and back), wherever it is.
  function swapLogos(on) {
    var imgs = document.getElementsByTagName('img');
    for (var i = 0; i < imgs.length; i++) {
      var src = imgs[i].getAttribute('src') || '';
      if (!LOGO.test(src)) continue;
      var want = on ? src.replace(/logo(-christmas)?\.png/, 'logo-christmas.png') : src.replace(/logo-christmas\.png/, 'logo.png');
      if (want !== src) imgs[i].setAttribute('src', want);
    }
  }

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
    r.innerHTML = '<div class="wrap"><span class="xm-star" aria-hidden="true"></span><b>Merry Christmas from Guts&amp;Bolts!</b>' +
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
    swapLogos(on);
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
  // The site (app/) redraws parts of the page; put the Christmas logo back if a new one shows up.
  if (window.MutationObserver) {
    document.addEventListener('DOMContentLoaded', function () {
      var header = document.querySelector('header');
      if (header) new MutationObserver(function () { if (isOn()) swapLogos(true); }).observe(header, { childList: true, subtree: true });
    });
  }

  window.gbChristmas = { isOn: isOn, available: available, set: set };
})();
