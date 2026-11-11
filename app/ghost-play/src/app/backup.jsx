// A disc backup's pieces shared by the drive's page and a disc from files (screens/drive.jsx, disc.jsx):
// where it can go (a menu of the places with room for it) and how it is going (a panel).
import {View, Text} from '@ps5-react/core';
import {COLOR, Icon, ProgressBar, px} from '../ui/kit.jsx';
import {toast} from './events.js';
import {openMenu} from './menus.jsx';
import {minutes} from '../../ui.jsx';
import {backupPlaces, gb, percent, startBackup} from '../data/discs.js';

const WIDTH = 1280 - 2 * 56;
const FAT32_MAX = 4 * 2 ** 30;

/** Asks where a backup of `bytes` goes, then starts it ({dev, kind, playlist, name}). */
export async function backUpTo(bytes, args) {
  let places;
  try { places = await backupPlaces(); } catch (e) { toast(e?.message || String(e), {error: true}); return; }
  const fits = places.filter(p => p.free > bytes + 64e6 && !(p.fat32 && bytes >= FAT32_MAX));
  if (!fits.length) {
    toast(!places.length ? 'Connect a USB drive to back up to'
      : `No drive has room for ${gb(bytes)}${places.some(p => p.fat32) && bytes >= FAT32_MAX ? ' (FAT32 drives hold files up to 4 GB)' : ''}`,
    {error: true});
    return;
  }
  openMenu('Back up to', fits.map(p => ({icon: p.icon, label: `${p.name}  ·  ${gb(p.free)} free`,
    run: () => startBackup({...args, place: p.path}, p.name)})));
}

export function Panel({icon, tone = COLOR.accent, title, right, children}) {
  return (
    <View className="p-[18px] gap-[10px] rounded-2xl bg-panel/75 border-2 border-line" style={{width: px(WIDTH)}}>
      <View className="flex-row items-center gap-[12px]">
        <Icon name={icon} size={24} color={tone} />
        <Text numberOfLines={1} className="flex-1 font-heavy text-[18px] text-snow">{title}</Text>
        {right ? <Text className="font-heavy text-[18px] text-snow">{right}</Text> : null}
      </View>
      {children}
    </View>
  );
}

export function BackupPanel({backup}) {
  const running = backup.state === 'running';
  const left = running && backup.rate > 0 && backup.total ? (backup.total - backup.done) / backup.rate : 0;
  const file = backup.path.split('/').slice(-2).join('/');
  if (running) {
    const facts = [backup.total ? `${gb(backup.done)} of ${gb(backup.total)}` : 'Starting',
      backup.rate > 0 ? `${Math.round(backup.rate / 1e6)} MB/s` : '', left > 0 ? (left < 60 ? 'under a minute left' : `${minutes(left)} left`) : '',
      backup.bad ? `${backup.bad} unreadable sectors` : ''].filter(Boolean).join('  ·  ');
    return (
      <Panel icon="download" title={`Backing up to ${backup.place}`} right={`${percent(backup)}%`}>
        <ProgressBar fraction={backup.total ? backup.done / backup.total : 0} />
        <Text className="font-mid text-[15px] text-soft">{facts}</Text>
        <Text numberOfLines={1} className="font-mid text-[14px] text-muted">{file}</Text>
      </Panel>
    );
  }
  if (backup.state === 'done') {
    return (
      <Panel icon="check" tone={COLOR.good} title={`Backed up to ${backup.place}`}>
        <Text numberOfLines={1} className="font-mid text-[15px] text-soft">{file}</Text>
        {backup.bad ? <Text className="font-mid text-[14px] text-muted">
          {`${backup.bad} sectors wouldn't read and were left as zeros: the copy may skip there.`}</Text> : null}
      </Panel>
    );
  }
  return (
    <Panel icon="warning" tone={COLOR.muted} title={backup.state === 'stopped' ? 'Backup stopped' : "The backup didn't finish"}>
      <Text className="font-mid text-[15px] text-soft">
        {backup.state === 'stopped' ? 'Nothing was kept.' : backup.error || 'It stopped early.'}</Text>
    </Panel>
  );
}

