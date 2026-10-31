// App-wide notifications between screens: 'progress' after a playback or a
// Continue Watching change, 'library' after a library change, 'profile' after
// switching profile, 'toast' for a message.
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

export const toast = (message, options) => appEvents.emit('toast', {message, ...options});
