// Settings, Ghost Stream's way: sections down the left, a panel row per setting on the right.
// Short choices are segmented pills (every choice in view, the pill glides to the pick, a check
// flashes when it is saved); long lists cycle with Cross; switches flip. Values reach the player
// when a title opens.
import {memo, useEffect, useState} from 'react';
import {Image, View, Text, FocusScope, ScrollView, motion, AnimatePresence, transitions} from '@ps5-react/core';
import {COLOR, Icon, Segmented, Switch, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {appEvents, toast} from '../app/events.js';
import {DEMO, accountState, rescanLibrary, signOut} from '../data/engine.js';
import {OPTIONS, label, next, savePrefs, usePrefs} from '../settings.js';
import {SCROBBLERS} from '../data/scrobble.js';
import {installed, installedNow, move as moveAddon, uninstall} from '../data/addons.js';
import {openMenu} from '../app/menus.jsx';
import {startCompanion} from '../app/companion.jsx';
import {call as engineCall} from '../data/native.js';
import {lastReport} from '../data/report.js';
import {VERSION} from '../version.js';

const LEFT = 56, TOP = 100, NAV_W = 250, ROWS_X = LEFT + NAV_W + 28, ROWS_W = 1280 - ROWS_X - 56;
const SAVED_MS = 1100;

// [kind, title, pref key, segment width]: seg = segmented pill, cycle = Cross cycles, flip = switch.
const SECTIONS = [
  {key: 'video', icon: 'picture', label: 'Video', rows: [
    ['seg', 'HDR output', 'hdrOutput', 150], ['seg', 'HDR on an SDR TV', 'toneMap', 100], ['seg', 'Refresh rate', 'refresh', 150],
    ['seg', 'Dolby Vision', 'dolbyVision', 160], ['seg', 'Upscaling', 'upscaler', 96], ['seg', 'Deinterlace', 'deinterlace', 90],
    ['seg', 'Decoder', 'decoder', 140], ['seg', 'View', 'viewMode', 84]]},
  {key: 'audio', icon: 'audio', label: 'Audio', rows: [
    ['seg', 'Output', 'audioOutput', 96], ['sink', 'TV or receiver', 'sink'], ['flip', 'Passthrough to the receiver', 'passthrough'],
    ['flip', 'Dolby Digital', 'ptAc3', null, 'passthrough'], ['flip', 'Dolby Digital Plus and Atmos', 'ptEac3', null, 'passthrough'],
    ['flip', 'DTS', 'ptDts', null, 'passthrough'], ['flip', 'Dolby TrueHD (experimental)', 'ptTruehd', null, 'passthrough'],
    ['seg', 'Night mode', 'nightMode', 80], ['seg', 'Boost', 'boost', 80], ['seg', 'Equaliser', 'eqPreset', 84], ['cycle', 'Language', 'audioLanguage'],
    ['flip', 'Skip commentary tracks', 'skipCommentary'], ['delay', 'Delay for this TV', 'audioDelayMs']]},
  {key: 'subtitles', icon: 'subs', label: 'Subtitles', rows: [
    ['flip', 'Subtitles', 'subtitlesOn'], ['cycle', 'Language', 'subLanguage'], ['seg', 'Size', 'subSize', 96],
    ['seg', 'Font', 'subFont', 104], ['seg', 'Colour', 'subColor', 84], ['seg', 'Edge', 'subEdge', 84],
    ['seg', 'Position', 'subPosition', 96], ['seg', 'Styled subtitles', 'subAss', 150],
    ['flip', 'Hide sound descriptions and names', 'subSdh'], ['cycle', 'Text encoding', 'subEncoding'], ['seg', 'Find missing ones', 'subSearch', 128]]},
  {key: 'playback', icon: 'play', label: 'Playback', rows: [
    ['seg', 'Resume', 'resume', 84], ['seg', 'Seek step', 'seekStep', 70], ['seg', 'Intros and recaps', 'skipIntro', 128],
    ['flip', 'Up Next card', 'upNext'], ['flip', 'Play the next episode', 'autoplayNext'], ['seg', 'Read ahead', 'readAhead', 70],
    ['flip', 'Controller vibration', 'vibration'], ['flip', 'Clock in the player', 'clock']]},
  {key: 'network', icon: 'magnet', label: 'Network and torrents', rows: [
    ['seg', 'Connections per stream', 'connections', 56], ['seg', 'Which copy plays first', 'sourceOrder', 132],
    ['seg', 'Torrent cache', 'torrentCache', 76], ['flip', 'Keep sharing after playback', 'keepSeeding']]},
  {key: 'accounts', icon: 'person', label: 'Accounts'},
  {key: 'addons', icon: 'addon', label: 'Addons'},
  {key: 'remote', icon: 'phone', label: 'Remote'},
  {key: 'about', icon: 'info', label: 'About'},
];

function useSavedFlash() {
  const [saved, setSaved] = useState(null);
  useEffect(() => {
    if (!saved) return undefined;
    const id = setTimeout(() => setSaved(null), SAVED_MS);
    return () => clearTimeout(id);
  }, [saved]);
  return [saved, key => setSaved({key, id: Date.now()})];
}

function SavedCheck({show, id}) {
  return (
    <View className="w-[26px] items-center">
      <AnimatePresence>
        {show ? (
          <motion.View key={id} initial={{opacity: 0, scale: 0.6}} animate={{opacity: 1, scale: 1}}
            exit={{opacity: 0, transition: transitions.exit}} transition={transitions.pop}>
            <View className="w-[24px] h-[24px] rounded-full bg-accent items-center justify-center">
              <Icon name="check" size={16} color={COLOR.white} />
            </View>
          </motion.View>
        ) : null}
      </AnimatePresence>
    </View>
  );
}

// A row that is itself the focus target: a cycling value, a switch, a link.
function PressRow({title, value, on, onPress, dim, after}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className={dim ? 'flex-row items-center h-[60px] px-[22px] gap-[16px] rounded-2xl bg-panel/75 border-2 border-line opacity-50'
        : 'flex-row items-center h-[60px] px-[22px] gap-[16px] rounded-2xl bg-panel/75 border-2 border-line focused:border-accent-hi focused:bg-raised'}
      style={{width: px(ROWS_W)}}>
      <Text className="flex-1 font-semi text-[16px] text-snow">{title}</Text>
      {on != null ? <Switch on={on} /> : value != null ? (
        <View className="flex-row items-center gap-[8px]">
          <Text className={focused ? 'font-semi text-[15px] text-snow' : 'font-semi text-[15px] text-soft'}>{value}</Text>
          <Icon name="chevron" size={16} color={focused ? COLOR.accent : COLOR.muted} />
        </View>
      ) : null}
      {after}
    </View>
  );
}

