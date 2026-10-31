// Bookmarks: moments the viewer marked in a title, kept per title (or per episode) and listed in
// the player's More panel.
import {read, update} from './store.js';

const NAME = 'bookmarks';
const keyOf = target => (target ? [target.meta?.id, target.video?.id].filter(Boolean).join('/') || target.file?.url || target.stream?.url || '' : '');

export const bookmarksFor = target => (read(NAME, {})[keyOf(target)] || []);

/** Marks `seconds` in what plays; a second mark within 2 s of an old one replaces it. */
export function addBookmark(target, seconds) {
  const key = keyOf(target);
  if (!key) return [];
  return update(NAME, {}, all => {
    const list = (all[key] || []).filter(t => Math.abs(t - seconds) > 2);
    return {...all, [key]: [...list, Math.floor(seconds)].sort((a, b) => a - b).slice(-50)};
  })[key];
}

export function removeBookmark(target, seconds) {
  const key = keyOf(target);
  return update(NAME, {}, all => ({...all, [key]: (all[key] || []).filter(t => t !== seconds)}))[key] || [];
}
