// What Ghost Play knows from the network, joined to what is on the console: details and artwork
// for local titles (matched by name and year), every copy of a title (this PS5, media servers,
// addons and their torrents), Home rows, search, sign-ins, and the last step before playback -
// turning a copy into an address the engine can open.
import * as A from './addons.js';
import * as Srv from './servers.js';
import * as Deb from './debrid.js';
import * as Scr from './scrobble.js';
import * as S from './sources.js';
import {read, update} from './store.js';
import {prefs} from '../settings.js';
import {hasEngine, job} from './native.js';
import {getJson} from './http.js';

const withTimeout = (promise, ms, fallback) =>
  Promise.race([promise.catch(() => fallback), new Promise(resolve => setTimeout(() => resolve(fallback), ms))]);

// --- local titles <-> IMDb ------------------------------------------------------------------

const matches = () => read('matches', {});   // local id -> {imdb, type} or {none: true}
export const imdbOf = id => (/^tt\d+$/.test(id) ? id : matches()[id]?.imdb || null);
export const localIdsFor = imdb => Object.entries(matches()).filter(([, m]) => m.imdb === imdb).map(([id]) => id);

const simplify = s => String(s || '').toLowerCase().replace(/[^a-z0-9]+/g, ' ').trim();

/** Finds a local title's IMDb id through the catalogue search (same name, year within one). */
export async function match(local) {
  const known = matches()[local.id];
  if (known) return known.none ? null : known.imdb;
  const found = await withTimeout(A.search(local.name), 6000, []);
  const type = local.type === 'series' ? 'series' : 'movie';
  const hit = found.find(m => m.type === type && simplify(m.name) === simplify(local.name)
      && (!local.year || !m.year || Math.abs(m.year - local.year) <= 1))
    || found.find(m => m.type === type && simplify(m.name) === simplify(local.name));
  update('matches', {}, all => ({...all, [local.id]: hit ? {imdb: hit.id, type} : {none: true}}));
  return hit ? hit.id : null;
}

/** A local title's details with the catalogue's artwork, story and cast laid over. */
export async function enrich(local) {
  const imdb = await match(local).catch(() => null);
  if (!imdb) return local;
  const online = await withTimeout(A.meta(local.type === 'series' ? 'series' : 'movie', imdb), 6000, null);
  if (!online) return {...local, imdb};
  const byEpisode = new Map(online.videos.map(v => [`${v.season}:${v.episode}`, v]));
  return {...local, imdb, poster: online.poster || local.poster, background: online.background || local.background,
    logo: online.logo, description: online.description || local.description, cast: online.cast, director: online.director,
    genres: online.genres?.length ? online.genres : local.genres, rating: online.rating, runtime: online.runtime || local.runtime,
    releaseInfo: online.releaseInfo || local.releaseInfo,
    videos: (local.videos || []).map(v => {
      const o = byEpisode.get(`${v.season}:${v.episode}`);
      return o ? {...v, title: v.title && !/^Episode \d+$/.test(v.title) ? v.title : o.title, overview: o.overview, thumbnail: o.thumbnail} : v;
    })};
}

// --- copies of a title ------------------------------------------------------------------------

const GB = gb => (gb ? `${gb >= 1 ? gb.toFixed(1) : Math.round(gb * 1024)} ${gb >= 1 ? 'GB' : 'MB'}` : '');

/**
 * Copies of a movie or episode beyond the console's own: media servers by IMDb id, then the
 * addons' streams. `id` is an IMDb id or IMDb id:season:episode.
 */
export async function onlineCopies(type, imdb, {name, year, season, episode} = {}) {
  const out = [];
  const servers = withTimeout(Srv.copiesOf({imdb, name, year, season, episode}), 8000, []);
  const addonId = season ? `${imdb}:${season}:${episode}` : imdb;
  const addons = withTimeout(A.streams(season ? 'series' : 'movie', addonId), 15000, {streams: [], addons: [], failed: []});
  for (const c of await servers) {
    const urls = Srv.playUrls(c.server, c);
    out.push({id: `srv-${c.server.id}-${c.serverItem}`, kind: 'network', addonName: c.server.name, label: c.name,
      detail: `${c.server.kind === 'plex' ? 'Plex' : c.server.kind === 'emby' ? 'Emby' : 'Jellyfin'}${c.size ? ` · ${GB(c.size)}` : ''}`,
      url: urls.url, transcodeUrl: urls.transcodeUrl, server: c.server, serverEntry: c, resumeAt: c.resumeAt, badges: []});
  }
  const a = await addons;
  for (const s of a.streams) {
    if (s.infoHash && Deb.signedInList().length) s.badges = [{text: Deb.DEBRID[Deb.signedInList()[0]].short}, ...s.badges];
    out.push(s);
  }
  return {streams: out, addons: [...new Set(out.map(s => s.addonName))], failed: a.failed};
}

