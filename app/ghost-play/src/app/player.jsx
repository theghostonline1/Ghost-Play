// The player page: the on-screen display over the video. On the console the engine draws the
// picture (and libass subtitles) under the interface, so this page paints nothing where the video
// shows; in the demo a stand-in picture fills it.
//
// Controls, as TV players do it and as users of PS5 players asked for:
// - OSD hidden: Cross pauses, Left/Right seek by the seek step, L1/R1 jump chapters, L2/R2 a
//   minute, Up/Down show the controls, Triangle opens subtitles, Square opens audio, Circle stops.
// - OSD shown: the seek bar scrubs with Left/Right (Cross jumps there); the buttons open panels.
// - Panels: audio (tracks, a delay stepper kept for the TV, night mode, boost, passthrough state),
//   subtitles (tracks, delay, style), speed, chapters, picture, episodes, more (A-B, sleep).
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {Image, View, Text, FocusScope, ScrollView, motion, AnimatePresence, transitions, useController,
  useNavigationEvents} from '@ps5-react/core';
import {job} from '../data/native.js';
import {Button, COLOR, Icon, Spinner, Tone, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {appEvents, toast} from './events.js';
import {DEMO, applyPicture, applySound, answerResume, applySubStyle, cachedMeta, closePlayer, loadStreams, openPlayer, setOsdVisible, setView, targetForFile, player, playNext, seekBy, seekTo, setAB,
  activeSkip, addSubtitle, creditsAt, isMusic, langName, playMusic, searchSubtitles, setMinimized, setAudioDelay, setAudioTrack, setPassthrough, setPicture, setSecondSub, setSleep, stepFrame, setSpeed, setSubDelay, setSubTrack, skipIntro, togglePause,
  usePlayer} from '../data/engine.js';
import {label, next, prefs, savePrefs, usePrefs} from '../settings.js';
import {addBookmark, bookmarksFor, removeBookmark} from '../data/bookmarks.js';
import {NowPlaying, musicSeek} from './music.jsx';
import {clock} from '../../ui.jsx';
import {episodeCode, wallClock} from '../format.js';

const HIDE_MS = 4000;
const BAR_W = 1280 - 2 * 56;  // the seek bar's width, logical px

/** Opens the player for a chosen copy of a title. */
export async function beginPlayback(nav, target, options = {}) {
  // A DVD or Blu-ray goes to its title list, however it was reached (Play on a title, Copies).
  const {stream, meta} = target;
  if (stream?.disc || /\.iso$/i.test(stream?.url || '')) {
    nav.push('disc', {entry: {name: meta?.name || stream.label, url: stream.url}, source: {name: stream.addonName}});
    return;
  }
  openPlayer(target, options);
  nav.push('player', {});
}

const isTorrent = stream => Boolean(stream.infoHash);
const isDebrid = stream => /Debrid|Premiumize|TorBox/.test(stream.addonName || '');

/** Plays a title (or episode) at once from the copy the settings prefer; "Copies" lists the rest. */
export async function quickPlay(nav, meta, video = null, options = {}) {
  const {streams} = await loadStreams(meta.type, video ? video.id : meta.id).catch(() => ({streams: []}));
  if (!streams.length) { toast('No copy of this to play'); return; }
  const rank = stream => {
    const kind = isTorrent(stream) ? 'torrent' : isDebrid(stream) ? 'debrid' : 'local';
    return kind === prefs.sourceOrder ? 0 : kind === 'local' ? 1 : kind === 'debrid' ? 2 : 3;
  };
  const stream = [...streams].sort((x, y) => rank(x) - rank(y))[0];
  beginPlayback(nav, {meta, video, stream, streams}, options);
}

/** Opens what a card stands for: a playable entry (a server's episode) plays, a title opens Details. */
export function openItem(nav, item) {
  if (item.entry) { playFile(nav, item.entry, item.entry.server?.name || 'Server'); return; }
  nav.push('details', {type: item.type, id: item.id, name: item.name});
}

/** Opens the player for a file from a source or a search. */
export function playFile(nav, file, sourceName = 'USB 1') {
  // A DVD or Blu-ray (folder or .iso) goes to its title list; a song plays as music.
  if (file.type === 'disc' || /\.iso$/i.test(file.url || '')) { nav.push('disc', {entry: file, source: {name: sourceName}}); return; }
  if (file.type === 'audio') { playMusic([file], 0, sourceName); nav.push('player', {}); return; }
  const known = targetForFile(file);
  if (known) {
    openPlayer({meta: known.meta, video: known.video, file, stream: {addonName: sourceName, label: file.name, url: file.url}});
    nav.push('player', {});
    return;
  }
  const [id, season, episode] = String(file.id || '').split(':');
  const meta = (file.id && cachedMeta(season ? 'series' : 'movie', id))
    || {id: file.name, type: 'video', name: file.name.replace(/\.[^.]+$/, ''), tone: 6, videos: []};
  const video = season ? meta.videos.find(entry => entry.season === Number(season) && entry.episode === Number(episode)) : null;
  openPlayer({meta, video, file, stream: {addonName: sourceName, label: file.name, url: file.url}});
  nav.push('player', {});
}

// --- the picture the demo stands in for ------------------------------------------------------

const SUB_LINE = {
  0: 'I came here to find my friend.', 1: '[distant thunder] I came here to find my friend.',
  2: 'Vine aquí a buscar a mi amigo.', 3: 'جئت إلى هنا لأجد صديقي.', 4: '友達を探しにここへ来た。',
};

function DemoPicture() {
  const meta = usePlayer(s => s.target?.meta);
  const subIndex = usePlayer(s => s.subIndex);
  const osd = usePlayer(s => s.osd);
  const p = usePrefs();
  if (!meta) return null;
  const line = subIndex >= 0 ? SUB_LINE[subIndex] : '';
  return (
    <View className="absolute inset-0 bg-ink">
      <Tone tone={meta.tone} />
      <View className="absolute inset-0 items-center justify-center">
        <Text className="font-heavy text-[64px] text-snow/15">{meta.name}</Text>
      </View>
      {line ? (
        <View className={osd ? 'absolute left-0 right-0 bottom-[240px] items-center'
          : p.subPosition === 'raised' ? 'absolute left-0 right-0 bottom-[150px] items-center'
            : 'absolute left-0 right-0 bottom-[60px] items-center'}>
          <View className={p.subEdge === 'box' ? 'px-[12px] py-[4px] rounded-[6px] bg-black/70' : 'px-[12px] py-[4px]'}>
            <Text className={p.subSize === 's' ? 'font-semi text-[22px] text-white'
              : p.subSize === 'l' ? 'font-semi text-[34px] text-white'
                : p.subSize === 'xl' ? 'font-semi text-[42px] text-white' : 'font-semi text-[28px] text-white'}
              style={{color: p.subColor === 'yellow' ? '#ffe45c' : p.subColor === 'lilac' ? '#d9ceff' : '#ffffff'}}>{line}</Text>
          </View>
        </View>
      ) : null}
    </View>
  );
}

// --- pieces of the OSD ---------------------------------------------------------------------


const TopBar = memo(function TopBar() {
  const target = usePlayer(s => s.target);
  const quality = usePlayer(s => s.quality);
  const p = usePrefs();
  const [now, setNow] = useState(() => wallClock());
  useEffect(() => {
    const id = setInterval(() => setNow(wallClock()), 15000);
    return () => clearInterval(id);
  }, []);
  if (!target) return null;
  const {meta, video} = target;
  return (
    <View className="absolute left-0 top-0 w-screen h-[170px] bg-gradient-to-b from-ink/90 to-transparent">
      <View className="absolute left-[56px] top-[34px] gap-[8px]">
        <Text numberOfLines={1} className="font-heavy text-[26px] text-snow w-[900px]">{meta.name}</Text>
        {video ? (
          <Text className="font-semi text-[15px] text-soft">{`${episodeCode(video.season, video.episode)}  ·  ${video.title}`}</Text>
        ) : null}
        {quality ? (
          <View className="flex-row gap-[6px] mt-[4px]">
            {quality.line.split(' · ').map(tag => (
              <View key={tag} className="h-[24px] px-[8px] justify-center rounded-[6px] bg-ink/60 border border-line">
                <Text className="font-semi text-[12px] text-snow">{tag}</Text>
              </View>
            ))}
          </View>
        ) : null}
      </View>
      {p.clock ? <Text className="absolute right-[56px] top-[34px] font-semi text-[22px] text-snow">{now}</Text> : null}
    </View>
  );
});

// The seek bar: buffered, played, chapter ticks, the A-B loop, and while scrubbing a preview box.
function SeekBar({scrub}) {
  const position = usePlayer(s => s.position);
  const duration = usePlayer(s => s.duration);
  const buffered = usePlayer(s => s.buffered);
  const chapters = usePlayer(s => s.chapters);
  const ab = usePlayer(s => s.ab);
  const meta = usePlayer(s => s.target?.meta);
  const w = px(BAR_W);
  const at = t => Math.round(w * Math.max(0, Math.min(1, duration ? t / duration : 0)));
  const shown = scrub != null ? scrub : position;
  // The picture at the scrub point, from the engine's preview decoder (a short pause between
  // presses so a fast drag asks once).
  const [thumb, setThumb] = useState(null);
  const asked = useRef(0);
  useEffect(() => {
    if (scrub == null || DEMO) { setThumb(null); return undefined; }
    const url = player.get().resolved?.url;
    if (!url) return undefined;
    const id = setTimeout(() => {
      const mine = ++asked.current;
      job('thumb.at', {url, seconds: scrub, width: 320})
        .then(r => { if (mine === asked.current && r?.uri) setThumb(r.uri); }).catch(() => {});
    }, 140);
    return () => clearTimeout(id);
  }, [scrub]);
  return (
    <View style={{width: w, height: px(24)}} className="justify-center">
      <View className="h-[6px] rounded-full bg-snow/20 overflow-hidden" style={{width: w}}>
        <View className="absolute left-0 top-0 h-[6px] bg-snow/30" style={{width: at(buffered)}} />
        <View className="absolute left-0 top-0 h-[6px] bg-accent-hi" style={{width: at(shown)}} />
      </View>
      {chapters.slice(1).map(chapter => (
        <View key={chapter.t} className="absolute w-[3px] h-[6px] bg-ink/80" style={{left: at(chapter.t)}} />
      ))}
      {ab ? <View className="absolute h-[6px] bg-warm/60" style={{left: at(ab.a), width: Math.max(2, at(ab.b) - at(ab.a))}} /> : null}
      <View className="absolute w-[16px] h-[16px] rounded-full bg-snow" style={{left: at(shown) - px(8)}} />
      {scrub != null ? (
        <View className="absolute bottom-[30px] w-[240px] h-[150px] rounded-xl bg-raised"
          style={{left: Math.max(0, Math.min(w - px(240), at(scrub) - px(120)))}}>
          <Tone tone={meta?.tone} style={{borderRadius: px(12)}} />
          {thumb ? <Image source={{uri: thumb}} resizeMode="cover" className="absolute inset-0 rounded-xl" /> : null}
          <View className="absolute left-0 right-0 bottom-0 h-[34px] rounded-b-xl bg-ink/70 items-center justify-center">
            <Text className="font-heavy text-[16px] text-snow">{clock(scrub)}</Text>
          </View>
          <View className="absolute inset-0 rounded-xl border-2 border-accent-hi" />
        </View>
      ) : null}
    </View>
  );
}

function Times() {
  const position = usePlayer(s => s.position);
  const duration = usePlayer(s => s.duration);
  const speed = usePlayer(s => s.speed);
  const left = Math.max(0, duration - position);
  return (
    <View className="flex-row justify-between" style={{width: px(BAR_W)}}>
      <Text className="font-semi text-[15px] text-snow">{clock(position)}</Text>
      <Text className="font-mid text-[14px] text-soft">
        {`-${clock(left)}  ·  ends ${wallClock(left / speed)}${speed !== 1 ? `  ·  ${speed}×` : ''}`}
      </Text>
    </View>
  );
}

function OsdButton({icon, label: text, onPress, focusKey: key, autoFocus, big}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} focusKey={key} autoFocus={autoFocus}
      onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className={big ? 'flex-row items-center h-[58px] min-w-[58px] px-[15px] gap-[8px] rounded-2xl bg-snow/10 border-2 border-transparent focused:bg-accent focused:border-accent-hi'
        : 'flex-row items-center h-[48px] min-w-[48px] px-[12px] gap-[8px] rounded-xl bg-snow/10 border-2 border-transparent focused:bg-accent focused:border-accent-hi'}>
      <Icon name={icon} size={big ? 28 : 22} color={COLOR.white} />
      {focused && text ? <Text className="font-semi text-[14px] text-white pr-[6px]">{text}</Text> : null}
    </View>
  );
}

