// The Boltworks Club payment page (checkout.html): Stripe's embedded payment form.
// The server makes the Checkout Session (worker/stripe.js); Stripe draws the card form in its
// own frame, so card numbers never touch Guts&Bolts.
// Open it as checkout.html?user=<user number>&item=<what> (items: worker/stripe.js ITEMS, like
// tbc_month or bolts_500). With no item it's the plain monthly Boltworks Club.

const appearance = {
  theme: 'stripe',
  labels: 'auto',
  inputs: 'spaced',
  variables: {
    borderRadius: '10px',
    colorBackground: '#ffffff',
    colorDanger: '#df1b41',
    colorPrimary: '#e11d2a',   // Guts&Bolts red, so the Pay button matches the site
    colorSuccess: '#00c853',
    colorText: '#30313d',
    fontFamily: 'default',
    fontSizeBase: '16px',
    spacingUnit: '4px',
  },
};

const status = document.getElementById('checkout-status');
const say = (text, bad) => { status.textContent = text; status.className = 'co-status' + (bad ? ' error' : ''); };

// The left card says what's being bought: name, what you get, and the price (read from
// /api/stripe/prices, the same prices the Bolts page shows, so it matches what Stripe charges).
const TIERS = { bwc: 'Boltworks Club', tbc: 'Turbo Boltworks Club', obc: 'Overclocked Boltworks Club' };
const TIER_COLOR = { bwc: '#2478e6', tbc: '#f2a900', obc: '#e11d2a' };
const PERKS = {
  bwc: ['Blue club badge next to your name', 'No ads anywhere on the site', '75 Fyxa cloud AI steps a day'],
  tbc: ['Gold club badge next to your name', 'No ads anywhere on the site', '200 Fyxa cloud AI steps a day'],
  obc: ['Red club badge next to your name', 'No ads anywhere on the site', '200 Fyxa cloud AI steps a day', 'Our biggest thank-you'],
};
const $ = (id) => document.getElementById(id);
const money = (p) => p && Number.isInteger(p.amount) ? (p.amount / 100).toLocaleString('en-US', { style: 'currency', currency: (p.currency || 'usd').toUpperCase() }) : '';
// Small pictures for the red card: a stack of Bolts coins, or a hex club badge in the tier's colour.
const COIN_ART = '<svg class="co-art" viewBox="0 0 64 64" aria-hidden="true">' + [0, 1, 2].map((i) =>
  `<g transform="translate(6 ${18 - i * 8})"><ellipse cx="26" cy="34" rx="25" ry="9" fill="#a87400"/><ellipse cx="26" cy="30" rx="25" ry="9" fill="#f2b705" stroke="#a87400" stroke-width="1.5"/><path d="M14 28h24M14 32h24" stroke="#7a5300" stroke-width="2.4" stroke-linecap="round"/></g>`).join('') + '</svg>';
const clubArt = (t) => `<svg class="co-art" viewBox="0 0 64 64" aria-hidden="true"><polygon points="32,3 57,17.5 57,46.5 32,61 7,46.5 7,17.5" fill="${TIER_COLOR[t]}" stroke="#fff" stroke-width="3"/>`
  + Array.from({ length: ({ bwc: 1, tbc: 2, obc: 3 })[t] }, (_, i, n = ({ bwc: 1, tbc: 2, obc: 3 })[t]) => `<path d="M${32 + (i - (n - 1) / 2) * 10 + 3} 20 l-6 24" stroke="#fff" stroke-width="5" stroke-linecap="round"/>`).join('') + '</svg>';
