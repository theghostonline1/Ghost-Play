// The player engine as the screens see it. On the console the interface runs inside Ghost Play's
// player, which hands it globalThis.__ghost: drives and folders are the console's own, and playback
// goes to the engine (decoded on the hardware, drawn under this interface); the player store is fed
// by reading the engine's state. In the desktop preview there is no engine: everything here is a
// demo (the catalogue, the files, the accounts, every number), and the top bar says so. The library
// and the online sources arrive with the engine's later phases; until then the console shows only
// what it really has.
import {useSyncExternalStore} from 'react';
import {CAST, DIRECTOR, MOVIES, SHOWS, SIGN_IN, SOURCES, TREE} from './demo.js';
import {EQ_PRESETS, prefs, savePrefs} from '../settings.js';
import * as L from './local.js';
import * as A from './addons.js';
import * as O from './online.js';
import * as Src from './sources.js';
import {job} from './native.js';

const native = globalThis.__ghost || null;
export const DEMO = !native;
const call = (name, args = {}) => JSON.parse(native.call(name, JSON.stringify(args)));

const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
const TITLES = [...MOVIES, ...SHOWS];
const byId = new Map(TITLES.map(title => [title.id, title]));

// --- library state (the engine keeps this on the console) -------------------------------------

const progress = new Map([
  ['sintel', {videoId: null, position: 372, duration: 888, updatedAt: 3}],
  ['caminandes', {videoId: 'caminandes:1:2', position: 40, duration: 146, updatedAt: 2}],
  ['tears-of-steel', {videoId: null, position: 180, duration: 734, updatedAt: 1}],
]);
const saved = new Set(['sintel', 'tears-of-steel', 'caminandes', 'spring']);
const watched = new Set(['big-buck-bunny', 'caminandes:1:1']);
let recent = ['tears', 'llama'];

const item = title => ({id: title.id, type: title.type, name: title.name, tone: title.tone, year: title.year,
  q: title.q, poster: null, background: null});

export function normalizeMeta(title) {
  const videos = (title.videos || []).map(video => ({...video, thumbnail: null, released: null}));
  return {...item(title), description: title.description, runtime: title.runtime, genres: title.genres,
    releaseInfo: String(title.year), videos, seasons: [...new Set(videos.map(video => video.season))],
    cast: CAST[title.id] || [], director: DIRECTOR[title.id] || '', logo: null};
}

const enriched = new Map();  // local id -> details with the catalogue's artwork and story

export function cachedMeta(type, id) {
  if (/^tt\d+/.test(id)) return A.cachedOnlineMeta(id);
  if (enriched.has(id)) return enriched.get(id);
  if (native) return L.meta(id);
  const title = byId.get(id);
  return title ? normalizeMeta(title) : null;
}

export async function loadMeta(type, id) {
  if (/^tt\d+/.test(id)) {
    const online = await A.meta(type, id);
    if (!online) throw new Error('No details for this title');
    return online;
  }
  if (!native) await wait(120);
  const meta = cachedMeta(type, id);
  if (!meta) throw new Error('No details for this title');
  if (!native || enriched.has(id)) return meta;
  const full = await O.enrich(meta).catch(() => meta);
  enriched.set(id, full);
  return full;
}

export const hasAired = () => true;

const progressOf = id => (native ? L.progressOf(id) : progress.get(id));

export async function loadTitleState(meta) {
  if (native) {
    const p = L.progressOf(meta.id);
    const keys = new Set();
    if (L.isWatched(meta.id)) keys.add('title');
    for (const video of meta.videos || []) if (L.isWatched(video.id)) keys.add(`${video.season}:${video.episode}`);
    return {resume: p && !p.videoId ? {positionMs: p.position * 1000, durationMs: p.duration * 1000} : null,
      saved: L.isSaved(meta.id), watchedKeys: keys};
  }
  const p = progress.get(meta.id);
  const keys = new Set();
  if (watched.has(meta.id)) keys.add('title');
  for (const video of meta.videos || []) if (watched.has(video.id)) keys.add(`${video.season}:${video.episode}`);
  return {resume: p && !p.videoId ? {positionMs: p.position * 1000, durationMs: p.duration * 1000} : null,
    saved: saved.has(meta.id), watchedKeys: keys};
}

export function episodeProgress(meta) {
  const map = new Map();
  const p = progressOf(meta.id);
  if (p?.videoId) map.set(p.videoId, {fraction: p.position / p.duration, positionMs: p.position * 1000, durationMs: p.duration * 1000});
  return map;
}

export function nextEpisode(meta, state) {
  const episodes = meta.videos.filter(video => video.season > 0);
  if (!episodes.length) return meta.videos[0] || null;
  const p = progressOf(meta.id);
  if (p?.videoId) return episodes.find(video => video.id === p.videoId) || episodes[0];
  let last = -1;
  episodes.forEach((video, index) => { if (state?.watchedKeys?.has(`${video.season}:${video.episode}`)) last = index; });
  return episodes[Math.min(last + 1, episodes.length - 1)];
}

export function isInProgress(resume) {
  return Boolean(resume && resume.durationMs && resume.positionMs / resume.durationMs > 0.02
    && resume.positionMs / resume.durationMs < 0.95);
}

export async function toggleLibrary(meta) {
  if (native) return L.toggleSaved(meta.id);
  if (saved.has(meta.id)) saved.delete(meta.id); else saved.add(meta.id);
  return saved.has(meta.id);
}

