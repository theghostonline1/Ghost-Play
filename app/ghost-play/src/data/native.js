// The engine's bridge: quick calls answer at once (__ghost.call); slow ones (network, torrents,
// IPTV) run on its worker threads and are awaited here (__ghost.start + poll), so the interface
// keeps drawing while they work.
const ghost = globalThis.__ghost || null;
export const hasEngine = Boolean(ghost);

export function call(name, args = {}) {
  if (!ghost) throw new Error('This needs the console');
  return JSON.parse(ghost.call(name, JSON.stringify(args)));
}

export function job(name, args = {}) {
  if (!ghost || !ghost.start) return Promise.reject(new Error('This needs the console'));
  const id = ghost.start(name, JSON.stringify(args));
  if (!id) return Promise.reject(new Error(`${name} is not available`));
  return new Promise((resolve, reject) => {
    const check = () => {
      const reply = ghost.poll(id);
      if (reply == null) { setTimeout(check, 40); return; }
      const value = JSON.parse(reply);
      if (value && value.error) reject(new Error(value.error)); else resolve(value);
    };
    check();
  });
}
