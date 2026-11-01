// Stremio addons (the open addon protocol): catalogs, details, streams and subtitles from any
// addon URL the user installs. Cinemeta (catalogues and details) and OpenSubtitles v3 come
// installed; neither needs an account.
import {getJson, pool} from './http.js';
import {read, write} from './store.js';
import {cleanLabel, streamHeaders} from './streams.js';

export const CINEMETA = 'https://v3-cinemeta.strem.io/manifest.json';
export const OPENSUBTITLES = 'https://opensubtitles-v3.strem.io/manifest.json';
const DEFAULTS = [CINEMETA, OPENSUBTITLES];

const base = url => url.replace(/\/manifest\.json(\?.*)?$/, '');
const query = url => (/\?.*$/.exec(url) || [''])[0];
const normalizeUrl = url => url.trim().replace(/^stremio:\/\//i, 'https://').replace(/\/?$/, '')
  .replace(/(\/manifest\.json)?$/, '/manifest.json');

function list() { return read('addons', null) || []; }
function save(addons) { write('addons', addons); }

/** The installed addons with their manifests, defaults fetched on first use. */
export async function installed() {
  let addons = list();
  // The defaults are fetched until they have arrived once. A first start without the network (every 1.0.0
  // on the console, which never had it) saved an empty list, and that kept Cinemeta out for good.
  if (!read('addons', null) || (!addons.length && !read('addons-defaults', false))) {
    const fetched = (await pool(DEFAULTS.map(url => () => fetchManifest(url)))).filter(Boolean);
    if (fetched.length) {
      addons = fetched;
      save(addons);
      write('addons-defaults', true);
    }
  }
  return addons;
}
export const installedNow = () => list();

async function fetchManifest(url) {
  const manifest = await getJson(url);
  if (!manifest?.id || !manifest?.resources) throw new Error('That address is not a Stremio addon');
  return {url, manifest};
}

export async function install(rawUrl) {
  const url = normalizeUrl(rawUrl);
  const addon = await fetchManifest(url);
  const addons = (await installed()).filter(a => a.manifest.id !== addon.manifest.id);
  save([...addons, addon]);
  return addon;
}

export function uninstall(id) { save(list().filter(a => a.manifest.id !== id)); }
export function move(id, delta) {
  const addons = [...list()];
  const i = addons.findIndex(a => a.manifest.id === id);
  const j = i + delta;
  if (i < 0 || j < 0 || j >= addons.length) return;
  [addons[i], addons[j]] = [addons[j], addons[i]];
  save(addons);
}

// A resource the addon serves for this type and id ("stream" for "tt0111161").
function serves(addon, resource, type, id) {
  const m = addon.manifest;
  for (const r of m.resources || []) {
    const name = typeof r === 'string' ? r : r.name;
    if (name !== resource) continue;
    const types = (typeof r === 'object' && r.types) || m.types || [];
    const prefixes = (typeof r === 'object' && r.idPrefixes) || m.idPrefixes;
    if (types.length && !types.includes(type)) continue;
    if (id && prefixes && prefixes.length && !prefixes.some(p => id.startsWith(p))) continue;
    return true;
  }
  return false;
}

const extraPath = extra => {
  const parts = Object.entries(extra).filter(([, v]) => v != null && v !== '')
    .map(([k, v]) => `${k}=${encodeURIComponent(v)}`);
  return parts.length ? `/${parts.join('&')}` : '';
};
const resourceUrl = (addon, resource, type, id, extra = {}) =>
  `${base(addon.url)}/${resource}/${type}/${encodeURIComponent(id)}${extraPath(extra)}.json${query(addon.url)}`;

// --- catalogues -----------------------------------------------------------------------------

/** Every catalogue the addons offer for the home screen (those that need no extra input). */
export async function homeCatalogs() {
  const out = [];
  for (const addon of await installed()) {
    for (const c of addon.manifest.catalogs || []) {
      const required = (c.extra || []).filter(e => e.isRequired).map(e => e.name);
      if (required.length || (c.extraRequired || []).length) continue;
      out.push({addon, type: c.type, id: c.id, name: c.name || c.id,
        title: `${c.name || c.id}${c.type === 'series' ? ' series' : c.type === 'movie' ? ' films' : ''}`});
    }
  }
  return out;
}

export async function catalog(addon, type, id, extra = {}) {
  const data = await getJson(resourceUrl(addon, 'catalog', type, id, extra));
  return (data?.metas || []).map(m => toItem(m, type));
}

export const toItem = (m, type) => ({id: m.id, type: m.type || type, name: m.name, poster: m.poster || null,
  background: m.background || null, logo: m.logo || null, year: parseInt(m.releaseInfo || m.year, 10) || null,
  rating: m.imdbRating || null, description: m.description || '', genres: m.genres || [], tone: tone(m.id), q: {}});

function tone(id) {
  let h = 0;
  for (const ch of String(id)) h = (h * 31 + ch.charCodeAt(0)) >>> 0;
  return h % 8;
}

/** Catalogue search across the addons that support it, merged by id. */
export async function search(text) {
  const tasks = [];
  for (const addon of await installed()) {
    for (const c of addon.manifest.catalogs || []) {
      if (!(c.extra || []).some(e => e.name === 'search') && !(c.extraSupported || []).includes('search')) continue;
      tasks.push(() => catalog(addon, c.type, c.id, {search: text}));
    }
  }
  const seen = new Set();
  return (await pool(tasks)).flat().filter(item => item && !seen.has(item.id) && seen.add(item.id));
}

// --- details --------------------------------------------------------------------------------

const metaCache = new Map();
export const cachedOnlineMeta = id => metaCache.get(id) || null;

export async function meta(type, id) {
  if (metaCache.has(id)) return metaCache.get(id);
  for (const addon of await installed()) {
    if (!serves(addon, 'meta', type, id)) continue;
    try {
      const data = await getJson(resourceUrl(addon, 'meta', type, id));
      if (data?.meta) {
        const m = normalize(data.meta, type);
        metaCache.set(id, m);
        return m;
      }
    } catch { /* the next addon */ }
  }
  return null;
}

function normalize(m, type) {
  const videos = (m.videos || []).map(v => ({id: v.id, season: v.season ?? 0, episode: v.episode ?? v.number ?? 0,
    name: v.name || v.title || '', title: v.name || v.title || '', overview: v.overview || v.description || '',
    thumbnail: v.thumbnail || null, released: v.released || null}))
    .sort((a, b) => a.season - b.season || a.episode - b.episode);
  return {...toItem(m, type), type: m.type || type, description: m.description || '',
    runtime: m.runtime || '', releaseInfo: m.releaseInfo || '', videos,
    seasons: [...new Set(videos.map(v => v.season))].filter(s => s > 0),
    cast: (m.cast || m.credits_cast || []).map(c => (typeof c === 'string' ? c : c.name)).slice(0, 12),
    director: [].concat(m.director || []).join(', '), imdb: /^tt\d+/.test(m.id) ? m.id : m.imdb_id || null,
    trailer: (m.trailerStreams || m.trailers || [])[0]?.ytId || null, links: m.links || []};
}

// --- streams --------------------------------------------------------------------------------

const SIZE = /(\d+(?:\.\d+)?)\s*(GB|MB)/i;

/** Streams for a movie id or an episode id ("tt0944947:1:2") from every addon, in addon order. */
export async function streams(type, id, onAddon) {
  const addons = (await installed()).filter(a => serves(a, 'stream', type, id));
  const results = await pool(addons.map(addon => async () => {
    const data = await getJson(resourceUrl(addon, 'stream', type, id));
    const list = (data?.streams || []).map((s, i) => toStream(addon, s, i)).filter(Boolean);
    onAddon?.(addon.manifest.name, list);
    return list;
  }), 6);
  const failed = addons.filter((_, i) => results[i] === null).map(a => a.manifest.name);
  return {streams: results.flat().filter(Boolean), addons: addons.map(a => a.manifest.name), failed};
}

function toStream(addon, s, i) {
  if (!s.url && !s.infoHash && !s.ytId) return null;
  const name = cleanLabel(s.name || addon.manifest.name);
  const text = cleanLabel(s.title || s.description || '');
  const size = SIZE.exec(text);
  const tags = [];
  if (/2160|4k/i.test(name + text)) tags.push('4K'); else if (/1080/.test(name + text)) tags.push('1080p');
  else if (/720/.test(name + text)) tags.push('720p');
  if (/dolby ?vision|\bdv\b/i.test(text)) tags.push('DV'); else if (/hdr/i.test(text)) tags.push('HDR');
  return {
    id: `${addon.manifest.id}-${i}`, kind: s.infoHash ? 'torrent' : 'addon', addonName: addon.manifest.name,
    label: name.split('\n')[0], detail: text, url: s.url || (s.ytId ? `https://www.youtube.com/watch?v=${s.ytId}` : null),
    infoHash: s.infoHash || null, fileIdx: s.fileIdx ?? null, sources: s.sources || [],
    headers: streamHeaders(s), filename: s.behaviorHints?.filename || null, bingeGroup: s.behaviorHints?.bingeGroup || null,
    size: size ? parseFloat(size[1]) * (/gb/i.test(size[2]) ? 1 : 1 / 1024) : null,
    subtitles: (s.subtitles || []).map(t => ({url: t.url, lang: t.lang || 'und', label: t.lang || 'Subtitles'})),
    badges: tags.map(text => ({text})),
  };
}

// --- subtitles ------------------------------------------------------------------------------

/** Subtitle files the addons know for this title; `extra` may carry videoHash, videoSize, filename. */
export async function subtitles(type, id, extra = {}) {
  const addons = (await installed()).filter(a => serves(a, 'subtitles', type, id));
  const lists = await pool(addons.map(addon => async () => {
    const data = await getJson(resourceUrl(addon, 'subtitles', type, id, extra));
    return (data?.subtitles || []).map(t => ({id: t.id, url: t.url, lang: t.lang || 'und', source: addon.manifest.name}));
  }));
  return lists.flat().filter(Boolean);
}