export async function setWatched(id, on) {
  if (native) { L.setWatched(id, on); return; }
  if (on) watched.add(id); else watched.delete(id);
}

export const isSaved = id => (native ? L.isSaved(id) : saved.has(id));
export const isWatched = id => (native ? L.isWatched(id) : watched.has(id));

export async function loadContinueWatching() {
  if (native) return L.continueWatching();
  return [...progress.entries()]
    .sort((a, b) => b[1].updatedAt - a[1].updatedAt)
    .map(([id, p]) => {
      const title = byId.get(id);
      const video = p.videoId ? title.videos.find(entry => entry.id === p.videoId) : null;
      return {...item(title), videoId: p.videoId, season: video?.season ?? null, episode: video?.episode ?? null,
        episodeTitle: video?.title || '', positionMs: p.position * 1000, durationMs: p.duration * 1000,
        fraction: p.position / p.duration};
    });
}

export async function removeFromContinueWatching(entry) {
  if (native) { L.removeProgress(entry.id); return; }
  progress.delete(entry.id);
}

/** Rows the network adds to Home (servers, watchlist, catalogues), loaded after the console's own. */
export const loadOnlineRows = () => O.homeRows().catch(() => []);

export async function loadHomeRows() {
  if (native) return L.homeRows();
  await wait(150);
  const all = TITLES.map(item);
  return [
    {key: 'recent', title: 'Recently added', source: 'USB 1', items: [...all].reverse()},
    {key: 'movies', title: 'Movies', source: '', items: MOVIES.map(item)},
    {key: 'hdr', title: '4K HDR', source: '', items: TITLES.filter(t => t.q.hdr).map(item)},
    {key: 'shows', title: 'Shows', source: '', items: SHOWS.map(item)},
    {key: 'debrid', title: 'Real-Debrid', source: 'Cloud', items: MOVIES.slice(0, 5).map(item)},
  ];
}

/** Everything playable: on the console the scanned library, in the demo its catalogue. */
export async function loadLibrary() {
  if (native) return L.allTitles();
  await wait(80);
  return TITLES.map(title => ({...item(title), saved: saved.has(title.id)}));
}

export async function loadAll() {
  if (native) return L.allTitles();
  return TITLES.map(item);
}

/** On the console: whether the drives are being scanned now, and a fresh scan on request. */
export const libraryScanning = () => (native ? L.scanning() : false);
export const rescanLibrary = () => { if (native) L.rescan(); };

// --- search ---------------------------------------------------------------------------------

export async function search(query, {onRow} = {}) {
  if (native) {
    const local = L.search(query);
    onRow?.(local);
    const rows = [...local, ...await O.searchRows(query).catch(() => [])];
    onRow?.(rows);
    return rows;
  }
  await wait(250);
  const q = query.toLowerCase();
  const titles = TITLES.filter(title => title.name.toLowerCase().includes(q)).map(item);
  const files = [];
  for (const [path, entries] of Object.entries(TREE)) {
    for (const entry of entries) {
      if (entry.type !== 'dir' && entry.name.toLowerCase().replace(/\./g, ' ').includes(q)) files.push({...entry, path});
    }
  }
  const rows = [];
  if (titles.length) rows.push({key: 'titles', title: 'Titles', source: '', items: titles});
  if (files.length) rows.push({key: 'files', title: 'Files', source: 'USB 1', items: files.map(entry => ({
    id: `file:${entry.path}/${entry.name}`, type: 'file', name: entry.name, tone: 6, file: entry}))});
  onRow?.(rows);
  return rows;
}

export const recentSearches = () => recent;
export function rememberSearch(text) { recent = [text, ...recent.filter(entry => entry !== text)].slice(0, 8); }
export function clearRecentSearches() { recent = []; }

// --- sources ------------------------------------------------------------------------------

export async function loadSources() {
  if (native) return Src.groups(call('sources.list'));
  await wait(60);
  return Src.groups(SOURCES[0].items);
}

export async function browse(source, path = '/') {
  if (source.provider) return {path, entries: await Src.list(source, path)};
  if (native) {
    const full = path === '/' ? source.path : `${source.path}${path}`;
    const listing = call('browse', {path: full});
    if (listing.error) throw new Error(listing.error);
    return {path, entries: listing.entries.map(entry => ({...entry, url: `${full}/${entry.name}`}))};
  }
  await wait(140);
  const entries = TREE[path];
  if (!entries) throw new Error(`${path} is not there any more`);
  const rank = entry => (entry.type === 'dir' ? 0 : 1);
  return {path, entries: [...entries].sort((a, b) => rank(a) - rank(b) || a.name.localeCompare(b.name))};
}

// --- streams: every way to play one title ----------------------------------------------------