function StepKey({icon, onPress}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="w-[40px] h-[40px] rounded-full items-center justify-center bg-ink border-2 border-line focused:bg-accent focused:border-accent-hi">
      <Icon name={icon} size={18} color={focused ? COLOR.white : COLOR.soft} />
    </View>
  );
}

// What the HDMI chain says it decodes, read from the console each time Audio opens.
function SinkRow({title}) {
  const [sink, setSink] = useState(null);
  useEffect(() => { try { setSink(engineCall('player.sink')); } catch { setSink(null); } }, []);
  const value = !sink || DEMO ? 'Dolby Digital, DTS' : !sink.known ? 'Lists no formats: passthrough is tried'
    : sink.formats.length ? sink.formats.join(', ') : 'PCM only';
  return <PressRow title={sink?.name ? `${title}: ${sink.name}` : title} value={value} />;
}

const Rows = memo(function Rows({section}) {
  const p = usePrefs();
  const [saved, flash] = useSavedFlash();
  const set = (key, value) => { if (p[key] !== value) { savePrefs({[key]: value}); flash(key); } };
  return section.rows.map(([kind, title, key, width, needs]) => {
    const dim = needs && !p[needs];
    const check = <SavedCheck show={saved?.key === key} id={saved?.id} />;
    if (kind === 'seg') {
      return (
        <View key={key} className="flex-row items-center h-[60px] px-[22px] gap-[16px] rounded-2xl bg-panel" style={{width: px(ROWS_W)}}>
          <Text className="flex-1 font-semi text-[16px] text-snow">{title}</Text>
          <Segmented options={OPTIONS[key].map(([value, text]) => ({value, label: text}))} value={p[key]}
            onPick={value => set(key, value)} keyPrefix={`set-${key}`} width={width} />
          {check}
        </View>
      );
    }
    if (kind === 'flip') {
      return <PressRow key={key} title={title} on={Boolean(p[key])} dim={dim} after={check}
        onPress={() => { if (!dim) set(key, !p[key]); }} />;
    }
    if (kind === 'sink') return <SinkRow key={key} title={title} />;
    if (kind === 'delay') {
      const value = p[key];
      return (
        <View key={key} className="flex-row items-center h-[60px] px-[22px] gap-[12px] rounded-2xl bg-panel" style={{width: px(ROWS_W)}}>
          <Text className="flex-1 font-semi text-[16px] text-snow">{title}</Text>
          <StepKey icon="back" onPress={() => set(key, Math.max(-500, value - 50))} />
          <Text className="w-[90px] text-center font-semi text-[15px] text-snow">{`${value > 0 ? '+' : ''}${value} ms`}</Text>
          <StepKey icon="plus" onPress={() => set(key, Math.min(500, value + 50))} />
          {check}
        </View>
      );
    }
    return <PressRow key={key} title={title} value={label(key)} after={check} onPress={() => set(key, next(key))} />;
  });
});

