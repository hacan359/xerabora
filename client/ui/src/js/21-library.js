/* ---- LIBRARY: every game the account touched, from the Web API --------- */

/* HighestAwardKind: mastered and completed are the hardcore and softcore
   full clears; beaten comes in the same two flavours. */
function awardBadge(g) {
  const a = g.award || '';
  if (a === 'mastered') return html`<span class="award gold">${t('MASTERED')}</span>`;
  if (a === 'completed') return html`<span class="award green">${t('COMPLETED · SC')}</span>`;
  if (a === 'beaten-hardcore') return html`<span class="award blue">${t('BEATEN')}</span>`;
  if (a === 'beaten-softcore') return html`<span class="award blue">${t('BEATEN · SC')}</span>`;
  return null;
}

/* START on a card: the click stays on the button, not on the card. */
/* Why an image cannot start now; '' when the console takes a launch. */
function startBlock() {
  const l = S.local.value;
  if (l && l.waiting) return t('starting...');
  return l && l.ready ? '' : t('The console is not in the OPL menu');
}

/* The start button of an image: across the foot of a card, or beside
   the links on the game page. Grey while the console is not in the OPL
   menu. */
function StartBtn({ rel, row }) {
  const why = startBlock();
  return html`<button class=${'play ' + (row ? 'row' : 'wide')} disabled=${!!why}
    title=${why || t('START FROM THIS PC')}
    onClick=${e => { e.stopPropagation(); if (!why) launchLocal(rel); }}>
    <svg viewBox="0 0 16 16" aria-hidden="true"><path d="M4 2.5v11a.6.6 0 0 0 .92.5l8.6-5.5a.6.6 0 0 0 0-1L4.92 2a.6.6 0 0 0-.92.5z" /></svg>
    <span>${row ? t('START') : t('START FROM THIS PC')}</span></button>`;
}

/* The image of a game in the games folder, by RetroAchievements id. */
function localFor(id) {
  const l = S.local.value;
  if (!id || !l || !l.games) return null;
  return l.games.find(x => x.id === id) || null;
}

/* A card: the award sits in the corner of the art, the console always
   shows in the foot, two bars for softcore and hardcore. */
function GameCard({ g }) {
  const here = localFor(g.id);
  const art = g.icon ? MEDIA + g.icon : '';
  const award = awardBadge(g);
  return html`<div class="card" onClick=${() => openGame(g.id)}>
    <div class="art">
      ${art && html`<div class="blur" style=${{ backgroundImage: 'url(' + art + ')' }} />`}
      ${art && html`<img src=${art} loading="lazy" alt="" onError=${e => e.target.remove()} />`}
      ${award && html`<span class="corner">${award}</span>`}
    </div>
    <div class="meta">
      <div class="name">${g.title}</div>
      <${Bars} awarded=${g.awarded} hardcore=${g.hardcore} total=${g.total} thin />
      <div class="foot">
        <span>${g.awarded} / ${g.total}${g.hardcore > 0
          ? html` <span class="gold">${t('({n} hc)', { n: g.hardcore })}</span>` : ''}</span>
        <span class="right mute">${g.console}</span>
      </div>
      ${here && html`<${StartBtn} rel=${here.rel} row />`}
    </div>
  </div>`;
}

/* An image of the games folder: the RetroAchievements art and title when
   the hash is found, else the file name. */
function LocalCard({ g }) {
  const art = g.icon || '';
  const name = g.title || g.rel.split('/').pop().replace(/\.iso$/i, '');
  return html`<div class="card" onClick=${() => { if (g.id) openGame(g.id); }}>
    <div class="art">
      ${art && html`<div class="blur" style=${{ backgroundImage: 'url(' + art + ')' }} />`}
      ${art && html`<img src=${art} loading="lazy" alt="" onError=${e => e.target.remove()} />`}
    </div>
    <div class="meta">
      <div class="name">${name}</div>
      <div class="foot">
        <span>${g.serial}</span>
        <span class="right mute">${g.id ? (g.layers > 1 ? 'DVD9' : g.dvd ? 'DVD' : 'CD')
          : t('not on RetroAchievements')}</span>
      </div>
      <${StartBtn} rel=${g.rel} row />
    </div>
  </div>`;
}