function PlayPause({autoFocus}) {
  const state = usePlayer(s => s.state);
  const playing = state === 'playing';
  return <OsdButton big icon={playing ? 'pause' : 'play'} label={playing ? 'Pause' : 'Play'} onPress={togglePause}
    focusKey="osd-play" autoFocus={autoFocus} />;
}

// --- panels ------------------------------------------------------------------------------

function PanelRow({title, value, checked, onPress, onFocus, autoFocus, focusKey: key}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} autoFocus={autoFocus} focusKey={key} onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[50px] px-[16px] gap-[12px] rounded-xl border-2 border-transparent focused:border-accent-hi focused:bg-raised">
      <View className="w-[22px]">
        {checked ? <Icon name="check" size={20} color={COLOR.accent} /> : null}
      </View>
      <Text numberOfLines={1} className={focused ? 'flex-1 font-semi text-[15px] text-snow' : 'flex-1 font-mid text-[15px] text-soft'}>{title}</Text>
      {value != null ? <Text className={focused ? 'font-semi text-[14px] text-snow' : 'font-mid text-[14px] text-muted'}>{value}</Text> : null}
    </View>
  );
}

// A minus/plus pair for delays, 50 ms a press.
function Stepper({title, value, unit = 'ms', step = 50, min = -500, max = 500, onChange}) {
  const sign = value > 0 ? '+' : '';
  return (
    <View className="flex-row items-center h-[50px] px-[16px] gap-[12px]">
      <View className="w-[22px]" />
      <Text className="flex-1 font-mid text-[15px] text-snow">{title}</Text>
      <StepKey icon="back" onPress={() => onChange(Math.max(min, value - step))} />
      <Text className="w-[90px] text-center font-semi text-[15px] text-snow">{`${sign}${value} ${unit}`}</Text>
      <StepKey icon="plus" onPress={() => onChange(Math.min(max, value + step))} />
    </View>
  );
}