export async function loadStreams(type, videoId) {
  if (native || /^tt\d+/.test(String(videoId))) {
    const parts = String(videoId).split(':');
    const online = /^tt\d+/.test(parts[0]);
    const titleId = online ? parts[0] : parts.slice(0, 2).join(':');
    const [season, episode] = online ? [Number(parts[1]) || 0, Number(parts[2]) || 0] : [Number(parts[2]) || 0, Number(parts[3]) || 0];
    const meta = cachedMeta(type, titleId) || {};
    // The console's own copies: of this title, or of local titles matched to this IMDb id.
    const localIds = !native ? [] : online ? O.localIdsFor(titleId) : [titleId];
    const local = localIds.flatMap(id => L.copies(id, season ? `${id}:${season}:${episode}` : id).map(c => ({...c, kind: 'local'})));
    const imdb = online ? titleId : O.imdbOf(titleId);
    const more = imdb ? await O.onlineCopies(type, imdb, {name: meta.name, year: meta.year, season, episode})
      : {streams: [], addons: [], failed: []};
    const streams = [...local, ...more.streams];
    return {streams, addons: [...new Set(streams.map(stream => stream.addonName))], torrentsOnly: 0, failed: (more.failed || []).join(', ')};
  }
  await wait(500);
  const id = String(videoId).split(':')[0];
  const title = byId.get(id);
  const q = title?.q || {res: '1080p', video: 'H.264', audio: 'AAC'};
  const tags = [q.res === '2160p' ? '4K' : q.res, q.hdr, q.audio.split(' ')[0]].filter(Boolean);
  const badge = (text, color) => ({text, color});
  const streams = [
    {id: 'local', addonName: 'USB 1', label: `${q.res} ${q.hdr || 'SDR'}`, url: `/mnt/usb0/Movies/${id}.mkv`,
      detail: `${title?.name || id}.mkv\n${q.video} · ${q.audio} · ${q.size || 1} GB`,
      badges: tags.map(text => badge(text, '#2f2b45'))},
    {id: 'nas', addonName: 'Living room NAS', label: '1080p SDR', url: `smb://nas/media/${id}.mkv`,
      detail: `${title?.name || id}.1080p.mkv\nH.264 · AAC 5.1 · 2.4 GB`, badges: [badge('1080p', '#2f2b45')]},
    {id: 'rd', addonName: 'Real-Debrid', label: `${q.res} cached`, url: 'https://rd.example/stream',
      detail: `${(title?.name || id).replace(/ /g, '.')}.${q.res}.REMUX\n${q.video} · ${q.audio} · 18.2 GB`,
      badges: [badge('RD', '#5b3df0'), ...tags.slice(0, 2).map(text => badge(text, '#2f2b45'))]},
    {id: 'torrent', addonName: 'Torrents', label: `${q.res} · 142 peers`, infoHash: 'demo',
      detail: `${(title?.name || id).replace(/ /g, '.')}.${q.res}.WEB-DL\n${q.video} · 9.6 GB · plays as it downloads`,
      badges: [badge('P2P', '#7a4cc2'), ...tags.slice(0, 1).map(text => badge(text, '#2f2b45'))]},
    {id: 'addon', addonName: 'Public Domain Movies', label: '1080p', url: 'https://archive.example/stream.mp4',
      detail: 'Stream from the addon\nH.264 · AAC · direct link', badges: []},
  ];
  const addons = [];
  for (const stream of streams) if (!addons.includes(stream.addonName)) addons.push(stream.addonName);
  return {streams, addons, torrentsOnly: 0, failed: ''};
}

// --- accounts -----------------------------------------------------------------------------

export const accountState = id => O.signedIn(id);
export const accountInfo = id => ({name: O.accountName(id)});
export const startSignIn = (id, extra) => O.startSignIn(id, extra);
export const pollSignIn = id => O.pollSignIn(id);
export const signOut = id => O.signOut(id);

// --- the player ---------------------------------------------------------------------------

function createStore(initial) {
  let value = initial;
  const listeners = new Set();
  return {
    get: () => value,
    set(partial) { value = {...value, ...partial}; for (const listener of listeners) listener(); },
    subscribe(listener) { listeners.add(listener); return () => listeners.delete(listener); },
  };
}

const IDLE = {open: false, osd: true, state: 'idle', status: '', resolved: null, target: null, resumeAt: 0, position: 0, duration: 0, buffered: 0, speed: 1,
  audio: [], audioIndex: 0, subs: [], subIndex: -1, sub2Index: -1, subDelayMs: 0, chapters: [], quality: null, stats: null,
  intro: null, segments: [], onlineSegments: [], next: null, ab: null, sleepAt: 0, zoom: 1, aspect: 0, bitstream: '', music: null, queue: null, minimized: false, error: ''};
export const player = createStore(IDLE);

/** Re-renders the caller only when `select(state)` changes. */
export function usePlayer(select) {
  return useSyncExternalStore(player.subscribe, () => select(player.get()));
}

// --- the console's player (__ghost) ----------------------------------------------------------

const LANG = {eng: 'English', en: 'English', spa: 'Spanish', es: 'Spanish', fre: 'French', fra: 'French', fr: 'French',
  ger: 'German', deu: 'German', de: 'German', ita: 'Italian', it: 'Italian', jpn: 'Japanese', ja: 'Japanese',
  ara: 'Arabic', ar: 'Arabic', por: 'Portuguese', pt: 'Portuguese', rus: 'Russian', ru: 'Russian', chi: 'Chinese',
  zho: 'Chinese', zh: 'Chinese', kor: 'Korean', ko: 'Korean', hin: 'Hindi', hi: 'Hindi', tur: 'Turkish', tr: 'Turkish',
  pol: 'Polish', pl: 'Polish', dut: 'Dutch', nld: 'Dutch', nl: 'Dutch', swe: 'Swedish', sv: 'Swedish', nor: 'Norwegian',
  dan: 'Danish', fin: 'Finnish', heb: 'Hebrew', tha: 'Thai', vie: 'Vietnamese', ind: 'Indonesian', ukr: 'Ukrainian',
  cze: 'Czech', ces: 'Czech', gre: 'Greek', ell: 'Greek', hun: 'Hungarian', rum: 'Romanian', ron: 'Romanian'};
