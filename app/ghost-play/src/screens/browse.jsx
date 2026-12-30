// A source's files: folders first, then what plays (video, audio, discs as ISO/BDMV/VIDEO_TS,
// playlists). Circle climbs a folder, and leaves the source at its top.
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {BackHandler, Image, View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {Button, COLOR, Icon, Spinner, Tag, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {browse, playMusic} from '../data/engine.js';
import {nowNext} from '../data/sources.js';
import {isStreamPlaylist, parsePlaylist, readPlaylist} from '../data/playlists.js';
import {playFile} from '../app/player.jsx';
import {failed, toast} from '../app/events.js';
import {Hints} from '../../ui.jsx';
import {art} from '../artwork.js';

const LEFT = 56, LIST_Y = 128, ROW_H = 64, ROW_GAP = 8, WIDTH = 1280 - 2 * LEFT;
const ICON = {dir: 'folder', video: 'file', audio: 'music', disc: 'disc', playlist: 'chapters', image: 'image', subtitle: 'subs',
  torrent: 'magnet', file: 'file'};

const size = gb => (gb >= 1 ? `${gb.toFixed(1)} GB` : gb >= 0.01 ? `${Math.round(gb * 1024)} MB` : '');

const EntryRow = memo(function EntryRow({entry, index, onPress, onFocus}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} focusKey={`entry-${index}`} autoFocus={index === 0}
      onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => setFocused(false)}
      className="flex-row items-center px-[18px] gap-[16px] rounded-2xl bg-panel/75 border-2 border-line focused:border-accent-hi focused:bg-raised"
      style={{width: px(WIDTH), height: px(ROW_H)}}>
      {entry.poster ? (
        <Image source={{uri: art(entry.poster, 'poster')}} resizeMode="cover" className="rounded-lg bg-raised"
          style={{width: px(entry.live ? 72 : 34), height: px(48)}} />
      ) : <Icon name={ICON[entry.type] || 'file'} size={24} color={entry.type === 'dir' || focused ? COLOR.accent : COLOR.muted} />}
      <Text numberOfLines={1} className="flex-1 font-semi text-[16px] text-snow">{entry.name}</Text>
      {entry.now ? <Text numberOfLines={1} className="w-[360px] font-mid text-[14px] text-soft">{entry.now}</Text> : null}
      {entry.tag ? <Text numberOfLines={1} className="font-mid text-[14px] text-muted">{entry.tag}</Text> : null}
      {(entry.tags || []).map(tag => <Tag key={tag}>{tag}</Tag>)}
      {entry.size ? <Text className="w-[76px] text-right font-mid text-[14px] text-muted">{size(entry.size)}</Text> : null}
      {entry.type === 'dir' ? <Icon name="chevron" size={18} color={focused ? COLOR.snow : COLOR.muted} /> : null}
    </View>
  );
});

