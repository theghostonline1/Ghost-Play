// Demo catalogue: the Blender Foundation's open movies (CC BY), so every title here is a real file
// anyone can download and test with. Runtimes are rounded; formats are what the demo pretends each
// file is, to exercise the badges, HDR and audio paths. Replaced by the engine's library in P2.

const movie = (id, name, year, minutes, genres, tone, q, description) =>
  ({id, type: 'movie', name, year, runtime: minutes, genres, tone, q, description});

export const MOVIES = [
  movie('sintel', 'Sintel', 2010, 15, ['Animation', 'Fantasy'], 1,
    {res: '2160p', hdr: 'HDR10', video: 'HEVC 10-bit', audio: 'E-AC-3 Atmos 7.1', size: 6.2},
    'A lone girl crosses a frozen world to find the baby dragon she raised and lost.'),
  movie('tears-of-steel', 'Tears of Steel', 2012, 12, ['Science Fiction', 'Action'], 2,
    {res: '2160p', hdr: 'Dolby Vision', video: 'HEVC 10-bit', audio: 'TrueHD 7.1', size: 8.4},
    'In a future Amsterdam, a team of scientists stages one moment from a breakup to save the world from robots.'),
  movie('big-buck-bunny', 'Big Buck Bunny', 2008, 10, ['Animation', 'Comedy'], 0,
    {res: '2160p', hdr: null, video: 'HEVC', audio: 'AC-3 5.1', size: 2.1},
    'A giant, gentle rabbit takes his revenge on the three rodents who bully the forest.'),
  movie('cosmos-laundromat', 'Cosmos Laundromat', 2015, 12, ['Animation', 'Drama'], 3,
    {res: '2160p', hdr: null, video: 'HEVC', audio: 'DTS-HD MA 5.1', size: 3.8},
    'On a desolate island, a suicidal sheep named Franck is offered another life by a strange salesman.'),
  movie('spring', 'Spring', 2019, 8, ['Animation', 'Fantasy'], 4,
    {res: '2160p', hdr: 'HDR10', video: 'AV1 10-bit', audio: 'Opus 5.1', size: 1.6},
    'A shepherd girl and her dog face ancient spirits to bring the spring back.'),
  movie('sprite-fright', 'Sprite Fright', 2021, 10, ['Animation', 'Horror', 'Comedy'], 5,
    {res: '2160p', hdr: null, video: 'HEVC', audio: 'E-AC-3 5.1', size: 2.9},
    'A group of rowdy teenagers on a trip to the woods meets its tiny, not so friendly inhabitants.'),
  movie('elephants-dream', 'Elephants Dream', 2006, 11, ['Animation', 'Science Fiction'], 6,
    {res: '1080p', hdr: null, video: 'H.264', audio: 'AAC Stereo', size: 0.8},
    'Two men explore a vast machine that may only exist inside one of their heads.'),
  movie('agent-327', 'Agent 327: Operation Barbershop', 2017, 4, ['Animation', 'Action'], 7,
    {res: '1080p', hdr: null, video: 'HEVC', audio: 'AC-3 5.1', size: 0.6},
    'Agent 327 goes undercover in a barbershop that hides a secret.'),
];

export const SHOWS = [
  {id: 'caminandes', type: 'series', name: 'Caminandes', year: 2013, runtime: 3, genres: ['Animation', 'Comedy'], tone: 2,
    q: {res: '1080p', hdr: null, video: 'H.264', audio: 'AAC Stereo', size: 0.4},
    description: 'Koro the llama takes on fences, roads and penguins in Patagonia.',
    videos: [
      {id: 'caminandes:1:1', season: 1, episode: 1, title: 'Llama Drama', runtime: 90,
        overview: 'Koro wants the grass on the other side of the road.'},
      {id: 'caminandes:1:2', season: 1, episode: 2, title: 'Gran Dillama', runtime: 146,
        overview: 'An electric fence stands between Koro and lunch.'},
      {id: 'caminandes:1:3', season: 1, episode: 3, title: 'Llamigos', runtime: 150,
        overview: 'Koro meets Oti the penguin over a single berry.'},
    ]},
];

