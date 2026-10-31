// Debrid services: sign-in, the account's cloud (torrents and downloads) as folders, and turning a
// torrent from an addon into a direct link. Real-Debrid signs in with a device code and AllDebrid
// with a PIN, both without a registered app; Premiumize, TorBox and Debrid-Link take the account's
// API key, typed here or sent from the companion page.
import {getJson, request, formBody, wait} from './http.js';
import {read, update} from './store.js';
import {ALLDEBRID_AGENT, REAL_DEBRID_OPEN_SOURCE_ID} from './keys.js';

export const DEBRID = {
  realdebrid: {name: 'Real-Debrid', short: 'RD', auth: 'device'},
  alldebrid: {name: 'AllDebrid', short: 'AD', auth: 'pin'},
  premiumize: {name: 'Premiumize', short: 'PM', auth: 'key', keyUrl: 'premiumize.me/account'},
  torbox: {name: 'TorBox', short: 'TB', auth: 'key', keyUrl: 'torbox.app/settings'},
  debridlink: {name: 'Debrid-Link', short: 'DL', auth: 'key', keyUrl: 'debrid-link.com/webapp/apikey'},
};

const accounts = () => read('debrid', {});
const account = id => accounts()[id] || null;
const setAccount = (id, value) => update('debrid', {}, all => {
  const next = {...all};
  if (value) next[id] = value; else delete next[id];
  return next;
});
export const signedIn = id => Boolean(account(id));
export const signedInList = () => Object.keys(DEBRID).filter(signedIn);
export const signOut = id => setAccount(id, null);

const magnetOf = (hash, name) => `magnet:?xt=urn:btih:${hash}${name ? `&dn=${encodeURIComponent(name)}` : ''}`;
const VIDEO = /\.(mkv|mp4|m4v|avi|mov|wmv|ts|m2ts|webm|mpg|mpeg|flv|iso)$/i;

// --- Real-Debrid ----------------------------------------------------------------------------

const RD = 'https://api.real-debrid.com';
async function rdToken() {
  const a = account('realdebrid');
  if (!a) throw new Error('Sign in to Real-Debrid first');
  if (Date.now() < a.expires - 60000) return a.token;
  const t = await getJson(`${RD}/oauth/v2/token`, {method: 'POST', form: {client_id: a.clientId,
    client_secret: a.clientSecret, code: a.refresh, grant_type: 'http://oauth.net/grant_type/device/1.0'}});
  setAccount('realdebrid', {...a, token: t.access_token, refresh: t.refresh_token, expires: Date.now() + t.expires_in * 1000});
  return t.access_token;
}
async function rd(path, {method = 'GET', form} = {}) {
  const response = await request(`${RD}/rest/1.0${path}`, {method, form, headers: {Authorization: `Bearer ${await rdToken()}`}});
  const text = await response.text();
  if (!response.ok) {
    let message = text;
    try { message = JSON.parse(text).error || text; } catch { /* plain text */ }
    throw new Error(`Real-Debrid: ${message || response.status}`);
  }
  return text ? JSON.parse(text) : null;
}

// --- AllDebrid ------------------------------------------------------------------------------

const AD = 'https://api.alldebrid.com';
async function ad(path, params = {}, method = 'GET') {
  const a = account('alldebrid');
  if (!a) throw new Error('Sign in to AllDebrid first');
  const query = formBody({agent: ALLDEBRID_AGENT, ...params});
  const data = method === 'GET'
    ? await getJson(`${AD}${path}?${query}`, {headers: {Authorization: `Bearer ${a.token}`}})
    : await getJson(`${AD}${path}`, {method: 'POST', body: query, headers: {Authorization: `Bearer ${a.token}`,
      'Content-Type': 'application/x-www-form-urlencoded'}});
  if (data?.status !== 'success') throw new Error(`AllDebrid: ${data?.error?.message || 'request failed'}`);
  return data.data;
}

// --- Premiumize, TorBox, Debrid-Link ----------------------------------------------------------

