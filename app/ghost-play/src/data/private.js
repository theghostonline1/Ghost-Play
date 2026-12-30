// What never leaves the console: addresses, logins, tokens and the names of files. clean() blanks them
// in a text on its way into the log or a report. It works twice over: every value the app has saved for
// a share, a server, a list or an account (and everything typed since the start) is looked for as it
// is, and then whatever looks like an address or a key goes too. The engine keeps them out of its own
// lines as they are written (engine/engine/src/eng_log_private.c).
import {read} from './store.js';

// The services Ghost Play itself talks to: which one failed says a lot, and nothing about who asked.
const OURS = new Set(['theghostonline.dev', 'api.real-debrid.com', 'api.alldebrid.com', 'www.premiumize.me', 'api.torbox.app',
  'debrid-link.com', 'plex.tv', 'v3-cinemeta.strem.io', 'opensubtitles-v3.strem.io', 'live.metahub.space', 'api.trakt.tv',
  'api.simkl.com', 'api.introdb.app']);
// "libc.prx" and "app.jsx.bundle" are no servers. A media file is no server either, but it has a name.
const PARTS = new Set(('c cc cpp h hpp js jsx mjs bundle json elf bin prx sprx self log txt old cfg ini xml png jpg jpeg webp bmp gif '
  + 'ttf otf ttc cer crt pem db dat request enqueue').split(' '));
const MEDIA = new Set(('mkv mp4 m4v avi mov wmv ts m2ts mts webm mpg mpeg vob flv ogv rmvb divx asf mxf mp3 m4a aac flac wav ogg opus '
  + 'wma alac ape dsf dff eac3 dts mka aif aiff iso img m3u m3u8 pls xspf cue srt ass ssa vtt sub idx sup smi torrent part').split(' '));

const typed = new Set();
/** Text typed on the console or sent from the phone: private from then on, saved or not. */
export function keepPrivate(...texts) {
  for (const text of texts) if (typeof text === 'string' && text.trim()) typed.add(text.trim());
}

const RECORDS = ['shares', 'iptv', 'servers', 'debrid', 'scrobble', 'feeds', 'device'];
const HARMLESS = new Set(['kind', 'type', 'auth']);

const hostOf = text => text.replace(/^[a-z][a-z0-9+.-]*:\/\//i, '').replace(/^[^/@]*@/, '').replace(/[/?#].*$/, '').replace(/:\d+$/, '');

function values() {
  const found = new Set();
  const add = text => {
    if (text.length < 3 || /^\d{1,3}$/.test(text)) return;
    found.add(text);
    const encoded = encodeURIComponent(text);
    if (encoded !== text) found.add(encoded);
  };
  const take = (text, key) => {
    add(text);
    if (key === 'path') text.split('/').forEach(add);
    else if (/[./:]/.test(text) && !/\s/.test(text)) { const host = hostOf(text); if (/[a-z0-9\]]$/i.test(host) && !OURS.has(host)) add(host); }
  };
  const walk = (value, key) => {
    if (typeof value === 'string') { if (!HARMLESS.has(key)) take(value, key); }
    else if (value && typeof value === 'object') for (const [k, v] of Object.entries(value)) walk(v, k);
  };
  for (const name of RECORDS) walk(read(name, null), '');
  for (const addon of read('addons', null) || []) {   // a manifest is full of ordinary words
    if (typeof addon?.url !== 'string' || OURS.has(hostOf(addon.url))) continue;
    [addon.url, addon.manifest?.id, addon.manifest?.name].forEach(text => { if (typeof text === 'string') take(text, ''); });
  }
  for (const text of typed) take(text, '');
  return [...found].sort((a, b) => b.length - a.length);
}

const fold = text => text.replace(/[A-Z]+/g, part => part.toLowerCase());   // keeps every position, unlike toLowerCase()
const wordy = ch => ch !== undefined && /[A-Za-z0-9]/.test(ch);

function blankValues(text, list) {
  let low = fold(text);
  for (const value of list) {
    const needle = fold(value);
    const first = wordy(needle[0]), last = wordy(needle[needle.length - 1]);
    let out = '', from = 0;
    for (let at = low.indexOf(needle); at >= 0;) {
      const end = at + needle.length;
      if ((first && wordy(low[at - 1])) || (last && wordy(low[end]))) { at = low.indexOf(needle, at + 1); continue; }
      out += `${text.slice(from, at)}<private>`;
      from = end;
      at = low.indexOf(needle, end);
    }
    if (from) { text = out + text.slice(from); low = fold(text); }
  }
  return text;
}

