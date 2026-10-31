// Playlists opened from a drive or share: M3U/M3U8 (with #EXTINF titles), PLS and XSPF, as Browse
// entries. Relative paths resolve against the playlist's folder. An M3U8 with #EXT-X- tags is an HLS
// stream and plays as one.
import {job} from './native.js';

const AUDIO = /\.(mp3|m4a|aac|flac|wav|ogg|opus|wma|alac|ape|dsf|dff|ac3|eac3|dts|mka|aiff?)(\?|$)/i;

const decode = text => text.replace(/&amp;/g, '&').replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"')
  .replace(/&#(\d+);/g, (_, n) => String.fromCharCode(Number(n)));

function resolve(base, ref) {
  ref = ref.trim();
  if (/^[a-z][a-z0-9+.-]*:/i.test(ref)) return ref.startsWith('file://') ? decodeURIComponent(ref.slice(7)) : ref;
  ref = ref.replace(/\\/g, '/');
  if (ref.startsWith('/')) return ref;
  const parts = base.slice(0, base.lastIndexOf('/')).split('/');
  for (const step of ref.split('/')) {
    if (step === '..') parts.pop();
    else if (step && step !== '.') parts.push(step);
  }
  return parts.join('/');
}

const nameOf = url => decodeURIComponent(url.slice(url.lastIndexOf('/') + 1).split('?')[0]) || url;

/** True for an HLS playlist, which plays directly rather than opening as a list. */
export const isStreamPlaylist = text => /#EXT-X-(TARGETDURATION|STREAM-INF|MEDIA-SEQUENCE)/.test(text);

export function parsePlaylist(url, text) {
  const items = [];
  if (/<playlist[\s>]/i.test(text)) {                       // XSPF
    for (const [, track] of text.matchAll(/<track>([\s\S]*?)<\/track>/gi)) {
      const location = track.match(/<location>([\s\S]*?)<\/location>/i)?.[1];
      const title = track.match(/<title>([\s\S]*?)<\/title>/i)?.[1];
      if (location) items.push({url: resolve(url, decode(location)), title: title && decode(title).trim()});
    }
  } else if (/^\s*\[playlist\]/i.test(text)) {              // PLS
    const files = {}, titles = {};
    for (const line of text.split(/\r?\n/)) {
      const m = line.match(/^(File|Title)(\d+)=(.*)$/i);
      if (m) (m[1].toLowerCase() === 'file' ? files : titles)[m[2]] = m[3];
    }
    for (const n of Object.keys(files).sort((a, b) => a - b)) items.push({url: resolve(url, files[n]), title: titles[n]});
  } else {                                                  // M3U
    let title = null;
    for (const raw of text.split(/\r?\n/)) {
      const line = raw.trim();
      if (!line) continue;
      if (line.startsWith('#EXTINF')) { title = line.slice(line.indexOf(',') + 1).trim() || null; continue; }
      if (line.startsWith('#')) continue;
      items.push({url: resolve(url, line), title});
      title = null;
    }
  }
  return items.map(item => ({name: item.title || nameOf(item.url), url: item.url,
    type: AUDIO.test(item.url) ? 'audio' : 'video'}));
}

/** The playlist's text, from a drive, a share or the web. */
export const readPlaylist = url => job('vfs.text', {url, max: 4 << 20}).then(r => {
  if (r?.error) throw new Error(r.error);
  return r.text;
});
