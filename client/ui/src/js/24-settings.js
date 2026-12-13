/* ---- SETTINGS: account, Web API key, the network switch ---------------- */

/* The tab re-renders on this key: the login and the network setting,
   not the whole state. */
const settingsKey = computed(() => {
  const s = S.state.value;
  if (!s) return '';
  const li = s.login || {}, lan = s.lan || {}, notice = s.notice || {};
  const dc = s.discord || {}, diag = s.diag || {}, hc = s.hardcore || {};
  return [li.ok, li.user, li.webapi, lan.on, lan.url, notice.on, dc.available, dc.on, diag.test, diag.dir,
          hc.available, hc.on, hc.active, hc.why].join('|');
});

function Msg({ text, good }) {
  return text ? html`<div class=${'msg ' + (good ? 'ok' : 'warn')}>${text}</div>` : null;
}

/* One setting: a title, a toggle when it has one, the body under them. */
function Pane({ title, on, busy, onToggle, wide, children }) {
  return html`<div class=${'pane' + (wide ? ' wide' : '') + (on ? ' on' : '') + (busy ? ' busy' : '')}>
    <div class="head">
      <span class="k">${title}</span>
      ${onToggle && html`<span class="tog" role="switch" aria-checked=${!!on} onClick=${onToggle} />`}
    </div>
    ${children}
  </div>`;
}

function AccountBlock({ li }) {
  const [msg, setMsg] = useState(['', true]);
  const [busy, setBusy] = useState(false);

  const signIn = async e => {
    e.preventDefault();
    const form = e.target;
    setBusy(true); setMsg([t('signing in...'), true]);
    try {
      const r = await postForm('/login', { user: form.user.value.trim(), password: form.password.value });
      if (r.ok) { setMsg(['', true]); await refreshState(); }
      else setMsg([r.error || t('failed'), false]);
    } catch (err) { setMsg([t('could not reach the client'), false]); }
    setBusy(false);
  };
  const signOut = async () => {
    try { await postForm('/logout', {}); } catch (err) { /* gone already */ }
    try { await refreshState(); } catch (err) { /* the poll catches up */ }
  };

  return html`<${Pane} title=${t('RETROACHIEVEMENTS ACCOUNT')}>
    ${li.ok
      ? html`<div class="who">${li.user}</div>
          <div class="note">${t('unlocks from the console are credited to this account')}</div>
          <${Btn} onClick=${signOut}>${t('SIGN OUT')}<//>`
      : html`<div class="note">${t('the account your unlocks are credited to; only a login token is stored')}</div>
          <form onSubmit=${signIn}>
            <label>${t('username')}</label><input class="f" name="user" autocomplete="username" />
            <label>${t('password')}</label><input class="f" name="password" type="password" autocomplete="current-password" />
            <${Btn} type="submit" primary disabled=${busy}>${t('SIGN IN')}<//>
          </form>`}
    <${Msg} text=${msg[0]} good=${msg[1]} />
  <//>`;
}

function KeyBlock({ li }) {
  const [msg, setMsg] = useState(['', true]);
  const [busy, setBusy] = useState(false);

  const save = async e => {
    e.preventDefault();
    const form = e.target;
    setBusy(true); setMsg([t('saving...'), true]);
    try {
      const r = await postForm('/apikey', { key: form.key.value.trim() });
      if (r.ok) {
        form.key.value = '';
        S.library.value = null;
        loadProfile();
        await refreshState();
        setMsg([t('saved'), true]);
      } else setMsg([r.error || t('failed'), false]);
    } catch (err) { setMsg([t('could not reach the client'), false]); }
    setBusy(false);
  };

  return html`<${Pane} title=${t('WEB API KEY')}>
    <div class="note">${tv('a read-only key that fills the library, leaderboards and profile. Get it at {link}, section "Keys", and paste it here.',
      { link: html`<a href="https://retroachievements.org/settings" target="_blank" rel="noopener">retroachievements.org/settings</a>` })}</div>
    <form onSubmit=${save}>
      <label>${t('key')} ${li.webapi && html`<span class="ok">${t('(saved, paste to replace)')}</span>`}</label>
      <input class="f" name="key" autocomplete="off" />
      <${Btn} type="submit" primary disabled=${busy}>${t('SAVE KEY')}<//>
    </form>
    <${Msg} text=${msg[0]} good=${msg[1]} />
  <//>`;
}