export const CAST = {
  sintel: [{name: 'Halina Reijn', character: 'Sintel'}, {name: 'Thom Hoffman', character: 'Shaman'}],
  'tears-of-steel': [{name: 'Derek de Lint', character: 'Old Thom'}, {name: 'Sergio Hasselbaink', character: 'Barley'},
    {name: 'Rogier Schippers', character: 'Thom'}, {name: 'Vanja Rukavina', character: 'Celia'}],
};

export const DIRECTOR = {
  sintel: 'Colin Levy', 'tears-of-steel': 'Ian Hubert', 'big-buck-bunny': 'Sacha Goedegebure',
  'cosmos-laundromat': 'Mathieu Auvray', spring: 'Andy Goralczyk', 'sprite-fright': 'Matthew Luhn',
  'elephants-dream': 'Bassam Kurdali', 'agent-327': 'Colin Levy', caminandes: 'Pablo Vazquez',
};

// Where the demo pretends files live: the USB drive's tree (the other sources reuse it).
const file = (name, size, extra = {}) => ({name, type: 'video', size, ...extra});
export const TREE = {
  '/': [
    {name: 'Movies', type: 'dir'}, {name: 'Shows', type: 'dir'}, {name: 'Discs', type: 'dir'},
    {name: 'Music', type: 'dir'}, {name: 'Playlists', type: 'dir'},
  ],
  '/Movies': [
    file('Big.Buck.Bunny.2008.2160p.HEVC.AC3.mkv', 2.1, {id: 'big-buck-bunny', tags: ['4K', '5.1']}),
    file('Cosmos.Laundromat.2015.2160p.DTS-HD.mkv', 3.8, {id: 'cosmos-laundromat', tags: ['4K', 'DTS-HD']}),
    file('Elephants.Dream.2006.1080p.mp4', 0.8, {id: 'elephants-dream', tags: ['1080p']}),
    file('Sintel.2010.2160p.HDR10.Atmos.mkv', 6.2, {id: 'sintel', tags: ['4K', 'HDR10', 'Atmos']}),
    file('Spring.2019.2160p.AV1.HDR10.mkv', 1.6, {id: 'spring', tags: ['4K', 'HDR10', 'AV1']}),
    file('Tears.of.Steel.2012.2160p.DV.TrueHD.mkv', 8.4, {id: 'tears-of-steel', tags: ['4K', 'DV', 'TrueHD']}),
  ],
  '/Shows': [{name: 'Caminandes', type: 'dir'}],
  '/Shows/Caminandes': [
    file('Caminandes.S01E01.Llama.Drama.mkv', 0.1, {id: 'caminandes:1:1', tags: ['1080p']}),
    file('Caminandes.S01E02.Gran.Dillama.mkv', 0.15, {id: 'caminandes:1:2', tags: ['1080p']}),
    file('Caminandes.S01E03.Llamigos.mkv', 0.15, {id: 'caminandes:1:3', tags: ['1080p']}),
  ],
  '/Discs': [
    {name: 'TEARS_OF_STEEL', type: 'disc', size: 24.1, id: 'tears-of-steel', tags: ['Blu-ray', 'BDMV']},
    {name: 'Sintel.iso', type: 'disc', size: 4.3, id: 'sintel', tags: ['DVD', 'ISO']},
  ],
  '/Music': [
    {name: 'Sintel Score.flac', type: 'audio', size: 0.3, tags: ['FLAC']},
    {name: 'Big Buck Bunny Score.flac', type: 'audio', size: 0.2, tags: ['FLAC']},
  ],
  '/Playlists': [
    {name: 'Open movies.m3u', type: 'playlist', size: 0.001, tags: ['M3U']},
    {name: 'Public channels.m3u8', type: 'playlist', size: 0.001, tags: ['IPTV']},
  ],
};