function StepKey({icon, onPress}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="w-[40px] h-[40px] rounded-full items-center justify-center bg-ink border-2 border-line focused:bg-accent focused:border-accent-hi">
      <Icon name={icon === 'back' ? 'back' : 'plus'} size={18} color={focused ? COLOR.white : COLOR.soft} />
    </View>
  );
}

const Heading = ({children}) => <Text className="font-heavy text-[12px] text-muted px-[16px] mt-[10px] mb-[2px]">{children}</Text>;

function cyclePref(key) {
  savePrefs({[key]: next(key)});
}

function AudioPanel() {
  const audio = usePlayer(s => s.audio);
  const index = usePlayer(s => s.audioIndex);
  const p = usePrefs();
  const bitstream = usePlayer(s => s.bitstream);
  const current = audio[index];
  const output = DEMO ? (current?.passthrough && p.passthrough ? `Bitstream ${current.codec}` : p.audioOutput === 'stereo' ? 'PCM stereo' : 'PCM 7.1')
    : bitstream ? `Bitstream · ${bitstream}` : p.passthrough ? 'PCM (not offered)' : 'PCM';
  return (
    <>
      <Heading>TRACKS</Heading>
      {audio.map((track, i) => (
        <PanelRow key={i} title={`${track.lang}  ·  ${track.label}`} checked={i === index} autoFocus={i === index}
          value={track.passthrough && p.passthrough ? 'Bitstream' : null} onPress={() => setAudioTrack(i)} />
      ))}
      <Heading>SOUND</Heading>
      <Stepper title="Delay" value={p.audioDelayMs} onChange={setAudioDelay} />
      <PanelRow title="Night mode" value={label('nightMode')} onPress={() => { cyclePref('nightMode'); applySound(); }} />
      <PanelRow title="Boost" value={label('boost')} onPress={() => { cyclePref('boost'); applySound(); }} />
      <PanelRow title="Equaliser" value={label('eqPreset')} onPress={() => { cyclePref('eqPreset'); applySound(); }} />
      <PanelRow title="Passthrough" value={output} onPress={() => setPassthrough(!p.passthrough)} />
    </>
  );
}