export const langName = code => LANG[String(code || '').toLowerCase()] || (code ? String(code).toUpperCase() : '');
const SUB_FORMAT = {subrip: 'SRT', srt: 'SRT', ass: 'ASS', ssa: 'SSA', webvtt: 'VTT', hdmv_pgs_subtitle: 'PGS',
  dvd_subtitle: 'VobSub', dvb_subtitle: 'DVB', mov_text: 'TX3G'};

let poll = null;
let sawOpen = false;
let session = 0;          // the open request this page waits for
let savedAt = 0;

// "2160p  ·  HDR10  ·  HEVC  ·  E-AC-3 5.1" -> its parts, wherever HDR is or is not.
function qualityOf(line) {
  const parts = String(line || '').split('·').map(part => part.trim()).filter(Boolean);
  const hdr = parts.find(part => /HDR|HLG|Dolby/i.test(part)) || null;
  const video = parts.find(part => /HEVC|H\.?26|AV1|VP[89]|MPEG|VC-1|ProRes|Theora|WMV/i.test(part)) || null;
  const audio = parts.length > 1 ? parts[parts.length - 1] : null;
  return {line: parts.join(' · '), res: parts[0], hdr, video, audio};
}

function saveProgress(s, final) {
  const t = s.target;
  if (!t || !t.meta?.id || !s.duration || t.meta.type === 'music') return;
  if (!final && Date.now() - savedAt < 10000) return;
  savedAt = Date.now();
  L.recordProgress(t.meta.id, t.video?.id || null, t.stream?.url || t.file?.url || null, s.position, s.duration);
  O.report(t, final ? 'stop' : 'progress', s.position, s.duration);
}

function readNative() {
  const n = call('player.state');
  if (n.session !== session) return;           // the previous title's last word
  if (!n.open) {
    if (sawOpen) {
      clearInterval(poll);
      poll = null;
      const position = n.position || player.get().position;
      player.set({state: n.state === 'error' ? 'error' : 'ended', error: n.error || '', position,
        duration: n.duration || player.get().duration});
      saveProgress(player.get(), true);
      if (n.state !== 'error' && player.get().queue) {
        // A song ended: the next one in the queue, or the player goes away when it was the last.
        setTimeout(() => {
          if (playTrack(1, true)) return;
          if (player.get().minimized) closePlayer(); else player.set({queue: null});   // the player screen closes itself
        }, 0);
      }
    } else if (n.state === 'error') {
      clearInterval(poll);
      poll = null;
      player.set({state: 'error', error: n.error || "This video couldn't be played"});
    }
    return;
  }
  sawOpen = true;
  const s = player.get();
  if (s.ab && s.ab.b !== Infinity && n.position >= s.ab.b) call('player.seek', {value: s.ab.a});
  if (s.sleepAt && Date.now() >= s.sleepAt) {
    if (n.state === 'playing') call('player.pause');
    player.set({sleepAt: 0});
  }
  if (n.state !== 'paused') stepped = 0;
  if (n.music && !s.music) player.set({music: n.music});
  player.set({state: n.state, position: n.position + (stepped ? steppedSeconds(n.fps) : 0), fps: n.fps || 0, duration: n.duration, buffered: n.buffered, error: n.error || '',
    audio: n.audio.map((t, i) => ({label: [t.codec, t.channels].filter(Boolean).join(' '),
      lang: [langName(t.lang) || 'Unknown', t.title].filter(Boolean).join(' · '), codec: t.codec,
      passthrough: i === n.audioIndex && Boolean(n.bitstream)})),
    audioIndex: n.audioIndex, bitstream: n.bitstream || '',
    subs: n.subs.map(t => ({id: t.id, label: [langName(t.lang), t.title].filter(Boolean).join(' · ') || `Track ${t.id + 1}`,
      format: SUB_FORMAT[t.codec] || String(t.codec || '').toUpperCase(), forced: t.forced, bitmap: t.bitmap})),
    subIndex: n.subIndex, sub2Index: n.sub2Index ?? -1, subDelayMs: n.subDelayMs,
    chapters: n.chapters.map((c, i) => ({t: c.t, title: c.title || `Chapter ${i + 1}`})),
    segments: segmentsOf(n.chapters, n.duration, s.onlineSegments),
    quality: n.quality ? qualityOf(n.quality) : s.quality,
    stats: {source: s.target?.stream?.addonName || 'This PS5', decoder: n.switching ? 'Switching' : 'Hardware first',
      output: prefs.hdrOutput === 'sdr' ? 'SDR (HDR tone-mapped)' : 'Matches the video',
      audioOut: n.bitstream ? `Bitstream · ${n.bitstream}` : 'PCM',
      bitrate: 0, buffer: Math.max(0, Math.round(n.buffered - n.position)), dropped: 0}});
  if (n.state === 'playing') saveProgress(player.get(), false);
}

const LANG_CODE = {system: 'en', en: 'en', es: 'es', fr: 'fr', de: 'de', ja: 'ja', ar: 'ar'};
const SUB_SIZE = {s: 80, m: 100, l: 125, xl: 150};
const SUB_COLOR = {white: '#ffffff', yellow: '#ffe45c', lilac: '#d9ceff'};