const PM = 'https://www.premiumize.me/api';
async function pm(path, params = {}, method = 'GET') {
  const key = account('premiumize')?.token;
  const query = formBody({apikey: key, ...params});
  const data = method === 'GET' ? await getJson(`${PM}${path}?${query}`)
    : await getJson(`${PM}${path}`, {method: 'POST', body: query, headers: {'Content-Type': 'application/x-www-form-urlencoded'}});
  if (data?.status === 'error') throw new Error(`Premiumize: ${data.message}`);
  return data;
}

const TB = 'https://api.torbox.app/v1/api';
async function tb(path, {method = 'GET', fields} = {}) {
  const key = account('torbox')?.token;
  const options = {method, headers: {Authorization: `Bearer ${key}`}};
  if (fields) {  // TorBox takes multipart forms
    const boundary = `----ghostplay${Date.now()}`;
    options.body = Object.entries(fields).map(([k, v]) =>
      `--${boundary}\r\nContent-Disposition: form-data; name="${k}"\r\n\r\n${v}\r\n`).join('') + `--${boundary}--\r\n`;
    options.headers['Content-Type'] = `multipart/form-data; boundary=${boundary}`;
  }
  const data = await getJson(`${TB}${path}`, options);
  if (data?.success === false) throw new Error(`TorBox: ${data.detail || data.error}`);
  return data?.data;
}

const DL = 'https://debrid-link.com/api/v2';
async function dl(path, {method = 'GET', form} = {}) {
  const key = account('debridlink')?.token;
  const data = await getJson(`${DL}${path}`, {method, form, headers: {Authorization: `Bearer ${key}`}});
  if (!data?.success) throw new Error(`Debrid-Link: ${data?.error || 'request failed'}`);
  return data.value;
}

// --- sign-in --------------------------------------------------------------------------------

