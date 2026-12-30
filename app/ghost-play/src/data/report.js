// "Send a report": what went wrong, with the logs that show why, to theghostonline.dev (the log site).
// The engine hands over its log, the helper's lines and the firmware (engine/ui/gp_report.cpp); here
// they are cut into runs, blanked (private.js) and posted. Only the developer can read a report.
import {FileSystem} from '@ps5-react/core';
import {call, job} from './native.js';
import {read, write} from './store.js';
import {clean, cleanLog} from './private.js';
import {request} from '../net.js';
import {DEFAULTS, prefs} from '../settings.js';
import {VERSION} from '../version.js';

const TITLE = 'PPSA99461';
export const NOTE_MAX = 600;
export const PROBLEMS = [
  {key: 'play', icon: 'play', label: "Something doesn't play"},
  {key: 'source', icon: 'server', label: 'A share, server or list'},
  {key: 'torrent', icon: 'magnet', label: 'Torrents'},
  {key: 'crash', icon: 'warning', label: 'It crashes'},
  {key: 'start', icon: 'refresh', label: "It doesn't start every time"},
  {key: 'other', icon: 'more', label: 'Something else'},
];

// A test build can point at another log site with <data>/log-site.txt (the Mac harness's local one).
function site() {
  try { return FileSystem.readFile(`${FileSystem.dataDir}/log-site.txt`).trim() || null; } catch { return null; }
}
const SITE = 'https://theghostonline.dev/srv/v1';

/** 32 random hex characters, made once: tells reports from one console apart, and says nothing else. */
export function consoleId() {
  const file = `${FileSystem.dataDir}/console-id`;
  try {
    const id = FileSystem.readFile(file).trim();
    if (/^[0-9a-f]{32}$/.test(id)) return id;
  } catch { /* the first report */ }
  const id = Array.from({length: 32}, () => Math.floor(Math.random() * 16).toString(16)).join('');
  try { FileSystem.writeFile(file, id, {sync: true}); } catch { /* a full disk: this report goes with an id of its own */ }
  return id;
}

// --- the log ------------------------------------------------------------------------------------

const START = /^\[[\d.]+\] GhostPlay: ghostplay: start (\d+\.\d+\.\d+) \(build ([^)]*)\), firmware (\S+)$/;

/** The runs in a log, oldest first. What stands before the first start line is left out: it is an older
 * Ghost Play's, which still wrote addresses into its log. In a log that was cut at the front and has no
 * start line at all, everything is the run that goes on now. */
export function runs(log, cut = false) {
  const out = [];
  for (const line of log.split('\n')) {
    const start = START.exec(line);
    if (start) out.push({version: start[1], build: start[2], firmware: start[3], lines: []});
    if (out.length && line) out[out.length - 1].lines.push(line);
  }
  if (!out.length && cut) out.push({version: VERSION, build: '', firmware: '', lines: log.split('\n').filter(Boolean)});
  return out;
}

export const crashOf = run => { const i = run.lines.findIndex(line => line.includes('ghostplay: CRASH signal=')); return i < 0 ? null : i; };

function ending(run) {
  const crash = crashOf(run);
  if (crash != null) return `it crashed: ${run.lines[crash]}`;
  return run.lines.some(line => line.includes('GhostPlay: ghostplay: quit')) ? 'closed from the app'
    : 'it stops without a word (closed from the PS menu, the console went off, or a crash nothing caught)';
}

const TROUBLE = /\b(?:error|failed|fails|FAILED|CRASH|exception|not started|does not answer|couldn't|could not|can't)\b/;
const lastTrouble = run => run.lines.findLast(line => TROUBLE.test(line)) || 'none in the log';

/** The end of a text, from the start of a line; the first line (the run's version and firmware) stays. */
export function tail(text, most) {
  if (text.length <= most) return text;
  const head = text.slice(0, text.indexOf('\n') + 1);
  const from = text.indexOf('\n', text.length - most + head.length);
  return `${head.length < 400 ? head : ''}[... the earlier lines are left out ...]\n${from < 0 ? '' : text.slice(from + 1)}`;
}

/** How many sources of each kind there are, never which. */
function sources() {
  const count = (list, kind) => {
    const by = {};
    for (const entry of list || []) by[kind(entry)] = (by[kind(entry)] || 0) + 1;
    return Object.entries(by).map(([name, n]) => `${name} ${n}`).join(', ') || 'none';
  };
  const byKind = entry => String(entry?.kind || '?');
  return [`shares: ${count(read('shares', []), byKind)}`, `media servers: ${count(read('servers', []), byKind)}`,
    `lists: ${count(read('iptv', []), byKind)}`, `feeds: ${(read('feeds', []) || []).length}`,
    `addons: ${(read('addons', null) || []).length}`, `debrid: ${Object.keys(read('debrid', {}) || {}).join(', ') || 'none'}`];
}

function audioFormats() {
  try { const sink = call('player.sink'); return !sink.known ? 'not known' : sink.formats.join(', ') || 'PCM only'; } catch { return 'not known'; }
}

const APP_LOG = 384 * 1024, BEFORE_LOG = 256 * 1024;