// The viewer's settings, in the engine's own request fields.
/** The formats Settings lets through to the receiver, as the engine's bits. */
const passthroughMask = () => (prefs.passthrough && prefs.audioOutput === 'auto'
  ? (prefs.ptAc3 ? 1 : 0) | (prefs.ptEac3 ? 2 : 0) | (prefs.ptDts ? 4 : 0) | (prefs.ptTruehd ? 8 : 0) : 0);

/** Passthrough on or off for what plays now: the playing track reopens with the new choice.
 * `remember` false keeps the setting and only decodes this title here (for speed). */
export function setPassthrough(on, remember = true) {
  if (remember) savePrefs({passthrough: on});
  if (!native || !player.get().open) return;
  call('player.passthrough', {mask: on ? passthroughMask() : 0});
  call('player.audio', {index: player.get().audioIndex});
}

function requestPrefs() {
  const audio = prefs.audioLanguage === 'original' ? [] : [LANG_CODE[prefs.audioLanguage] || 'en'];
  const subOn = prefs.subtitlesOn && prefs.subLanguage !== 'forced';
  return {
    prefs: {
      audioLanguages: audio,
      subtitleLanguages: [LANG_CODE[prefs.subLanguage] || 'en'],
      subtitlesEnabled: subOn,
      subtitleStyle: {size: SUB_SIZE[prefs.subSize] || 100, color: SUB_COLOR[prefs.subColor] || '#ffffff',
        bold: false, outline: prefs.subEdge === 'outline' || prefs.subEdge === 'shadow',
        background: prefs.subEdge === 'box' ? 0.6 : 0, offset: prefs.subPosition === 'raised' ? 8 : 0},
      autoplayNext: prefs.autoplayNext, clock: false,
    },
    view: {fit: 0, fill: 1, stretch: 2}[prefs.viewMode] ?? 0,
    sdr: prefs.hdrOutput === 'sdr',
    refresh: {vrr: 0, 60: 1, 120: 2}[prefs.refresh] ?? 0,
    deinterlace: {off: 0, auto: 1, on: 2}[prefs.deinterlace] ?? 1,
    software: prefs.decoder === 'software',
    passthrough: passthroughMask(),
    stereo: prefs.audioOutput === 'stereo',
    sdh: Boolean(prefs.subSdh),
    assOverride: prefs.subAss === 'viewer',
    subEncoding: {cp1252: 'CP1252', cp1256: 'CP1256', gbk: 'GB18030', cp1251: 'CP1251'}[prefs.subEncoding] || '',
  };
}

let opening = 0;  // the latest open, so a slow resolve for an earlier one is dropped

// Subtitle files beside a video on a drive: the same name (movie.en.srt), or all of them when the folder
// holds one video, also inside a Subs/ or Subtitles/ folder (scene releases keep them there). The
// language comes from a tag in the name.
const SUB_LANG = {en: 'en', eng: 'en', english: 'en', es: 'es', spa: 'es', spanish: 'es', fr: 'fr', fre: 'fr', fra: 'fr',
  french: 'fr', de: 'de', ger: 'de', deu: 'de', german: 'de', it: 'it', ita: 'it', italian: 'it', pt: 'pt', por: 'pt',
  portuguese: 'pt', ru: 'ru', rus: 'ru', russian: 'ru', ar: 'ar', ara: 'ar', arabic: 'ar', ja: 'ja', jpn: 'ja', japanese: 'ja',
  zh: 'zh', chi: 'zh', zho: 'zh', chinese: 'zh', ko: 'ko', kor: 'ko', korean: 'ko', nl: 'nl', dut: 'nl', nld: 'nl', dutch: 'nl',
  tr: 'tr', tur: 'tr', turkish: 'tr', pl: 'pl', pol: 'pl', polish: 'pl', sv: 'sv', swe: 'sv', swedish: 'sv', he: 'he',
  heb: 'he', hebrew: 'he', el: 'el', gre: 'el', ell: 'el', greek: 'el', fa: 'fa', per: 'fa', fas: 'fa', persian: 'fa'};
const subLang = name => name.toLowerCase().replace(/\.[^.]+$/, '').split(/[._\- ()[\]]+/).reverse().map(t => SUB_LANG[t]).find(Boolean) || 'und';

export function localSubtitles(url) {
  if (!native || !url || url[0] !== '/') return [];
  const dir = url.slice(0, url.lastIndexOf('/'));
  const base = url.slice(dir.length + 1).replace(/\.[^.]+$/, '').toLowerCase();
  const list = path => { try { return call('browse', {path}).entries || []; } catch { return []; } };
  const here = list(dir);
  const alone = here.filter(entry => entry.type === 'video').length === 1;
  const mine = name => alone || name.toLowerCase().startsWith(base);
  const found = here.filter(entry => entry.type === 'subtitle' && mine(entry.name)).map(entry => `${dir}/${entry.name}`);
  for (const folder of here.filter(entry => entry.type === 'dir' && /^(subs?|subtitles?)$/i.test(entry.name))) {
    const inner = list(`${dir}/${folder.name}`);
    found.push(...inner.filter(entry => entry.type === 'subtitle' && (alone || mine(entry.name))).map(entry => `${dir}/${folder.name}/${entry.name}`));
    // Subs/<episode name>/2_English.srt
    for (const sub of inner.filter(entry => entry.type === 'dir' && entry.name.toLowerCase().startsWith(base))) {
      found.push(...list(`${dir}/${folder.name}/${sub.name}`).filter(entry => entry.type === 'subtitle')
        .map(entry => `${dir}/${folder.name}/${sub.name}/${entry.name}`));
    }
  }
  return found.slice(0, 24).map(path => ({url: path, lang: subLang(path.slice(path.lastIndexOf('/') + 1)),
    label: path.slice(path.lastIndexOf('/') + 1)}));
}

