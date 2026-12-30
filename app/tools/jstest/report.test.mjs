// "Send a report", without a console: made-up private data in the app's saved records and in the log must not be in what
// goes out, and every answer of the log site has its own words on the screen.
//   node --import ./app/tools/jstest/register.mjs app/tools/jstest/report.test.mjs
//   GP_REPORT_SERVER=<server_reports.py>   also sends to that log site, started here, and reads the report back from its list
import assert from 'node:assert/strict';
import {execFileSync, spawn} from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const DATA = fs.mkdtempSync(path.join(os.tmpdir(), 'gp-report-'));
process.env.GP_TEST_DATA = DATA;
process.on('exit', () => fs.rmSync(DATA, {recursive: true, force: true}));
const save = (name, value) => fs.writeFileSync(path.join(DATA, `${name}.json`), JSON.stringify(value));

// Nothing of this exists. Every value here is searched for in the body that goes out.
const HASH = '0123456789abcdef0123456789abcdef01234567', B32 = 'MFRGGZDFMZTWQ2LKNNWG23TPOBYXE43U';
const PRIVATE = {
  nasHost: 'attic-nas.fritz.example', nasUser: 'wilhelmina', nasPass: 'correct horse', nasShare: 'FamilyVideos',
  bareHost: 'KELLERKISTE', bareUser: 'opa', jellyfin: 'https://media.wilhelmina-home.example:8920/jf', jellyfinToken: '5f1c0a9be27d4c33a8d1e6f70b942c11',
  jellyfinUser: 'Wilhelmina P', plexToken: 'xYz-9Kq2_LmN4pQ7rS8t', listUrl: 'http://line.stream-example.tv:8080/get.php?username=w1lly&password=s3cr3t99',
  listUser: 'w1lly', listPass: 's3cr3t99', mac: '00:1A:79:4C:2B:9E', portal: 'http://portal.mag-example.net/c/', debridToken: 'A1B2C3D4E5F6G7H8J9K0L1M2N3P4Q5R6S7T8',
  addonUrl: 'https://my-addon.example.org/eyJrZXkiOiJhYmMxMjMifQ/manifest.json', addonName: 'Willys Streams', feed: 'https://pods.example.fm/private/8842/feed.xml',
  lan: '192.168.178.23', public4: '203.0.113.77', six: 'fe80::1c2a:3bff:fe4d:5e6f', email: 'wilhelmina.p@mail.example', code: '4711',
  typedLink: 'https://files.typed-example.io/d/Kx81?sig=9f8e7d', typedMagnet: `magnet:?xt=urn:btih:${HASH}&dn=Wedding.2019.mkv`, hash: HASH, b32: B32,
  film: 'Wedding of Wilhelmina', homeFile: '/mnt/usb0/Home videos/Wedding (2019) part 1.mp4',
};
save('shares', [{id: 'smb-1', kind: 'smb', host: PRIVATE.nasHost, path: `${PRIVATE.nasShare}/2019`, user: PRIVATE.nasUser, pass: PRIVATE.nasPass, name: 'Attic'},
  {id: 'smb-2', kind: 'smb', host: PRIVATE.bareHost, path: 'Filme', user: PRIVATE.bareUser, pass: '', name: ''}]);
save('servers', [{id: 'jf-1', kind: 'jellyfin', name: 'Wilhelmina Media', url: PRIVATE.jellyfin, token: PRIVATE.jellyfinToken, userId: 'c0ffee00c0ffee00c0ffee00c0ffee00', user: PRIVATE.jellyfinUser},
  {id: 'plex-1', kind: 'plex', name: 'Plexiglas', url: 'http://192.168.178.40:32400', token: PRIVATE.plexToken}]);
save('iptv', [{id: 'iptv-1', kind: 'm3u', url: PRIVATE.listUrl, name: 'Line one'}, {id: 'iptv-2', kind: 'stalker', url: PRIVATE.portal, mac: PRIVATE.mac, name: ''},
  {id: 'iptv-3', kind: 'xtream', url: 'http://line.stream-example.tv:8080', user: PRIVATE.listUser, pass: PRIVATE.listPass}]);
save('debrid', {realdebrid: {token: PRIVATE.debridToken, refresh: 'ZZ9PLURALZALPHA7', clientId: 'CLIENT55X', clientSecret: 'deadbeefdeadbeefdeadbeef', expires: 1}});
save('feeds', [{id: 'feed-1', name: 'Willy talks', url: PRIVATE.feed}]);
save('addons', [{url: 'https://v3-cinemeta.strem.io/manifest.json', manifest: {id: 'com.linvo.cinemeta', name: 'Cinemeta'}},
  {url: PRIVATE.addonUrl, manifest: {id: 'org.willy.streams', name: PRIVATE.addonName}}]);

