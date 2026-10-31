// The console's own library: what the player's scan found on the drives (__ghost library.scan),
// made into titles by their file names - "Movie.Name.2019.2160p.HDR.mkv" is a movie, "Show S01E02"
// an episode - with progress, watched and saved state kept in the app's data folder. engine.js
// hands every library call here when it runs on the console.
import {FileSystem} from '@ps5-react/core';

const ghost = globalThis.__ghost;
const call = (name, args = {}) => JSON.parse(ghost.call(name, JSON.stringify(args)));
const STATE_FILE = `${FileSystem.dataDir}/state.json`;

// --- file names ----------------------------------------------------------------------------

const JUNK = /\b(2160p|1080p|1080i|720p|576p|480p|4k|uhd|hdr10\+?|hdr|dv|dovi|dolby[ .]?vision|sdr|blu-?ray|bdrip|brrip|bdremux|remux|web-?dl|web-?rip|webrip|web|hdtv|dvdrip|dvd|x264|x265|h ?264|h ?265|hevc|avc|av1|vp9|10bit|8bit|aac|ac3|eac3|ddp?5 ?1|dd\+?|dts(-hd)?|truehd|atmos|flac|opus|proper|repack|extended|unrated|imax|remastered|multi|subbed|dubbed|internal|limited|3d|h?sbs|\d{3,5}x\d{3,5})\b/i;

function cleanWords(text) {
  return text.replace(/[._]+/g, ' ').replace(/\[[^\]]*\]/g, ' ').replace(/\s+-\s+$/, '').replace(/\s{2,}/g, ' ').trim();
}

function quality(name) {
  const n = name.toLowerCase();
  const wide = Number((/\b(\d{3,5})x\d{3,5}\b/.exec(n) || [])[1] || 0);
  const res = /\b(2160p|4k|uhd)\b/.test(n) || wide >= 3800 ? '2160p' : /\b1080[pi]\b/.test(n) || wide >= 1900 ? '1080p' : /\b720p\b/.test(n) ? '720p'
    : /\b(576p|480p|dvd)\b/.test(n) ? '480p' : null;
  const hdr = /\b(dv|dovi|dolby[ .]?vision)\b/.test(n) ? 'Dolby Vision' : /\bhdr(10\+?)?\b/.test(n) ? 'HDR10' : null;
  const video = /\b(x265|h ?265|hevc)\b/.test(n) ? 'HEVC' : /\b(x264|h ?264|avc)\b/.test(n) ? 'H.264' : /\bav1\b/.test(n) ? 'AV1'
    : /\bvp9\b/.test(n) ? 'VP9' : null;
  const audio = /\batmos\b/.test(n) ? 'Atmos' : /\btruehd\b/.test(n) ? 'TrueHD' : /\bdts-?hd\b/.test(n) ? 'DTS-HD'
    : /\bdts\b/.test(n) ? 'DTS' : /\b(eac3|ddp|dd\+)/.test(n) ? 'E-AC-3' : /\b(ac3|dd5)/.test(n) ? 'AC-3' : null;
  return {res, hdr, video, audio};
}

