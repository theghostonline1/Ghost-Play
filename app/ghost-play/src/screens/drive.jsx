// A disc drive (the PS5's own or a USB one) and the disc in it. A DVD or Blu-ray, 4K ones included, lists
// its titles to play, as a disc from files does, and Back up copies it to a USB drive or the internal
// storage: the whole disc as an .iso (an exact copy, still encrypted, that plays here with the same keys
// as the disc), or, when the viewer's keys open it, one title decrypted to an .m2ts with every audio and
// subtitle track. An empty drive is looked at again every few seconds, so a disc shows when it goes in.
import {useCallback, useEffect, useState} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {Button, COLOR, Icon, Spinner, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {openMenu} from '../app/menus.jsx';
import {failed} from '../app/events.js';
import {playFile} from '../app/player.jsx';
import {BackupPanel, Panel, backUpTo} from '../app/backup.jsx';
import {Hints, clock} from '../../ui.jsx';
import {TitleRow, playTitle} from './disc.jsx';
import {driveState, gb, stopBackup, useBackup} from '../data/discs.js';

const LEFT = 56, WIDTH = 1280 - 2 * LEFT;

function kindLabel(drive) {
  if (!drive?.media || drive.game) return '';
  if (drive.disc?.uhd || drive.uhd) return '4K Ultra HD Blu-ray';
  return {bluray: 'Blu-ray', dvd: 'DVD'}[drive.disc?.kind || drive.kind] || '';
}

// What a disc that can't be played from here (yet) says.
function Notice({drive}) {
  const info = drive.disc;
  if (!info) {
    return (
      <Panel icon="disc" title="Ghost Play can't read the video on this disc">
        <Text className="font-mid text-[15px] text-soft">It can still copy the whole disc to an image.</Text>
      </Panel>
    );
  }
  if (info.locked) {
    return (
      <Panel icon="lock" title={`This ${info.uhd ? '4K Blu-ray' : 'Blu-ray'} is encrypted`}>
        <Text className="font-mid text-[15px] text-soft">
          {`It plays with your own AACS keys, and ${info.why || 'they do not open it yet'}. Put your KEYDB.cfg at ${info.keys} (FTP or USB), then open the drive again.`}
        </Text>
        <Text className="font-mid text-[15px] text-soft">
          You can back it up as a disc image now: the image plays here too, with the same keys.</Text>
      </Panel>
    );
  }
  if (info.bdplus) {
    return (
      <Panel icon="warning" title="This disc also uses BD+">
        <Text className="font-mid text-[15px] text-soft">
          Ghost Play can't undo BD+, so the video may not play. The disc image copies fine.</Text>
      </Panel>
    );
  }
  return null;
}

export function DriveScreen({params, hide, covered}) {
  const nav = useNav();
  const {source} = params;
  const dev = source.path;
  const [drive, setDrive] = useState(null);
  const [error, setError] = useState('');
  const backup = useBackup();
  const mine = backup.dev === dev && backup.state !== 'idle';
  const busy = mine && backup.state === 'running';

  const load = useCallback(() => {
    setError('');
    return driveState(dev).then(setDrive).catch(e => setError(failed('drive', e)));
  }, [dev]);
  useEffect(() => { load(); }, [load]);
  // An empty drive, or one spinning a disc up: look again, so the disc shows when it is ready.
  useEffect(() => {
    if (!drive || drive.media || covered || hide) return undefined;
    const id = setTimeout(load, drive.busy ? 1500 : 3000);
    return () => clearTimeout(id);
  }, [drive, covered, hide, load]);

  const info = drive?.media && !drive.game ? drive.disc : null;
  const name = info?.name || (drive?.media && !drive.game ? 'Disc' : source.name);
  const titles = info && !info.locked ? [...info.titles].sort((a, b) => (b.n === info.main) - (a.n === info.main)) : [];
  const main = titles.find(t => t.n === info.main) || titles[0];
  const canBackUp = Boolean(drive?.media && !drive.game);

  const backUp = () => {
    const to = (kind, bytes, playlist, fileName) => backUpTo(bytes, {dev, kind, playlist, name: fileName});
    const whole = drive.gb * 1e9;
    const options = [{icon: 'disc', label: `Whole disc (.iso)  ·  ${gb(whole)}`, run: () => to('iso', whole, 0, name)}];
    if (info?.kind === 'bluray' && main && !info.bdplus) {
      options.push({icon: 'play', label: `Main feature (.m2ts)  ·  ${gb(main.bytes)}`, run: () => to('title', main.bytes, main.n, name)});
      const others = titles.filter(t => t !== main).slice(0, 10);
      if (others.length) {
        options.push({icon: 'chapters', label: 'Another title (.m2ts)', run: () => openMenu('Which title?', others.map(t => ({
          icon: 'chapters', label: `Title ${t.n}  ·  ${clock(t.seconds)}  ·  ${gb(t.bytes)}`,
          run: () => to('title', t.bytes, t.n, `${name} - title ${t.n}`)})))});
      }
    }
    if (options.length === 1) options[0].run(); else openMenu(`Back up ${name}`, options);
  };

  const openCopy = () => playFile(nav, {name: backup.name, url: backup.path}, backup.place);

  let body = null;
  if (error) {
    body = <Text className="font-semi text-[18px] text-soft">{error}</Text>;
  } else if (!drive) {
    body = <><Spinner /><Text className="font-semi text-[17px] text-soft">Reading the disc</Text></>;
  } else if (!drive.media || drive.game) {
    body = (
      <>
        <Icon name="disc" size={44} color={COLOR.accent} />
        <Text className="font-heavy text-[22px] text-snow">{drive.game ? 'This is a game disc' : drive.busy ? 'The disc is spinning up' : 'No disc in the drive'}</Text>
        <Text className="font-mid text-[16px] text-soft text-center">
          {drive.game ? 'Ghost Play plays and backs up DVD and Blu-ray movies, 4K ones too.'
            : 'Put in a DVD or Blu-ray, 4K ones too. It shows here when it is ready.'}</Text>
      </>
    );
  }

  return (
    <FocusScope autoFocus restoreFocus focusKey="drive" inert={covered} onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <View className="absolute top-[40px] flex-row items-center gap-[14px]" style={{left: px(LEFT), width: px(WIDTH)}}>
          <View className="w-[52px] h-[52px] rounded-xl bg-accent items-center justify-center">
            <Icon name="disc" size={26} color={COLOR.white} />
          </View>
          <Text numberOfLines={1} className="flex-1 font-heavy text-[28px] text-snow">{name}</Text>
          <Text className="font-semi text-[15px] text-muted">{kindLabel(drive)}</Text>
        </View>
        {body ? (
          <View className="absolute inset-0 items-center justify-center gap-[12px]" style={{paddingLeft: px(LEFT), paddingRight: px(LEFT)}}>
            {body}
            {error || drive ? <View className="mt-[14px]"><Button icon="refresh" label="Look again" autoFocus onPress={load} /></View> : null}
          </View>
        ) : (
          <View className="absolute gap-[14px]" style={{left: px(LEFT), top: px(116), width: px(WIDTH), bottom: px(64)}}>
            <View className="flex-row gap-[12px]">
              {main && !busy ? <Button primary label={titles.length > 1 ? 'Play the main feature' : 'Play'} autoFocus
                onPress={() => playTitle(nav, info, main, source.name)} /> : null}
              {busy ? <Button icon="stop" label="Stop the backup" autoFocus onPress={() => stopBackup()} />
                : canBackUp ? <Button icon="download" label="Back up" autoFocus={!main} onPress={backUp} /> : null}
              {mine && backup.state === 'done' ? <Button icon="disc" label="Open the copy" onPress={openCopy} /> : null}
            </View>
            {mine ? <BackupPanel backup={backup} /> : null}
            {!busy ? <Notice drive={drive} /> : null}
            {titles.length ? (
              <ScrollView className="flex-1" contentContainerStyle={{gap: px(8)}}>
                {titles.map(title => (
                  <TitleRow key={title.n} title={title} main={title.n === info.main} onPress={() => playTitle(nav, info, title, source.name)} />
                ))}
              </ScrollView>
            ) : null}
          </View>
        )}
        <View className="absolute right-[56px] bottom-[18px]"><Hints items={[['cross', 'Select'], ['circle', 'Back']]} /></View>
      </View>
    </FocusScope>
  );
}