const at = n => `[${n}.250] GhostPlay: `;
const START = (n, version = '1.2.0') => `${at(n)}ghostplay: start ${version} (build Dec 29 2026 21:00:00), firmware 14.23`;
// An older Ghost Play's run, with the addresses it still wrote.
const OLD = [`${at(1)}ghostplay: app start`, `${at(2)}companion: http://${PRIVATE.lan}:7961/ code ${PRIVATE.code}`, `${at(3)}bridge: open ${PRIVATE.film} (session 1)`,
  `${at(4)}vfs: open smb://${PRIVATE.nasHost}/${PRIVATE.nasShare}/x.mkv failed: old words`];
const CRASHED = [START(10), `${at(11)}ui: ready`, `${at(12)}bridge: open torrent, 1 byte name (session 1)`,
  `${at(13)}GhostPlay: ghostplay: CRASH signal=11 addr=0x10 main thread in main:player rip=0x4b5a41 rsp=0x7eeff0 main=0x401000`.replace('GhostPlay: GhostPlay', 'GhostPlay')];
const NOW = [START(20), `${at(21)}ghostplay: helper is running`, `${at(22)}ui: screen: player`,
  // what C lines and JavaScript errors could still carry
  `${at(23)}vfs: open smb .mkv, 14 byte name failed: SMB2 tree connect failed for ${PRIVATE.nasShare} as ${PRIVATE.nasUser}`,
  `${at(24)}ui: error: ${PRIVATE.nasHost} answered 401`, `${at(25)}ui: error: api.real-debrid.com answered 503`,
  `${at(26)}ui: error: could not log in to ${PRIVATE.bareHost.toLowerCase()} as OPA with "${PRIVATE.nasPass}"`,
  `${at(27)}ffmpeg[16]: [https @ 0x880] HTTP error 403 for ${PRIVATE.listUrl}`, `${at(28)}ffmpeg[16]: Failed to open ${PRIVATE.jellyfin}/Videos/77/stream.mkv?api_key=${PRIVATE.jellyfinToken}`,
  `${at(29)}net: images: cdn.willy-posters.example unreachable (6), pinned to ${PRIVATE.public4} from doh`, `${at(30)}net: ${PRIVATE.six} refused`,
  `${at(31)}ui: error: ${PRIVATE.typedMagnet}`, `${at(32)}ui: error: torrent ${PRIVATE.hash} / ${PRIVATE.b32}`, `${at(33)}ui: error: ${PRIVATE.homeFile} is not there any more`,
  `${at(34)}ui: error: portal said mac=${PRIVATE.mac} user=${PRIVATE.listUser} for ${PRIVATE.email}`, `${at(35)}ui: error: Authorization: Bearer ${PRIVATE.plexToken}`,
  `${at(36)}ui: error: ${PRIVATE.typedLink} timed out`, `${at(37)}ui: error: ${PRIVATE.addonName} gave no streams`, `${at(38)}ui: error: ${PRIVATE.film}.mkv could not be read`,
  // and what has to stay readable
  `${at(39)}player: open ok - 2160p HDR10 HEVC 23.976 fps E-AC-3 5.1`, `${at(40)}hw: load /system/common/lib/libSceVideodec2.sprx -> 0x2a`,
  `${at(41)}PlaybackController: video decoder opened (backend=sceVideodec2CreateDecoder, codec=173, 3840x2160 @ 23.98 fps)`, `${at(42)}ui: fonts from /data/homebrew/PPSA99461/fonts`,
  `${at(43)}P8_VDEC_FATAL_010_FIRST_FRAME_DECODED decode failed repeatedly rc=-1`, `${at(44)}player: error at 12.5 / 600.0 s - This video could not be decoded.`];

let reply = {firmware: '14.23', log: [...OLD, ...CRASHED, ...NOW, ''].join('\n'), cut: false, helper: '[5.000] version 3 on firmware 14.23\n[6.000] Ghost Play pid 90: real root given'};
globalThis.__ghost = {call: name => JSON.stringify(name === 'player.sink' ? {known: true, name: 'WILLYS TV', formats: ['Dolby Digital']} : {}),
  start: () => 1, poll: () => JSON.stringify(reply)};

const {gather, sendReport, runs, tail, reportBody, weigh, lastReport, consoleId, PROBLEMS} = await import('../../ghost-play/src/data/report.js');
const {clean, keepPrivate} = await import('../../ghost-play/src/data/private.js');
const {VERSION} = await import('../../ghost-play/src/version.js');
keepPrivate(PRIVATE.typedLink, PRIVATE.typedMagnet, PRIVATE.film);

const root = fileURLToPath(new URL('../../../', import.meta.url));
const has = (text, value) => text.toLowerCase().includes(value.toLowerCase());
const done = [];
const test = async (name, run) => { await run(); done.push(name); };

