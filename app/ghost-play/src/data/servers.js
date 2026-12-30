// Media servers: Jellyfin and Emby (one API, Quick Connect or a password) and Plex (a PIN at
// plex.tv/link). Libraries browse as folders with artwork; files play directly from the server, with
// the server's transcode as a second copy; position and watched state go back to the server.
import {getJson, request} from './http.js';
import {read, update, newId} from './store.js';
import {PLEX_PRODUCT} from './keys.js';
import {VERSION} from '../version.js';

const deviceId = () => update('device', null, id => id || newId('ps5')) ;
const all = () => read('servers', []);
const save = list => update('servers', [], () => list);
export const servers = () => all();
export const serverById = id => all().find(s => s.id === id) || null;
export const removeServer = id => save(all().filter(s => s.id !== id));
const store = server => save([...all().filter(s => s.id !== server.id), server]);
const TICKS = 10000000;

// --- Jellyfin and Emby ----------------------------------------------------------------------

function mbHeaders(server, token = server.token) {
  const auth = `MediaBrowser Client="Ghost Play", Device="PlayStation 5", DeviceId="${deviceId()}", Version="${VERSION}"`
    + (token ? `, Token="${token}"` : '');
  return server.kind === 'emby'
    ? {'X-Emby-Authorization': auth, ...(token ? {'X-Emby-Token': token} : {}), Accept: 'application/json'}
    : {Authorization: auth, Accept: 'application/json'};
}
const mb = (server, path, options = {}) =>
  getJson(`${server.url}${path}`, {...options, headers: {...mbHeaders(server), ...(options.headers || {})}});
const cleanUrl = url => url.trim().replace(/\/+$/, '').replace(/^(?!https?:\/\/)/i, 'http://');

/** Checks the address and returns {name, version}. */
export async function probe(kind, url) {
  const base = cleanUrl(url);
  if (kind === 'plex') return {name: 'Plex', url: base};
  const info = await getJson(`${base}/System/Info/Public`);
  if (!info?.Id) throw new Error('No server answered at that address');
  return {name: info.ServerName, version: info.Version, url: base};
}

export async function passwordSignIn(kind, url, username, password) {
  const {name, url: base} = await probe(kind, url);
  const server = {id: newId(kind), kind, name, url: base};
  const r = await mb(server, '/Users/AuthenticateByName', {method: 'POST', json: {Username: username, Pw: password}});
  store({...server, token: r.AccessToken, userId: r.User.Id, user: r.User.Name});
  return name;
}

/** Jellyfin Quick Connect: {code, poll()} - the code is approved in another signed-in client. */
export async function quickConnect(url) {
  const {name, url: base} = await probe('jellyfin', url);
  const server = {id: newId('jellyfin'), kind: 'jellyfin', name, url: base};
  const start = await mb(server, '/QuickConnect/Initiate', {method: 'POST'}).catch(() => null);
  if (!start?.Secret) throw new Error('Quick Connect is turned off on this server');
  return {url: `${name} › Quick Connect`, code: start.Code, expiresIn: 600, interval: 3000, async poll() {
    const state = await mb(server, `/QuickConnect/Connect?Secret=${start.Secret}`).catch(() => null);
    if (!state?.Authenticated) return 'waiting';
    const r = await mb(server, '/Users/AuthenticateWithQuickConnect', {method: 'POST', json: {Secret: start.Secret}});
    store({...server, token: r.AccessToken, userId: r.User.Id, user: r.User.Name});
    return 'done';
  }};
}

const mbImage = (server, id, tag, type = 'Primary', size = 450) =>
  (tag ? `${server.url}/Items/${id}/Images/${type}?maxHeight=${size}&tag=${tag}&quality=90` : null);

