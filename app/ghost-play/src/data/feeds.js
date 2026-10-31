// RSS and Atom video feeds (podcasts, channels, archive.org collections): each item with an
// enclosure or media link becomes a playable file, newest first.
import {getText} from './http.js';
import {read, update, newId} from './store.js';

export const feeds = () => read('feeds', []);
export const removeFeed = id => update('feeds', [], list => list.filter(f => f.id !== id));

const decode = text => text.replace(/<!\[CDATA\[([\s\S]*?)\]\]>/g, '$1').replace(/&lt;/g, '<').replace(/&gt;/g, '>')
  .replace(/&quot;/g, '"').replace(/&#39;|&apos;/g, "'").replace(/&#(\d+);/g, (_, n) => String.fromCodePoint(+n))
  .replace(/&amp;/g, '&').trim();
const tag = (xml, name) => { const m = new RegExp(`<${name}(?:\\s[^>]*)?>([\\s\\S]*?)</${name}>`, 'i').exec(xml); return m ? decode(m[1]) : ''; };
const attr = (xml, name, a) => { const m = new RegExp(`<${name}\\s[^>]*?${a}=["']([^"']+)["']`, 'i').exec(xml); return m ? decode(m[1]) : ''; };
const MEDIA = /\.(mp4|m4v|mkv|webm|mov|mp3|m4a|aac|ogg|opus|flac|m3u8|ts)(\?|$)/i;

export function parse(xml) {
  const title = tag(xml.replace(/<(item|entry)[\s\S]*$/i, ''), 'title') || 'Feed';
  const image = attr(xml, 'itunes:image', 'href') || tag(tag(xml, 'image'), 'url') || null;
  const blocks = xml.match(/<(item|entry)[\s>][\s\S]*?<\/(item|entry)>/gi) || [];
  const items = [];
  for (const b of blocks) {
    const url = attr(b, 'enclosure', 'url') || attr(b, 'media:content', 'url')
      || (/<link[^>]+rel=["']enclosure["'][^>]*href=["']([^"']+)/i.exec(b) || [])[1]
      || [tag(b, 'link'), attr(b, 'link', 'href')].find(u => MEDIA.test(u)) || '';
    if (!url) continue;
    const kind = /audio\//.test(attr(b, 'enclosure', 'type')) || /\.(mp3|m4a|aac|ogg|opus|flac)(\?|$)/i.test(url) ? 'audio' : 'video';
    const date = Date.parse(tag(b, 'pubDate') || tag(b, 'published') || tag(b, 'updated')) || 0;
    items.push({type: kind, name: tag(b, 'title') || url.split('/').pop(), url: decode(url), date,
      poster: attr(b, 'media:thumbnail', 'url') || attr(b, 'itunes:image', 'href') || image,
      overview: tag(b, 'description').replace(/<[^>]+>/g, '').slice(0, 400),
      tag: date ? new Date(date).toISOString().slice(0, 10) : ''});
  }
  items.sort((a, b) => b.date - a.date);
  return {title, image, items};
}

export async function addFeed(url) {
  const clean = url.trim().replace(/^(?!https?:\/\/)/i, 'https://');
  const {title, items} = parse(await getText(clean));
  if (!items.length) throw new Error('That feed has no video or audio');
  const feed = {id: newId('feed'), name: title, url: clean};
  update('feeds', [], list => [...list.filter(f => f.url !== clean), feed]);
  return feed;
}

export async function items(feed) { return parse(await getText(feed.url)).items; }
