// A DVD or Blu-ray from a folder or an .iso: its titles, the main feature first, with their length and
// chapters. Cross plays one (chapters are then in the player's Chapters panel). An encrypted Blu-ray
// without the viewer's own keys says where KEYDB.cfg goes. A Blu-ray that plays can save a title as an
// .m2ts (decrypted, every track kept), say from an image backed up before the keys were in.
import {useEffect, useState} from 'react';
import {BackHandler, View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {Button, COLOR, Icon, Spinner, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {openPlayer} from '../data/engine.js';
import {job} from '../data/native.js';
import {gb, stopBackup, useBackup} from '../data/discs.js';
import {openMenu} from '../app/menus.jsx';
import {failed} from '../app/events.js';
import {BackupPanel, backUpTo} from '../app/backup.jsx';
import {Hints, clock} from '../../ui.jsx';

const LEFT = 56, WIDTH = 1280 - 2 * LEFT;

export function TitleRow({title, main, onPress, autoFocus}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} autoFocus={autoFocus} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[64px] px-[18px] gap-[16px] rounded-2xl bg-panel/75 border-2 border-line focused:border-accent-hi focused:bg-raised"
      style={{width: px(WIDTH)}}>
      <Icon name={main ? 'play' : 'chapters'} size={24} color={main || focused ? COLOR.accent : COLOR.muted} />
      <Text className="flex-1 font-semi text-[17px] text-snow">{main ? `Main feature · Title ${title.n}` : `Title ${title.n}`}</Text>
      <Text className="font-mid text-[15px] text-muted">
        {[title.seconds ? clock(title.seconds) : '', title.chapters ? `${title.chapters} chapters` : '',
          title.angles > 1 ? `${title.angles} angles` : ''].filter(Boolean).join('  ·  ')}
      </Text>
    </View>
  );
}

/** Plays one title of a disc read by disc.info (or disc.drive). */
export function playTitle(nav, info, title, sourceName) {
  const name = info.name;
  openPlayer({meta: {id: `disc:${info.root}:${title.n}`, type: 'movie', name, tone: 4, videos: []},
    file: {name, url: title.url}, stream: {addonName: sourceName || 'Disc', label: `Title ${title.n}`, url: title.url}});
  nav.push('player', {});
}

export function DiscScreen({params, hide, covered}) {
  const nav = useNav();
  const {entry, source} = params;
  const [info, setInfo] = useState(null);
  const [error, setError] = useState('');
  useEffect(() => {
    job('disc.info', {path: entry.url}).then(r => (r?.error ? setError(failed('disc', r.error)) : setInfo(r)))
      .catch(e => setError(failed('disc', e)));
  }, [entry.url]);

  // Nothing focusable while it loads or when it fails: Circle is taken here then.
  useEffect(() => {
    if (covered || hide || info?.titles?.length) return undefined;
    const sub = BackHandler.addEventListener('hardwareBackPress', () => { nav.pop(); return true; });
    return () => sub.remove();
  });

  const play = title => playTitle(nav, {...info, name: info.name || entry.name}, title, source?.name);
  // The main feature first, then the rest in disc order.
  const titles = info ? [...info.titles].sort((a, b) => (b.n === info.main) - (a.n === info.main)) : [];
  const backup = useBackup();
  const mine = Boolean(info) && backup.dev === info.root && backup.state !== 'idle';
  const busy = mine && backup.state === 'running';
  const canSave = info?.kind === 'bluray' && !info.bdplus && titles.length > 0;
  const save = () => {
    const name = info.name || entry.name;
    const to = t => backUpTo(t.bytes, {dev: info.root, kind: 'title', playlist: t.n, name: t.n === info.main ? name : `${name} - title ${t.n}`});
    if (titles.length === 1) { to(titles[0]); return; }
    openMenu('Save as .m2ts', titles.slice(0, 11).map(t => ({icon: t.n === info.main ? 'play' : 'chapters',
      label: `${t.n === info.main ? 'Main feature' : `Title ${t.n}`}  ·  ${clock(t.seconds)}  ·  ${gb(t.bytes)}`, run: () => to(t)})));
  };

  return (
    <FocusScope autoFocus restoreFocus focusKey="disc" inert={covered} onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <View className="absolute top-[40px] flex-row items-center gap-[14px]" style={{left: px(LEFT), width: px(WIDTH)}}>
          <View className="w-[52px] h-[52px] rounded-xl bg-accent items-center justify-center">
            <Icon name="disc" size={26} color={COLOR.white} />
          </View>
          <Text numberOfLines={1} className="flex-1 font-heavy text-[28px] text-snow">{info?.name || entry.name}</Text>
          {info ? <Text className="font-semi text-[15px] text-muted">{info.kind === 'bluray' ? (info.uhd ? '4K Ultra HD Blu-ray' : 'Blu-ray') : 'DVD'}</Text> : null}
        </View>
        {!info && !error ? <View className="absolute inset-0 items-center justify-center"><Spinner /></View> : null}
        {error ? (
          <View className="absolute inset-0 items-center justify-center">
            <Text className="font-semi text-[18px] text-soft">{error}</Text>
          </View>
        ) : null}
        {info?.locked ? (
          <View className="absolute inset-0 items-center justify-center gap-[12px]" style={{paddingLeft: px(LEFT), paddingRight: px(LEFT)}}>
            <Icon name="lock" size={40} color={COLOR.accent} />
            <Text className="font-heavy text-[22px] text-snow">This Blu-ray is encrypted</Text>
            <Text className="font-mid text-[16px] text-soft text-center">
              {`It plays with your own AACS keys${info.why ? `, and ${info.why}` : ''}. Put your KEYDB.cfg at ${info.keys} (FTP or USB), then open the disc again.`}
            </Text>
          </View>
        ) : null}
        {titles.length ? (
          <View className="absolute gap-[14px]" style={{left: px(LEFT), top: px(116), width: px(WIDTH), bottom: px(70)}}>
            {canSave ? (
              <View className="flex-row gap-[12px]">
                {busy ? <Button icon="stop" label="Stop saving" onPress={() => stopBackup()} />
                  : <Button icon="download" label="Save as .m2ts" onPress={save} />}
              </View>
            ) : null}
            {mine ? <BackupPanel backup={backup} /> : null}
            <ScrollView className="flex-1" contentContainerStyle={{gap: px(8)}}>
              {titles.map((title, i) => (
                <TitleRow key={title.n} title={title} main={title.n === info.main} autoFocus={i === 0} onPress={() => play(title)} />
              ))}
            </ScrollView>
          </View>
        ) : null}
        <View className="absolute right-[56px] bottom-[18px]"><Hints items={[['cross', 'Play'], ['circle', 'Back']]} /></View>
      </View>
    </FocusScope>
  );
}