function OnlineSubsPanel({onDone}) {
  const [list, setList] = useState(null);
  useEffect(() => { searchSubtitles().then(setList).catch(() => setList([])); }, []);
  if (!list) return <View className="h-[120px] items-center justify-center"><Spinner /></View>;
  if (!list.length) return <PanelRow title="Nothing found for this title" autoFocus onPress={onDone} />;
  return list.map((sub, i) => (
    <PanelRow key={sub.url} title={langName(sub.lang)} value={sub.source} autoFocus={i === 0}
      onPress={() => { addSubtitle(sub); toast(`${langName(sub.lang)} subtitles added`); onDone(); }} />
  ));
}

function SubtitlesPanel({onSwitch}) {
  const subs = usePlayer(s => s.subs);
  const index = usePlayer(s => s.subIndex);
  const delay = usePlayer(s => s.subDelayMs);
  const sub2 = usePlayer(s => s.sub2Index);
  usePrefs();
  // Picture-based tracks (PGS, VobSub) only show one at a time.
  const textTracks = subs.filter(t => !t.bitmap && !['PGS', 'VobSub', 'DVB'].includes(t.format));
  const second = subs.find((t, i) => (t.id ?? i) === sub2);
  return (
    <>
      <Heading>TRACKS</Heading>
      <PanelRow title="Off" checked={index < 0} autoFocus={index < 0} onPress={() => setSubTrack(-1)} />
      {subs.map((track, i) => {
        const id = track.id ?? i;   // the engine's track number on the console
        return <PanelRow key={id} title={track.label} value={track.format} checked={id === index} autoFocus={id === index}
          onPress={() => setSubTrack(id)} />;
      })}
      <PanelRow title="Search online" value="All languages" onPress={() => onSwitch('subsOnline')} />
      {textTracks.length > 1 ? (
        <PanelRow title="Second subtitle, at the top" value={second ? second.label : 'Off'} onPress={() => {
          const ids = [-1, ...textTracks.map(t => t.id ?? subs.indexOf(t)).filter(id => id !== index)];
          setSecondSub(ids[(ids.indexOf(sub2) + 1) % ids.length]);
        }} />
      ) : null}
      <Heading>TIMING</Heading>
      <Stepper title="Delay" value={delay} min={-10000} max={10000} onChange={setSubDelay} />
      <Heading>STYLE</Heading>
      <PanelRow title="Size" value={label('subSize')} onPress={() => { cyclePref('subSize'); applySubStyle(); }} />
      <PanelRow title="Colour" value={label('subColor')} onPress={() => { cyclePref('subColor'); applySubStyle(); }} />
      <PanelRow title="Edge" value={label('subEdge')} onPress={() => { cyclePref('subEdge'); applySubStyle(); }} />
      <PanelRow title="Position" value={label('subPosition')} onPress={() => { cyclePref('subPosition'); applySubStyle(); }} />
    </>
  );
}

const SPEEDS = [0.25, 0.5, 0.75, 1, 1.25, 1.5, 1.75, 2, 3, 4];
function SpeedPanel() {
  const speed = usePlayer(s => s.speed);
  const bitstream = usePlayer(s => s.bitstream);
  // The receiver decodes a bitstream at its own pace: speed needs the sound decoded here.
  if (bitstream) {
    return <PanelRow title="Speed needs decoded sound" value="Decode here" autoFocus onPress={() => setPassthrough(false, false)} />;
  }
  return SPEEDS.map(value => (
    <PanelRow key={value} title={value === 1 ? 'Normal' : `${value}×`} checked={value === speed} autoFocus={value === speed}
      onPress={() => setSpeed(value)} />
  ));
}

