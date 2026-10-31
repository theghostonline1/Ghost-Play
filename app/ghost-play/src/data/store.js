// Small persistent records in the app's data folder: accounts, added sources, caches. Each name is
// one JSON file, written to a temporary name and renamed so a crash never leaves half a file.
import {FileSystem} from '@ps5-react/core';

const cache = new Map();
const file = name => `${FileSystem.dataDir}/${name}.json`;

export function read(name, fallback) {
  if (cache.has(name)) return cache.get(name);
  let value = fallback;
  try { if (FileSystem.exists(file(name))) value = JSON.parse(FileSystem.readFile(file(name))); } catch { value = fallback; }
  cache.set(name, value);
  return value;
}

export function write(name, value) {
  cache.set(name, value);
  try {
    FileSystem.writeFile(`${file(name)}.tmp`, JSON.stringify(value), {sync: true});
    FileSystem.rename(`${file(name)}.tmp`, file(name));
  } catch { /* storage full or read-only: the value still lives for this session */ }
}

export const update = (name, fallback, change) => { const next = change(read(name, fallback)); write(name, next); return next; };

let counter = 0;
export const newId = prefix => `${prefix}-${Date.now().toString(36)}${(counter++).toString(36)}`;