/** Everything a report can carry, blanked: [{key, label, icon, text, fixed}], and the firmware. */
export async function gather() {
  const raw = await job('report.logs');
  const all = runs(raw.log || '', raw.cut);
  if (!all.length) throw new Error("Ghost Play can't read its own log, so there is nothing to send. Is your ELF loader running?");
  const now = all[all.length - 1], before = all.slice(0, -1), previous = before[before.length - 1];
  const crashed = all.findLast(run => crashOf(run) != null);
  const settings = Object.keys(DEFAULTS).filter(key => prefs[key] !== DEFAULTS[key]).map(key => `${key}=${prefs[key]}`);
  const about = [`Ghost Play ${VERSION}${now.build ? `, build ${now.build}` : ''}`, `firmware ${raw.firmware || now.firmware || 'unknown'}`,
    `runs in this log: ${all.length}`, `last trouble now: ${lastTrouble(now)}`,
    ...(previous ? [`the run before: ${ending(previous)}`, `last trouble then: ${lastTrouble(previous)}`] : []),
    ...sources(), `the TV or receiver takes: ${audioFormats()}`, `settings that were changed: ${settings.join(', ') || 'none'}`];
  const items = [{key: 'app.log', label: "Ghost Play's log", icon: 'file', fixed: true, text: tail(now.lines.join('\n'), APP_LOG)}];
  if (before.length) items.push({key: 'app-before.log', label: 'The log from before', icon: 'file', text: tail(before.map(run => run.lines.join('\n')).join('\n\n'), BEFORE_LOG)});
  if (crashed) {
    const at = crashOf(crashed);
    items.push({key: 'crash.txt', label: 'Crash record', icon: 'warning', text: [crashed.lines[0], ...crashed.lines.slice(Math.max(1, at - 60), at + 1)].join('\n')});
  }
  items.push({key: 'helper.log', label: "The helper's log", icon: 'layers', text: raw.helper || ''},
    {key: 'about.txt', label: 'Settings and kinds of sources', icon: 'sliders', text: about.join('\n')});
  for (const item of items) item.text = (await cleanLog(item.text)).trim();
  return {firmware: raw.firmware || '', items: items.filter(item => item.text)};
}

// --- sending ------------------------------------------------------------------------------------

/** What a text weighs on its way, in bytes. */
export function weigh(text) {
  let n = 0;
  for (let i = 0; i < text.length; i++) {
    const c = text.charCodeAt(i);
    if (c < 0x80) n += 1;
    else if (c < 0x800) n += 2;
    else if (c >= 0xd800 && c < 0xdc00) { n += 4; i++; }
    else n += 3;
  }
  return n;
}

const BODY_MAX = 1000 * 1000;   // PS5 React's transport sends at most 1 MiB

/** The body, its longest log cut (the end is what counts) until the whole fits. */
export function reportBody(head, logs) {
  let fitted = {...logs}, body = JSON.stringify({...head, logs: fitted});
  for (let round = 0; round < 40 && weigh(body) > BODY_MAX; round++) {
    const name = Object.keys(fitted).sort((a, b) => fitted[b].length - fitted[a].length)[0];
    fitted = {...fitted, [name]: tail(fitted[name], Math.floor(fitted[name].length * 0.7))};
    body = JSON.stringify({...head, logs: fitted});
  }
  return body;
}

const refusal = text => clean(String(text)).replace(/[.\s]+$/, '').slice(0, 160);

/** Posts the report and resolves with its number; the error's message is for the screen. */
export async function sendReport({problem, note = '', firmware = '', items}) {
  const logs = Object.fromEntries(items.map(item => [item.key, item.text]));
  const body = reportBody({app: 'ghost-play', key: `ghost-play:${TITLE}:${VERSION}`, name: 'Ghost Play', problem,
    note: clean(note).slice(0, NOTE_MAX), console: consoleId(), appVersion: VERSION, firmware}, logs);
  let response;
  try {
    response = await request(`${site() || SITE}/report`, {method: 'POST', body, headers: {'Content-Type': 'application/json'},
      timeoutMs: 30000, maxBytes: 64 * 1024});
  } catch (error) {
    console.warn(`report: not sent: ${clean(error?.message || error)}`);
    throw new Error("Couldn't reach theghostonline.dev. Check the console's internet connection, then send it again.");
  }
  let reply = null;
  try { reply = await response.json(); } catch { /* not the log site's own words */ }
  console.log(`report: answer ${response.status}${reply?.id ? `, number ${reply.id}` : ''}`);
  if (response.ok && Number.isInteger(reply?.id)) {
    write('last-report', {id: reply.id, at: Date.now()});
    return reply.id;
  }
  if (response.status === 429) throw new Error('Too many reports in the last hour. Try again later.');
  if (response.status >= 400 && response.status < 500 && reply?.error) throw new Error(`theghostonline.dev didn't take the report: ${refusal(reply.error)}.`);
  throw new Error(`theghostonline.dev has a problem right now${response.ok ? '' : ` (${response.status})`}. Try again later.`);
}

export const lastReport = () => read('last-report', null)?.id || null;