/* The folder of disc images the console starts games from. */
function GamesBlock() {
  const [msg, setMsg] = useState(['', true]);
  const [busy, setBusy] = useState(false);
  useEffect(() => { if (!S.local.value) loadLocal(); }, []);
  const l = S.local.value || {};

  const save = async e => {
    e.preventDefault();
    setBusy(true); setMsg([t('saving...'), true]);
    try {
      const r = await postForm('/games/dir', { dir: e.target.dir.value.trim() });
      setMsg(r.ok ? [t('saved, scanning the folder'), true] : [r.error || t('failed'), false]);
    } catch (err) { setMsg([t('could not reach the client'), false]); }
    setBusy(false);
    loadLocal();
  };
  const rescan = async () => {
    try { await postForm('/games/rescan', {}); } catch (err) { /* the poll shows it */ }
    loadLocal();
  };

  return html`<${Pane} title=${t('GAMES ON THIS PC')}>
    <div class="note">${t('A folder of PS2 disc images (.iso). The console starts them over the network cable; LIBRARY, ON THIS PC lists them.')}</div>
    <form onSubmit=${save}>
      <label>${t('folder')}</label>
      <input class="f" name="dir" key=${l.dir || ''} defaultValue=${l.dir || ''} placeholder="D:\\PS2" autocomplete="off" />
      <${Btn} type="submit" primary disabled=${busy}>${t('SAVE FOLDER')}<//>
      ${l.dir && html`<${Btn} onClick=${rescan} disabled=${busy || l.scanning}>${t('SCAN AGAIN')}<//>`}
    </form>
    ${l.note && html`<div class="note">${l.scanning ? t('scanning...') : l.note}</div>`}
    <${Msg} text=${msg[0]} good=${msg[1]} />
  <//>`;
}

function LanBlock({ lan }) {
  const [msg, setMsg] = useState(['', true]);
  const [busy, setBusy] = useState(false);

  const flip = async () => {
    setBusy(true); setMsg([t(lan.on ? 'closing...' : 'opening...'), true]);
    try {
      const r = await postForm('/lan', { on: lan.on ? '0' : '1' });
      if (!r.ok) { setMsg([r.error || t('failed'), false]); setBusy(false); return; }
      /* The listener reopens on the next request. */
      await new Promise(res => setTimeout(res, 700));
      await refreshState();
      setMsg(['', true]);
    } catch (err) { setMsg([t('could not reach the client'), false]); }
    setBusy(false);
  };

  return html`<${Pane} title=${t('OTHER DEVICES')} on=${!!lan.on} busy=${busy} onToggle=${flip}>
    <div class="note">${t('Opens this page to devices on your network.')}</div>
    ${lan.on && html`<div class="who">${lan.url
      ? html`<a href=${lan.url}>${lan.url}</a>` : t('(no network address found yet)')}</div>`}
    <${Msg} text=${msg[0]} good=${msg[1]} />
  <//>`;
}

function NoticeBlock({ notice }) {
  const [msg, setMsg] = useState(['', true]);
  const [busy, setBusy] = useState(false);

  const flip = async () => {
    setBusy(true); setMsg(['', true]);
    try {
      const r = await postForm('/notice', { on: notice.on ? '0' : '1' });
      if (!r.ok) { setMsg([r.error || t('failed'), false]); setBusy(false); return; }
      await refreshState();
    } catch (err) { setMsg([t('could not reach the client'), false]); }
    setBusy(false);
  };

  return html`<${Pane} title=${t('UNLOCK ON THE TV')} on=${!!notice.on} busy=${busy} onToggle=${flip}>
    <div class="note">${t('Shows unlocks on the TV.')}</div>
    <${Msg} text=${msg[0]} good=${msg[1]} />
  <//>`;
}

