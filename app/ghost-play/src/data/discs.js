// Disc drives and backups (the engine's ui/gp_disc.cpp). A backup runs on the engine's own thread; this
// keeps its state for the screens (the drive's page, the top bar's chip), polling while one runs, and
// says so with a toast when it ends.
import {useSyncExternalStore} from 'react';
import {job} from './native.js';
import {toast} from '../app/events.js';

const GB = 1e9;
export const gb = bytes => `${(bytes / GB).toFixed(bytes >= 100 * GB ? 0 : 1)} GB`;

/** What is in a drive; {light: true} only asks the drive, without reading the disc. */
export const driveState = (dev, light = false) => job('disc.drive', {dev, light});
/** Where a backup can go: [{path, name, icon, free, fat32}]. */
export const backupPlaces = () => job('disc.places').then(r => r.places || []);

/** The tag on a drive's tile. */
export function driveTag(drive, backup) {
  if (backup?.state === 'running' && backup.dev === drive?.dev) return `Backing up ${percent(backup)}%`;
  if (!drive) return '';
  if (!drive.media) return drive.busy ? 'Spinning up' : 'No disc';
  if (drive.game) return 'Game disc';
  if (drive.kind === 'bluray') return drive.uhd ? '4K Blu-ray' : 'Blu-ray';
  return drive.kind === 'dvd' ? 'DVD' : 'Disc';
}

export const percent = b => (b.total ? Math.floor((b.done / b.total) * 100) : 0);

let state = {state: 'idle'};
const listeners = new Set();
function set(next) {
  state = next;
  for (const listener of listeners) listener();
}
const subscribe = listener => { listeners.add(listener); return () => listeners.delete(listener); };

/** The backup's state: {state: idle|running|done|failed|stopped, name, place, path, done, total, rate, bad, error}. */
export function useBackup() {
  return useSyncExternalStore(subscribe, () => state);
}

let timer = null;
async function poll() {
  timer = null;
  let next = null;
  try { next = await job('disc.backupState'); } catch { /* asked again below */ }
  if (next) {
    const was = state.state;
    set(next);
    if (was === 'running' && next.state !== 'running') {
      if (next.state === 'done') toast(`${next.name} is backed up to ${next.place}`);
      else if (next.state === 'failed') toast(next.error || 'The backup stopped', {error: true});
      else if (next.state === 'stopped') toast('Backup stopped');
    }
  }
  if (!next || next.state === 'running') timer = setTimeout(poll, 1000);
}

/** Starts a backup: {dev, kind: 'iso'|'title', playlist, place, name}. */
export async function startBackup(args, placeName) {
  const reply = await job('disc.backup', args);
  set({state: 'running', kind: args.kind, name: args.name, dev: args.dev, place: placeName, path: reply.path, done: 0, total: 0,
    rate: 0, bad: 0, error: ''});
  if (!timer) poll();
  if (reply.resume) toast('Continuing the backup that was cut short');
  return reply;
}

export const stopBackup = () => job('disc.backupCancel');
