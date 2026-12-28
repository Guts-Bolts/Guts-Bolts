// The New Year theme ("Auld Lang Shine"), 31 December to 6 January. seasons.js brings this in
// (with newyear.css) only then, so the rest of the year it costs nothing.
//
//   - A gold and red ribbon under the menu. On the 31st it counts down to midnight in the
//     visitor's own time ("3 hours 12 minutes to 2027!"); from midnight on it says Happy New Year.
//   - A few fireworks behind the page on one <canvas> that never catches clicks: fewer on phones,
//     paused while the tab is hidden, a big burst at midnight, and none at all when the device
//     asks for less motion.
//   - A party popper button in the top bar turns it all off (or on) for this browser
//     (localStorage 'gb.newyear'), like the Santa hat does for Christmas.
// Everything is drawn with CSS, SVG and canvas: no pictures.
(function () {
  var KEY = 'gb.newyear';
  var root = document.documentElement;
  var reduce = window.matchMedia ? window.matchMedia('(prefers-reduced-motion: reduce)') : null;
  function calm() { return !!(reduce && reduce.matches); }
  function isOn() { try { return localStorage.getItem(KEY) !== 'off'; } catch (e) { return true; } }
  function save(on) { try { if (on) localStorage.removeItem(KEY); else localStorage.setItem(KEY, 'off'); } catch (e) { /* private window */ } }

  // The year that's starting (or just started), and how long until it does (0 once it has).
  function nextYear(d) { return d.getMonth() === 11 ? d.getFullYear() + 1 : d.getFullYear(); }
  function msLeft(d) { return d.getMonth() === 11 ? Math.max(0, new Date(d.getFullYear() + 1, 0, 1) - d) : 0; }
  function countdown(ms) {
    var mins = Math.ceil(ms / 60000), h = Math.floor(mins / 60), m = mins % 60;
    if (mins <= 1) return Math.max(1, Math.ceil(ms / 1000)) + ' seconds';
    return (h ? h + ' hour' + (h === 1 ? '' : 's') + ' ' : '') + m + ' minute' + (m === 1 ? '' : 's');
  }
  function words(d) {
    var y = nextYear(d), left = msLeft(d);
    if (left > 0) return { big: countdown(left) + ' to ' + y + '!', small: 'Thanks for building and playing with us this year. See you on the other side!' };
    return { big: 'Happy New Year ' + y + ' from Guts&Bolts!', small: 'New year, new games. What will you make first?' };
  }

  function topBar() { return document.querySelector('.topbar') || document.querySelector('.co-top') || document.querySelector('body > header'); }

  // --- The ribbon under the menu.
  var ticker = 0;
  function addRibbon() {
    if (document.getElementById('ny-ribbon')) return;
    var bar = topBar();
    if (!bar) return;
    var after = bar;
    if (bar.parentElement && bar.parentElement.id === 'nav') after = bar.parentElement;
    else if (bar.nextElementSibling && bar.nextElementSibling.tagName === 'NAV') after = bar.nextElementSibling;
    var r = document.createElement('div');
    r.id = 'ny-ribbon';
    r.className = 'ny-ribbon';
    r.innerHTML = '<div class="wrap"><span class="ny-spark" aria-hidden="true"></span><b class="ny-big"></b> <span class="ny-small"></span>' +
      '<span class="ny-spark" aria-hidden="true"></span></div>';
    after.parentNode.insertBefore(r, after.nextSibling);
    tick();
    if (!ticker) ticker = setInterval(tick, 1000);
  }
  var wasLeft = -1;
  function tick() {
    var r = document.getElementById('ny-ribbon');
    if (!r) return;
    var d = new Date(), w = words(d), left = msLeft(d);
    r.querySelector('.ny-big').textContent = w.big;
    r.querySelector('.ny-small').textContent = w.small;
    r.classList.toggle('ny-now', left === 0);
    if (wasLeft > 0 && left === 0 && fw) fw.party();   // midnight, with the page open: a big burst
    wasLeft = left;
  }

  // --- The party popper button in the top bar.
  var POPPER = '<svg viewBox="0 0 32 32" aria-hidden="true"><path class="cone" d="M4 28 L11 9 L23 21 Z"/>' +
    '<path class="band" d="M7.2 19.4 L14.8 26.2 M9.4 13.6 L19.6 23"/>' +
    '<circle class="dot a" cx="21" cy="7" r="2"/><circle class="dot b" cx="27" cy="12" r="1.6"/><circle class="dot c" cx="17" cy="4" r="1.3"/>' +
    '<path class="curl" d="M22 15 C25 13 25 9 28 8"/></svg>';
  function label() { return isOn() ? 'Turn the New Year theme off' : 'Turn the New Year theme on'; }
  function addButton() {
    var wrap = document.querySelector('.topbar .wrap') || document.querySelector('.co-top .wrap') || document.querySelector('body > header .wrap');
    if (!wrap || wrap.querySelector('.ny-toggle')) return;
    var btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'ny-toggle';
    btn.innerHTML = POPPER;
    btn.addEventListener('click', function () { save(!isOn()); dress(); });
    wrap.appendChild(btn);
  }
  function refreshButton() {
    var btn = document.querySelector('.ny-toggle');
    if (!btn) return;
    btn.setAttribute('aria-pressed', isOn() ? 'true' : 'false');
    btn.setAttribute('aria-label', label());
    btn.title = label();
  }

  // --- Fireworks: rockets go up, pop into sparks that fall and fade.
  var fw = null;
  var COLORS = ['#ffcf4a', '#ff3b30', '#ffffff', '#ffd98a', '#ff7a59'];
  function startFireworks() {
    if (fw || calm() || !document.body) return;
    var c = document.createElement('canvas');
    c.className = 'ny-fireworks';
    c.setAttribute('aria-hidden', 'true');
    document.body.appendChild(c);
    var ctx = c.getContext('2d');
    if (!ctx) { c.remove(); return; }
    var w = 0, h = 0, raf = 0, last = 0, wait = 0.6, rockets = [], sparks = [];
    function size() {
      var dpr = Math.min(window.devicePixelRatio || 1, 1.5);
      w = window.innerWidth; h = window.innerHeight;
      c.width = Math.round(w * dpr); c.height = Math.round(h * dpr);
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    }
    function launch() {
      rockets.push({ x: w * (0.1 + Math.random() * 0.8), y: h + 4, vy: -(h * 0.55 + Math.random() * h * 0.35), top: h * (0.12 + Math.random() * 0.35),
        color: COLORS[Math.floor(Math.random() * COLORS.length)] });
    }
    function pop(r) {
      var n = w < 600 ? 26 : 42;
      for (var i = 0; i < n; i++) {
        var a = (i / n) * 6.2832 + Math.random() * 0.2, sp = 50 + Math.random() * 90;
        sparks.push({ x: r.x, y: r.y, vx: Math.cos(a) * sp, vy: Math.sin(a) * sp, life: 1.1 + Math.random() * 0.7, age: 0, color: r.color });
      }
    }
    function frame(t) {
      raf = requestAnimationFrame(frame);
      var dt = last ? Math.min((t - last) / 1000, 0.05) : 0.016;
      last = t;
      wait -= dt;
      if (wait <= 0) { launch(); wait = (w < 600 ? 2.6 : 1.6) + Math.random() * 1.4; }
      ctx.clearRect(0, 0, w, h);
      for (var i = rockets.length - 1; i >= 0; i--) {
        var r = rockets[i];
        r.y += r.vy * dt; r.vy *= 0.985;
        ctx.globalAlpha = 0.9; ctx.fillStyle = r.color;
        ctx.fillRect(r.x - 1, r.y, 2, 6);
        if (r.y <= r.top || r.vy > -40) { pop(r); rockets.splice(i, 1); }
      }
      for (var j = sparks.length - 1; j >= 0; j--) {
        var s = sparks[j];
        s.age += dt;
        if (s.age >= s.life) { sparks.splice(j, 1); continue; }
        s.vy += 60 * dt; s.vx *= 0.98; s.vy *= 0.98;
        s.x += s.vx * dt; s.y += s.vy * dt;
        ctx.globalAlpha = Math.max(0, 1 - s.age / s.life);
        ctx.fillStyle = s.color;
        ctx.beginPath(); ctx.arc(s.x, s.y, 1.8, 0, 6.2832); ctx.fill();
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
    fw = {
      party: function () { for (var k = 0; k < 8; k++) setTimeout(launch, k * 220); },
      stop: function () {
        cancelAnimationFrame(raf);
        window.removeEventListener('resize', size);
        document.removeEventListener('visibilitychange', vis);
        c.remove(); fw = null;
      },
    };
  }
  function stopFireworks() { if (fw) fw.stop(); }

  function dress() {
    var on = isOn();
    root.classList.toggle('gb-ny', on);
    if (on) { addRibbon(); startFireworks(); }
    else {
      stopFireworks();
      var r = document.getElementById('ny-ribbon');
      if (r) r.remove();
      clearInterval(ticker); ticker = 0;
    }
    addButton();
    refreshButton();
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', dress); else dress();
  if (reduce) {
    var onMotion = function () { if (calm()) stopFireworks(); else if (isOn()) startFireworks(); };
    if (reduce.addEventListener) reduce.addEventListener('change', onMotion); else if (reduce.addListener) reduce.addListener(onMotion);
  }
  // (for the tests in worker/test/new-year-theme.test.mjs)
  window.gbNewYear = { isOn: isOn, words: words, nextYear: nextYear, msLeft: msLeft };
})();