function ChaptersPanel({onDone}) {
  const chapters = usePlayer(s => s.chapters);
  const position = usePlayer(s => s.position);
  const current = chapters.reduce((found, chapter, i) => (chapter.t <= position ? i : found), 0);
  return chapters.map((chapter, i) => (
    <PanelRow key={chapter.t} title={chapter.title} value={clock(chapter.t)} checked={i === current} autoFocus={i === current}
      onPress={() => { seekTo(chapter.t); onDone(); }} />
  ));
}

const ZOOMS = [[1, '100%'], [1.25, '125%'], [1.5, '150%'], [2, '200%'], [0.75, '75%']];
const ASPECTS = [[0, 'As recorded'], [16 / 9, '16:9'], [4 / 3, '4:3'], [2.35, '2.35:1'], [1.85, '1.85:1'], [21 / 9, '21:9']];
const after = (list, value) => list[(list.findIndex(([v]) => v === value) + 1) % list.length][0];
const nameOf = (list, value) => (list.find(([v]) => v === value) || list[0])[1];

function PicturePanel() {
  usePrefs();
  const zoom = usePlayer(s => s.zoom);
  const aspect = usePlayer(s => s.aspect);
  return (
    <>
      <PanelRow title="View" value={label('viewMode')} onPress={() => { cyclePref('viewMode'); setView(prefs.viewMode); }} autoFocus />
      <PanelRow title="Zoom" value={nameOf(ZOOMS, zoom)} onPress={() => setPicture({zoom: after(ZOOMS, zoom)})} />
      <PanelRow title="Aspect ratio" value={nameOf(ASPECTS, aspect)} onPress={() => setPicture({aspect: after(ASPECTS, aspect)})} />
      <PanelRow title="Upscaling" value={label('upscaler')} onPress={() => { cyclePref('upscaler'); applyPicture(); }} />
      <PanelRow title="HDR output" value={label('hdrOutput')} onPress={() => cyclePref('hdrOutput')} />
    </>
  );
}

function EpisodesPanel({onDone}) {
  const target = usePlayer(s => s.target);
  const videos = target?.meta?.videos || [];
  return videos.map(video => (
    <PanelRow key={video.id} title={`${episodeCode(video.season, video.episode)}  ${video.title}`} checked={video.id === target.video?.id}
      autoFocus={video.id === target.video?.id} onPress={() => { onDone(); openPlayer({...target, video}, {fromStart: true}); }} />
  ));
}

const SLEEP = [0, 15, 30, 60, 90];
function MorePanel({onDone, onStats, statsOn}) {
  const ab = usePlayer(s => s.ab);
  const state = usePlayer(s => s.state);
  const target = usePlayer(s => s.target);
  const [marks, setMarks] = useState(() => bookmarksFor(target));
  const focusedMark = useRef(null);
  useController(action => {
    if (action === 'square' && focusedMark.current != null && marks.includes(focusedMark.current)) {
      setMarks(removeBookmark(target, focusedMark.current));
      focusedMark.current = null;
    }
  });
  const sleepAt = usePlayer(s => s.sleepAt);
  const minutesLeft = sleepAt ? Math.max(1, Math.round((sleepAt - Date.now()) / 60000)) : 0;
  const loop = () => {
    const {position} = player.get();
    if (!ab) setAB({a: position, b: Infinity});
    else if (ab.b === Infinity) setAB({a: ab.a, b: Math.max(position, ab.a + 1)});
    else setAB(null);
  };
  const nextSleep = () => {
    const index = SLEEP.findIndex(value => value >= minutesLeft);
    setSleep(SLEEP[(Math.max(0, index) + 1) % SLEEP.length]);
  };
  return (
    <>
      <PanelRow title="A-B loop" autoFocus value={!ab ? 'Set A' : ab.b === Infinity ? `Set B (A ${clock(ab.a)})` : 'Clear'} onPress={loop} />
      <PanelRow title="Sleep timer" value={minutesLeft ? `${minutesLeft} min` : 'Off'} onPress={nextSleep} />
      {!DEMO && state === 'paused' ? <PanelRow title="Next frame" value="R1 while paused" onPress={stepFrame} /> : null}
      <Heading>BOOKMARKS</Heading>
      <PanelRow title="Mark this moment" value={clock(player.get().position)} onPress={() => {
        setMarks(addBookmark(target, player.get().position));
        toast('Bookmarked');
      }} />
      {marks.map(t => (
        <PanelRow key={t} title={clock(t)} value="Square removes" onPress={() => { seekTo(t); onDone(); }}
          onFocus={() => { focusedMark.current = t; }} />
      ))}
      <PanelRow title="Statistics" value={statsOn ? 'On' : 'Off'} onPress={onStats} />
      <PanelRow title="Start over" onPress={() => { seekTo(0); onDone(); }} />
    </>
  );
}

const PANELS = {
  audio: {title: 'Audio', Body: AudioPanel}, subs: {title: 'Subtitles', Body: SubtitlesPanel},
  speed: {title: 'Speed', Body: SpeedPanel}, chapters: {title: 'Chapters', Body: ChaptersPanel},
  picture: {title: 'Picture', Body: PicturePanel}, episodes: {title: 'Episodes', Body: EpisodesPanel},
  more: {title: 'More', Body: MorePanel}, subsOnline: {title: 'Subtitles online', Body: OnlineSubsPanel},
};

