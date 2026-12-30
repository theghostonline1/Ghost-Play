// App-wide notifications between screens: 'progress' after a playback or a
// Continue Watching change, 'library' after a library change, 'profile' after
// switching profile, 'toast' for a message.
import {clean} from '../data/private.js';

const listeners = new Map();

export const appEvents = {
  on(name, listener) {
    if (!listeners.has(name)) listeners.set(name, new Set());
    listeners.get(name).add(listener);
    return () => listeners.get(name).delete(listener);
  },
  /** Calls every listener; returns how many there were. */
  emit(name, payload) {
    const all = [...(listeners.get(name) || [])];
    for (const listener of all) {
      try { listener(payload); } catch (error) { console.error(`${name} listener failed:`, error); }
    }
    return all.length;
  },
};

/** An error's words for the screen, written down in the log without anything private in them. */
export function failed(where, error) {
  const message = error?.message || String(error);
  console.warn(`error: ${where}: ${clean(message)}`);
  return message;
}

export function toast(message, options) {
  if (options?.error) failed('message', message);
  return appEvents.emit('toast', {message, ...options});
}
