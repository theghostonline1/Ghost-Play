// Every place Ghost Play can play from, behind one shape. A source lists folders (list) whose
// entries either open further (type 'dir', with their own path) or play: with a url (and headers),
// or with resolve() when the playable address has to be asked for first (debrid links, server
// streams, torrents, Stalker channels).
import {call, job, hasEngine} from './native.js';
import {read, update, newId} from './store.js';
import * as Debrid from './debrid.js';
import * as Servers from './servers.js';
import * as Feeds from './feeds.js';
import {prefs} from '../settings.js';

// --- file kinds -------------------------------------------------------------------------------

const EXT = {
  video: /\.(mkv|mp4|m4v|avi|mov|wmv|ts|m2ts|mts|webm|mpg|mpeg|vob|flv|3gp|ogv|rmvb|divx|asf|y4m|obu|mxf)$/i,
  audio: /\.(mp3|m4a|aac|flac|wav|ogg|opus|wma|alac|ape|dsf|dff|ac3|eac3|dts|mka|aiff?)$/i,
  disc: /\.(iso|img)$/i,
  playlist: /\.(m3u8?|pls|xspf|cue)$/i,
  image: /\.(jpe?g|png|gif|webp|bmp|heic)$/i,
  subtitle: /\.(srt|ass|ssa|vtt|sub|idx|sup|smi)$/i,
  torrent: /\.torrent$/i,
};
export function kindOf(name) {
  for (const [kind, re] of Object.entries(EXT)) if (re.test(name)) return kind;
  return 'other';
}

const sortEntries = entries => entries.sort((a, b) => (a.type === 'dir') !== (b.type === 'dir')
  ? (a.type === 'dir' ? -1 : 1) : a.name.localeCompare(b.name, undefined, {numeric: true, sensitivity: 'base'}));

// --- network shares ---------------------------------------------------------------------------

export const SHARE_KINDS = {
  smb: {name: 'SMB share', icon: 'share', scheme: 'smb', port: 445, needs: ['host', 'path', 'user', 'pass']},
  nfs: {name: 'NFS export', icon: 'share', scheme: 'nfs', port: 0, needs: ['host', 'path']},
  sftp: {name: 'SFTP', icon: 'drive', scheme: 'sftp', port: 22, needs: ['host', 'path', 'user', 'pass']},
  ftp: {name: 'FTP', icon: 'drive', scheme: 'ftp', port: 21, needs: ['host', 'path', 'user', 'pass']},
  ftps: {name: 'FTPS', icon: 'drive', scheme: 'ftps', port: 21, needs: ['host', 'path', 'user', 'pass']},
  webdav: {name: 'WebDAV', icon: 'globe', scheme: 'davs', port: 443, needs: ['host', 'path', 'user', 'pass']},
};
export const shares = () => read('shares', []);
export const removeShare = id => update('shares', [], list => list.filter(s => s.id !== id));

const enc = s => encodeURIComponent(s || '');
const encPath = path => path.split('/').map(part => encodeURIComponent(part)).join('/');

