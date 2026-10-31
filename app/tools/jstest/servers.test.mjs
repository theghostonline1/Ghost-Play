import * as S from '../../ghost-play/src/data/servers.js';
try {
  const name = await S.passwordSignIn('jellyfin', 'https://demo.jellyfin.org/stable', 'demo', '');
  const server = S.servers().find(s => s.kind === 'jellyfin');
  console.log('jellyfin', name, server.user);
  const libs = await S.list(server, '/');
  console.log('libraries', libs.map(l => l.name));
  const movies = libs.find(l => /movie/i.test(l.name)) || libs[0];
  const items = await S.list(server, movies.path);
  console.log('items', items.length, items.slice(0, 3).map(i => `${i.type} ${i.name} ${i.tag} poster=${!!i.poster} imdb=${i.imdb}`));
  const video = items.find(i => i.type === 'video');
  if (video) { const u = S.playUrls(server, video); console.log('play', u.url.replace(/api_key=\w+/, 'api_key=…'));
    const head = await fetch(u.url, {headers: {Range: 'bytes=0-15'}}); console.log('stream status', head.status, head.headers.get('content-type')); }
  const rows = await S.homeRows(); console.log('rows', rows.map(r => `${r.title}:${r.items.length}`));
  const found = await S.search('night'); console.log('search', found.length, found[0]?.name);
  const imdb = items.find(i => i.imdb)?.imdb;
  if (imdb) console.log('copiesOf', imdb, (await S.copiesOf(imdb)).length);
} catch (e) { console.log('jellyfin ERR', e.message); }
try { const p = await S.plexPin(); console.log('plex', p.url, p.code, await p.poll()); } catch (e) { console.log('plex ERR', e.message); }
