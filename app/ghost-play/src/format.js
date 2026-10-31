// Display text shared by the screens.
const TYPE_LABEL = {movie: 'Movie', series: 'Series', anime: 'Anime', channel: 'Channel', tv: 'TV', other: 'Other'};
export const typeLabel = type => TYPE_LABEL[type] || (type ? String(type)[0].toUpperCase() + String(type).slice(1) : '');

export function year(meta) {
  const text = String(meta?.releaseInfo || meta?.year || meta?.released || '');
  const match = /\d{4}/.exec(text);
  return match ? match[0] : '';
}

export function runtimeLabel(runtime) {
  if (runtime == null || runtime === '') return '';
  if (typeof runtime === 'number') {
    const h = Math.floor(runtime / 60), m = runtime % 60;
    return h ? `${h}h ${m}m` : `${m}m`;
  }
  return String(runtime).replace(/(\d+)h(\d+)min/, '$1h $2m').replace(/(\d+)\s*min$/, '$1m');
}

export function rating(meta) {
  const value = meta?.imdbRating;
  return value && value !== 'N/A' && value !== '0' ? String(value) : '';
}

export const episodeCode = (season, episode) =>
  season != null && episode != null ? `S${season}:E${episode}` : '';

export function clock(ms) {
  const total = Math.max(0, Math.round(Number(ms || 0) / 1000));
  const h = Math.floor(total / 3600), m = Math.floor((total % 3600) / 60);
  return h ? `${h}h ${m}m` : `${m}m`;
}

export function remainingLabel(positionMs, durationMs) {
  if (!durationMs) return '';
  const left = Math.max(0, durationMs - positionMs);
  return left < 60000 ? 'Almost done' : `${clock(left)} left`;
}

export function releaseDate(value) {
  if (!value) return '';
  const date = new Date(value);
  if (Number.isNaN(date.getTime())) return String(value).slice(0, 10);
  const months = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October',
    'November', 'December'];
  return `${months[date.getUTCMonth()]} ${date.getUTCDate()}, ${date.getUTCFullYear()}`;
}

// On the console the time comes from the console's own settings (its time zone, summer time and
// 12/24-hour choice): the C library's local-time conversion is not to be trusted there.
let zone = null;
let zoneRead = 0;
function consoleZone() {
  const ghost = globalThis.__ghost;
  if (!ghost) return null;
  if (!zone || Date.now() - zoneRead > 60000) {
    zone = JSON.parse(ghost.call('clock', '{}'));
    zoneRead = Date.now();
  }
  return zone;
}

export function wallClock(offsetSeconds = 0) {
  const pad = n => String(n).padStart(2, '0');
  const z = consoleZone();
  if (!z) {
    const date = new Date(Date.now() + offsetSeconds * 1000);
    return `${pad(date.getHours())}:${pad(date.getMinutes())}`;
  }
  const date = new Date(Date.now() + offsetSeconds * 1000 + z.offset * 60000);
  const h = date.getUTCHours(), m = pad(date.getUTCMinutes());
  return z.h24 ? `${pad(h)}:${m}` : `${h % 12 || 12}:${m} ${h < 12 ? 'AM' : 'PM'}`;
}