/** Starts a sign-in: {url, code, expiresIn, poll()} where poll resolves 'waiting' or 'done'. */
export async function startSignIn(id) {
  if (id === 'realdebrid') {
    const c = await getJson(`${RD}/oauth/v2/device/code?client_id=${REAL_DEBRID_OPEN_SOURCE_ID}&new_credentials=yes`);
    return {url: c.verification_url.replace(/^https?:\/\//, ''), code: c.user_code, expiresIn: c.expires_in,
      interval: c.interval * 1000, async poll() {
        const cred = await getJson(`${RD}/oauth/v2/device/credentials?client_id=${REAL_DEBRID_OPEN_SOURCE_ID}&code=${c.device_code}`)
          .catch(() => null);
        if (!cred?.client_secret) return 'waiting';
        const t = await getJson(`${RD}/oauth/v2/token`, {method: 'POST', form: {client_id: cred.client_id,
          client_secret: cred.client_secret, code: c.device_code, grant_type: 'http://oauth.net/grant_type/device/1.0'}});
        setAccount('realdebrid', {clientId: cred.client_id, clientSecret: cred.client_secret, token: t.access_token,
          refresh: t.refresh_token, expires: Date.now() + t.expires_in * 1000});
        return 'done';
      }};
  }
  if (id === 'alldebrid') {
    const p = (await getJson(`${AD}/v4/pin/get?agent=${ALLDEBRID_AGENT}`)).data;
    return {url: p.base_url.replace(/^https?:\/\//, ''), code: p.pin, expiresIn: p.expires_in, interval: 5000,
      async poll() {
        const r = await getJson(`${AD}/v4/pin/check?agent=${ALLDEBRID_AGENT}&check=${p.check}&pin=${p.pin}`).catch(() => null);
        if (!r?.data?.activated || !r.data.apikey) return 'waiting';
        setAccount('alldebrid', {token: r.data.apikey});
        return 'done';
      }};
  }
  throw new Error(`${DEBRID[id]?.name || id} signs in with an API key`);
}

/** Saves an API key after checking it with the service. */
export async function signInWithKey(id, key) {
  const before = account(id);
  setAccount(id, {token: key.trim()});
  try {
    await info(id);
  } catch (e) {
    setAccount(id, before);
    throw new Error(`${DEBRID[id].name} did not accept that key`);
  }
}

/** {user, premium, expires (ms or null)} */
export async function info(id) {
  if (id === 'realdebrid') {
    const u = await rd('/user');
    return {user: u.username, premium: u.type === 'premium', expires: u.expiration ? Date.parse(u.expiration) : null};
  }
  if (id === 'alldebrid') {
    const u = (await ad('/v4/user')).user;
    return {user: u.username, premium: u.isPremium, expires: u.premiumUntil ? u.premiumUntil * 1000 : null};
  }
  if (id === 'premiumize') {
    const u = await pm('/account/info');
    if (u.status !== 'success') throw new Error('Premiumize refused the key');
    return {user: String(u.customer_id), premium: (u.premium_until || 0) * 1000 > Date.now(), expires: (u.premium_until || 0) * 1000};
  }
  if (id === 'torbox') {
    const u = await tb('/user/me');
    return {user: u.email, premium: u.plan > 0, expires: u.premium_expires_at ? Date.parse(u.premium_expires_at) : null};
  }
  if (id === 'debridlink') {
    const u = await dl('/account/infos');
    return {user: u.pseudo || u.email, premium: u.accountType > 0, expires: u.premiumLeft ? Date.now() + u.premiumLeft * 1000 : null};
  }
  throw new Error(`unknown service ${id}`);
}

// --- the cloud as folders -------------------------------------------------------------------

const entry = (name, extra) => ({name, ...extra});
const sizeOf = bytes => (bytes ? bytes / 1073741824 : null);

/** Folders and files of the account: '/' lists torrents and downloads, '/t/<id>' a torrent's files. */
export async function list(id, path = '/') {
  if (id === 'realdebrid') {
    if (path === '/') {
      const torrents = await rd('/torrents?limit=100');
      return torrents.map(t => entry(t.filename, {type: 'dir', path: `/t/${t.id}`,
        tag: t.status === 'downloaded' ? `${Math.round(t.bytes / 1e9 * 10) / 10} GB` : `${t.status} ${t.progress}%`}));
    }
    const t = await rd(`/torrents/info/${path.slice(3)}`);
    const files = t.files.filter(f => f.selected);
    return files.map((f, i) => entry(f.path.split('/').pop(), {type: VIDEO.test(f.path) ? 'video' : 'other',
      size: sizeOf(f.bytes), debridLink: t.links[i] || null}));
  }
  if (id === 'alldebrid') {
    if (path === '/') {
      const {magnets} = await ad('/v4.1/magnet/status', {}, 'POST');
      return [].concat(magnets || []).map(m => entry(m.filename, {type: 'dir', path: `/t/${m.id}`,
        tag: m.statusCode === 4 ? `${Math.round(m.size / 1e9 * 10) / 10} GB` : m.status}));
    }
    const {magnets} = await ad('/v4/magnet/files', {'id[]': path.slice(3)});
    const out = [];
    const walk = (nodes, prefix = '') => {
      for (const n of nodes || []) {
        if (n.e) walk(n.e, `${prefix}${n.n}/`);
        else out.push(entry(n.n, {type: VIDEO.test(n.n) ? 'video' : 'other', size: sizeOf(n.s), debridLink: n.l}));
      }
    };
    walk(magnets?.[0]?.files);
    return out;
  }
  if (id === 'premiumize') {
    const data = await pm('/folder/list', path === '/' ? {} : {id: path.slice(3)});
    return (data.content || []).map(c => (c.type === 'folder'
      ? entry(c.name, {type: 'dir', path: `/f/${c.id}`})
      : entry(c.name, {type: VIDEO.test(c.name) ? 'video' : 'other', size: sizeOf(c.size), url: c.stream_link || c.link})));
  }
  if (id === 'torbox') {
    if (path === '/') {
      const torrents = await tb('/torrents/mylist?bypass_cache=true');
      return (torrents || []).map(t => entry(t.name, {type: 'dir', path: `/t/${t.id}`,
        tag: t.download_finished ? `${Math.round(t.size / 1e9 * 10) / 10} GB` : `${Math.round((t.progress || 0) * 100)}%`}));
    }
    const t = await tb(`/torrents/mylist?id=${path.slice(3)}&bypass_cache=true`);
    return (t.files || []).map(f => entry(f.short_name || f.name, {type: VIDEO.test(f.name) ? 'video' : 'other',
      size: sizeOf(f.size), torbox: {torrent: t.id, file: f.id}}));
  }
  if (id === 'debridlink') {
    if (path === '/') {
      const torrents = await dl('/seedbox/list?perPage=50');
      return (torrents || []).map(t => entry(t.name, {type: 'dir', path: `/t/${t.id}`,
        tag: t.downloadPercent >= 100 ? `${Math.round(t.totalSize / 1e9 * 10) / 10} GB` : `${t.downloadPercent}%`}));
    }
    const [t] = await dl(`/seedbox/list?ids=${path.slice(3)}`);
    return (t?.files || []).map(f => entry(f.name, {type: VIDEO.test(f.name) ? 'video' : 'other', size: sizeOf(f.size), url: f.downloadUrl}));
  }
  return [];
}

/** A direct, playable link for a file listed by list(). */
export async function linkFor(id, file) {
  if (file.url) return file.url;
  if (id === 'realdebrid') return (await rd('/unrestrict/link', {method: 'POST', form: {link: file.debridLink}})).download;
  if (id === 'alldebrid') return (await ad('/v4/link/unlock', {link: file.debridLink})).link;
  if (id === 'torbox') {
    const key = account('torbox')?.token;
    return tb(`/torrents/requestdl?token=${key}&torrent_id=${file.torbox.torrent}&file_id=${file.torbox.file}&redirect=false`);
  }
  throw new Error('This file has no link');
}

// --- torrents from addons -------------------------------------------------------------------

function pick(files, {fileIdx, filename}) {
  const videos = files.filter(f => VIDEO.test(f.name));
  if (filename) {
    const named = files.find(f => f.name.toLowerCase() === filename.toLowerCase())
      || files.find(f => f.name.toLowerCase().endsWith(filename.toLowerCase()));
    if (named) return named;
  }
  if (fileIdx != null && files[fileIdx] && VIDEO.test(files[fileIdx].name)) return files[fileIdx];
  return videos.sort((a, b) => (b.size || 0) - (a.size || 0))[0] || null;
}

/**
 * Adds the torrent to the account and resolves with {url, filename} once the service has it (at
 * once when it is cached). `onProgress(text)` reports while the service downloads; gives up after
 * `timeout` ms with an error that says how far it got.
 */
export async function resolveTorrent(id, stream, {onProgress, timeout = 25000} = {}) {
  const magnet = magnetOf(stream.infoHash, stream.filename);
  const until = Date.now() + timeout;
  if (id === 'realdebrid') {
    const added = await rd('/torrents/addMagnet', {method: 'POST', form: {magnet}});
    let t = await rd(`/torrents/info/${added.id}`);
    if (t.status === 'waiting_files_selection') {
      const files = t.files.map((f, i) => ({name: f.path.split('/').pop(), size: f.bytes, id: f.id, i}));
      const chosen = pick(files, stream);
      await rd(`/torrents/selectFiles/${added.id}`, {method: 'POST', form: {files: chosen ? String(chosen.id) : 'all'}});
    }
    for (;;) {
      t = await rd(`/torrents/info/${added.id}`);
      if (t.status === 'downloaded' && t.links.length) {
        const selected = t.files.filter(f => f.selected).map((f, i) => ({name: f.path.split('/').pop(), size: f.bytes, link: t.links[i]}));
        const chosen = pick(selected, {...stream, fileIdx: null}) || selected[0];
        const u = await rd('/unrestrict/link', {method: 'POST', form: {link: chosen.link}});
        return {url: u.download, filename: u.filename};
      }
      if (/error|dead|virus|magnet_error/.test(t.status)) throw new Error(`Real-Debrid: ${t.status.replace('_', ' ')}`);
      if (Date.now() > until) throw new Error(`Real-Debrid is still downloading it (${t.progress}%)`);
      onProgress?.(`Real-Debrid ${t.status.replace('_', ' ')} ${t.progress || 0}%`);
      await wait(2000);
    }
  }
  if (id === 'alldebrid') {
    const up = await ad('/v4/magnet/upload', {'magnets[]': magnet});
    const magnetId = up.magnets?.[0]?.id;
    if (!magnetId) throw new Error(`AllDebrid: ${up.magnets?.[0]?.error?.message || 'magnet refused'}`);
    for (;;) {
      const {magnets} = await ad('/v4.1/magnet/status', {id: magnetId}, 'POST');
      const m = Array.isArray(magnets) ? magnets[0] : magnets;
      if (m?.statusCode === 4) {
        const files = await list('alldebrid', `/t/${magnetId}`);
        const chosen = pick(files, stream);
        if (!chosen) throw new Error('AllDebrid: no video in this torrent');
        return {url: await linkFor('alldebrid', chosen), filename: chosen.name};
      }
      if (m?.statusCode > 4) throw new Error(`AllDebrid: ${m.status}`);
      if (Date.now() > until) throw new Error(`AllDebrid is still downloading it`);
      onProgress?.(`AllDebrid ${m?.status || 'queued'}`);
      await wait(2000);
    }
  }
  if (id === 'premiumize') {
    const data = await pm('/transfer/directdl', {src: magnet}, 'POST');
    if (data.status === 'success' && data.content?.length) {
      const files = data.content.map(c => ({name: c.path.split('/').pop(), size: c.size, url: c.stream_link || c.link}));
      const chosen = pick(files, stream);
      return {url: chosen.url, filename: chosen.name};
    }
    await pm('/transfer/create', {src: magnet}, 'POST');
    throw new Error('Premiumize does not have it yet; it is downloading to your cloud');
  }
  if (id === 'torbox') {
    const created = await tb('/torrents/createtorrent', {method: 'POST', fields: {magnet, seed: '3', allow_zip: 'false'}});
    const torrentId = created.torrent_id;
    for (;;) {
      const t = await tb(`/torrents/mylist?id=${torrentId}&bypass_cache=true`);
      if (t?.download_finished || t?.download_present) {
        const files = (t.files || []).map(f => ({name: f.short_name || f.name, size: f.size, id: f.id}));
        const chosen = pick(files, stream);
        return {url: await linkFor('torbox', {torbox: {torrent: torrentId, file: chosen.id}}), filename: chosen.name};
      }
      if (Date.now() > until) throw new Error(`TorBox is still downloading it (${Math.round((t?.progress || 0) * 100)}%)`);
      onProgress?.(`TorBox ${t?.download_state || 'queued'} ${Math.round((t?.progress || 0) * 100)}%`);
      await wait(2000);
    }
  }
  if (id === 'debridlink') {
    const t = await dl('/seedbox/add', {method: 'POST', form: {url: magnet, async: 'true'}});
    for (;;) {
      const [s] = await dl(`/seedbox/list?ids=${t.id}`);
      if (s?.downloadPercent >= 100) {
        const files = s.files.map(f => ({name: f.name, size: f.size, url: f.downloadUrl}));
        const chosen = pick(files, stream);
        return {url: chosen.url, filename: chosen.name};
      }
      if (Date.now() > until) throw new Error(`Debrid-Link is still downloading it (${s?.downloadPercent || 0}%)`);
      onProgress?.(`Debrid-Link ${s?.downloadPercent || 0}%`);
      await wait(2000);
    }
  }
  throw new Error(`unknown service ${id}`);
}