function HardcoreBlock({ hc }) {
  const [msg, setMsg] = useState(['', true]);
  const [busy, setBusy] = useState(false);

  const flip = async () => {
    setBusy(true); setMsg(['', true]);
    try {
      const r = await postForm('/hardcore', { on: hc.on ? '0' : '1' });
      if (!r.ok) { setMsg([r.error || t('failed'), false]); setBusy(false); return; }
      await refreshState();
    } catch (err) { setMsg([t('could not reach the client'), false]); }
    setBusy(false);
  };

  return html`<${Pane} title="HARDCORE" on=${!!hc.on} busy=${busy} onToggle=${flip}>
    <div class="note">${t('Turns hardcore mode on and off.')}</div>
    ${hc.on && hc.why === 'mods' && html`<div class="msg warn">${t('Off for this game: it runs with patches. Check the game again.')}</div>`}
    <${Msg} text=${msg[0]} good=${msg[1]} />
  <//>`;
}

function DiscordBlock({ discord }) {
  const [msg, setMsg] = useState(['', true]);
  const [busy, setBusy] = useState(false);

  const flip = async () => {
    setBusy(true); setMsg(['', true]);
    try {
      const r = await postForm('/discord', { on: discord.on ? '0' : '1' });
      if (!r.ok) { setMsg([r.error || t('failed'), false]); setBusy(false); return; }
      await refreshState();
    } catch (err) { setMsg([t('could not reach the client'), false]); }
    setBusy(false);
  };

  return html`<${Pane} title="DISCORD" on=${!!discord.on} busy=${busy} onToggle=${flip}>
    <div class="note">${t('Shows your game in Discord.')}</div>
    <${Msg} text=${msg[0]} good=${msg[1]} />
  <//>`;
}

/* Test mode and the report of the last minute, for looking into an
   achievement that fired when it should not have, or did not fire. */
function DiagBlock({ diag }) {
  const [msg, setMsg] = useState(['', true]);
  const [busy, setBusy] = useState(false);

  const flip = async () => {
    setBusy(true); setMsg(['', true]);
    try {
      const r = await postForm('/diag', { on: diag.test ? '0' : '1' });
      if (!r.ok) { setMsg([r.error || t('failed'), false]); setBusy(false); return; }
      /* The client switches on its next turn, within a second. */
      await new Promise(done => setTimeout(done, 1200));
      await refreshState();
    } catch (err) { setMsg([t('could not reach the client'), false]); }
    setBusy(false);
  };

  const save = async () => {
    setBusy(true); setMsg(['', true]);
    try {
      const r = await postForm('/diag/save', {});
      setMsg(r.ok ? [t('saved: {path}', { path: r.path }), true] : [t(r.error || 'failed'), false]);
    } catch (err) { setMsg([t('could not reach the client'), false]); }
    setBusy(false);
  };

  return html`<${Pane} title=${t('TEST MODE')} on=${!!diag.test} busy=${busy} onToggle=${flip}>
    <div class="note">${t('Writes unlocks to a file, not to RetroAchievements.')}</div>
    <${Btn} onClick=${save} disabled=${busy}>${t('SAVE THE LAST MINUTE')}<//>
    <div class="note">${t('an achievement did not unlock, or unlocked by itself? Save the last minute right after it happens and attach the file to your report.')}</div>
    ${diag.dir && html`<div class="note">${t('files go to {dir}', { dir: diag.dir })}</div>`}
    <${Msg} text=${msg[0]} good=${msg[1]} />
  <//>`;
}


/* ABOUT: the version this client runs, the newest release on GitHub,
   and where to go with a problem. The release list includes
   prereleases, which /releases/latest leaves out. */
const REPO = 'https://github.com/hacan359/xerabora';
const latestRelease = signal(null);
let latestAsked = false;