/** "nas.local:4445/Media" with user and password -> smb://user:pass@nas.local:4445/Media/<path> */
export function shareUrl(share, path = '/') {
  const kind = SHARE_KINDS[share.kind];
  let host = share.host.replace(/^[a-z]+:\/\//i, '').replace(/\/+$/, '');
  let base = '';
  const slash = host.indexOf('/');
  if (slash >= 0) { base = host.slice(slash); host = host.slice(0, slash); }
  const scheme = share.kind === 'webdav' ? (share.tls === false ? 'dav' : 'davs') : kind.scheme;
  const auth = share.user ? `${enc(share.domain ? `${share.domain};${share.user}` : share.user)}:${enc(share.pass)}@` : '';
  const full = `${base}/${share.path || ''}/${path}`.replace(/\/+/g, '/');
  return `${scheme}://${auth}${host}${encPath(full)}`;
}

export async function addShare(fields) {
  const share = {id: newId(fields.kind), ...fields};
  share.name = share.name || `${share.host.replace(/^[a-z]+:\/\//i, '')}${share.path ? `/${share.path}` : ''}`;
  await job('vfs.list', {url: shareUrl(share)});  // proves the address and the password
  update('shares', [], list => [...list, share]);
  return share;
}

// --- torrents ---------------------------------------------------------------------------------

/** Adds a magnet or .torrent and resolves with {id, name, files}, waiting for the file list. */
export async function addTorrent(link) {
  const args = /^magnet:/i.test(link) ? {magnet: link} : {url: link};
  await job('torrent.settings', {cacheMB: (prefs.torrentCache || 6) * 1024, seed: Boolean(prefs.keepSeeding)}).catch(() => {});
  const t = await job('torrent.add', {...args, wait: 60});
  if (t.pending) throw new Error(`No peer has sent the file list yet (${t.peers} connected)`);
  return t;
}

/** The playable address of one file of a torrent: torrent://<hash>/<index>. */
export const torrentUrl = (id, index) => `torrent://${id}/${index}`;

/** For an addon stream with an info hash: add it and pick the file the addon meant (or the largest video). */
export async function torrentStream(stream) {
  const trackers = (stream.sources || []).filter(s => s.startsWith('tracker:')).map(s => `&tr=${encodeURIComponent(s.slice(8))}`).join('');
  const t = await addTorrent(`magnet:?xt=urn:btih:${stream.infoHash}${trackers}`);
  let index = stream.fileIdx ?? -1;
  if (stream.filename) index = t.files.findIndex(f => f.name.toLowerCase().endsWith(stream.filename.toLowerCase()));
  if (index < 0 || kindOf(t.files[index]?.name || '') !== 'video') {
    const videos = t.files.filter(f => kindOf(f.name) === 'video').sort((a, b) => b.size - a.size);
    index = videos[0]?.i ?? 0;
  }
  return {url: torrentUrl(t.id, index), torrent: t.id, filename: t.files[index]?.name};
}

// --- IPTV -------------------------------------------------------------------------------------

export const playlists = () => read('iptv', []);
export const removePlaylist = id => update('iptv', [], list => list.filter(p => p.id !== id));
const loaded = new Map();  // playlist id -> load reply (counts, groups, epg)

export async function loadPlaylist(p, force = false) {
  if (!force && loaded.has(p.id)) return loaded.get(p.id);
  const reply = await job('iptv.load', {id: p.id, kind: p.kind, url: p.url, user: p.user, pass: p.pass, mac: p.mac});
  loaded.set(p.id, reply);
  const epg = p.epg || reply.epg;
  if (epg) job('epg.load', {id: p.id, url: epg}).catch(() => {});
  return reply;
}

export async function addPlaylist(fields) {
  const p = {id: newId('iptv'), ...fields};
  const reply = await loadPlaylist(p, true);
  p.name = p.name || (p.kind === 'm3u' ? p.url.replace(/^https?:\/\//, '').split(/[/?]/)[0] : p.url.replace(/^https?:\/\//, '').split(/[:/]/)[0]);
  update('iptv', [], list => [...list, p]);
  return {playlist: p, reply};
}

/** A catch-up address for a programme that started at `start` (s) and lasted `seconds`. */
export function catchupUrl(channel, start, seconds) {
  const p = n => String(n).padStart(2, '0');
  const d = new Date(start * 1000);
  const ymd = `${d.getUTCFullYear()}-${p(d.getUTCMonth() + 1)}-${p(d.getUTCDate())}`;
  const minutes = Math.ceil(seconds / 60);
  if (channel.catchup === 'xc') {
    const m = /^(https?:\/\/[^/]+)\/live\/([^/]+)\/([^/]+)\/(\d+)/.exec(channel.url);
    if (m) return `${m[1]}/timeshift/${m[2]}/${m[3]}/${minutes}/${ymd}:${p(d.getUTCHours())}-${p(d.getUTCMinutes())}/${m[4]}.ts`;
  }
  const end = start + seconds, now = Math.floor(Date.now() / 1000);
  const fill = template => template
    .replace(/\$?\{utc\}|\$\{start\}/g, start).replace(/\$?\{lutc\}|\$\{now\}|\$\{timestamp\}/g, now)
    .replace(/\$?\{utcend\}|\$\{end\}/g, end).replace(/\$?\{duration\}/g, seconds)
    .replace(/\{Y\}/g, d.getUTCFullYear()).replace(/\{m\}/g, p(d.getUTCMonth() + 1)).replace(/\{d\}/g, p(d.getUTCDate()))
    .replace(/\{H\}/g, p(d.getUTCHours())).replace(/\{M\}/g, p(d.getUTCMinutes())).replace(/\{S\}/g, p(d.getUTCSeconds()))
    .replace(/\{offset:1\}/g, now - start);
  if (channel.catchupSource) return /^https?:/.test(channel.catchupSource) ? fill(channel.catchupSource) : channel.url + fill(channel.catchupSource);
  if (channel.catchup === 'append' || channel.catchup === 'shift' || channel.catchup === 'default')
    return `${channel.url}${channel.url.includes('?') ? '&' : '?'}utc=${start}&lutc=${now}`;
  if (channel.catchup === 'flussonic' || channel.catchup === 'fs')
    return channel.url.replace(/\/(index|video|mono)[^/]*\.m3u8.*$/, `/$1-${start}-${seconds}.m3u8`);
  return null;
}

const channelHeaders = c => ({...(c.ua ? {'User-Agent': c.ua} : {}), ...(c.referer ? {Referer: c.referer} : {})});

function channelEntry(p, c) {
  const live = c.kind === 'live';
  return {type: c.kind === 'series' ? 'dir' : 'video', name: c.name, poster: c.logo || null, tag: c.rating ? `★ ${c.rating}` : '',
    path: c.kind === 'series' ? `/show/${c.id}` : null, channel: live ? {...c, playlist: p.id} : null,
    live, url: c.url.startsWith('stalker:') ? null : c.url, headers: channelHeaders(c),
    resolve: c.url.startsWith('stalker:') ? async () => ({url: (await job('iptv.link', {id: p.id, cmd: c.id})).url}) : null};
}

async function listPlaylist(p, path) {
  const info = await loadPlaylist(p);
  const KINDS = [['live', 'Live TV'], ['movie', 'Films'], ['series', 'Series']];
  if (path === '/') {
    const present = KINDS.filter(([k]) => info[k].count);
    if (present.length === 1) return listPlaylist(p, `/${present[0][0]}`);
    return present.map(([k, label]) => ({type: 'dir', name: label, path: `/${k}`, tag: String(info[k].count)}));
  }
  const parts = path.split('/').filter(Boolean);
  if (parts[0] === 'show') {
    const {episodes} = await job('iptv.episodes', {id: p.id, series: parts[1]});
    return episodes.map(e => ({type: 'video', name: `S${e.season}E${String(e.episode).padStart(2, '0')}  ${e.name}`, url: e.url,
      poster: e.image || null, season: e.season, episode: e.episode}));
  }
  const kind = parts[0];
  if (parts.length === 1) {
    const groups = info[kind].groups;
    if (groups.length <= 1) return listPlaylist(p, `/${kind}/${encodeURIComponent(groups[0] || '')}`);
    return [{type: 'dir', name: 'All', path: `/${kind}/*`}, ...groups.map(g => ({type: 'dir', name: g, path: `/${kind}/${encodeURIComponent(g)}`}))];
  }
  const group = parts[1] === '*' ? '' : decodeURIComponent(parts[1]);
  const {items} = await job('iptv.items', {id: p.id, kind, group, limit: 5000});
  return items.map(c => channelEntry(p, c));
}

/** Now and next for channels (by tvg id or name), in the order given; [] where the guide has nothing. */
export async function nowNext(playlistId, channels) {
  try {
    const {channels: out} = await job('epg.now', {id: playlistId, channels: channels.map(c => ({tvg: c.tvg || '', name: c.name}))});
    return out;
  } catch { return channels.map(() => []); }
}
export async function guide(playlistId, channel, from, to) {
  try {
    const {channels: out} = await job('epg.guide', {id: playlistId, from, to, channels: [{tvg: channel.tvg || '', name: channel.name}]});
    return out[0] || [];
  } catch { return []; }
}

// --- the Sources screen ---------------------------------------------------------------------

/** Groups of tiles for the Sources screen, from what the user has added and what the console has. */
export function groups(drives) {
  const out = [{key: 'local', title: 'On this PS5', items: drives}];
  const network = shares().map(s => ({id: s.id, provider: 'share', ref: s, icon: SHARE_KINDS[s.kind].icon, name: s.name,
    tag: SHARE_KINDS[s.kind].name, kind: 'files'}));
  if (hasEngine) network.push({id: 'dlna', provider: 'dlna', icon: 'cast', name: 'DLNA servers', tag: 'On your network', kind: 'files'});
  if (network.length) out.push({key: 'lan', title: 'Network', items: network});
  const servers = Servers.servers().map(s => ({id: s.id, provider: 'server', ref: s, icon: 'server', name: s.name,
    tag: s.kind === 'plex' ? 'Plex' : s.kind === 'emby' ? 'Emby' : 'Jellyfin', good: true, kind: 'files'}));
  if (servers.length) out.push({key: 'servers', title: 'Media servers', items: servers});
  const cloud = Debrid.signedInList().map(id => ({id, provider: 'debrid', ref: id, icon: 'cloud', name: Debrid.DEBRID[id].name,
    tag: 'Signed in', good: true, kind: 'files'}));
  if (hasEngine) cloud.push({id: 'torrents', provider: 'torrents', icon: 'magnet', name: 'Torrents', tag: 'Magnet links', kind: 'files'});
  if (cloud.length) out.push({key: 'cloud', title: 'Debrid and torrents', items: cloud});
  const more = [
    ...playlists().map(p => ({id: p.id, provider: 'iptv', ref: p, icon: 'tv', name: p.name,
      tag: p.kind === 'xtream' ? 'Xtream' : p.kind === 'stalker' ? 'Portal' : 'Playlist', kind: 'files'})),
    ...Feeds.feeds().map(f => ({id: f.id, provider: 'feed', ref: f, icon: 'rss', name: f.name, tag: 'Feed', kind: 'files'})),
    {id: 'link', icon: 'globe', name: 'Open a link', kind: 'link'},
    {id: 'add', icon: 'plus', name: 'Add a source', kind: 'add'},
  ];
  out.push({key: 'more', title: 'Live TV and more', items: more});
  return out;
}

/** The entries of a source at `path` ('/' its top). */
export async function list(source, path = '/') {
  switch (source.provider) {
    case 'share': {
      const {entries} = await job('vfs.list', {url: shareUrl(source.ref, path)});
      return sortEntries(entries.map(e => ({type: e.dir ? 'dir' : kindOf(e.name) === 'other' ? 'file' : kindOf(e.name), name: e.name,
        path: e.dir ? `${path === '/' ? '' : path}/${e.name}` : null, size: e.size > 0 ? e.size / 1073741824 : null,
        url: e.dir ? null : shareUrl(source.ref, `${path}/${e.name}`)})));
    }
    case 'dlna': {
      const {entries} = await job('vfs.list', {url: path === '/' ? 'dlna://' : `dlna:/${path}`});
      return entries.map(e => ({type: e.dir ? 'dir' : /^audio/.test(e.mime || '') ? 'audio' : 'video', name: e.name,
        path: e.dir ? e.url.slice('dlna:/'.length) : null, url: e.dir ? null : e.url, size: e.size > 0 ? e.size / 1073741824 : null}));
    }
    case 'server': {
      const server = source.ref;
      return (await Servers.list(server, path)).map(e => ({...e, server,
        resolve: e.type === 'dir' ? null : async () => ({url: Servers.playUrls(server, e).url, transcodeUrl: Servers.playUrls(server, e).transcodeUrl})}));
    }
    case 'debrid': {
      const id = source.ref;
      return (await Debrid.list(id, path)).map(e => ({...e, resolve: e.type === 'dir' ? null : async () => ({url: await Debrid.linkFor(id, e)})}));
    }
    case 'torrents': {
      if (path === '/') {
        const {torrents} = await job('torrent.list');
        return torrents.map(t => ({type: 'dir', name: t.name || t.id, path: `/${t.id}`,
          tag: t.meta ? `${t.peers} peers · ${Math.round(t.down / 1024)} KB/s` : 'Finding peers'}));
      }
      const id = path.slice(1);
      const t = await job('torrent.add', {magnet: `magnet:?xt=urn:btih:${id}`, wait: 30});
      return (t.files || []).map(f => ({type: kindOf(f.name) === 'other' ? 'file' : kindOf(f.name), name: f.name.split('/').pop(),
        size: f.size / 1073741824, url: torrentUrl(t.id, f.i)}));
    }
    case 'iptv': return listPlaylist(source.ref, path);
    case 'feed': return (await Feeds.items(source.ref)).map(e => ({...e}));
    default: {
      const listing = call('browse', {path: path === '/' ? source.path : `${source.path}${path}`});
      if (listing.error) throw new Error(listing.error);
      const full = path === '/' ? source.path : `${source.path}${path}`;
      return listing.entries.map(e => ({...e, path: e.type === 'dir' ? `${path === '/' ? '' : path}/${e.name}` : null, url: `${full}/${e.name}`}));
    }
  }
}

export function removeSource(source) {
  if (source.provider === 'share') removeShare(source.id);
  else if (source.provider === 'server') Servers.removeServer(source.id);
  else if (source.provider === 'debrid') Debrid.signOut(source.id);
  else if (source.provider === 'iptv') removePlaylist(source.id);
  else if (source.provider === 'feed') Feeds.removeFeed(source.id);
}