// Intro, recap and credits by chapter name, for what IntroDB does not know.
const SEGMENT_NAMES = [['recap', /\brecap\b|^previously\b/i], ['intro', /\bintro\b|^(opening|op|title sequence|main titles?)$|^opening (credits|titles|theme)/i],
  ['outro', /\bcredits\b|^(ed|ending|outro|end)$/i]];
function segmentsOf(chapters, duration, online) {
  const out = [...online];
  chapters.forEach((chapter, i) => {
    const kind = SEGMENT_NAMES.find(([, re]) => re.test(chapter.title || ''))?.[0];
    if (!kind || out.some(seg => seg.kind === kind)) return;
    const end = i + 1 < chapters.length ? chapters[i + 1].t : duration;
    if (end - chapter.t > 5 && end - chapter.t < 900) out.push({kind, start: chapter.t, end});
  });
  return out;
}

async function openNative(target, resumeAt) {
  const mine = ++opening;
  clearInterval(poll);
  poll = null;
  let r;
  try {
    r = await O.resolve(target, status => { if (mine === opening) player.set({status}); });
  } catch (e) {
    if (mine === opening) player.set({state: 'error', error: e?.message || String(e)});
    return;
  }
  if (mine !== opening || !player.get().open) return;
  O.skipSegments(target.meta, target.video).then(list => { if (mine === opening) player.set({onlineSegments: list}); })
    .catch(() => {});
  const subtitles = await O.addonSubtitles(target.meta, target.video).catch(() => []);
  if (mine !== opening || !player.get().open) return;
  if (!resumeAt && target.stream?.resumeAt > 10) resumeAt = target.stream.resumeAt;
  player.set({status: '', resolved: r});
  const reply = call('player.open', {url: r.url, headers: r.headers, title: target.meta.name, startPosition: resumeAt,
    season: target.video?.season || 0, episode: target.video?.episode || 0, episodeTitle: target.video?.title || '',
    subtitles: [...(player.get().externalSubs || []), ...localSubtitles(r.url), ...subtitles], ...requestPrefs()});
  session = reply.session;
  call('player.speed', {value: 1});
  applySound();
  applyPicture();
  sawOpen = false;
  savedAt = Date.now();
  O.report(target, 'start', resumeAt || 0, 0);
  try { call('companion.title', {title: target.video ? `${target.meta.name} · ${target.video.title || ''}` : target.meta.name}); } catch { /* no companion */ }
  poll = setInterval(readNative, 250);
}

/** On the console: the library title and episode a file from Browse belongs to, if the scan knows it. */
export function targetForFile(file) {
  return native && file.url ? L.forFile(file.url) : null;
}

/** The view mode of what plays now (fit, fill, stretch). */
export function setView(mode) {
  if (native) call('player.view', {index: {fit: 0, fill: 1, stretch: 2}[mode] ?? 0});
}

/** The subtitle style from the settings, on what plays now. */
export function applySubStyle() {
  if (!native) return;
  const size = SUB_SIZE[prefs.subSize] || 100;
  const colour = {white: 0, yellow: 1, lilac: 2}[prefs.subColor] ?? 0;
  const edge = {outline: 0, shadow: 1, box: 2, none: 3}[prefs.subEdge] ?? 0;
  call('player.subStyle', {index: (size << 8) | (colour << 4) | (edge << 1) | (prefs.subPosition === 'raised' ? 1 : 0)});
}

/** The controls are on screen: the engine keeps its subtitles above them. */
export function setOsdVisible(osd) {
  player.set({osd});
  if (native) call('player.osd', {index: osd ? 1 : 0});
}

let timer = null;
function tick() {
  const s = player.get();
  if (s.state !== 'playing') return;
  const position = Math.min(s.duration, s.position + 0.25 * s.speed);
  const patch = {position, buffered: Math.min(s.duration, position + 30)};
  if (s.ab && position >= s.ab.b) patch.position = s.ab.a;
  if (s.sleepAt && Date.now() >= s.sleepAt) Object.assign(patch, {state: 'paused', sleepAt: 0});
  if (position >= s.duration) Object.assign(patch, {state: 'ended'});
  player.set(patch);
  const id = s.target.meta.id;
  progress.set(id, {videoId: s.target.video?.id || null, position: patch.position, duration: s.duration, updatedAt: Date.now()});
}

function tracksFor(q) {
  const audio = [{label: q.audio, lang: 'English', codec: q.audio.split(' ')[0], passthrough: !/AAC|Opus/.test(q.audio)}];
  if (!/Stereo/.test(q.audio)) audio.push({label: 'AAC Stereo', lang: 'English', codec: 'AAC', passthrough: false});
  audio.push({label: 'AC-3 Stereo', lang: 'English · Commentary', codec: 'AC-3', commentary: true, passthrough: true});
  const subs = [
    {label: 'English', format: 'SRT'}, {label: 'English SDH', format: 'PGS'},
    {label: 'Español', format: 'ASS'}, {label: 'العربية', format: 'SRT'}, {label: '日本語', format: 'PGS'},
  ];
  return {audio, subs};
}