export const SOURCES = [
  {key: 'local', title: 'On this PS5', items: [
    {id: 'usb0', icon: 'usb', name: 'USB 1', tag: '412 GB free', kind: 'files'},
    {id: 'internal', icon: 'drive', name: 'Internal', tag: '236 GB free', kind: 'files'},
    {id: 'disc', icon: 'disc', name: 'Disc', tag: 'No disc', kind: 'disc'},
  ]},
  {key: 'lan', title: 'Network', items: [
    {id: 'smb-nas', icon: 'share', name: 'Living room NAS', tag: 'SMB', kind: 'files'},
    {id: 'nfs-box', icon: 'share', name: 'Media box', tag: 'NFS', kind: 'files'},
    {id: 'dlna', icon: 'cast', name: 'DLNA servers', tag: '2 found', kind: 'files'},
  ]},
  {key: 'servers', title: 'Media servers', items: [
    {id: 'jellyfin', icon: 'server', name: 'Jellyfin', tag: 'Signed in', good: true, kind: 'files'},
    {id: 'plex', icon: 'server', name: 'Plex', tag: 'Sign in', kind: 'account'},
    {id: 'emby', icon: 'server', name: 'Emby', tag: 'Sign in', kind: 'account'},
  ]},
  {key: 'cloud', title: 'Debrid and torrents', items: [
    {id: 'realdebrid', icon: 'cloud', name: 'Real-Debrid', tag: 'Premium', good: true, kind: 'files'},
    {id: 'alldebrid', icon: 'cloud', name: 'AllDebrid', tag: 'Sign in', kind: 'account'},
    {id: 'premiumize', icon: 'cloud', name: 'Premiumize', tag: 'Sign in', kind: 'account'},
    {id: 'torbox', icon: 'cloud', name: 'TorBox', tag: 'Sign in', kind: 'account'},
    {id: 'torrents', icon: 'magnet', name: 'Torrents', tag: '6 GB cache', kind: 'files'},
  ]},
  {key: 'live', title: 'Live TV and more', items: [
    {id: 'iptv', icon: 'tv', name: 'IPTV', tag: '2 playlists', kind: 'files'},
    {id: 'addons', icon: 'addon', name: 'Stremio addons', tag: '3 addons', kind: 'files'},
    {id: 'rss', icon: 'rss', name: 'RSS feeds', tag: '1 feed', kind: 'files'},
    {id: 'link', icon: 'globe', name: 'Open a link', kind: 'link'},
    {id: 'add', icon: 'plus', name: 'Add a source', kind: 'add'},
  ]},
];

// Device-code sign-in as each service shows it (the codes are made up).
export const SIGN_IN = {
  realdebrid: {name: 'Real-Debrid', url: 'real-debrid.com/device', code: 'K7QXHWDA'},
  alldebrid: {name: 'AllDebrid', url: 'alldebrid.com/pin', code: 'R4TM'},
  premiumize: {name: 'Premiumize', url: 'premiumize.me/device', code: 'PZ-81Q4'},
  torbox: {name: 'TorBox', url: 'torbox.app/settings', code: 'API key'},
  trakt: {name: 'Trakt', url: 'trakt.tv/activate', code: '6D2F91C0'},
  simkl: {name: 'SIMKL', url: 'simkl.com/pin', code: 'GHX42'},
  opensubtitles: {name: 'OpenSubtitles', url: 'opensubtitles.com', code: 'Sign in on the web page'},
  plex: {name: 'Plex', url: 'plex.tv/link', code: 'X9VL'},
  jellyfin: {name: 'Jellyfin', url: 'Quick Connect on your server', code: '482913'},
  emby: {name: 'Emby', url: 'emby.media/pin', code: '7713'},
};
