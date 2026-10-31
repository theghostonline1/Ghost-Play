// Trakt and SIMKL: device-code / PIN sign-in, then what is played is scrobbled (start, pause,
// stop with progress) and watched state can be read back. Both need the app's client id (keys.js);
// without one the service is not offered.
import {getJson, request} from './http.js';
import {read, update} from './store.js';
import {KEYS} from './keys.js';

export const SCROBBLERS = {
  trakt: {name: 'Trakt', available: () => Boolean(KEYS.traktId && KEYS.traktSecret)},
  simkl: {name: 'SIMKL', available: () => Boolean(KEYS.simklId)},
};
const tokens = () => read('scrobble', {});
const setToken = (id, value) => update('scrobble', {}, all => { const n = {...all}; if (value) n[id] = value; else delete n[id]; return n; });
export const signedIn = id => Boolean(tokens()[id]);
export const signOut = id => setToken(id, null);

const TRAKT = 'https://api.trakt.tv';
const traktHeaders = token => ({'trakt-api-version': '2', 'trakt-api-key': KEYS.traktId,
  ...(token ? {Authorization: `Bearer ${token}`} : {})});
const SIMKL = 'https://api.simkl.com';
const simklHeaders = token => ({'simkl-api-key': KEYS.simklId, ...(token ? {Authorization: `Bearer ${token}`} : {})});

export async function startSignIn(id) {
  if (id === 'trakt') {
    const c = await getJson(`${TRAKT}/oauth/device/code`, {method: 'POST', json: {client_id: KEYS.traktId}});
    return {url: c.verification_url.replace(/^https?:\/\//, ''), code: c.user_code, expiresIn: c.expires_in,
      interval: c.interval * 1000, async poll() {
        const r = await request(`${TRAKT}/oauth/device/token`, {method: 'POST',
          json: {code: c.device_code, client_id: KEYS.traktId, client_secret: KEYS.traktSecret}});
        if (r.status !== 200) return 'waiting';
        const t = await r.json();
        setToken('trakt', {token: t.access_token, refresh: t.refresh_token, expires: Date.now() + t.expires_in * 1000});
        return 'done';
      }};
  }
  const c = await getJson(`${SIMKL}/oauth/pin?client_id=${KEYS.simklId}&redirect=urn:ietf:wg:oauth:2.0:oob`);
  return {url: c.verification_url.replace(/^https?:\/\//, ''), code: c.user_code, expiresIn: c.expires_in,
    interval: (c.interval || 5) * 1000, async poll() {
      const r = await getJson(`${SIMKL}/oauth/pin/${c.user_code}?client_id=${KEYS.simklId}`).catch(() => null);
      if (!r?.access_token) return 'waiting';
      setToken('simkl', {token: r.access_token});
      return 'done';
    }};
}

async function traktToken() {
  const t = tokens().trakt;
  if (!t) return null;
  if (Date.now() < t.expires - 86400000) return t.token;
  const r = await getJson(`${TRAKT}/oauth/token`, {method: 'POST', json: {refresh_token: t.refresh, client_id: KEYS.traktId,
    client_secret: KEYS.traktSecret, redirect_uri: 'urn:ietf:wg:oauth:2.0:oob', grant_type: 'refresh_token'}});
  setToken('trakt', {token: r.access_token, refresh: r.refresh_token, expires: Date.now() + r.expires_in * 1000});
  return r.access_token;
}

// What is playing, as both services name it: a movie by IMDb id, or an episode of a show.
const body = ({imdb, season, episode}, progress) => (season
  ? {show: {ids: {imdb}}, episode: {season, number: episode}, progress}
  : {movie: {ids: {imdb}}, progress});

/** state: 'start' | 'pause' | 'stop'; progress 0-100. Silent when nothing is signed in or ids are missing. */
export async function scrobble(state, what, progress) {
  if (!what?.imdb) return;
  const p = Math.max(0, Math.min(100, progress));
  try {
    if (signedIn('trakt') && SCROBBLERS.trakt.available()) {
      await request(`${TRAKT}/scrobble/${state}`, {method: 'POST', json: body(what, p), headers: traktHeaders(await traktToken())});
    }
    if (signedIn('simkl') && SCROBBLERS.simkl.available()) {
      await request(`${SIMKL}/scrobble/${state}`, {method: 'POST', json: body(what, p), headers: simklHeaders(tokens().simkl.token)});
    }
  } catch { /* scrobbling never interrupts playback */ }
}

/** The Trakt watchlist as catalogue items (Home row), or [] when not signed in. */
export async function watchlist() {
  if (!signedIn('trakt') || !SCROBBLERS.trakt.available()) return [];
  const list = await getJson(`${TRAKT}/sync/watchlist?extended=full`, {headers: traktHeaders(await traktToken())});
  return list.map(e => e.movie || e.show).filter(x => x?.ids?.imdb).map(x => ({id: x.ids.imdb, type: x.title && e2type(x),
    name: x.title, year: x.year, poster: null, tone: 0, q: {}}));
}
const e2type = x => (x.aired_episodes != null ? 'series' : 'movie');
