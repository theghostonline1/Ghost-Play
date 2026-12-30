// Copies: every way to play a title or an episode, from this PS5, the network, debrid services,
// torrents (Ghost Play streams them itself) and addons, filtered by kind. Choosing one plays it.
import {memo, useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {Ambient, COLOR, Icon, Segmented, Spinner, Tag, Tone, Button, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {cachedMeta, loadMeta, loadStreams} from '../data/engine.js';
import {episodeCode} from '../format.js';
import {beginPlayback} from '../app/player.jsx';
import {failed} from '../app/events.js';
import {Hints} from '../../ui.jsx';

const LEFT = 56, LIST_Y = 172, ROW_H = 92, ROW_GAP = 10, WIDTH = 1280 - 2 * LEFT;

const KINDS = [
  {value: 'all', label: 'All'}, {value: 'local', label: 'This PS5'}, {value: 'network', label: 'Network'},
  {value: 'debrid', label: 'Debrid'}, {value: 'torrent', label: 'Torrents'}, {value: 'addon', label: 'Addons'},
];
const ICON = {local: 'usb', network: 'share', debrid: 'cloud', torrent: 'magnet', addon: 'addon'};

export function kindOf(stream) {
  if (stream.infoHash) return 'torrent';
  if (/Debrid|Premiumize|TorBox/.test(stream.addonName || '')) return 'debrid';
  if (/^USB|Internal|Disc/.test(stream.addonName || '')) return 'local';
  if (/NAS|SMB|NFS|DLNA|Jellyfin|Plex|Emby|box/i.test(stream.addonName || '')) return 'network';
  return 'addon';
}

const CopyRow = memo(function CopyRow({stream, last, index, onPress}) {
  const [focused, setFocused] = useState(false);
  const kind = kindOf(stream);
  const [file, ...rest] = String(stream.detail || '').split('\n');
  return (
    <View onPress={onPress} autoFocus={index === 0} focusKey={`copy-${index}`}
      onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center px-[18px] gap-[18px] rounded-2xl bg-panel/75 border-2 border-line focused:border-accent-hi focused:bg-raised"
      style={{width: px(WIDTH), height: px(ROW_H)}}>
      <View className={focused ? 'w-[52px] h-[52px] rounded-xl bg-accent items-center justify-center'
        : 'w-[52px] h-[52px] rounded-xl bg-ink items-center justify-center'}>
        <Icon name={ICON[kind]} size={26} color={focused ? COLOR.white : COLOR.accent} />
      </View>
      <View className="w-[230px] gap-[4px]">
        <Text numberOfLines={1} className="font-heavy text-[17px] text-snow">{stream.label || stream.addonName}</Text>
        <Text numberOfLines={1} className="font-mid text-[13px] text-muted">{stream.addonName}</Text>
      </View>
      <View className="flex-1 gap-[4px]">
        <Text numberOfLines={1} className="font-semi text-[14px] text-soft">{file}</Text>
        {rest.length ? <Text numberOfLines={1} className="font-inter text-[13px] text-muted">{rest.join('  ·  ')}</Text> : null}
      </View>
      <View className="flex-row gap-[5px]">
        {last ? <Tag strong>Last played</Tag> : null}
        {(stream.badges || []).slice(0, 3).map((badge, i) => <Tag key={i}>{badge.text || badge.label || ''}</Tag>)}
      </View>
    </View>
  );
});

export function StreamsScreen({params, hide, covered}) {
  const nav = useNav();
  const [meta, setMeta] = useState(() => cachedMeta(params.type, params.id));
  const [data, setData] = useState(null);
  const [filter, setFilter] = useState('all');
  const live = useRef(true);
  useEffect(() => () => { live.current = false; }, []);

  const load = useCallback(() => {
    setData(null);
    loadStreams(params.type, params.videoId || params.id)
      .then(result => { if (live.current) setData(result); })
      .catch(e => { if (live.current) setData({streams: [], failed: failed('streams', e)}); });
  }, [params.type, params.videoId, params.id]);
  useEffect(() => { load(); }, [load]);
  useEffect(() => {
    if (meta?.videos) return;
    loadMeta(params.type, params.id).then(full => { if (live.current) setMeta(full); }).catch(() => {});
  }, [params.type, params.id, meta]);

  const kinds = useMemo(() => {
    const present = new Set((data?.streams || []).map(kindOf));
    return KINDS.filter(kind => kind.value === 'all' || present.has(kind.value));
  }, [data]);
  const visible = useMemo(() => (data?.streams || []).filter(stream => filter === 'all' || kindOf(stream) === filter), [data, filter]);

  const play = useCallback(stream => {
    const base = meta || {id: params.id, type: params.type, name: params.name, videos: []};
    const video = params.season != null ? (base.videos.find(entry => entry.id === params.videoId)
      || {id: params.videoId, season: params.season, episode: params.episode, title: params.episodeTitle || ''}) : null;
    beginPlayback(nav, {meta: base, video, stream, streams: visible}, {fromStart: Boolean(params.startFromBeginning)});
  }, [meta, params, visible, nav]);

  const renderRow = useCallback(({item, index}) => (
    <CopyRow stream={item} index={index} last={item.id === params.lastPlayed} onPress={() => play(item)} />
  ), [play, params.lastPlayed]);

  const name = meta?.name || params.name;
  const episodeLine = params.season != null ? `${episodeCode(params.season, params.episode)}  ·  ${params.episodeTitle}` : '';
  return (
    <FocusScope autoFocus restoreFocus focusKey={`copies-${params.id}-${params.videoId || ''}`} inert={covered} onBack={() => nav.pop()}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <Ambient tone={meta?.tone} />
        <View className="absolute top-[40px] flex-row items-center gap-[18px]" style={{left: px(LEFT), width: px(WIDTH)}}>
          <View className="w-[64px] h-[64px]"><Tone tone={meta?.tone} style={{borderRadius: px(16)}} /></View>
          <View className="flex-1 gap-[4px]">
            <Text numberOfLines={1} className="font-heavy text-[30px] text-snow">{name}</Text>
            {episodeLine ? <Text className="font-semi text-[15px] text-soft">{episodeLine}</Text> : null}
          </View>
          {data ? <Text className="font-semi text-[16px] text-muted">{`${data.streams.length} ${data.streams.length === 1 ? 'copy' : 'copies'}`}</Text> : null}
        </View>
        {!data ? (
          <View className="absolute left-0 right-0 items-center" style={{top: px(LIST_Y + 120)}}><Spinner size={34} /></View>
        ) : data.streams.length ? (
          <>
            {/* The list comes first so focus starts on a copy, not on the filter. */}
            <ScrollView className="absolute bottom-0" style={{top: px(LIST_Y), left: px(LEFT - 4), right: 0}}>
              <View style={{paddingLeft: px(4), paddingTop: px(4)}}>
                <VirtualList key={filter} data={visible} keyExtractor={stream => stream.id} renderItem={renderRow}
                  itemHeight={ROW_H} rowGap={ROW_GAP} />
              </View>
              <View className="h-[200px]" />
            </ScrollView>
            <View className="absolute" style={{left: px(LEFT), top: px(LIST_Y - 52)}}>
              <Segmented options={kinds} value={filter} onPick={setFilter} pickOnFocus keyPrefix="kind" width={120} />
            </View>
          </>
        ) : (
          <View className="absolute gap-[16px]" style={{left: px(LEFT), top: px(LIST_Y + 20)}}>
            <Text className="font-heavy text-[22px] text-snow">{data.failed || 'No copy of this anywhere yet'}</Text>
            <Button icon="refresh" label="Look again" onPress={load} autoFocus />
          </View>
        )}
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Play'], ['circle', 'Back']]} />
        </View>
      </View>
    </FocusScope>
  );
}