function Panel({name, onClose, onStats, statsOn, onSwitch}) {
  const {title, Body} = PANELS[name];
  return (
    <FocusScope trap autoFocus focusKey={`panel-${name}`} onBack={() => { onClose(); return true; }}>
      <motion.View className="absolute right-0 top-0 h-screen w-[440px] bg-panel/95 border-l border-line pt-[40px] px-[16px]"
        initial={{x: 60}} animate={{x: 0}} exit={{x: 80, transition: transitions.exit}} transition={transitions.panel}>
        <Text className="font-heavy text-[22px] text-snow px-[16px] mb-[10px]">{title}</Text>
        <ScrollView className="flex-1">
          <View className="gap-[2px] pb-[120px]">
            <Body onDone={onClose} onStats={onStats} statsOn={statsOn} onSwitch={onSwitch} />
          </View>
        </ScrollView>
      </motion.View>
    </FocusScope>
  );
}

// While a copy is being prepared: what is happening (peers, a debrid service's progress).
function Opening() {
  const status = usePlayer(s => s.status);
  const name = usePlayer(s => s.target?.meta?.name);
  return (
    <View className="absolute inset-0 items-center justify-center gap-[16px] bg-ink">
      <Spinner size={40} />
      <Text className="font-heavy text-[22px] text-snow">{name || ''}</Text>
      {status ? <Text className="font-mid text-[15px] text-soft">{status}</Text> : null}
    </View>
  );
}

function Stats() {
  const stats = usePlayer(s => s.stats);
  const quality = usePlayer(s => s.quality);
  const buffered = usePlayer(s => s.buffered - s.position);
  if (!stats) return null;
  const rows = [['Source', stats.source], ['Video', `${quality.video} · ${quality.res} · ${quality.hdr || 'SDR'}`],
    ['Decoder', stats.decoder], ['Output', stats.output], ['Audio', stats.audioOut],
    ['Bitrate', `${stats.bitrate} Mbit/s`], ['Buffer', `${Math.round(buffered)} s`], ['Dropped', String(stats.dropped)]];
  return (
    <View className="absolute left-[56px] top-[180px] w-[420px] p-[16px] gap-[6px] rounded-2xl bg-ink/85 border border-line">
      {rows.map(([name, value]) => (
        <View key={name} className="flex-row gap-[12px]">
          <Text className="w-[80px] font-mid text-[13px] text-muted">{name}</Text>
          <Text numberOfLines={1} className="flex-1 font-semi text-[13px] text-snow">{value}</Text>
        </View>
      ))}
    </View>
  );
}

// Skip intro, and Up Next near the end of an episode.
function Prompts({osd}) {
  const intro = usePlayer(activeSkip);
  const ended = usePlayer(s => s.state === 'ended');
  // Up Next from the start of the credits when they are known (15 s to decide), else the last 15 s.
  const upNext = usePlayer(s => {
    const credits = creditsAt(s);
    return s.next && (s.state === 'ended' || (credits != null ? s.position >= credits : s.duration - s.position <= 15)) ? s.next : null;
  });
  const left = usePlayer(s => {
    const credits = creditsAt(s);
    return Math.ceil(credits != null ? Math.min(credits + 15, s.duration) - s.position : s.duration - s.position);
  });
  const p = usePrefs();
  useEffect(() => {
    if (intro && p.skipIntro === 'auto') skipIntro();
  }, [intro, p.skipIntro]);
  useEffect(() => {
    if (upNext && (left <= 0 || ended) && p.autoplayNext) playNext();
  }, [upNext, left, ended, p.autoplayNext]);
  // With the controls hidden the prompt takes focus, so Cross answers it.
  const showing = intro && p.skipIntro === 'ask' ? 'skip-intro' : upNext && p.upNext ? 'up-next' : null;
  useEffect(() => {
    if (showing && !osd) setTimeout(() => focusKey(showing), 0);
  }, [showing, osd]);
  if (intro && p.skipIntro === 'ask') {
    return (
      <View className={osd ? 'absolute right-[56px] bottom-[200px]' : 'absolute right-[56px] bottom-[60px]'}>
        <Button icon="next" label={intro.kind === 'recap' ? 'Skip recap' : 'Skip intro'} onPress={skipIntro} focusKey="skip-intro" autoFocus={!osd} />
      </View>
    );
  }
  if (upNext && p.upNext) {
    return (
      <View className={osd ? 'absolute right-[56px] bottom-[200px] w-[360px] p-[18px] gap-[12px] rounded-3xl bg-panel/95 border border-line'
        : 'absolute right-[56px] bottom-[60px] w-[360px] p-[18px] gap-[12px] rounded-3xl bg-panel/95 border border-line'}>
        <Text className="font-heavy text-[12px] text-muted">{`UP NEXT  ·  ${Math.max(0, left)} s`}</Text>
        <Text numberOfLines={1} className="font-heavy text-[17px] text-snow">{`${episodeCode(upNext.season, upNext.episode)}  ${upNext.title}`}</Text>
        <Button primary label="Play now" onPress={playNext} focusKey="up-next" autoFocus={!osd} />
      </View>
    );
  }
  return null;
}