function askLatest() {
  if (latestAsked) return;
  latestAsked = true;
  fetch('https://api.github.com/repos/hacan359/xerabora/releases?per_page=1')
    .then(r => r.json())
    .then(list => { if (Array.isArray(list) && list[0]) latestRelease.value = list[0]; })
    .catch(() => { latestAsked = false; });
}

function AboutBlock() {
  askLatest();
  const v = S.version.value;
  const rel = latestRelease.value;
  const newer = rel && v && rel.tag_name !== 'v' + v;

  return html`<${Pane} title=${t('ABOUT')} wide>
    <div class="who">xeRAbora ${v ? 'v' + v : ''}</div>
    ${rel && html`<div class="note">${newer
      ? tv('{tag} is out: {link}', { tag: rel.tag_name, link: html`<a class="ok" href=${rel.html_url} target="_blank" rel="noopener">${t('download')}</a>` })
      : t('this is the latest release')}</div>`}
    <div class="note">${t('something does not work? Read the guide first, then open an issue with the debug build\'s logs.')}</div>
    <div class="links">
      <a href=${REPO + '/blob/main/docs/TROUBLESHOOTING.md'} target="_blank" rel="noopener">${t('BEFORE YOU REPORT')}</a>
      <a href=${REPO + '/issues'} target="_blank" rel="noopener">${t('ISSUES')}</a>
      <a href="https://discord.gg/JZVNPF7cS2" target="_blank" rel="noopener">DISCORD</a>
      <a href=${REPO + '/releases'} target="_blank" rel="noopener">${t('RELEASES')}</a>
      <a href="https://hacan359.github.io/xerabora/" target="_blank" rel="noopener">${t('PROJECT PAGE')}</a>
    </div>
    <div class="note">${t('Built on Open PS2 Loader, rcheevos and ps2sdk. The Android app by MrRexD. The PC client is MIT; the OPL fork keeps OPL\'s AFL 3.0.')}</div>
  <//>`;
}

/* The look of the page, per browser like the language. */
function ThemeBlock() {
  return html`<${Pane} title=${t('THEME')}>
    <div class="subsets">
      ${THEMES.map(([k, label]) => html`<${Chip} key=${k} on=${S.theme.value === k} onClick=${() => setPref('theme', k)}>${t(label)}<//>`)}
    </div>
    <div class="note">${t('kept in this browser, like the language')}</div>
  <//>`;
}

function SettingsTab() {
  settingsKey.value;
  const s = S.state.peek();
  const li = (s && s.login) || { ok: false, user: '', webapi: false };
  const lan = (s && s.lan) || { on: false, url: '' };
  const notice = (s && s.notice) || { on: true };
  const discord = (s && s.discord) || { available: false, on: false };
  const hc = (s && s.hardcore) || { available: false, on: false, active: false, why: '' };
  const diag = (s && s.diag) || { test: false, dir: '' };

  if (REMOTE) {
    return html`<div class="tab"><div class="set">
      <${Pane} title=${t('OTHER DEVICES')} wide>
        <div>${tv('this page is open from {host}', { host: html`<span class="ok">${location.host}</span>` })}</div>
        <div class="note">${t('account, Web API key, the network switch and QUIT are changed on the PC that runs xerabora; from here you watch.')}</div>
        ${li.ok && html`<div class="note">${tv('signed in as {user}', { user: html`<span class="ok">${li.user}</span>` })}</div>`}
      <//>
      <${ThemeBlock} />
      <${AboutBlock} />
    </div></div>`;
  }

  return html`<div class="tab"><div class="set">
    <${AccountBlock} li=${li} />
    <${KeyBlock} li=${li} />
    <${GamesBlock} />
    ${hc.available && html`<${HardcoreBlock} hc=${hc} />`}
    <${NoticeBlock} notice=${notice} />
    <${LanBlock} lan=${lan} />
    ${discord.available && html`<${DiscordBlock} discord=${discord} />`}
    <${DiagBlock} diag=${diag} />
    <${ThemeBlock} />
    <${AboutBlock} />
  </div></div>`;
}