// --- Home and search ------------------------------------------------------------------------

const serverItem = e => (e.imdb && !e.season
  ? {id: e.imdb, type: e.type === 'dir' ? 'series' : 'movie', name: e.name, poster: e.poster, year: e.year, tone: 5, q: {}}
  : {id: `srv:${e.server?.id}:${e.serverItem}`, type: 'entry', name: e.seriesName ? `${e.seriesName} · ${e.name}` : e.name,
    poster: e.poster, tone: 5, q: {}, entry: e});

/** The rows Home adds from the network: servers' continue/new, the Trakt watchlist, addon catalogues. */
export async function homeRows() {
  const rows = [];
  const [serverRows, watch, catalogs] = await Promise.all([
    withTimeout(Srv.homeRows(), 8000, []),
    withTimeout(Scr.watchlist(), 6000, []),
    withTimeout(A.homeCatalogs(), 6000, []),
  ]);
  for (const r of serverRows) rows.push({key: `srv-${r.title}`, title: r.title, source: '', items: r.items.map(e => serverItem({...e, server: r.server}))});
  if (watch.length) rows.push({key: 'trakt', title: 'Trakt watchlist', source: '', items: watch});
  const lists = await Promise.all(catalogs.slice(0, 6).map(c => withTimeout(A.catalog(c.addon, c.type, c.id), 8000, [])));
  catalogs.slice(0, 6).forEach((c, i) => { if (lists[i].length) rows.push({key: `cat-${c.addon.manifest.id}-${c.id}-${c.type}`, title: c.title, source: '', items: lists[i].slice(0, 30)}); });
  return rows;
}

export async function searchRows(text) {
  const [titles, onServers] = await Promise.all([withTimeout(A.search(text), 8000, []), withTimeout(Srv.search(text), 8000, [])]);
  const rows = [];
  if (titles.length) rows.push({key: 'online', title: 'Films and series', source: '', items: titles.slice(0, 40)});
  if (onServers.length) rows.push({key: 'servers', title: 'On your servers', source: '', items: onServers.map(serverItem)});
  return rows;
}

// --- sign-in --------------------------------------------------------------------------------

const pending = new Map();
export const accountName = id => Deb.DEBRID[id]?.name || Scr.SCROBBLERS[id]?.name || (id === 'plex' ? 'Plex' : id === 'jellyfin' ? 'Jellyfin' : id);
export const signedIn = id => (Deb.DEBRID[id] ? Deb.signedIn(id) : Scr.SCROBBLERS[id] ? Scr.signedIn(id)
  : id === 'plex' ? Srv.servers().some(s => s.kind === 'plex') : false);

/** {name, url, code, expiresIn}; the matching poll is kept for pollSignIn. `extra.url` names a Jellyfin server. */
export async function startSignIn(id, extra = {}) {
  const flow = Deb.DEBRID[id] ? await Deb.startSignIn(id) : Scr.SCROBBLERS[id] ? await Scr.startSignIn(id)
    : id === 'plex' ? await Srv.plexPin() : id === 'jellyfin' ? await Srv.quickConnect(extra.url) : null;
  if (!flow) throw new Error(`${accountName(id)} cannot sign in this way`);
  pending.set(id, flow);
  return {name: accountName(id), url: flow.url, code: flow.code, expiresIn: flow.expiresIn};
}

export async function pollSignIn(id) {
  const flow = pending.get(id);
  await new Promise(resolve => setTimeout(resolve, flow?.interval || 3000));
  if (!flow) return 'waiting';
  const state = await flow.poll().catch(() => 'waiting');
  if (state === 'done') pending.delete(id);
  return state;
}

export function signOut(id) {
  if (Deb.DEBRID[id]) Deb.signOut(id);
  else if (Scr.SCROBBLERS[id]) Scr.signOut(id);
  else if (id === 'plex') for (const s of Srv.servers().filter(x => x.kind === 'plex')) Srv.removeServer(s.id);
}

// --- just before playback -------------------------------------------------------------------

/**
 * The address, headers and helpers for a chosen copy: debrid or the built-in engine for torrents,
 * the server's stream, a Stalker link. `onStatus(text)` reports progress while it works.
 */
export async function resolve(target, onStatus) {
  const stream = target.stream || {};
  const file = target.file || {};
  const headers = stream.headers || file.headers || {};
  if (stream.infoHash) {
    const accounts = Deb.signedInList();
    if (accounts.length && prefs.sourceOrder !== 'torrent') {
      for (const id of accounts) {
        try {
          onStatus?.(`Asking ${Deb.DEBRID[id].name}`);
          const r = await Deb.resolveTorrent(id, stream, {onProgress: onStatus});
          return {url: r.url, headers: {}, via: Deb.DEBRID[id].name};
        } catch (e) { onStatus?.(e.message); }
      }
    }
    onStatus?.('Finding peers');
    const r = await S.torrentStream(stream);
    return {url: r.url, headers: {}, torrent: r.torrent, via: 'Torrents'};
  }
  if (!stream.resolve && !file.resolve && file.server && file.serverItem) {
    const urls = Srv.playUrls(file.server, file);
    return {url: urls.url, headers, transcodeUrl: urls.transcodeUrl};
  }
  const resolver = stream.resolve || file.resolve;
  if (resolver) {
    onStatus?.('Opening');
    const r = await resolver();
    return {url: r.url, headers: r.headers || headers, transcodeUrl: r.transcodeUrl};
  }
  return {url: stream.url || file.url, headers, transcodeUrl: stream.transcodeUrl};
}