/** What a file name says: {kind: 'movie' | 'episode', name, year, season, episode, episodeTitle, q}. */
export function parseName(file) {
  const base = file.replace(/\.[a-z0-9]{2,5}$/i, '');
  // "Some.Movie.2024" and "some-clip-name" (two or more dashes, no spaces) read with spaces.
  let spaced = /\s/.test(base) ? base : base.replace(/[._]/g, ' ');
  if (!/\s/.test(base) && (base.match(/-/g) || []).length >= 2) spaced = spaced.replace(/-/g, ' ');
  const q = quality(spaced);
  const ep = /^(.*?)[\s.\-_[(]*[Ss](\d{1,2})[\s.\-_]*[Ee](\d{1,3})(.*)$/.exec(spaced) || /^(.*?)[\s.\-_]+(\d{1,2})x(\d{2,3})\b(.*)$/.exec(spaced);
  if (ep && cleanWords(ep[1])) {
    const rest = cleanWords(ep[4]);
    const cut = rest.search(JUNK);
    const episodeTitle = (cut >= 0 ? rest.slice(0, cut) : rest).replace(/^[\s\-–]+|[\s\-–]+$/g, '');
    const show = cleanWords(ep[1]).replace(/\s*\(?\b(19|20)\d{2}\b\)?\s*$/, '');
    return {kind: 'episode', name: show, season: Number(ep[2]), episode: Number(ep[3]), episodeTitle, q};
  }
  let text = cleanWords(spaced);
  const cut = text.search(JUNK);
  if (cut > 0) text = text.slice(0, cut);
  const years = [...text.matchAll(/\(?\b((?:19|20)\d{2})\b\)?/g)];
  let year = null;
  if (years.length) {
    const last = years[years.length - 1];
    if (last.index > 0) {
      year = Number(last[1]);
      text = text.slice(0, last.index);
    }
  }
  const name = text.replace(/[\s\-–(]+$/, '').trim() || base;
  return {kind: 'movie', name, year, q};
}

// "the office us" from an all-lowercase file name reads as "The Office Us".
const titleCase = text => (text === text.toLowerCase() ? text.replace(/\b\w/g, c => c.toUpperCase()) : text);

const slug = text => text.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '');
function tone(id) {
  let h = 0;
  for (const ch of id) h = (h * 31 + ch.charCodeAt(0)) >>> 0;
  return h % 8;
}
const better = (a, b) => (b.res === '2160p' && a.res !== '2160p') || (b.hdr && !a.hdr) ? b : a;

// --- the library ---------------------------------------------------------------------------

let built = null;       // {titles, list, files: Map path -> {title, video}}
let builtFrom = -1;     // scannedAt of the scan it was built from
let scanAsked = false;

function build(items) {
  const titles = new Map();
  for (const item of items) {
    const p = parseName(item.name);
    p.name = titleCase(p.name);
    const id = p.kind === 'episode' ? `show:${slug(p.name)}` : `movie:${slug(p.name)}${p.year ? `-${p.year}` : ''}`;
    let t = titles.get(id);
    if (!t) {
      t = {id, type: p.kind === 'episode' ? 'series' : 'movie', name: p.name, year: p.year || null, tone: tone(id),
        q: p.q, files: [], episodes: new Map(), added: 0};
      titles.set(id, t);
    }
    t.q = better(t.q, p.q);
    t.added = Math.max(t.added, item.mtime || 0);
    const file = {...item, q: p.q, disc: Boolean(item.disc)};
    if (p.kind === 'episode') {
      const vid = `${id}:${p.season}:${p.episode}`;
      let v = t.episodes.get(vid);
      if (!v) {
        v = {id: vid, season: p.season, episode: p.episode, title: p.episodeTitle || `Episode ${p.episode}`, files: []};
        t.episodes.set(vid, v);
      }
      v.files.push(file);
    } else {
      t.files.push(file);
    }
  }
  const files = new Map();
  for (const t of titles.values()) {
    t.videos = [...t.episodes.values()].sort((a, b) => a.season - b.season || a.episode - b.episode);
    for (const f of t.files) files.set(f.path, {title: t, video: null});
    for (const v of t.videos) for (const f of v.files) files.set(f.path, {title: t, video: v});
  }
  return {titles, list: [...titles.values()].sort((a, b) => a.name.localeCompare(b.name)), files};
}

function library() {
  const state = call('library.state');
  if (!scanAsked && !state.scanning) {
    scanAsked = true;
    call('library.scan');       // once per launch: what changed since the last one
  }
  if (!built || builtFrom !== state.scannedAt) {
    built = build(state.items || []);
    builtFrom = state.scannedAt;
  }
  return built;
}

export function scanning() {
  return Boolean(call('library.state').scanning);
}

export function rescan() {
  scanAsked = true;
  call('library.scan');
}

const item = t => ({id: t.id, type: t.type, name: t.name, year: t.year, tone: t.tone, q: t.q, poster: null, background: null});

export function meta(id) {
  const t = library().titles.get(id);
  if (!t) return null;
  return {...item(t), description: '', runtime: null, genres: [], releaseInfo: t.year ? String(t.year) : '',
    videos: t.videos.map(v => ({id: v.id, season: v.season, episode: v.episode, title: v.title, overview: '', thumbnail: null,
      released: null})),
    seasons: [...new Set(t.videos.map(v => v.season))], cast: [], director: '', logo: null};
}

/** The title and episode a file belongs to (from Browse), or null. */
export function forFile(path) {
  const hit = library().files.get(path);
  return hit ? {meta: meta(hit.title.id), video: hit.video ? meta(hit.title.id).videos.find(v => v.id === hit.video.id) : null}
    : null;
}

// --- what has been watched ---------------------------------------------------------------------

let state = null;
function load() {
  if (state) return state;
  try {
    state = FileSystem.exists(STATE_FILE) ? JSON.parse(FileSystem.readFile(STATE_FILE)) : {};
  } catch (err) {
    console.warn(`state: ${err.message}`);
    state = {};
  }
  state.progress ||= {};
  state.watched ||= [];
  state.saved ||= [];
  return state;
}
function save() {
  try {
    FileSystem.writeFile(STATE_FILE, JSON.stringify(state));
  } catch (err) {
    console.warn(`state: ${err.message}`);
  }
}

/** A title (or episode) played to `position` of `duration` seconds, from `file`. */
export function recordProgress(titleId, videoId, file, position, duration) {
  const s = load();
  const key = videoId || titleId;
  if (!duration || position < 10) return;
  if (position > duration * 0.92 || duration - position < 30) {
    delete s.progress[titleId];
    if (!s.watched.includes(key)) s.watched.push(key);
  } else {
    s.progress[titleId] = {videoId, file, position, duration, updatedAt: Date.now()};
  }
  save();
}

export function progressOf(titleId) {
  return load().progress[titleId] || null;
}

export const isWatched = id => load().watched.includes(id);
export const isSaved = id => load().saved.includes(id);

export function setWatched(id, on) {
  const s = load();
  s.watched = s.watched.filter(x => x !== id);
  if (on) s.watched.push(id);
  if (on) delete s.progress[id];
  save();
}

export function toggleSaved(id) {
  const s = load();
  if (s.saved.includes(id)) s.saved = s.saved.filter(x => x !== id);
  else s.saved.push(id);
  save();
  return s.saved.includes(id);
}

export function removeProgress(id) {
  delete load().progress[id];
  save();
}

// --- what the screens ask for ---------------------------------------------------------------

export function continueWatching() {
  const lib = library();
  return Object.entries(load().progress)
    .filter(([id]) => lib.titles.has(id))
    .sort((a, b) => b[1].updatedAt - a[1].updatedAt)
    .map(([id, p]) => {
      const t = lib.titles.get(id);
      const v = p.videoId ? t.videos.find(x => x.id === p.videoId) : null;
      return {...item(t), videoId: p.videoId, season: v?.season ?? null, episode: v?.episode ?? null,
        episodeTitle: v?.title || '', positionMs: p.position * 1000, durationMs: p.duration * 1000,
        fraction: p.position / p.duration};
    });
}

export function homeRows() {
  const {list} = library();
  const rows = [];
  const recent = [...list].sort((a, b) => b.added - a.added).slice(0, 30);
  if (recent.length) rows.push({key: 'recent', title: 'Recently added', source: '', items: recent.map(item)});
  const saved = list.filter(t => isSaved(t.id));
  if (saved.length) rows.push({key: 'saved', title: 'Saved', source: '', items: saved.map(item)});
  const movies = list.filter(t => t.type === 'movie');
  if (movies.length) rows.push({key: 'movies', title: 'Movies', source: '', items: movies.map(item)});
  const shows = list.filter(t => t.type === 'series');
  if (shows.length) rows.push({key: 'shows', title: 'Shows', source: '', items: shows.map(item)});
  const hdr = list.filter(t => t.q.hdr || t.q.res === '2160p');
  if (hdr.length) rows.push({key: 'hdr', title: '4K and HDR', source: '', items: hdr.map(item)});
  return rows;
}

export function allTitles() {
  return library().list.map(t => ({...item(t), added: t.added, saved: isSaved(t.id)}));
}

export function search(query) {
  const q = query.toLowerCase();
  const lib = library();
  const titles = lib.list.filter(t => t.name.toLowerCase().includes(q)).map(item);
  const files = [];
  for (const [path, hit] of lib.files) {
    const name = path.slice(path.lastIndexOf('/') + 1);
    if (name.toLowerCase().replace(/[._]/g, ' ').includes(q)) {
      files.push({id: `file:${path}`, type: 'file', name,
        file: {name, path: path.slice(0, path.lastIndexOf('/')), url: path, type: hit.title ? 'video' : 'video', tags: []}});
    }
    if (files.length >= 30) break;
  }
  const rows = [];
  if (titles.length) rows.push({key: 'titles', title: 'Titles', source: '', items: titles});
  if (files.length) rows.push({key: 'files', title: 'Files', source: '', items: files});
  return rows;
}

const tagsOf = q => [q.res === '2160p' ? '4K' : q.res, q.hdr, q.video, q.audio].filter(Boolean);
// Best copy first: resolution, then HDR, then size.
const score = f => (parseInt(f.q.res, 10) || 0) * 10 + (f.q.hdr ? 5 : 0) + Math.min(f.size || 0, 100) / 100;

/** Every copy of a title or an episode, on every drive. */
export function copies(id, videoId) {
  const t = library().titles.get(id);
  if (!t) return [];
  const v = videoId && videoId !== id ? t.videos.find(x => x.id === videoId) : null;
  const files = v ? v.files : t.files.length ? t.files : t.videos.flatMap(x => x.files);
  return [...files].sort((x, y) => score(y) - score(x)).map((f, i) => ({
    id: `copy-${i}-${f.path}`, addonName: f.root, url: f.path, disc: f.disc,
    label: [f.q.res === '2160p' ? '4K' : f.q.res || '', f.q.hdr || ''].filter(Boolean).join(' ') || (f.disc ? 'Disc' : 'Video'),
    detail: `${f.name}\n${[f.q.video, f.q.audio, f.size ? `${f.size.toFixed(1)} GB` : ''].filter(Boolean).join(' · ')}`,
    badges: tagsOf(f.q).slice(0, 3).map(text => ({text})),
  }));
}