// Services signed in to here: debrid (a code on the phone, or the account's API key) and the
// trackers. Media servers, playlists and shares are added and removed in Sources.
const ACCOUNTS = [
  ['realdebrid', 'Real-Debrid', 'signin'], ['alldebrid', 'AllDebrid', 'signin'], ['premiumize', 'Premiumize', 'form'],
  ['torbox', 'TorBox', 'form'], ['debridlink', 'Debrid-Link', 'form'], ['plex', 'Plex', 'signin'],
  ['trakt', 'Trakt', 'signin'], ['simkl', 'SIMKL', 'signin'],
];

function AccountsRows() {
  const nav = useNav();
  const [, setVersion] = useState(0);
  useEffect(() => appEvents.on('accounts', () => setVersion(v => v + 1)), []);
  useEffect(() => appEvents.on('sources', () => setVersion(v => v + 1)), []);
  return ACCOUNTS.filter(([id]) => !SCROBBLERS[id] || SCROBBLERS[id].available()).map(([id, name, how]) => {
    const on = accountState(id);
    return (
      <PressRow key={id} title={name} value={on ? 'Signed in' : 'Sign in'}
        after={on ? <View className="w-[8px] h-[8px] rounded-full bg-good" /> : <View className="w-[8px]" />}
        onPress={() => {
          if (!on) { nav.push(how === 'form' ? 'form' : 'signin', how === 'form' ? {kind: id} : {service: id}); return; }
          signOut(id);
          setVersion(v => v + 1);
          appEvents.emit('sources');
          toast(`Signed out of ${name}`);
        }} />
    );
  });
}

// Stremio addons, in the order their streams are listed.
function AddonRows() {
  const nav = useNav();
  const [list, setList] = useState(installedNow());
  useEffect(() => { installed().then(setList).catch(() => {}); }, []);
  useEffect(() => appEvents.on('sources', () => setList(installedNow())), []);
  const refresh = () => setList(installedNow());
  return (
    <>
      {list.map(({manifest}, i) => (
        <PressRow key={manifest.id} title={manifest.name} value={manifest.version ? `v${manifest.version}` : ''}
          onPress={() => openMenu(manifest.name, [
            ...(i > 0 ? [{icon: 'prev', label: 'Move up', run: () => { moveAddon(manifest.id, -1); refresh(); }}] : []),
            ...(i < list.length - 1 ? [{icon: 'next', label: 'Move down', run: () => { moveAddon(manifest.id, 1); refresh(); }}] : []),
            {icon: 'trash', label: 'Remove', run: () => { uninstall(manifest.id); refresh(); toast(`${manifest.name} removed`); }},
          ])} />
      ))}
      <PressRow title="Install an addon" value="Add" onPress={() => nav.push('form', {kind: 'addon'})} />
    </>
  );
}

// The phone and PC companion: its address, the pairing code and a QR code that opens the page
// already paired. Casting (DLNA) runs with it.
function RemoteRows() {
  const p = usePrefs();
  const [info, setInfo] = useState(null);
  useEffect(() => {
    if (DEMO) return undefined;
    const load = () => { try { setInfo(engineCall('companion.info')); } catch { setInfo(null); } };
    load();
    return appEvents.on('companion-changed', load);
  }, []);
  // The switch shows the server, not the saved choice, so a press on a server that failed to start
  // tries again instead of saving "off".
  const on = p.companion !== false && Boolean(info?.on);
  const toggle = () => {
    savePrefs({companion: !on});
    const now = startCompanion(!on);
    setInfo(now);
    if (!on && now?.error) toast(`The companion did not start: ${now.error}`, {error: true});
  };
  return (
    <>
      <PressRow title="Phone and PC companion" on={on} onPress={toggle} />
      {on ? (
        <View className="flex-row gap-[22px] p-[20px] rounded-2xl bg-panel" style={{width: px(ROWS_W)}}>
          {info.qr ? <Image source={info.qr} className="rounded-xl" style={{width: px(150), height: px(150)}} /> : null}
          <View className="flex-1 gap-[10px] justify-center">
            <Text className="font-heavy text-[22px] text-snow">{info.address}</Text>
            <Text className="font-mid text-[15px] text-soft">Open it in a browser on your phone or PC, or scan the code.</Text>
            <View className="flex-row items-center gap-[10px]">
              <Text className="font-semi text-[15px] text-muted">Code</Text>
              <Text className="font-heavy text-[26px] text-snow tracking-[4px]">{info.pin}</Text>
            </View>
          </View>
        </View>
      ) : null}
      <PressRow title="Cast to Ghost Play (DLNA)" value={on ? 'On' : 'With the companion'} />
    </>
  );
}