function mbEntry(server, item) {
  const folder = item.IsFolder || ['CollectionFolder', 'Folder', 'BoxSet', 'Series', 'Season', 'UserView'].includes(item.Type);
  const label = item.Type === 'Episode' ? `${item.IndexNumber ?? ''}. ${item.Name}` : item.Name;
  return {
    type: folder ? 'dir' : 'video', name: label, path: folder ? `/i/${item.Id}` : null, serverItem: item.Id,
    poster: mbImage(server, item.Type === 'Episode' ? item.Id : item.Id, item.ImageTags?.Primary,
      'Primary', item.Type === 'Episode' ? 240 : 450),
    tag: item.ProductionYear ? String(item.ProductionYear) : item.ChildCount ? `${item.ChildCount}` : '',
    resumeAt: (item.UserData?.PlaybackPositionTicks || 0) / TICKS, watched: Boolean(item.UserData?.Played),
    imdb: item.ProviderIds?.Imdb || null, year: item.ProductionYear || null, overview: item.Overview || '',
    season: item.ParentIndexNumber ?? null, episode: item.IndexNumber ?? null, seriesName: item.SeriesName || null,
    size: item.MediaSources?.[0]?.Size ? item.MediaSources[0].Size / 1073741824 : null,
  };
}

const FIELDS = 'Fields=ProductionYear,ProviderIds,Overview,MediaSources,ChildCount&EnableImageTypes=Primary,Backdrop';

// --- Plex -----------------------------------------------------------------------------------

const plexHeaders = (token) => ({'X-Plex-Product': PLEX_PRODUCT, 'X-Plex-Client-Identifier': deviceId(),
  'X-Plex-Device': 'PlayStation 5', 'X-Plex-Platform': 'PlayStation', 'X-Plex-Version': VERSION,
  Accept: 'application/json', ...(token ? {'X-Plex-Token': token} : {})});

export async function plexPin() {
  const pin = await getJson('https://plex.tv/api/v2/pins?strong=false', {method: 'POST', headers: plexHeaders()});
  return {url: 'plex.tv/link', code: pin.code, expiresIn: pin.expiresIn || 900, interval: 2000, async poll() {
    const p = await getJson(`https://plex.tv/api/v2/pins/${pin.id}`, {headers: plexHeaders()}).catch(() => null);
    if (!p?.authToken) return 'waiting';
    await addPlexServers(p.authToken);
    return 'done';
  }};
}

async function addPlexServers(account) {
  const resources = await getJson('https://plex.tv/api/v2/resources?includeHttps=1&includeRelay=1', {headers: plexHeaders(account)});
  const found = (resources || []).filter(r => (r.provides || '').includes('server'));
  if (!found.length) throw new Error('This Plex account has no servers');
  for (const r of found) {
    // Local addresses first, then remote, then Plex's relay; the first that answers is kept.
    const connections = [...r.connections].sort((a, b) => (b.local - a.local) || (a.relay - b.relay));
    let url = null;
    for (const c of connections) {
      const ok = await request(`${c.uri}/identity`, {headers: plexHeaders(r.accessToken)}).then(x => x.ok).catch(() => false);
      if (ok) { url = c.uri; break; }
    }
    if (!url) continue;
    store({id: `plex-${r.clientIdentifier}`, kind: 'plex', name: r.name, url, token: r.accessToken, account,
      connections: connections.map(c => c.uri)});
  }
}

const px = (server, path, options = {}) => getJson(`${server.url}${path}`, {...options, headers: plexHeaders(server.token)});
const plexImage = (server, thumb, w = 300, h = 450) => (thumb
  ? `${server.url}/photo/:/transcode?width=${w}&height=${h}&minSize=1&url=${encodeURIComponent(thumb)}&X-Plex-Token=${server.token}`
  : null);

function plexEntry(server, m) {
  const folder = ['show', 'season', 'artist', 'album', 'collection'].includes(m.type) || m.key?.endsWith('/children');
  const imdb = (m.Guid || []).map(g => g.id).find(g => g.startsWith('imdb://'))?.slice(7) || null;
  return {
    type: folder ? 'dir' : 'video', name: m.type === 'episode' ? `${m.index ?? ''}. ${m.title}` : m.title,
    path: folder ? `/m/${m.ratingKey}` : null, serverItem: m.ratingKey,
    poster: plexImage(server, m.type === 'episode' ? m.thumb : m.thumb || m.parentThumb, m.type === 'episode' ? 427 : 300,
      m.type === 'episode' ? 240 : 450),
    tag: m.year ? String(m.year) : m.leafCount ? `${m.leafCount}` : '', resumeAt: (m.viewOffset || 0) / 1000,
    watched: (m.viewCount || 0) > 0, imdb, year: m.year || null, overview: m.summary || '',
    season: m.parentIndex ?? null, episode: m.index ?? null, seriesName: m.grandparentTitle || null,
    part: m.Media?.[0]?.Part?.[0]?.key || null,
    size: m.Media?.[0]?.Part?.[0]?.size ? m.Media[0].Part[0].size / 1073741824 : null,
  };
}

