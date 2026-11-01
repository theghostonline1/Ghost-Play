// Sources: everywhere Ghost Play can play from, grouped as the engine finds them: this PS5 (USB,
// internal, the disc drive), the network (SMB, NFS, DLNA), media servers, debrid and torrents,
// live TV and addons. A tile opens its files, or its sign-in when it has no account yet.
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView, motion, transitions} from '@ps5-react/core';
import {COLOR, Icon, SectionTitle, Spinner, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {loadSources, accountState} from '../data/engine.js';
import {addTorrent, removeSource} from '../data/sources.js';
import {driveState, driveTag, useBackup} from '../data/discs.js';
import {appEvents, toast} from '../app/events.js';
import {askText} from './keyboard.jsx';
import {playFile} from '../app/player.jsx';
import {openMenu} from '../app/menus.jsx';
import {Hints} from '../../ui.jsx';

const LEFT = 56, TILE_W = 214, TILE_H = 128, GAP = 16, LIFT = 8;

const SourceTile = memo(function SourceTile({source, onPress, autoFocus, onFocusTile}) {
  const [focused, setFocused] = useState(false);
  const signedIn = source.kind === 'account' && accountState(source.id);
  const good = source.good || signedIn;
  const tag = signedIn ? 'Signed in' : source.tag;
  return (
    <motion.View onPress={onPress} autoFocus={autoFocus} focusKey={`source-${source.id}`}
      onFocus={() => { setFocused(true); onFocusTile?.(source); }} onBlur={() => setFocused(false)} whileFocus={{y: -LIFT}} transition={transitions.focus}
      className={focused ? 'p-[16px] justify-between rounded-2xl bg-raised border-2 border-accent-hi'
        : 'p-[16px] justify-between rounded-2xl bg-panel border-2 border-line'}
      style={{width: px(TILE_W), height: px(TILE_H)}}>
      <View className={focused ? 'w-[44px] h-[44px] rounded-xl bg-accent items-center justify-center'
        : 'w-[44px] h-[44px] rounded-xl bg-ink items-center justify-center'}>
        <Icon name={source.icon} size={24} color={focused ? COLOR.white : COLOR.accent} />
      </View>
      <View className="gap-[5px]">
        <Text numberOfLines={1} className="font-semi text-[16px] text-snow">{source.name}</Text>
        {tag ? (
          <View className="flex-row items-center gap-[6px]">
            {good ? <View className="w-[7px] h-[7px] rounded-full bg-good" /> : null}
            <Text numberOfLines={1} className="font-mid text-[12px] text-muted">{tag}</Text>
          </View>
        ) : null}
      </View>
    </motion.View>
  );
});

function Group({title, count, children}) {
  return (
    <View scrollAnchor className="gap-[8px]">
      <SectionTitle title={title} count={count} />
      <View className="flex-row flex-wrap" style={{gap: px(GAP), width: px(1280 - 2 * LEFT + LIFT)}}>{children}</View>
    </View>
  );
}

export function SourcesScreen({hide, covered}) {
  const nav = useNav();
  const [groups, setGroups] = useState(null);
  const reload = useCallback(() => { loadSources().then(setGroups).catch(() => setGroups([])); }, []);
  // A drive's tile says what disc is in it: the drive is asked (nothing read off the disc) whenever the
  // screen shows, and again every few seconds while it stays in view.
  const [drives, setDrives] = useState({});
  const backup = useBackup();
  useEffect(() => {
    if (!groups || hide || covered) return undefined;
    const tiles = groups.flatMap(group => group.items).filter(source => source.kind === 'disc' && source.path);
    if (!tiles.length) return undefined;
    let live = true;
    const ask = () => tiles.forEach(tile => driveState(tile.path, true)
      .then(drive => { if (live) setDrives(now => ({...now, [tile.id]: drive})); }).catch(() => {}));
    ask();
    const id = setInterval(ask, 5000);
    return () => { live = false; clearInterval(id); };
  }, [groups, hide, covered]);
  useEffect(() => { reload(); }, [reload]);
  useEffect(() => appEvents.on('sources', reload), [reload]);
  useEffect(() => appEvents.on('accounts', reload), [reload]);

  // Back from a source's page lands on the tile that opened it.
  const opened = useRef(null);
  useEffect(() => {
    if (covered || !opened.current) return undefined;
    const id = setTimeout(() => focusKey(`source-${opened.current}`), 0);
    return () => clearTimeout(id);
  }, [covered]);

  const open = useCallback(source => {
    opened.current = source.id;
    if (source.kind === 'files') nav.push('browse', {source});
    else if (source.kind === 'account') nav.push(accountState(source.id) ? 'browse' : 'signin', {source, service: source.id});
    else if (source.kind === 'link') {
      askText(nav, {title: 'Open a link', kind: 'url', placeholder: 'https://… or magnet:?xt=…'}).then(async url => {
        if (!url) return;
        if (/^magnet:|\.torrent(\?|$)/i.test(url)) {
          try {
            await addTorrent(url);
            nav.push('browse', {source: {id: 'torrents', provider: 'torrents', name: 'Torrents', icon: 'magnet'}});
          } catch (e) { toast(e?.message || String(e), {error: true}); }
          return;
        }
        playFile(nav, {name: url.split('/').pop().split('?')[0] || url, url}, 'Link');
      });
    }
    else if (source.kind === 'add') nav.push('add-source', {});
    else if (source.kind === 'disc' && source.path) nav.push('drive', {source});
    else if (source.kind === 'disc') toast('No disc in the drive');
  }, [nav]);

  // Square on a source the user added: remove it (or sign out of the service).
  const current = useRef(null);
  const onFocusTile = useCallback(source => { current.current = source; }, []);
  const onAction = useCallback(action => {
    const source = current.current;
    if ((action !== 'square' && action !== 'options') || !source?.provider || !['share', 'server', 'debrid', 'iptv', 'feed'].includes(source.provider)) return false;
    openMenu(source.name, [{icon: 'trash', label: source.provider === 'debrid' ? 'Sign out' : 'Remove', run: () => {
      removeSource(source);
      toast(source.provider === 'debrid' ? `Signed out of ${source.name}` : `${source.name} removed`);
      reload();
    }}]);
    return true;
  }, [reload]);

  return (
    <FocusScope restoreFocus focusKey="screen-sources" inert={covered} onBack={() => { focusKey('tab:sources'); return true; }} onAction={onAction}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink'}>
        {!groups ? <View className="absolute inset-0 items-center justify-center"><Spinner /></View> : (
          <ScrollView revealAlign="start" revealMargin={LIFT} className="absolute bottom-0" style={{top: px(92), left: 0, right: 0}}>
            <View className="gap-[22px] pb-[260px]" style={{paddingLeft: px(LEFT), paddingTop: px(LIFT)}}>
              {groups.map(group => (
                <Group key={group.key} title={group.title} count={group.items.length}>
                  {group.items.map(source => {
                    const tagged = source.kind === 'disc' && source.path
                      ? {...source, tag: driveTag(drives[source.id] || null, backup) || 'Disc drive'} : source;
                    return <SourceTile key={source.id} source={tagged} onPress={() => open(tagged)} onFocusTile={onFocusTile} />;
                  })}
                </Group>
              ))}
            </View>
          </ScrollView>
        )}
        <View className="absolute left-0 bottom-0 w-screen h-[64px] bg-gradient-to-t from-ink to-transparent" />
        <View className="absolute right-[56px] bottom-[18px]"><Hints items={[['cross', 'Open'], ['square', 'Options'], ['shoulders', 'Tabs']]} /></View>
      </View>
    </FocusScope>
  );
}

// Add a source: every kind Ghost Play connects to.
const KINDS = [
  {key: 'smb', icon: 'share', name: 'SMB share'}, {key: 'nfs', icon: 'share', name: 'NFS export'},
  {key: 'sftp', icon: 'drive', name: 'SFTP'}, {key: 'ftp', icon: 'drive', name: 'FTP'}, {key: 'ftps', icon: 'lock', name: 'FTPS'},
  {key: 'webdav', icon: 'globe', name: 'WebDAV'}, {key: 'jellyfin', icon: 'server', name: 'Jellyfin'},
  {key: 'plex', icon: 'server', name: 'Plex', signin: true}, {key: 'emby', icon: 'server', name: 'Emby'},
  {key: 'realdebrid', icon: 'cloud', name: 'Real-Debrid', signin: true}, {key: 'alldebrid', icon: 'cloud', name: 'AllDebrid', signin: true},
  {key: 'premiumize', icon: 'cloud', name: 'Premiumize'}, {key: 'torbox', icon: 'cloud', name: 'TorBox'},
  {key: 'debridlink', icon: 'cloud', name: 'Debrid-Link'}, {key: 'magnet', icon: 'magnet', name: 'Torrent or magnet'},
  {key: 'm3u', icon: 'tv', name: 'IPTV playlist'}, {key: 'xtream', icon: 'tv', name: 'Xtream account'},
  {key: 'stalker', icon: 'tv', name: 'MAG portal'}, {key: 'addon', icon: 'addon', name: 'Stremio addon'},
  {key: 'rss', icon: 'rss', name: 'RSS feed'},
];

export function AddSourceScreen({hide, covered}) {
  const nav = useNav();
  const pick = kind => {
    if (kind.signin) nav.replace('signin', {service: kind.key});
    else nav.replace('form', {kind: kind.key});
  };
  return (
    <FocusScope autoFocus restoreFocus focusKey="screen-add-source" inert={covered} onBack={() => nav.pop()}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink'}>
        <Text className="absolute top-[44px] font-heavy text-[30px] text-snow" style={{left: px(LEFT)}}>Add a source</Text>
        <View className="absolute flex-row flex-wrap" style={{top: px(110), left: px(LEFT), width: px(1280 - 2 * LEFT + LIFT), gap: px(GAP)}}>
          {KINDS.map((kind, i) => (
            <SourceTile key={kind.key} source={{id: kind.key, icon: kind.icon, name: kind.name}} autoFocus={i === 0}
              onPress={() => pick(kind)} />
          ))}
        </View>
      </View>
    </FocusScope>
  );
}