function AboutRows() {
  const nav = useNav();
  const last = lastReport();
  return (
    <>
      <PressRow title="Something not working?" value={last ? `Send a report (your last: ${last})` : 'Send a report'} onPress={() => nav.push('report', {})} />
      <PressRow title="Ghost Play" value={DEMO ? `${VERSION} · demo engine` : VERSION} />
      <View className="px-[22px] py-[16px] gap-[6px] rounded-2xl bg-panel" style={{width: px(ROWS_W)}}>
        <Text className="font-semi text-[16px] text-snow">Credits</Text>
        <Text className="font-inter text-[13px] leading-[20px] text-soft">
          {'Interface engine: PS5 React by half144 and contributors (GPL-3.0). Player engine: EVO Player and '
            + 'Prospero Player lineage (GPL-3.0). Inter and Noto fonts (OFL).' + (DEMO ? ' Demo films: Blender Foundation open movies (CC BY).' : '')}
        </Text>
      </View>
    </>
  );
}

// What this build of the player acts on. The demo shows every planned setting; the console only
// the ones that do something there yet.
const ON_CONSOLE = new Set(['hdrOutput', 'viewMode', 'audioLanguage', 'subtitlesOn', 'subLanguage', 'subSize',
  'subColor', 'subEdge', 'subPosition', 'resume', 'seekStep', 'upNext', 'autoplayNext', 'vibration', 'clock',
  'sourceOrder', 'torrentCache', 'keepSeeding', 'nightMode', 'boost', 'eqPreset', 'audioDelayMs', 'upscaler', 'refresh', 'deinterlace', 'decoder', 'audioOutput', 'sink', 'passthrough', 'ptAc3', 'ptEac3', 'ptDts', 'ptTruehd', 'subAss', 'subSdh', 'subEncoding']);
const CONSOLE_SECTIONS = new Set(['video', 'audio', 'subtitles', 'playback', 'network', 'library', 'accounts', 'addons', 'remote', 'about']);

function LibraryRows() {
  return <PressRow title="Scan drives again" value="Scan" onPress={() => { rescanLibrary(); toast('Scanning your drives'); }} />;
}

function SectionTab({entry, selected, onFocus}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusable focusKey={`section-${entry.key}`} onFocus={() => { setFocused(true); onFocus(); }} onBlur={() => setFocused(false)}
      className={selected ? 'flex-row items-center h-[50px] pl-[14px] pr-[16px] gap-[12px] rounded-xl bg-panel/75 border-2 border-transparent focused:border-accent-hi'
        : 'flex-row items-center h-[50px] pl-[14px] pr-[16px] gap-[12px] rounded-xl border-2 border-transparent focused:border-accent-hi'}>
      <View className={selected ? 'w-[4px] h-[22px] rounded-full bg-accent' : 'w-[4px] h-[22px]'} />
      <Icon name={entry.icon} size={20} color={selected || focused ? COLOR.accent : COLOR.muted} />
      <Text className={selected || focused ? 'font-semi text-[15px] text-snow' : 'font-mid text-[15px] text-soft'}>{entry.label}</Text>
    </View>
  );
}

const sections = () => (DEMO ? SECTIONS : [...SECTIONS.slice(0, 4), {key: 'library', icon: 'layers', label: 'Library'},
  ...SECTIONS.slice(4)].filter(entry => CONSOLE_SECTIONS.has(entry.key))
  .map(entry => (entry.rows ? {...entry, rows: entry.rows.filter(row => ON_CONSOLE.has(row[2]))} : entry)));

export function SettingsScreen({hide, covered}) {
  const [section, setSection] = useState('video');
  const list = sections();
  const current = list.find(entry => entry.key === section) || list[0];
  return (
    <FocusScope restoreFocus focusKey="screen-settings" inert={covered} onBack={() => { focusKey('tab:settings'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <View className="absolute gap-[6px]" style={{left: px(LEFT), top: px(TOP), width: px(NAV_W)}}>
          <FocusScope focusKey="settings-sections" restoreFocus>
            {list.map(entry => (
              <SectionTab key={entry.key} entry={entry} selected={entry.key === section} onFocus={() => setSection(entry.key)} />
            ))}
          </FocusScope>
        </View>
        <ScrollView className="absolute bottom-0" style={{left: px(ROWS_X), top: px(TOP), width: px(ROWS_W + 8)}}>
          <View key={section} className="gap-[10px] pb-[220px]">
            {current.rows ? <Rows section={current} /> : section === 'accounts' ? <AccountsRows /> : section === 'addons' ? <AddonRows />
              : section === 'remote' ? <RemoteRows /> : section === 'library' ? <LibraryRows /> : <AboutRows />}
          </View>
        </ScrollView>
      </View>
    </FocusScope>
  );
}
