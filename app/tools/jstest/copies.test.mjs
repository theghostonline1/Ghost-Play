import * as S from '../../ghost-play/src/data/servers.js';
console.log((await S.copiesOf({imdb: 'tt7993892', name: 'Caminandes: Llamigos', year: 2016})).map(c => c.name));
const server = S.servers().find(s => s.kind === 'jellyfin');
const c = (await S.copiesOf({imdb: 'tt7993892', name: 'Caminandes: Llamigos'}))[0];
console.log((await fetch(S.playUrls(server, c).transcodeUrl)).status);