// --- one interface for the three -------------------------------------------------------------

/** Libraries at '/', a folder's children below it. */
export async function list(server, path = '/') {
  if (server.kind === 'plex') {
    if (path === '/') {
      const d = await px(server, '/library/sections');
      return (d.MediaContainer.Directory || []).map(s => ({type: 'dir', name: s.title, path: `/s/${s.key}`, tag: s.type}));
    }
    const route = path.startsWith('/s/') ? `/library/sections/${path.slice(3)}/all?includeGuids=1`
      : `/library/metadata/${path.slice(3)}/children?includeGuids=1`;
    const d = await px(server, route);
    return (d.MediaContainer.Metadata || []).map(m => plexEntry(server, m));
  }
  const route = path === '/' ? `/Users/${server.userId}/Views`
    : `/Users/${server.userId}/Items?ParentId=${path.slice(3)}&SortBy=ParentIndexNumber,IndexNumber,SortName&${FIELDS}`;
  const d = await mb(server, route);
  return (d.Items || []).map(item => mbEntry(server, item));
}

/** Rows for Home: what is half watched and what was added last, across every server. */
export async function homeRows() {
  const rows = [];
  for (const server of all()) {
    try {
      if (server.kind === 'plex') {
        const onDeck = await px(server, '/library/onDeck?includeGuids=1');
        const recent = await px(server, '/library/recentlyAdded?X-Plex-Container-Size=20&includeGuids=1');
        rows.push({server, title: `Continue on ${server.name}`, items: (onDeck.MediaContainer.Metadata || []).map(m => plexEntry(server, m))});
        rows.push({server, title: `New on ${server.name}`, items: (recent.MediaContainer.Metadata || []).slice(0, 20).map(m => plexEntry(server, m))});
      } else {
        const resume = await mb(server, `/Users/${server.userId}/Items/Resume?Limit=20&${FIELDS}`);
        const latest = await mb(server, `/Users/${server.userId}/Items/Latest?Limit=20&${FIELDS}`);
        rows.push({server, title: `Continue on ${server.name}`, items: (resume.Items || []).map(i => mbEntry(server, i))});
        rows.push({server, title: `New on ${server.name}`, items: (latest || []).map(i => mbEntry(server, i))});
      }
    } catch { /* an offline server just has no rows */ }
  }
  return rows.filter(r => r.items.length);
}

export async function search(text) {
  const out = [];
  for (const server of all()) {
    try {
      if (server.kind === 'plex') {
        const d = await px(server, `/hubs/search?query=${encodeURIComponent(text)}&limit=10&includeGuids=1`);
        for (const hub of d.MediaContainer.Hub || []) for (const m of hub.Metadata || []) {
          if (['movie', 'show', 'episode'].includes(m.type)) out.push({...plexEntry(server, m), server});
        }
      } else {
        const d = await mb(server, `/Users/${server.userId}/Items?searchTerm=${encodeURIComponent(text)}`
          + `&IncludeItemTypes=Movie,Series,Episode&Recursive=true&Limit=20&${FIELDS}`);
        for (const item of d.Items || []) out.push({...mbEntry(server, item), server});
      }
    } catch { /* skip */ }
  }
  return out;
}

/**
 * Copies of a title on the servers: found by name, kept when the server's IMDb id matches (or, when
 * the server has none, the year). Episodes by the show, then season and episode number.
 */