function line(label, value) {
  const d = document.createElement('div'), dt = document.createElement('dt'), dd = document.createElement('dd');
  dt.textContent = label; dd.textContent = value; d.append(dt, dd); $('checkout-lines').append(d);
  $('checkout-lines').hidden = false;
}
function perks(list) {
  const ul = $('checkout-perks');
  for (const p of list) { const li = document.createElement('li'); li.textContent = p; ul.append(li); }
}
async function describe(item) {
  const bolts = /^bolts_(\d+)$/.exec(item), club = /^(bwc|tbc|obc)_(month|year)$/.exec(item);
  const title = $('checkout-title'), what = $('checkout-what'), hero = $('checkout-hero');
  if (bolts) {
    const n = Number(bolts[1]).toLocaleString('en-US');
    document.title = 'Buy Bolts - Guts&Bolts';
    $('checkout-kind').textContent = 'BOLTS PACK';
    title.textContent = 'Buy ' + n + ' Bolts';
    what.textContent = 'Paid once. The Bolts go straight into your wallet.';
    hero.insertAdjacentHTML('beforeend', COIN_ART); hero.classList.add('has-art');
    line('Bolts', n); line('Payment', 'One time');
    perks(['Added to your wallet once the payment goes through', 'Spend them on items and more around Guts&Bolts', 'Paid once, no subscription']);
  } else if (club) {
    document.title = 'Join ' + TIERS[club[1]] + ' - Guts&Bolts';
    $('checkout-kind').textContent = 'BOLTWORKS CLUB MEMBERSHIP';
    title.textContent = 'Join ' + TIERS[club[1]];
    what.textContent = (club[2] === 'year' ? 'Paid once a year' : 'Paid once a month') + ': no ads, a club badge next to your name, and more perks. Cancel any time.';
    hero.insertAdjacentHTML('beforeend', clubArt(club[1])); hero.classList.add('has-art');
    line('Plan', TIERS[club[1]]); line('Renews', club[2] === 'year' ? 'Every year' : 'Every month'); line('Cancel', 'Any time');
    perks(PERKS[club[1]]);
  } else {
    perks(PERKS.bwc);
  }
  // The price, when Stripe has one for this item.
  const items = await fetch('/api/stripe/prices').then((r) => (r.ok ? r.json() : {})).then((j) => j.items || {}).catch(() => ({}));
  const price = money(items[item]);
  if (price) {
    $('checkout-price').textContent = price;
    $('checkout-every').textContent = club ? (club[2] === 'year' ? 'a year' : 'a month') : '';
    $('checkout-total').hidden = false;
  }
}

async function start() {
  const q = new URLSearchParams(location.search);
  const userId = q.get('user') || '';
  const item = q.get('item') || 'bwc_month';
  describe(item).catch(() => {});
  if (typeof window.Stripe !== 'function') { say('Couldn\'t load the payment form. Is something blocking stripe.com?', true); return; }
  const config = await fetch('/api/stripe/config').then((r) => r.json()).catch(() => ({}));
  if (!config.publishableKey) { say('Payments aren\'t set up yet. Check back soon!', true); return; }
  const stripe = window.Stripe(config.publishableKey);

  const clientSecret = fetch('/api/stripe/checkout', {
    method: 'POST',
    headers: { 'content-type': 'application/json' },
    body: JSON.stringify({ userId, item }),
  }).then(async (r) => {
    const j = await r.json().catch(() => ({}));
    if (!r.ok || !j.client_secret) throw new Error(j.error || 'Couldn\'t start the payment.');
    return j.client_secret;
  });
  let serverError = '';
  clientSecret.catch((e) => { serverError = e.message; say(serverError, true); });

  const checkout = stripe.initCheckoutFormSdk({ clientSecret, appearance });
  const form = checkout.createForm({ layout: 'expanded' });
  form.mount('#checkout-form');

  const loadActionsResult = await checkout.loadActions();
  if (loadActionsResult.type === 'success') {
    say('');
    form.on('confirm', async (event) => {
      try {
        await loadActionsResult.actions.confirm({ formConfirmEvent: event });
      } catch (error) {
        console.error('Payment confirmation error:', error);
        say('The payment didn\'t go through. Check your card details and try again.', true);
      }
    });
  } else {
    // Show what the server said (like which setting is missing), not just "it failed".
    document.getElementById('checkout-form').hidden = true;
    say(serverError || 'Couldn\'t load the payment form. Try again in a bit.', true);
  }
}

start().catch((e) => say(String(e && e.message || e), true));