/** target: {meta, video, stream}. Opens the player page; resumes where the title was left. */
export function openPlayer(target, {fromStart = false} = {}) {
  if (native) {
    const p = fromStart || prefs.resume === 'never' ? null : L.progressOf(target.meta.id);
    const resumeAt = p && (p.videoId || null) === (target.video?.id || null) && p.position > 10 ? p.position : 0;
    const ask = resumeAt > 0 && prefs.resume === 'ask';
    const videos = target.meta.videos || [];
    const index = target.video ? videos.findIndex(video => video.id === target.video.id) : -1;
    player.set({...IDLE, open: true, state: ask ? 'ask' : 'opening', target, resumeAt, quality: null, stats: null,
      next: index >= 0 ? videos[index + 1] || null : null});
    if (!ask) openNative(target, resumeAt);
    return;
  }
  const title = byId.get(target.meta.id);
  const q = title?.q || {res: '1080p', hdr: null, video: 'H.264', audio: 'AAC Stereo'};
  const duration = target.video?.runtime || (title?.runtime || 10) * 60;
  const p = progress.get(target.meta.id);
  const resumeAt = !fromStart && prefs.resume !== 'never' && p && (p.videoId || null) === (target.video?.id || null)
    && p.position > 10 && p.position < duration - 30 ? p.position : 0;
  const ask = resumeAt > 0 && prefs.resume === 'ask';
  const {audio, subs} = tracksFor(q);
  const series = target.meta.type === 'series';
  const index = series ? title.videos.findIndex(video => video.id === target.video?.id) : -1;
  const sourceName = target.stream?.addonName || 'USB 1';
  player.set({...IDLE, open: true, state: ask ? 'ask' : 'opening', target, duration, resumeAt, position: ask ? 0 : resumeAt, audio, subs,
    audioIndex: 0, subIndex: prefs.subtitlesOn ? 0 : -1,
    chapters: Array.from({length: 6}, (_, i) => ({t: Math.round(duration * i / 6), title: i ? `Chapter ${i + 1}` : 'Opening'})),
    quality: {line: [q.res, q.hdr || 'SDR', q.video, q.audio].join(' · '), res: q.res, hdr: q.hdr, video: q.video, audio: q.audio},
    stats: {source: sourceName, decoder: /AV1/.test(q.video) ? 'Software (dav1d)' : 'Hardware',
      output: `${q.hdr ? 'HDR10' : 'SDR'} · 23.976 Hz on a 120 Hz VRR link`,
      audioOut: audio[0].passthrough && prefs.passthrough ? `Bitstream ${audio[0].codec}` : 'PCM 7.1', bitrate: 62, buffer: 30, dropped: 0},
    intro: series ? {start: 4, end: 22} : null,
    next: series && index >= 0 ? title.videos[index + 1] || null : null});
  clearInterval(timer);
  timer = setInterval(tick, 250);
  if (!ask) start();
}

function start() {
  setTimeout(() => {
    if (player.get().state === 'opening') player.set({state: 'playing'});
  }, 700);
}

/** The resume prompt's answer. */
export function answerResume(fromStart) {
  const {resumeAt, target} = player.get();
  if (native) {
    player.set({state: 'opening'});
    openNative(target, fromStart ? 0 : resumeAt);
    return;
  }
  player.set({state: 'opening', position: fromStart ? 0 : resumeAt});
  start();
}

/** The next episode of the playing series, or null. */
// --- music -------------------------------------------------------------------------------------

export const isMusic = s => Boolean(s.queue) || s.target?.meta?.type === 'music';

const shuffled = n => {
  const order = [...Array(n).keys()];
  for (let i = n - 1; i > 0; i--) { const j = Math.floor(Math.random() * (i + 1)); [order[i], order[j]] = [order[j], order[i]]; }
  return order;
};

function openTrack(queue, pos) {
  const file = queue.files[queue.order[pos]];
  const {minimized} = player.get();   // openPlayer starts from a clean state
  openPlayer({meta: {id: file.url, type: 'music', name: file.name.replace(/\.[^.]+$/, ''), tone: 3, videos: []}, file,
    stream: {addonName: queue.source, label: file.name, url: file.url}}, {fromStart: true});
  player.set({queue: {...queue, pos}, minimized});
}

/** A song and the rest of its folder as the queue. */
export function playMusic(files, index, source) {
  player.set({minimized: false});
  openTrack({files, source, order: [...files.keys()], shuffle: false, repeat: 'off'}, index);
}

/** The next (+1) or previous (-1) song; `ended` follows repeat-one. False when there is none. */
export function playTrack(step, ended = false) {
  const {queue: q, position} = player.get();
  if (!q) return false;
  if (step < 0 && position > 3) { seekTo(0); return true; }
  let pos = ended && q.repeat === 'one' ? q.pos : q.pos + step;
  if (pos >= q.order.length) { if (q.repeat !== 'all') return false; pos = 0; }
  if (pos < 0) pos = 0;
  openTrack(q, pos);
  return true;
}