function ResumeAsk() {
  const resumeAt = usePlayer(s => s.resumeAt);
  return (
    <FocusScope trap autoFocus focusKey="resume-ask">
      <View className="absolute inset-0 bg-ink/60 items-center justify-center">
        <View className="p-[22px] gap-[12px] rounded-3xl bg-panel border border-line">
          <Button primary label={`Resume from ${clock(resumeAt)}`} onPress={() => answerResume(false)} autoFocus />
          <Button icon="replay" label="Start over" onPress={() => answerResume(true)} />
        </View>
      </View>
    </FocusScope>
  );
}

// --- the page --------------------------------------------------------------------------

export function PlayerScreen({hide}) {
  const nav = useNav();
  const state = usePlayer(s => s.state);
  const music = usePlayer(isMusic);
  const queue = usePlayer(s => s.queue);
  const hasNext = usePlayer(s => Boolean(s.next));
  const error = usePlayer(s => s.error);
  const series = usePlayer(s => s.target?.meta?.type === 'series');
  const chapters = usePlayer(s => s.chapters);
  const [osd, setOsd] = useState(true);
  const [panel, setPanel] = useState(null);
  const [scrub, setScrub] = useState(null);
  const [statsOn, setStatsOn] = useState(false);
  const [seekFocused, setSeekFocused] = useState(false);
  const hideTimer = useRef(null);
  const p = usePrefs();

  const poke = useCallback(() => {
    setOsd(true);
    clearTimeout(hideTimer.current);
    hideTimer.current = setTimeout(() => {
      if (player.get().state === 'playing') { setOsd(false); setScrub(null); }
    }, HIDE_MS);
  }, []);
  useEffect(() => { poke(); return () => clearTimeout(hideTimer.current); }, [poke]);
  useEffect(() => { if (state === 'paused') { clearTimeout(hideTimer.current); setOsd(true); } else poke(); }, [state, poke]);
  useNavigationEvents(event => { if (osd && event.type !== 'back') poke(); });
  // The engine lifts its subtitles above the controls while they show.
  useEffect(() => { setOsdVisible(osd); }, [osd]);

  const stop = useCallback(() => {
    if (!player.get().open) return;
    closePlayer();
    appEvents.emit('progress');
    nav.pop();
  }, [nav]);
  // From the page that says it won't play: the report starts with what this was.
  const report = useCallback(() => {
    const torrent = /^(?:torrent:|magnet:)/i.test(player.get().target?.stream?.url || '');
    stop();
    nav.push('report', {problem: torrent ? 'torrent' : 'play'});
  }, [nav, stop]);
  // The end closes the player, unless the next episode is about to start.
  // A song's queue moves on by itself (engine.js); the screen closes once it has run out.
  useEffect(() => {
    if (state === 'ended' && !queue && !(hasNext && p.autoplayNext)) stop();
  }, [state, queue, hasNext, p.autoplayNext, stop]);

  const chapterJump = dir => {
    const {position} = player.get();
    const times = chapters.map(chapter => chapter.t);
    const target = dir > 0 ? times.find(t => t > position + 1) : [...times].reverse().find(t => t < position - 3);
    if (target != null) seekTo(target); else if (dir < 0) seekTo(0);
  };

  // Raw input while the controls are hidden, and scrubbing while the seek bar has focus.
  useController(action => {
    if (panel || state === 'ask') return;
    if (music) { musicSeek(action); return; }
    if (seekFocused && osd && (action === 'left' || action === 'right')) {
      const {position, duration} = player.get();
      const from = scrub != null ? scrub : position;
      setScrub(Math.max(0, Math.min(duration - 1, from + (action === 'right' ? 1 : -1) * p.seekStep)));
      poke();
      return;
    }
    // Triangle and Square open the subtitle and audio panels with or without the controls up.
    if (action === 'triangle') { openPanel('subs'); return; }
    if (action === 'square') { openPanel('audio'); return; }
    if (osd) return;
    if (action === 'left' || action === 'right') { seekBy((action === 'right' ? 1 : -1) * p.seekStep); return; }
    if (action === 'r1' && state === 'paused' && stepFrame()) return;   // paused: frame by frame
    if (action === 'l1' || action === 'r1') { chapterJump(action === 'r1' ? 1 : -1); return; }
    if (action === 'l2' || action === 'r2') { seekBy(action === 'r2' ? 60 : -60); return; }
    if (action === 'up' || action === 'down') { poke(); setTimeout(() => focusKey('osd-play'), 0); }
  });

  const onBack = () => {
    if (music && state !== 'error') {   // the song plays on behind the menus
      setMinimized(true);
      nav.pop();
      toast('Still playing: the music button in the top bar brings it back');
      return true;
    }
    if (scrub != null) { setScrub(null); return true; }
    if (osd && state === 'playing') { clearTimeout(hideTimer.current); setOsd(false); return true; }
    stop();
    return true;
  };

  const openPanel = name => { clearTimeout(hideTimer.current); setPanel(name); };
  // The panel animates out; focus goes back to the controls at once so Circle works straight away.
  const closePanel = () => {
    setPanel(null);
    poke();
    setTimeout(() => focusKey('osd-play') || focusKey('surface'), 0);
  };

  if (music) {
    return (
      <FocusScope trap autoFocus focusKey="player" onBack={onBack}>
        <View className={hide ? 'hidden' : 'absolute inset-0'}>
          <NowPlaying onAudio={() => openPanel('audio')} />
          {state === 'opening' ? <Opening /> : null}
          {state === 'error' ? (
            <FocusScope trap autoFocus focusKey="player-error">
              <View className="absolute inset-0 items-center justify-center gap-[20px] bg-ink/85">
                <Text className="font-heavy text-[24px] text-snow">{error || "This song couldn't be played"}</Text>
                <View className="flex-row gap-[16px]">
                  <Button icon="back" label="Back" onPress={stop} autoFocus />
                  <Button icon="send" label="Send a report" onPress={report} />
                </View>
              </View>
            </FocusScope>
          ) : null}
          <AnimatePresence>
            {panel ? <Panel key={panel} name={panel} onClose={() => { setPanel(null); setTimeout(() => focusKey('music-play'), 0); }}
              statsOn={false} onStats={() => {}} /> : null}
          </AnimatePresence>
        </View>
      </FocusScope>
    );
  }

  return (
    <FocusScope trap autoFocus focusKey="player" onBack={onBack}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        {DEMO ? <DemoPicture /> : null}
        {/* With the controls hidden one invisible target keeps focus: Cross pauses. */}
        {!osd ? <View focusKey="surface" autoFocus onPress={() => { togglePause(); poke(); }} className="absolute inset-0" /> : null}
        <motion.View className="absolute left-0 top-0 w-screen h-[170px]" initial={false}
          animate={{y: osd ? 0 : -180}} transition={transitions.panel}>
          <TopBar />
        </motion.View>
        {statsOn ? <Stats /> : null}
        <motion.View className="absolute left-0 bottom-0 w-screen h-[230px]" initial={false}
          animate={{y: osd ? 0 : 240}} transition={transitions.panel}>
          <View className="absolute inset-0 bg-gradient-to-t from-ink/95 via-ink/70 to-transparent" />
          {osd ? (
            <FocusScope focusKey="osd" restoreFocus>
              <View className="absolute left-[56px] bottom-[34px] gap-[14px]">
                <View focusKey="osd-seek" focusable onFocus={() => setSeekFocused(true)}
                  onBlur={() => { setSeekFocused(false); setScrub(null); }}
                  onPress={() => { if (scrub != null) { seekTo(scrub); setScrub(null); } else togglePause(); }}
                  className="py-[6px] rounded-full">
                  <SeekBar scrub={scrub} />
                </View>
                <Times />
                <View className="flex-row items-center gap-[10px] mt-[4px]">
                  <OsdButton icon="back10" label={`${p.seekStep} s`} onPress={() => seekBy(-p.seekStep)} focusKey="osd-back" />
                  <PlayPause autoFocus />
                  <OsdButton icon="fwd10" label={`${p.seekStep} s`} onPress={() => seekBy(p.seekStep)} focusKey="osd-fwd" />
                  <View className="w-[24px]" />
                  <OsdButton icon="audio" label="Audio" onPress={() => openPanel('audio')} focusKey="osd-audio" />
                  <OsdButton icon="subs" label="Subtitles" onPress={() => openPanel('subs')} focusKey="osd-subs" />
                  <OsdButton icon="speed" label="Speed" onPress={() => openPanel('speed')} focusKey="osd-speed" />
                  <OsdButton icon="chapters" label="Chapters" onPress={() => openPanel('chapters')} focusKey="osd-chapters" />
                  <OsdButton icon="picture" label="Picture" onPress={() => openPanel('picture')} focusKey="osd-picture" />
                  {series ? <OsdButton icon="library" label="Episodes" onPress={() => openPanel('episodes')} focusKey="osd-episodes" /> : null}
                  <OsdButton icon="more" label="More" onPress={() => openPanel('more')} focusKey="osd-more" />
                </View>
              </View>
            </FocusScope>
          ) : null}
        </motion.View>
        {state === 'playing' || state === 'paused' || state === 'ended' ? <Prompts osd={osd} /> : null}
        {state === 'opening' ? <Opening /> : null}
        {state === 'ask' ? <ResumeAsk /> : null}
        {state === 'error' ? (
          <FocusScope trap autoFocus focusKey="player-error">
            <View className="absolute inset-0 items-center justify-center gap-[20px] bg-ink/85">
              <Text className="font-heavy text-[24px] text-snow">{error || "This video couldn't be played"}</Text>
              <View className="flex-row gap-[16px]">
                <Button icon="back" label="Back" onPress={stop} autoFocus />
                <Button icon="send" label="Send a report" onPress={report} />
              </View>
            </View>
          </FocusScope>
        ) : null}
        <AnimatePresence>
          {panel ? <Panel key={panel} name={panel} onClose={closePanel} statsOn={statsOn} onSwitch={setPanel}
            onStats={() => setStatsOn(on => !on)} /> : null}
        </AnimatePresence>
      </View>
    </FocusScope>
  );
}
