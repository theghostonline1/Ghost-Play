// HTTP for the online services, over PS5 React's bounded transport (4 MiB per response). Custom
// headers turn the transport's own redirects off, so they are followed here, keeping the headers
// only while the host stays the same.
import {Http} from '@ps5-react/core';

export const USER_AGENT = 'GhostPlay/1.0 (PlayStation 5)';
const MAX = 4 * 1024 * 1024;

const host = url => (/^https?:\/\/([^/?#]+)/i.exec(url) || [])[1] || '';
const resolve = (base, location) => (/^https?:/i.test(location) ? location
  : location.startsWith('/') ? base.replace(/^(https?:\/\/[^/]+).*$/i, '$1') + location
    : base.replace(/[^/]*$/, '') + location);

export const formBody = fields => Object.entries(fields).filter(([, v]) => v != null)
  .map(([k, v]) => `${encodeURIComponent(k)}=${encodeURIComponent(v)}`).join('&');

export class HttpError extends Error {
  constructor(status, url, body) {
    super(`${host(url)} answered ${status}`);
    this.status = status;
    this.body = body;
  }
}

/** One request; `json` or `form` set the body and its type. Resolves with the transport's response. */
export async function request(url, {method = 'GET', headers = {}, body, json, form, maxBytes = MAX, signal} = {}) {
  const h = {...headers};
  let data = body;
  if (json !== undefined) { h['Content-Type'] = 'application/json'; data = JSON.stringify(json); }
  else if (form) { h['Content-Type'] = 'application/x-www-form-urlencoded'; data = formBody(form); }
  const custom = Object.keys(h).length > 0;
  let target = url;
  for (let hop = 0; hop < 6; hop++) {
    const response = await Http.request(target, {method, headers: h, body: data, maxBytes, signal,
      ...(custom ? {followRedirects: false} : {})});
    const location = response.headers.location;
    if (!custom || response.status < 300 || response.status >= 400 || !location) return response;
    const next = resolve(target, location);
    if (host(next) !== host(target)) for (const key of Object.keys(h)) if (/^(authorization|x-|cookie)/i.test(key)) delete h[key];
    if (response.status === 303) { method = 'GET'; data = undefined; }
    target = next;
  }
  throw new Error(`${host(url)} redirected too many times`);
}

export async function getText(url, options) {
  const response = await request(url, options);
  const text = await response.text();
  if (!response.ok) throw new HttpError(response.status, url, text);
  return text;
}

export async function getJson(url, options) {
  const response = await request(url, options);
  const text = await response.text();
  if (!response.ok) throw new HttpError(response.status, url, text);
  try { return text ? JSON.parse(text) : null; } catch { throw new Error(`${host(url)} sent something that is not JSON`); }
}

export const postJson = (url, json, options = {}) => getJson(url, {...options, method: 'POST', json});
export const postForm = (url, form, options = {}) => getJson(url, {...options, method: 'POST', form});

/** Runs `tasks` (functions returning promises) with at most `limit` in flight; failures become null. */
export async function pool(tasks, limit = 4) {
  const out = new Array(tasks.length).fill(null);
  let next = 0;
  const worker = async () => {
    while (next < tasks.length) {
      const i = next++;
      try { out[i] = await tasks[i](); } catch { out[i] = null; }
    }
  };
  await Promise.all(Array.from({length: Math.min(limit, tasks.length)}, worker));
  return out;
}

export const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
