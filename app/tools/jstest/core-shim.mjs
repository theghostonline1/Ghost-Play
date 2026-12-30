// @ps5-react/core for Node: Http over fetch, FileSystem over fs, for testing the data modules.
import fs from 'node:fs';
const DATA = process.env.GP_TEST_DATA || '/tmp/gp-jstest';
fs.mkdirSync(DATA, {recursive: true});
export const Http = {
  async request(url, {method = 'GET', headers = {}, body, maxBytes = 1 << 20, followRedirects = true} = {}) {
    const r = await fetch(url, {method, headers, body, redirect: followRedirects ? 'follow' : 'manual'});
    const buf = Buffer.from(await r.arrayBuffer());
    if (buf.length > maxBytes) throw new Error(`response larger than ${maxBytes}`);
    const h = {};
    r.headers.forEach((v, k) => { h[k] = v; });
    const text = buf.toString('utf8');
    return {status: r.status, ok: r.ok, url: r.url, headers: h, text: async () => text, json: async () => JSON.parse(text)};
  },
};
export const FileSystem = {
  dataDir: DATA, tempDir: '/tmp',
  exists: p => fs.existsSync(p),
  readFile: p => fs.readFileSync(p, 'utf8'),
  writeFile: (p, t) => fs.writeFileSync(p, t),
  appendFile: (p, t) => fs.appendFileSync(p, t),
  rename: (a, b) => fs.renameSync(a, b),
  remove: p => fs.rmSync(p),
  mkdir: (p, o = {}) => fs.mkdirSync(p, o),
  stat: p => { try { const s = fs.statSync(p); return {name: p.split('/').pop(), isDirectory: s.isDirectory(), isFile: s.isFile(), size: s.size, modified: s.mtimeMs}; } catch { return null; } },
  readDir: p => fs.readdirSync(p, {withFileTypes: true}).map(d => ({name: d.name, isDirectory: d.isDirectory(), isFile: d.isFile(), size: 0})),
};
export const Downloads = {};
// react, for the data modules that only use its store hook
export const useSyncExternalStore = (subscribe, get) => get();