export function BrowseScreen({params, hide, covered}) {
  const nav = useNav();
  const {source} = params;
  // The folders opened so far, each with the name it was opened by: Circle goes back along them.
  const [trail, setTrail] = useState([{path: '/', name: ''}]);
  const path = trail[trail.length - 1].path;
  const playlistUrl = trail[trail.length - 1].playlist;   // a playlist opened like a folder
  const [listing, setListing] = useState(null);
  const listingRef = useRef(null);
  listingRef.current = listing;
  const [error, setError] = useState('');
  const [from, setFrom] = useState(null);  // the folder just left, so climbing up lands on it

  useEffect(() => {
    let live = true;
    setListing(null);
    const load = playlistUrl
      ? readPlaylist(playlistUrl).then(text => ({path, entries: parsePlaylist(playlistUrl, text)}))
      : browse(source, path);
    load.then(result => { if (live) { setListing(result); setError(''); } })
      .catch(e => { if (live) { setError(failed('browse', e)); setListing({path, entries: []}); } });
    return () => { live = false; };
  }, [source.id, path, playlistUrl]);

  // Live channels: what is on now, from the playlist's guide.
  useEffect(() => {
    const channels = (listing?.entries || []).filter(e => e.channel);
    if (!channels.length || channels[0].now !== undefined) return undefined;
    let live = true;
    const fill = () => nowNext(channels[0].channel.playlist, channels.map(e => e.channel)).then(lists => {
      if (!live) return;
      const t = Date.now() / 1000;
      const next = listing.entries.map(e => {
        const i = channels.indexOf(e);
        if (i < 0) return e;
        const [now] = lists[i] || [];
        return {...e, now: now ? `${now.title}  ·  ${Math.max(0, Math.round((now.stop - t) / 60))} min left` : ''};
      });
      setListing(l => (l && l.path === listing.path ? {...l, entries: next} : l));
    });
    fill();
    const id = setInterval(fill, 60000);
    return () => { live = false; clearInterval(id); };
  }, [listing]);

  useEffect(() => {
    if (!listing || !from) return;
    const index = listing.entries.findIndex(entry => entry.name === from);
    if (index >= 0) setTimeout(() => focusKey(`entry-${index}`), 0);
  }, [listing, from]);

  const open = useCallback(entry => {
    if (entry.type === 'dir') {
      const next = entry.path || (path === '/' ? `/${entry.name}` : `${path}/${entry.name}`);
      setFrom(null);
      setTrail(t => [...t, {path: next, name: entry.name}]);
      return;
    }
    if (entry.type === 'playlist' && entry.url && !/\.m3u8(\?|$)/i.test(entry.url)) {
      // An HLS .m3u8 plays as a stream; other playlists list their entries.
      readPlaylist(entry.url).then(text => {
        if (isStreamPlaylist(text)) { playFile(nav, {...entry, type: 'video'}, source.name); return; }
        setFrom(null);
        setTrail(t => [...t, {path: `${path}/${entry.name}`, name: entry.name, playlist: entry.url}]);
      }).catch(e => toast(e?.message || String(e), {error: true}));
      return;
    }
    if (entry.type === 'subtitle' || entry.type === 'image' || entry.type === 'file') { toast('This file does not play'); return; }
    if (entry.type === 'audio') {   // the folder's songs become the queue
      const songs = (listingRef.current?.entries || []).filter(e => e.type === 'audio');
      playMusic(songs, Math.max(0, songs.indexOf(entry)), source.name);
      nav.push('player', {});
      return;
    }
    playFile(nav, entry, source.name);
  }, [nav, path, source.name]);

  const focusedEntry = useRef(null);
  const renderItem = useCallback(({item, index}) => (
    <EntryRow entry={item} index={index} onPress={() => open(item)} onFocus={() => { focusedEntry.current = item; }} />
  ), [open]);
  const onAction = useCallback(action => {
    const entry = focusedEntry.current;
    if ((action === 'square' || action === 'triangle') && entry?.channel) { nav.push('guide', {entry, source}); return true; }
    return false;
  }, [nav, source]);
  const up = () => {
    if (trail.length <= 1) return nav.pop();
    setFrom(trail[trail.length - 1].name);
    setTrail(t => t.slice(0, -1));
    return true;
  };
  const crumbs = trail.slice(1).map(step => step.name).slice(-3);

  // Circle reaches a scope's onBack only through a focused element. An empty or unreadable folder
  // has none (while it loads either), so this screen also takes Circle directly while it is on top.
  const empty = !listing || !listing.entries.length;
  useEffect(() => {
    if (covered || hide || !empty) return undefined;
    const sub = BackHandler.addEventListener('hardwareBackPress', () => { up(); return true; });
    return () => sub.remove();
  });

  return (
    <FocusScope autoFocus restoreFocus focusKey={`browse-${source.id}`} inert={covered} onBack={up} onAction={onAction}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <View className="absolute top-[40px] flex-row items-center gap-[14px]" style={{left: px(LEFT), width: px(WIDTH)}}>
          <View className="w-[52px] h-[52px] rounded-xl bg-accent items-center justify-center">
            <Icon name={source.icon || 'folder'} size={26} color={COLOR.white} />
          </View>
          <Text className="font-heavy text-[28px] text-snow">{source.name}</Text>
          {crumbs.map((crumb, i) => (
            <View key={i} className="flex-row items-center gap-[10px]">
              <Icon name="chevron" size={16} color={COLOR.muted} />
              <View className="h-[32px] px-[12px] justify-center rounded-lg bg-panel/75 border border-line">
                <Text numberOfLines={1} className="font-semi text-[14px] text-soft">{crumb}</Text>
              </View>
            </View>
          ))}
        </View>
        {!listing ? <View className="absolute inset-0 items-center justify-center"><Spinner /></View>
          : listing.entries.length ? (
            <ScrollView className="absolute bottom-0" style={{top: px(LIST_Y), left: px(LEFT - 4), right: 0}}>
              <View style={{paddingLeft: px(4), paddingTop: px(4)}}>
                <VirtualList key={path} data={listing.entries} keyExtractor={(entry, i) => `${i}-${entry.name}`} renderItem={renderItem}
                  itemHeight={ROW_H} rowGap={ROW_GAP} />
              </View>
              <View className="h-[240px]" />
            </ScrollView>
          ) : (
            <View className="absolute gap-[18px]" style={{left: px(LEFT), top: px(LIST_Y + 40)}}>
              <Text className="font-heavy text-[22px] text-snow">{error || 'Nothing here plays'}</Text>
              <Button icon="back" label={path === '/' ? 'Back' : 'Up a folder'} onPress={up} autoFocus focusKey="browse-up" />
            </View>
          )}
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Open'], ...((listing?.entries || []).some(e => e.channel) ? [['square', 'Guide']] : []),
            ['circle', path === '/' ? 'Back' : 'Up']]} />
        </View>
      </View>
    </FocusScope>
  );
}