export function setShuffle(on) {
  const q = player.get().queue;
  if (!q) return;
  const current = q.order[q.pos];
  // Shuffled: the song playing first, then the rest in a random order; back in folder order otherwise.
  const order = on ? [current, ...shuffled(q.files.length).filter(i => i !== current)] : [...q.files.keys()];
  player.set({queue: {...q, shuffle: on, order, pos: order.indexOf(current)}});
}

export function cycleRepeat() {
  const q = player.get().queue;
  if (q) player.set({queue: {...q, repeat: {off: 'all', all: 'one', one: 'off'}[q.repeat]}});
}

export const setMinimized = minimized => player.set({minimized});

export function playNext() {
  const {target, next} = player.get();
  if (!next) return false;
  openPlayer({...target, video: next}, {fromStart: true});
  return true;
}

export function closePlayer() {
  if (native) {
    job('thumb.close').catch(() => {});
    if (poll) saveProgress(player.get(), true);
    call('player.stop');
    clearInterval(poll);
    poll = null;
  }
  clearInterval(timer);
  timer = null;
  const s = player.get();
  player.set({...IDLE});
  return {position: s.position, duration: s.duration, target: s.target};
}

// Frames stepped since the pause: the engine's clock stays where it paused, so the position shown
// and the place playback resumes from add them on.
let stepped = 0;
const steppedSeconds = fps => stepped / (fps > 1 ? fps : 24);

/** Paused: one frame on. False when nothing is paused. */
export function stepFrame() {
  const s = player.get();
  if (!native || s.state !== 'paused') return false;
  call('player.step');
  stepped++;
  player.set({position: s.position + 1 / (s.fps > 1 ? s.fps : 24)});
  return true;
}

export const togglePause = () => {
  if (native) {
    if (stepped && player.get().state === 'paused') {
      call('player.seek', {value: player.get().position});   // resume on the stepped frame
      stepped = 0;
    }
    call('player.pause');
    return;
  }
  const {state} = player.get();
  if (state === 'playing') player.set({state: 'paused'});
  else if (state === 'paused' || state === 'ended') player.set({state: 'playing'});
};
export const seekTo = t => {
  stepped = 0;
  const s = player.get();
  const to = Math.max(0, Math.min(s.duration - 1, t));
  if (native) call('player.seek', {value: to});
  player.set({position: to});
};
export const seekBy = d => seekTo(player.get().position + d);
export const setSpeed = speed => {
  if (native) call('player.speed', {value: speed});
  player.set({speed});
};

/** The sound settings, sent to the engine's audio processing (at open and whenever one changes). */
export function applySound() {
  if (!native) return;
  call('player.audioDelay', {value: prefs.audioDelayMs || 0});
  call('player.boost', {value: Number(prefs.boost) || 100});
  call('player.night', {value: {off: 0, low: 1, high: 2}[prefs.nightMode] || 0});
  call('player.eq', {gains: EQ_PRESETS[prefs.eqPreset] || EQ_PRESETS.flat});
}
/** The upscaler from the settings, and this title's zoom and forced aspect (0 = the video's own). */
export function applyPicture() {
  if (!native) return;
  call('player.upscaler', {mode: {off: 0, fsr: 1, anime4k: 2}[prefs.upscaler] ?? 1});
  const {zoom, aspect} = player.get();
  call('player.picture', {zoom, aspect});
}
export const setPicture = change => { player.set(change); applyPicture(); };
export const setAudioTrack = audioIndex => { if (native) call('player.audio', {index: audioIndex}); player.set({audioIndex}); };
export const setSubTrack = subIndex => { if (native) call('player.sub', {index: subIndex}); player.set({subIndex}); };
/** Subtitles found online for what plays (data/online.js searchSubtitles). */
export function searchSubtitles() {
  const {target} = player.get();
  return target ? O.searchSubtitles(target.meta, target.video, target.file || target.stream) : Promise.resolve([]);
}

/** A subtitle file added to what plays and shown at once. */
export function addSubtitle(sub) {
  const label = `${langName(sub.lang) || sub.lang} · ${sub.source || 'Online'}`;
  player.set({externalSubs: [...(player.get().externalSubs || []), {url: sub.url, lang: sub.lang, label}]});
  if (native) call('player.addSub', {url: sub.url, lang: sub.lang, label});
}

/** A second subtitle track at the top of the picture (-1 = none); text tracks only. */
export const setSecondSub = sub2Index => { if (native) call('player.sub2', {index: sub2Index}); player.set({sub2Index}); };
export const setSubDelay = subDelayMs => { if (native) call('player.subDelay', {value: subDelayMs}); player.set({subDelayMs}); };
export function setAudioDelay(ms) {
  // The audio delay belongs to the TV or sound system, not the file: kept across titles.
  savePrefs({audioDelayMs: ms});
  applySound();
  player.set({});
}
export const setAB = ab => player.set({ab});
export const setSleep = minutes => player.set({sleepAt: minutes ? Date.now() + minutes * 60000 : 0});
/** The intro or recap playing now (the Skip button's), or null. */
export const activeSkip = s => (s.segments || []).find(seg => seg.kind !== 'outro' && s.position >= seg.start && s.position < seg.end - 1)
  || (s.intro && s.position >= s.intro.start && s.position < s.intro.end ? s.intro : null);
/** Where the credits start, if known: Up Next shows from there. */
export const creditsAt = s => (s.segments || []).find(seg => seg.kind === 'outro')?.start ?? null;
export const skipIntro = () => { const seg = activeSkip(player.get()); if (seg) seekTo(seg.end); };