const extensionOf = address => (/\/[^/?#]*(\.[a-z0-9]{2,5})(?:[?#]|$)/i.exec(address) || [])[1] || '';
const digits = text => text.replace(/\D/g, '').length;

/** Whole links first: with only its server blanked, the rest of one would stay. */
function blankLinks(text) {
  if (text.includes('://')) {
    text = text.replace(/\b([a-z][a-z0-9+.-]{1,15}):\/\/([^\s"'<>]+)/gi, (all, scheme, rest) => {
      const host = hostOf(rest);
      return `${scheme}://${OURS.has(host) ? `${host}/` : ''}<address>${extensionOf(rest)}`;
    });
  }
  if (/magnet:/i.test(text)) text = text.replace(/magnet:[^\s"'<>]+/gi, 'magnet:<link>');
  return text.includes('@') ? text.replace(/[\w.+-]+@[\w-]+(?:\.[\w-]+)+/g, '<e-mail>') : text;
}

function blankShapes(text) {
  // A path on a drive runs to the end of the line, names have spaces. Ghost Play's own folders stay.
  if (/\/(?:mnt|data)\//.test(text)) {
    text = text.replace(/(\/mnt\/[a-z]+\d*|\/data)\/(?!ghostplay\b|homebrew\/PPSA99461\b)(?!<)[^\n]*?( is not there any more)?$/gm, '$1/<file>$2');
  }
  text = text.replace(/\b(?!127\.0\.0\.1\b)(?:\d{1,3}\.){3}\d{1,3}\b(?::\d{1,5}\b)?/g, '<address>');
  if (/[0-9a-f]:[0-9a-f]{0,4}:/i.test(text)) {   // a MAC address or IPv6; 12:34:56 is a time
    text = text.replace(/\b(?:[0-9a-f]{2}[:-]){5}[0-9a-f]{2}\b/gi, '<address>')
      .replace(/(?<![\w:.])[0-9a-f:]{6,45}(?![\w:])/gi, all => (/[0-9a-f]/i.test(all) && (all.includes('::') || all.split(':').length > 4) ? '<address>' : all));
  }
  if (/\.[a-z]{2}/i.test(text)) {
    text = text.replace(/(?<![\w./<-])(?:[a-z0-9_-]{1,63}\.)+([a-z]{2,24})(?![\w-]|\.[a-z0-9])(?::\d{1,5}\b)?/gi, (all, end) => {
      const last = end.toLowerCase();
      if (OURS.has(all.toLowerCase()) || PARTS.has(last) || /[a-z][A-Z]/.test(end)) return all;
      return MEDIA.has(last) ? `<file>.${last}` : '<address>';
    });
  }
  text = text.replace(/\b(api[_-]?key|(?:access|refresh|auth)?[_-]?token|password|passwd|pass|pwd|secret|authorization|username|user|login|session[_-]?id|sid|mac)(\s*[=:]\s*)(?!<)("[^"\n]*"|'[^'\n]*'|(?:Bearer |Basic )?[^\s&,;)]+)/gi, '$1$2<private>')
    .replace(/\b(Bearer|Basic) (?!<)[\w.~+/=-]{8,}/g, '$1 <private>')
    .replace(/(\bcode )\d{4}\b/g, '$1<private>');
  // Tokens and info hashes: long, with digits in them. A function's name has a digit or two at most.
  return text.replace(/\b[A-Za-z0-9_-]{20,}\b/g, word => (digits(word) >= 3 && !/^[A-Z0-9]+(?:_[A-Z0-9]+)+$/.test(word)
    || /^[A-Z2-7]{32}$/.test(word) ? '<key>' : word));
}

const blank = (text, list) => blankShapes(blankValues(blankLinks(text), list));

/** A text without anything private in it. */
export const clean = text => blank(String(text), values());

const PART = 8 * 1024;
/** The same for a whole log, a piece at a time so the screen keeps drawing. */
export async function cleanLog(text) {
  const list = values();
  let out = '';
  for (let from = 0; from < text.length;) {
    let to = Math.min(text.length, from + PART);
    if (to < text.length) { const line = text.indexOf('\n', to); to = line < 0 ? text.length : line + 1; }
    out += blank(text.slice(from, to), list);
    from = to;
    await new Promise(resolve => setTimeout(resolve, 0));
  }
  return out;
}
