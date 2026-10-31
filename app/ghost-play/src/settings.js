// Ghost Play's preferences: the choices each Settings row cycles through, their defaults, and
// persistence (Ghost Stream's settings.js pattern). The player reads them when a title opens.
import {useSyncExternalStore} from 'react';
import {FileSystem} from '@ps5-react/core';

const FILE = `${FileSystem.dataDir}/settings.json`;

// [value, label] pairs; a row cycles to the next one on Cross.
export const OPTIONS = {
  hdrOutput: [['auto', 'Match the video'], ['sdr', 'Always SDR']],
  toneMap: [['bt2390', 'BT.2390'], ['clip', 'Clip']],
  refresh: [['vrr', 'Match frame rate'], ['60', '60 Hz'], ['120', '120 Hz']],
  dolbyVision: [['reshape', 'Reshape profile 5'], ['base', 'Base layer only']],
  upscaler: [['fsr', 'FSR'], ['anime4k', 'Anime4K'], ['off', 'Off']],
  deinterlace: [['auto', 'Auto'], ['on', 'Always'], ['off', 'Off']],
  decoder: [['hardware', 'Hardware first'], ['software', 'Software']],
  viewMode: [['fit', 'Fit'], ['fill', 'Fill'], ['stretch', 'Stretch']],
  audioOutput: [['auto', 'Auto'], ['pcm', 'PCM 7.1'], ['stereo', 'Stereo']],
  nightMode: [['off', 'Off'], ['low', 'Low'], ['high', 'High']],
  boost: [[100, '100%'], [150, '150%'], [200, '200%']],
  eqPreset: [['flat', 'Flat'], ['bass', 'Bass'], ['voice', 'Voice'], ['cinema', 'Cinema'], ['music', 'Music'], ['treble', 'Treble']],
  audioLanguage: [['system', 'Console language'], ['original', 'Original'], ['en', 'English'], ['es', 'Spanish'],
    ['fr', 'French'], ['de', 'German'], ['ja', 'Japanese'], ['ar', 'Arabic']],
  subLanguage: [['system', 'Console language'], ['en', 'English'], ['es', 'Spanish'], ['fr', 'French'],
    ['de', 'German'], ['ja', 'Japanese'], ['ar', 'Arabic'], ['forced', 'Forced only']],
  subSize: [['s', 'Small'], ['m', 'Medium'], ['l', 'Large'], ['xl', 'Extra large']],
  subFont: [['inter', 'Inter'], ['noto', 'Noto Sans'], ['roboto', 'Roboto']],
  subColor: [['white', 'White'], ['yellow', 'Yellow'], ['lilac', 'Lilac']],
  subEdge: [['outline', 'Outline'], ['shadow', 'Shadow'], ['box', 'Box'], ['none', 'None']],
  subPosition: [['bottom', 'Bottom'], ['raised', 'Raised']],
  subAss: [['keep', 'As styled'], ['viewer', 'My style']],
  subEncoding: [['auto', 'Auto'], ['cp1252', 'Western'], ['cp1256', 'Arabic'], ['gbk', 'Chinese'], ['cp1251', 'Cyrillic']],
  subSearch: [['off', 'Off'], ['opensubtitles', 'OpenSubtitles'], ['subdl', 'SubDL']],
  resume: [['ask', 'Ask'], ['always', 'Always'], ['never', 'Never']],
  seekStep: [[10, '10 s'], [5, '5 s'], [30, '30 s']],
  skipIntro: [['ask', 'Show a button'], ['auto', 'Skip'], ['off', 'Off']],
  readAhead: [[30, '30 s'], [60, '1 min'], [120, '2 min'], [300, '5 min']],
  connections: [[6, '6'], [3, '3'], [1, '1']],
  torrentCache: [[6, '6 GB'], [2, '2 GB'], [12, '12 GB'], [24, '24 GB']],
  sourceOrder: [['local', 'Local first'], ['debrid', 'Debrid first'], ['torrent', 'Torrents first']],
};

export const DEFAULTS = {
  hdrOutput: 'auto', toneMap: 'bt2390', refresh: 'vrr', dolbyVision: 'reshape', upscaler: 'fsr', deinterlace: 'auto',
  decoder: 'hardware', viewMode: 'fit',
  audioOutput: 'auto', passthrough: true, ptAc3: true, ptEac3: true, ptDts: true, ptTruehd: false,
  nightMode: 'off', boost: 100, eqPreset: 'flat', audioLanguage: 'system', skipCommentary: true, audioDelayMs: 0,
  subtitlesOn: true, subLanguage: 'system', subSize: 'm', subFont: 'inter', subColor: 'white', subEdge: 'outline',
  subPosition: 'bottom', subEncoding: 'auto', subSearch: 'off', subSdh: false, subAss: 'keep',
  resume: 'ask', seekStep: 10, skipIntro: 'ask', upNext: true, autoplayNext: true, readAhead: 60,
  vibration: true, clock: true,
  connections: 6, torrentCache: 6, keepSeeding: false, sourceOrder: 'local',
  companion: true, dlnaRenderer: true,
};

function load() {
  try {
    if (!FileSystem.exists(FILE)) return {...DEFAULTS};
    const saved = JSON.parse(FileSystem.readFile(FILE));
    const out = {...DEFAULTS};
    for (const key of Object.keys(DEFAULTS)) {
      const value = saved[key];
      if (value === undefined) continue;
      if (OPTIONS[key] ? OPTIONS[key].some(([v]) => v === value) : typeof value === typeof DEFAULTS[key]) out[key] = value;
    }
    return out;
  } catch (err) {
    console.warn(`settings: ${err.message}`);
    return {...DEFAULTS};
  }
}

// One shared object: the player and the screens read it directly; usePrefs re-renders on change.
export const prefs = load();
const listeners = new Set();
let version = 0;

export function savePrefs(partial) {
  Object.assign(prefs, partial);
  version++;
  for (const listener of listeners) listener();
  try {
    FileSystem.writeFile(FILE, JSON.stringify(prefs));
  } catch (err) {
    console.warn(`settings: ${err.message}`);
  }
}

export function usePrefs() {
  useSyncExternalStore(listener => { listeners.add(listener); return () => listeners.delete(listener); }, () => version);
  return prefs;
}

export function label(key, value = prefs[key]) {
  const found = OPTIONS[key]?.find(([v]) => v === value);
  return found ? found[1] : String(value);
}

export function next(key) {
  const list = OPTIONS[key];
  const index = list.findIndex(([v]) => v === prefs[key]);
  return list[(index + 1) % list.length][0];
}

// Equaliser presets, dB at 31, 62, 125, 250, 500 Hz, 1, 2, 4, 8, 16 kHz.
export const EQ_PRESETS = {
  flat: [0, 0, 0, 0, 0, 0, 0, 0, 0, 0],
  bass: [6, 5, 4, 2, 0, 0, 0, 0, 0, 0],
  voice: [-4, -3, -1, 0, 2, 4, 4, 2, 0, -2],
  cinema: [4, 3, 1, 0, -1, 1, 2, 2, 3, 2],
  music: [3, 2, 1, 0, -1, -1, 0, 1, 2, 3],
  treble: [0, 0, 0, 0, 0, 1, 2, 4, 5, 6],
};