export async function copiesOf({imdb, name, year, season, episode}) {
  const out = [];
  for (const server of all()) {
    try {
      let items = [];
      if (server.kind === 'plex') {
        const sections = (await px(server, '/library/sections')).MediaContainer.Directory || [];
        for (const s of sections.filter(x => (season ? x.type === 'show' : x.type === 'movie'))) {
          const d = await px(server, `/library/sections/${s.key}/all?guid=${encodeURIComponent(`imdb://${imdb}`)}&includeGuids=1`);
          items.push(...(d.MediaContainer.Metadata || []));
        }
        if (season && items[0]) {
          const eps = await px(server, `/library/metadata/${items[0].ratingKey}/allLeaves?includeGuids=1`);
          items = (eps.MediaContainer.Metadata || []).filter(m => m.parentIndex === season && m.index === episode);
        }
        out.push(...items.map(m => ({...plexEntry(server, m), server})));
      } else {
        const d = await mb(server, `/Users/${server.userId}/Items?searchTerm=${encodeURIComponent(name)}&Recursive=true`
          + `&IncludeItemTypes=${season ? 'Series' : 'Movie'}&${FIELDS}`);
        items = (d.Items || []).filter(i => (i.ProviderIds?.Imdb ? i.ProviderIds.Imdb === imdb
          : !year || !i.ProductionYear || Math.abs(i.ProductionYear - year) <= 1));
        if (season && items[0]) {
          const eps = await mb(server, `/Shows/${items[0].Id}/Episodes?UserId=${server.userId}&Season=${season}&${FIELDS}`);
          items = (eps.Items || []).filter(i => i.IndexNumber === episode);
        }
        out.push(...items.map(i => ({...mbEntry(server, i), server})));
      }
    } catch { /* skip */ }
  }
  return out;
}

/** {url, transcodeUrl} for an entry from list(), search() or copiesOf(). */
export function playUrls(server, entry) {
  if (server.kind === 'plex') {
    const token = `X-Plex-Token=${server.token}`;
    return {
      url: entry.part ? `${server.url}${entry.part}?${token}` : null,
      transcodeUrl: `${server.url}/video/:/transcode/universal/start.m3u8?path=${encodeURIComponent(`/library/metadata/${entry.serverItem}`)}`
        + `&protocol=hls&directPlay=0&directStream=1&videoResolution=3840x2160&maxVideoBitrate=40000&${token}`
        + `&X-Plex-Client-Identifier=${deviceId()}&X-Plex-Product=${encodeURIComponent(PLEX_PRODUCT)}`,
    };
  }
  const key = `${server.kind === 'emby' ? 'api_key' : 'ApiKey'}=${server.token}`;
  return {
    url: `${server.url}/Videos/${entry.serverItem}/stream?static=true&${key}`,
    transcodeUrl: `${server.url}/Videos/${entry.serverItem}/master.m3u8?${key}&MediaSourceId=${entry.serverItem}`
      + `&VideoCodec=hevc,h264&AudioCodec=eac3,ac3,aac&MaxStreamingBitrate=60000000&DeviceId=${deviceId()}`
      + `&PlaySessionId=${newId('gp')}`,
  };
}

/** Tells the server where playback is: state 'start' | 'progress' | 'stop', seconds. */
export async function report(server, entry, state, position, duration) {
  try {
    if (server.kind === 'plex') {
      const t = Math.round(position * 1000), d = Math.round(duration * 1000);
      const s = state === 'stop' ? 'stopped' : 'playing';
      await request(`${server.url}/:/timeline?ratingKey=${entry.serverItem}&key=/library/metadata/${entry.serverItem}`
        + `&state=${s}&time=${t}&duration=${d}`, {headers: plexHeaders(server.token)});
      if (state === 'stop' && duration && position / duration > 0.9) {
        await request(`${server.url}/:/scrobble?key=${entry.serverItem}&identifier=com.plexapp.plugins.library`, {headers: plexHeaders(server.token)});
      }
      return;
    }
    const body = {ItemId: entry.serverItem, PositionTicks: Math.round(position * TICKS), PlayMethod: 'DirectStream', CanSeek: true};
    const path = state === 'start' ? '/Sessions/Playing' : state === 'stop' ? '/Sessions/Playing/Stopped' : '/Sessions/Playing/Progress';
    await request(`${server.url}${path}`, {method: 'POST', json: body, headers: mbHeaders(server)});
  } catch { /* the server being away never stops playback */ }
}

export async function setPlayed(server, entry, played) {
  if (server.kind === 'plex') {
    const route = played ? '/:/scrobble' : '/:/unscrobble';
    await request(`${server.url}${route}?key=${entry.serverItem}&identifier=com.plexapp.plugins.library`, {headers: plexHeaders(server.token)});
    return;
  }
  await request(`${server.url}/Users/${server.userId}/PlayedItems/${entry.serverItem}`,
    {method: played ? 'POST' : 'DELETE', headers: mbHeaders(server)});
}