await test('one version everywhere', () => {
  assert.equal(/GP_VERSION "([\d.]+)"/.exec(fs.readFileSync(`${root}engine/ui/gp_version.h`, 'utf8'))[1], VERSION);
  const app = JSON.parse(fs.readFileSync(`${root}app/ghost-play/app.json`, 'utf8')).version.split('.').map(Number).join('.');
  assert.equal(app, VERSION);
});

const {items, firmware} = await gather();
const byKey = Object.fromEntries(items.map(item => [item.key, item.text]));
const everything = JSON.stringify(byKey);

await test('nothing private goes along', () => {
  for (const [name, value] of Object.entries(PRIVATE)) {
    assert.ok(!has(everything, value), `${name} is in the report`);
    assert.ok(!has(everything, encodeURIComponent(value)), `${name} is in the report, encoded`);
  }
  for (const part of ['fritz.example', 'wilhelmina', 'stream-example', 'willy', 'Wedding', 'Plexiglas', 'Filme', 'Attic', 'CLIENT55X', 'ZZ9PLURAL', 'c0ffee', 'WILLYS TV', 'old words', 'Videos/77', 'get.php'])
    assert.ok(!has(everything, part), `"${part}" is in the report:\n${everything.split('\\n').find(line => has(line, part))}`);
});

await test('the log still says what happened', () => {
  const log = byKey['app.log'];
  for (const words of ['start 1.2.0 (build Dec 29 2026 21:00:00), firmware 14.23', 'api.real-debrid.com answered 503', 'answered 401', 'HTTP error 403', '2160p HDR10 HEVC 23.976 fps E-AC-3 5.1',
    '/system/common/lib/libSceVideodec2.sprx -> 0x2a', 'sceVideodec2CreateDecoder, codec=173', '/data/homebrew/PPSA99461/fonts', 'P8_VDEC_FATAL_010_FIRST_FRAME_DECODED', 'error at 12.5 / 600.0 s',
    'https://<address>.mkv', 'magnet:<link>', '/mnt/usb0/<file> is not there any more', '[22.250]'])
    assert.ok(log.includes(words), `"${words}" is gone from the log:\n${log}`);
  assert.equal(firmware, '14.23');
});

await test('the run before, its crash and the summary', () => {
  assert.ok(byKey['app-before.log'].includes('CRASH signal=11 addr=0x10 main thread in main:player rip=0x4b5a41'));
  assert.ok(byKey['crash.txt'].startsWith('[10.250]') && byKey['crash.txt'].endsWith('main=0x401000'));
  for (const words of [`Ghost Play ${VERSION}, build Dec 29 2026 21:00:00`, 'firmware 14.23', 'runs in this log: 2', 'the run before: it crashed: ', 'last trouble now: [44.250]',
    'shares: smb 2', 'media servers: jellyfin 1, plex 1', 'lists: m3u 1, stalker 1, xtream 1', 'addons: 2', 'debrid: realdebrid', 'takes: Dolby Digital'])
    assert.ok(byKey['about.txt'].includes(words), `"${words}" is not in\n${byKey['about.txt']}`);
  assert.ok(byKey['helper.log'].includes('real root given'));
  assert.deepEqual(items.map(item => item.key), ['app.log', 'app-before.log', 'crash.txt', 'helper.log', 'about.txt']);
});

await test('runs and long logs', () => {
  assert.equal(runs(OLD.join('\n')).length, 0);                    // only an older version's lines: nothing to send
  assert.equal(runs('a line\nanother', true)[0].lines.length, 2);     // one run longer than what the engine hands over
  const long = `${START(1)}\n${'x'.repeat(99)}\n`.replace(/$/, `${'y'.repeat(99)}\n`.repeat(5000));
  const cut = tail(long, 10000);
  assert.ok(cut.startsWith(START(1)) && cut.length < 10200 && cut.endsWith(`${'y'.repeat(99)}\n`) && cut.includes('left out'));
  const body = reportBody({app: 'ghost-play'}, {'app.log': 'ü"\n'.repeat(400000), 'about.txt': 'short'});
  assert.ok(weigh(body) <= 1000 * 1000 && weigh(body) === Buffer.byteLength(body) && JSON.parse(body).logs['about.txt'] === 'short');
});