/** Subtitles the addons offer for this title, best languages first, as the engine's request list. */
export async function addonSubtitles(meta, video) {
  const imdb = meta.imdb || imdbOf(meta.id);
  if (!imdb) return [];
  const id = video ? `${imdb}:${video.season}:${video.episode}` : imdb;
  const subs = await withTimeout(A.subtitles(video ? 'series' : 'movie', id), 4000, []);
  const want = [prefs.subLanguage === 'system' ? 'eng' : prefs.subLanguage, 'eng'];
  const iso3 = {en: 'eng', es: 'spa', fr: 'fre', de: 'ger', ja: 'jpn', ar: 'ara'};
  const rank = s => {
    const i = want.map(w => iso3[w] || w).indexOf(s.lang);
    return i < 0 ? 9 : i;
  };
  return [...subs].sort((a, b) => rank(a) - rank(b)).slice(0, 12)
    .map(s => ({url: s.url, lang: s.lang, label: `${s.lang.toUpperCase()} · ${s.source}`}));
}

/** Every subtitle the addons have for what plays, in all languages; with the OpenSubtitles hash of the
 * file (drives and shares) the exact release is matched too. Preferred language first. */
export async function searchSubtitles(meta, video, file) {
  const imdb = meta.imdb || imdbOf(meta.id);
  const extra = {};
  if (file?.url && hasEngine) {
    const h = await job('file.hash', {url: file.url}).catch(() => null);
    if (h?.hash) Object.assign(extra, {videoHash: h.hash, videoSize: String(h.size)});
    extra.filename = file.url.slice(file.url.lastIndexOf('/') + 1);
  }
  if (!imdb) return [];
  const id = video ? `${imdb}:${video.season}:${video.episode}` : imdb;
  const subs = await withTimeout(A.subtitles(video ? 'series' : 'movie', id, extra), 12000, []);
  const want = prefs.subLanguage === 'system' ? 'eng' : ({en: 'eng', es: 'spa', fr: 'fre', de: 'ger', ja: 'jpn', ar: 'ara'}[prefs.subLanguage] || prefs.subLanguage);
  const seen = new Set();
  return subs.filter(s => s.url && !seen.has(s.url) && seen.add(s.url))
    .sort((a, b) => (b.lang === want) - (a.lang === want) || a.lang.localeCompare(b.lang)).slice(0, 80);
}

/** Intro, recap and credits times from IntroDB (keyless; one request for all three, kept a day):
 * [{kind: 'intro'|'recap'|'outro', start, end}] in seconds, [] when it has none. */
export async function skipSegments(meta, video) {
  const imdb = meta.imdb || imdbOf(meta.id);
  if (!imdb) return [];
  const key = video ? `${imdb}:${video.season}:${video.episode}` : imdb;
  const cached = read('segments', {})[key];
  if (cached && Date.now() - cached.at < 86400000) return cached.list;
  const q = video ? `imdb_id=${imdb}&season=${video.season}&episode=${video.episode}` : `imdb_id=${imdb}`;
  const r = await withTimeout(getJson(`https://api.introdb.app/segments?${q}`), 3000, null);
  if (!r) return [];
  const list = ['intro', 'recap', 'outro'].filter(kind => r[kind] && r[kind].end_sec > r[kind].start_sec)
    .map(kind => ({kind, start: r[kind].start_sec, end: r[kind].end_sec}));
  update('segments', {}, all => ({...all, [key]: {at: Date.now(), list}}));
  return list;
}

// --- while playing --------------------------------------------------------------------------

/** Tells the server (if the copy is a server's) and Trakt/SIMKL where playback is. */
export function report(target, state, position, duration) {
  const stream = target?.stream || {};
  const entry = stream.serverEntry || target?.file?.server && target.file;
  const server = stream.server || target?.file?.server;
  if (server && entry) Srv.report(server, entry, state, position, duration);
  const imdb = target?.meta?.imdb || imdbOf(target?.meta?.id || '');
  if (imdb && duration) {
    const progress = position / duration * 100;
    Scr.scrobble(state === 'stop' ? 'stop' : state === 'pause' ? 'pause' : 'start',
      {imdb, season: target.video?.season, episode: target.video?.episode}, progress);
  }
}