/* ON THIS PC: the games folder, the scan, and the console's answer. */
function LocalGames() {
  const l = S.local.value;
  if (!l) return html`<${Empty}>${t('loading...')}<//>`;
  if (l.error) return html`<${Empty}>${t('could not reach the client')}<//>`;
  if (!l.dir) return html`<${Empty}>${t('no games folder yet: set it in SETTINGS')}<//>`;
  const known = l.games.filter(g => g.id), other = l.games.filter(g => !g.id);
  const msg = S.launchMsg.value || l.answer;
  return html`<div>
    <div class="note">${l.scanning ? t('scanning {dir}...', { dir: l.dir }) : l.dir}
      ${l.note && !l.scanning ? ' · ' + l.note : ''}</div>
    ${msg && html`<div class="msg ok">${msg}</div>`}
    <div class="grid">${known.map(g => html`<${LocalCard} key=${g.rel} g=${g} />`)}</div>
    ${other.length > 0 && html`<h3 class="sub">${t('NOT ON RETROACHIEVEMENTS')}</h3>
      <div class="grid">${other.map(g => html`<${LocalCard} key=${g.rel} g=${g} />`)}</div>`}
    ${!l.games.length && !l.scanning && html`<${Empty}>${t('no disc images in this folder')}<//>`}
  </div>`;
}

const LIB_FILTERS = [['all', 'ALL {n}'], ['new', 'NOT STARTED'], ['progress', 'IN PROGRESS'],
                     ['beaten', 'BEATEN'], ['mastered', 'MASTERED']];

function LibraryTab() {
  useEffect(() => { loadLibrary(); loadLocal(); }, []);
  const library = S.library.value;
  const filter = S.libFilter.value;
  const local = S.local.value;
  const nLocal = local && local.games ? local.games.length : 0;
  const pcChip = html`<${Chip} on=${filter === 'pc'} onClick=${() => { S.libFilter.value = 'pc'; loadLocal(); }}>
    ${t('ON THIS PC {n}', { n: nLocal })}<//>`;

  if (filter === 'pc' || !library || library.error) {
    return html`<div class="tab">
      <div class="filters">
        ${library && !library.error && html`<${Chip} on=${false} onClick=${() => { S.libFilter.value = 'all'; }}>
          ${t('ALL {n}', { n: library.length })}<//>`}
        ${pcChip}
      </div>
      ${filter === 'pc' ? html`<${LocalGames} />`
        : !library ? html`<${Empty}>${t('loading your library...')}<//>`
        : html`<${Empty}>${t('could not reach the client')}<//>`}
    </div>`;
  }

  const consoles = S.libConsoles.value;
  const open = S.libConsolesOpen.value;

  const isMastered = g => g.mastered || (g.total > 0 && g.awarded >= g.total);
  const shown = library.filter(g => {
    const ok =
      filter === 'all' ? true :
      filter === 'new' ? g.awarded === 0 :
      filter === 'progress' ? g.awarded > 0 && g.awarded < g.total && !(g.award || '').startsWith('beaten') :
      filter === 'beaten' ? (g.award || '').startsWith('beaten') :
      isMastered(g);
    return ok && (consoles.size === 0 || consoles.has(g.console));
  });

  /* Console chips: several can be on; an empty set means all. */
  const perConsole = {};
  for (const g of library) perConsole[g.console] = (perConsole[g.console] || 0) + 1;
  const names = Object.keys(perConsole).sort();
  const conLabel = consoles.size === 0 ? t('ALL CONSOLES')
    : t(consoles.size > 1 ? '{n} CONSOLES' : '{n} CONSOLE', { n: consoles.size });
  const toggleConsole = c => {
    const next = new Set(consoles);
    next.has(c) ? next.delete(c) : next.add(c);
    S.libConsoles.value = next;
  };

  return html`<div class="tab">
    <div class="filters">
      ${LIB_FILTERS.map(([k, label]) => html`<${Chip} key=${k} on=${filter === k}
        onClick=${() => { S.libFilter.value = k; }}>${t(label, { n: library.length })}<//>`)}
      ${pcChip}
      <${Chip} on=${consoles.size > 0} onClick=${() => { S.libConsolesOpen.value = !open; }}>
        ${conLabel} ${open ? '▴' : '▾'}<//>
    </div>
    ${open && html`<div class="filters">
      ${names.map(c => html`<${Chip} key=${c} on=${consoles.has(c)} n=${perConsole[c]}
        onClick=${() => toggleConsole(c)}>${c.toUpperCase()}<//>`)}
    </div>`}
    <div class="grid">${shown.map(g => html`<${GameCard} key=${g.id} g=${g} />`)}</div>
    ${!shown.length && html`<${Empty}>${t('nothing matches these filters')}<//>`}
  </div>`;
}