await test('no log to read', async () => {
  const before = reply;
  reply = {firmware: '', log: '', cut: false, helper: ''};
  await assert.rejects(gather(), /can't read its own log/);
  reply = before;
});

// --- the log site's answers

let answer = {status: 200, body: '{"id":41}'}, got = null;
const server = http.createServer((req, res) => {
  let body = '';
  req.on('data', part => { body += part; });
  req.on('end', () => { got = {url: req.url, type: req.headers['content-type'], body: JSON.parse(body)}; res.writeHead(answer.status, {'Content-Type': 'application/json'}); res.end(answer.body); });
});
await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
const point = port => fs.writeFileSync(path.join(DATA, 'log-site.txt'), `http://127.0.0.1:${port}/srv/v1\n`);
const send = (extra = {}) => sendReport({problem: 'play', note: `It stops on ${PRIVATE.lan}, mail ${PRIVATE.email}`, firmware, items, ...extra});
const says = async (status, body, words) => { answer = {status, body}; await assert.rejects(send(), error => { assert.match(error.message, words); return true; }); };

await test('a report that is taken', async () => {
  point(server.address().port);
  assert.equal(await send(), 41);
  assert.equal(lastReport(), 41);
  assert.equal(got.url, '/srv/v1/report');
  assert.equal(got.type, 'application/json');
  const {logs, note, ...head} = got.body;
  assert.deepEqual(head, {app: 'ghost-play', key: `ghost-play:PPSA99461:${VERSION}`, name: 'Ghost Play', problem: 'play', console: consoleId(), appVersion: VERSION, firmware: '14.23'});
  assert.match(head.console, /^[0-9a-f]{32}$/);
  assert.equal(fs.readFileSync(path.join(DATA, 'console-id'), 'utf8'), head.console);
  assert.equal(note, 'It stops on <address>, mail <e-mail>');
  assert.deepEqual(Object.keys(logs), items.map(item => item.key));
  await send({items: items.filter(item => item.key === 'app.log')});     // the others switched off
  assert.deepEqual(Object.keys(got.body.logs), ['app.log']);
});

await test('every refusal has its words', async () => {
  await says(422, '{"ok":false,"error":"a report needs the app\'s log"}', /^theghostonline\.dev didn't take the report: a report needs the app's log\.$/);
  await says(429, '{"ok":false,"error":"too many at once, try later"}', /^Too many reports in the last hour\. Try again later\.$/);
  await says(502, '<html>Bad gateway</html>', /has a problem right now \(502\)/);
  await says(200, '<html>Sign in to this Wi-Fi</html>', /has a problem right now\. Try again/);
  const {port} = server.address();
  await new Promise(resolve => { server.closeAllConnections(); server.close(resolve); });
  point(port);
  await assert.rejects(send(), /^Error: Couldn't reach theghostonline\.dev\. Check the console's internet connection, then send it again\.$/);
});

await test('a disk that takes no file', async () => {
  const before = consoleId();
  fs.rmSync(path.join(DATA, 'console-id'));
  fs.mkdirSync(path.join(DATA, 'console-id'));      // reading and writing it both fail
  assert.match(consoleId(), /^[0-9a-f]{32}$/);
  fs.rmdirSync(path.join(DATA, 'console-id'));
  fs.writeFileSync(path.join(DATA, 'console-id'), before);
});

if (process.env.GP_REPORT_SERVER) {
  await test('the real log site takes it', async () => {
    const store = fs.mkdtempSync(path.join(os.tmpdir(), 'gp-srv-')), port = 20000 + Math.floor(Math.random() * 20000);
    const site = spawn('python3', [process.env.GP_REPORT_SERVER, '--data', store, '--port', String(port)], {stdio: 'ignore'});
    try {
      point(port);
      for (let i = 0; i < 100; i++) { try { await fetch(`http://127.0.0.1:${port}/srv/v1/health`); break; } catch { await new Promise(r => setTimeout(r, 100)); } }
      const id = await send();
      const list = execFileSync('python3', [process.env.GP_REPORT_SERVER, '--data', store, '--list', 'ghost-play'], {encoding: 'utf8'});
      for (const words of [`${id}`, 'ghost-play', VERSION, '14.23', 'play', 'app.log']) assert.ok(list.includes(words), `"${words}" is not in the list:\n${list}`);
      for (const problem of PROBLEMS) assert.ok(Number.isInteger(await send({problem: problem.key})), problem.key);
      await assert.rejects(send({problem: 'nonsense'}), /didn't take the report: pick what went wrong\./);
      for (let taken = 1 + PROBLEMS.length; taken < 10; taken++) await send();
      await assert.rejects(send(), /Too many reports in the last hour/);     // its limit: ten an hour
      const kept = fs.readdirSync(path.join(store, 'logs'), {recursive: true});
      assert.ok(kept.length > 0);
      if (process.env.GP_SHOW_LIST) console.log(list);
    } finally { site.kill(); fs.rmSync(store, {recursive: true, force: true}); }
  });
}
assert.equal(clean('nothing to hide in 12.5 s'), 'nothing to hide in 12.5 s');
console.log(`report: PASS (${done.length}: ${done.join(', ')})`);
process.exit(0);
