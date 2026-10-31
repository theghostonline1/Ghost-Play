// Home: a spotlight card for whatever has focus (its art, what the file is, how far in you are),
// then Continue Watching and the library's rows. Rows keep their place when you come back.
import {memo, useCallback, useEffect, useRef, useState, useSyncExternalStore} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {Art, Button, PosterCard, ProgressBar, SectionTitle, Spinner, Tag, WideCard, px, CONTENT_X} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {Hints} from '../../ui.jsx';
import {cachedMeta, isWatched, libraryScanning, loadContinueWatching, loadHomeRows, loadOnlineRows} from '../data/engine.js';
import {episodeCode, remainingLabel, runtimeLabel} from '../format.js';
import {appEvents} from '../app/events.js';
import {openItemMenu} from '../app/menus.jsx';
import {openItem, quickPlay} from '../app/player.jsx';

const SPOT_Y = 100, SPOT_H = 286;
const ROWS_Y = SPOT_Y + SPOT_H + 22;
const LIFT = 10;  // room above a rail for the focused card's lift
const CARD_W = 132, CARD_H = 198, WIDE_W = 300, WIDE_H = 170, GAP = 16;
const ROW_H = 34 + 6 + CARD_H + 2 * LIFT + 18;
const WIDE_ROW_H = 34 + 6 + WIDE_H + 2 * LIFT + 18;
const SETTLE_MS = 140;

function createStore(initial) {
  let value = initial;
  const listeners = new Set();
  return {
    get: () => value,
    set(next) { value = next; for (const listener of listeners) listener(); },
    subscribe(listener) { listeners.add(listener); return () => listeners.delete(listener); },
  };
}

// --- spotlight ---------------------------------------------------------------------------

function tagsOf(q) {
  if (!q) return [];
  return [q.res === '2160p' ? '4K' : q.res, q.hdr, q.audio && /Atmos|TrueHD|DTS/.test(q.audio) ? q.audio.split(' ')[0] : null]
    .filter(Boolean);
}

const Spotlight = memo(function Spotlight({store}) {
  const spot = useSyncExternalStore(store.subscribe, store.get);
  if (!spot) return <View className="absolute rounded-3xl bg-panel border border-line" style={box()} />;
  const {meta, cw} = spot;
  const facts = [meta.year, runtimeLabel(meta.runtime), ...(meta.genres || []).slice(0, 2)].filter(Boolean).join('  ·  ');
  return (
    <View className="absolute rounded-3xl bg-panel border border-line" style={box()}>
      <Art uri={meta.background} tone={meta.tone} style={ART_CORNERS} />
      <View className="absolute inset-0 rounded-3xl bg-gradient-to-r from-panel from-35% to-transparent to-95%" />
      <View className="absolute left-[36px] top-[30px] w-[560px] gap-[12px]">
        <View className="flex-row gap-[6px] h-[22px]">
          {tagsOf(meta.q).map((tag, i) => <Tag key={tag} strong={i === 0}>{tag}</Tag>)}
        </View>
        <Text numberOfLines={1} className="font-heavy text-[38px] text-snow tracking-[-0.5px]">{meta.name}</Text>
        {facts ? <Text className="font-mid text-[15px] text-soft">{facts}</Text> : null}
        {meta.description ? <Text numberOfLines={2} className="font-inter text-[15px] leading-[22px] text-snow/85 w-[520px]">{meta.description}</Text> : null}
      </View>
      {cw ? (
        <View className="absolute left-[36px] bottom-[28px] w-[360px] gap-[8px]">
          <Text className="font-semi text-[14px] text-snow">
            {[cw.season != null ? episodeCode(cw.season, cw.episode) : '', remainingLabel(cw.positionMs, cw.durationMs)].filter(Boolean).join('  ·  ')}
          </Text>
          <ProgressBar fraction={cw.fraction} />
        </View>
      ) : null}
    </View>
  );
});

const ART_CORNERS = {borderRadius: px(24)};
const box = () => ({left: px(CONTENT_X), top: px(SPOT_Y), width: px(1280 - 2 * CONTENT_X), height: px(SPOT_H)});

// --- rows --------------------------------------------------------------------------------

function Rail({children, height}) {
  return (
    <ScrollView horizontal revealAlign="start" revealMargin={LIFT} className="flex-row"
      style={{marginLeft: px(CONTENT_X - LIFT), height: px(height + 2 * LIFT), paddingLeft: px(LIFT), paddingTop: px(LIFT),
        paddingRight: px(1280 - CONTENT_X - CARD_W), gap: px(GAP)}}>
      {children}
    </ScrollView>
  );
}

const ContinueRow = memo(function ContinueRow({items, onFocusItem, onOpen}) {
  return (
    <View scrollAnchor className="w-screen gap-[6px]" style={{height: px(WIDE_ROW_H)}}>
      <View style={{marginLeft: px(CONTENT_X)}}><SectionTitle title="Continue watching" count={items.length} /></View>
      <Rail height={WIDE_H}>
        {items.map((item, index) => (
          <WideCard key={`${item.id}:${item.videoId || ''}`} focusKey={`cw-${index}`} autoFocus={index === 0}
            width={WIDE_W} height={WIDE_H} image={item.background} tone={item.tone} title={item.name}
            caption={item.season != null ? `${episodeCode(item.season, item.episode)}  ·  ${item.episodeTitle}` : remainingLabel(item.positionMs, item.durationMs)}
            fraction={item.fraction} onFocus={() => onFocusItem(item, item)} onPress={() => onOpen(item)} />
        ))}
      </Rail>
    </View>
  );
});

const Row = memo(function Row({row, rowIndex, first, onFocusItem, onOpen}) {
  return (
    <View scrollAnchor className="w-screen gap-[6px]" style={{height: px(ROW_H)}}>
      <View style={{marginLeft: px(CONTENT_X)}}><SectionTitle title={row.title} count={row.items.length} /></View>
      <Rail height={CARD_H}>
        {row.items.map((item, index) => (
          <PosterCard key={`${item.id}-${index}`} item={item} focusKey={`row-${rowIndex}-${index}`} watched={isWatched(item.id)}
            autoFocus={first && index === 0} onFocus={() => onFocusItem(item, null)} onPress={() => onOpen(item)} />
        ))}
      </Rail>
    </View>
  );
});

// --- screen ------------------------------------------------------------------------------

export function HomeScreen({hide, covered}) {
  const nav = useNav();
  const spot = useRef(createStore(null)).current;
  const timer = useRef(null);
  const focused = useRef(null);
  const [rows, setRows] = useState(null);
  const [cw, setCw] = useState([]);

  // On the console the drives are scanned at launch (the first load starts it): show what is found
  // once the scan ends.
  const [scanning, setScanning] = useState(false);
  const refresh = useCallback(async () => {
    const [nextRows, nextCw] = await Promise.all([loadHomeRows().catch(() => []), loadContinueWatching().catch(() => [])]);
    setRows(nextRows);
    setCw(nextCw);
    setScanning(libraryScanning());
    // Servers, the watchlist and the addons' catalogues follow when they answer.
    const online = await loadOnlineRows();
    if (online.length) setRows([...nextRows, ...online]);
  }, []);
  useEffect(() => { refresh(); }, [refresh]);
  useEffect(() => {
    if (!scanning) return undefined;
    const id = setInterval(() => {
      if (!libraryScanning()) { setScanning(false); refresh(); }
    }, 2000);
    return () => clearInterval(id);
  }, [scanning, refresh]);
  useEffect(() => appEvents.on('progress', () => loadContinueWatching().then(setCw).catch(() => {})), []);
  useEffect(() => appEvents.on('library', refresh), [refresh]);
  useEffect(() => () => clearTimeout(timer.current), []);

  const onFocusItem = useCallback((item, cwItem) => {
    focused.current = {item, cw: cwItem};
    clearTimeout(timer.current);
    timer.current = setTimeout(() => {
      spot.set({meta: {...item, ...(cachedMeta(item.type, item.id) || {})}, cw: cwItem});
    }, spot.get() ? SETTLE_MS : 0);
  }, [spot]);

  const openTitle = useCallback(item => openItem(nav, item), [nav]);
  // Continue Watching picks up where it was left, without a stop on the way.
  const resume = useCallback(item => {
    const meta = cachedMeta(item.type, item.id) || item;
    quickPlay(nav, meta, item.videoId ? meta.videos?.find(video => video.id === item.videoId) || null : null);
  }, [nav]);

  const onAction = useCallback(action => {
    const current = focused.current;
    if ((action === 'square' || action === 'options') && current) { openItemMenu({item: current.item, cw: current.cw}); return true; }
    if (action === 'triangle') { focusKey('tab:search'); return true; }
    return false;
  }, []);

  const renderRow = useCallback(({item, index}) => (
    <Row row={item} rowIndex={index} first={!cw.length && index === 0} onFocusItem={onFocusItem} onOpen={openTitle} />
  ), [cw.length, onFocusItem, openTitle]);

  return (
    <FocusScope autoFocus restoreFocus focusKey="screen-home" inert={covered} onAction={onAction}
      onBack={() => { focusKey('tab:home'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink'}>
        <Spotlight store={spot} />
        {rows && !rows.length && !cw.length ? (
          <View className="absolute gap-[18px]" style={{left: px(CONTENT_X + 36), top: px(SPOT_Y + 40)}}>
            <Text className="font-heavy text-[34px] text-snow">{scanning ? 'Looking for videos' : 'Play media'}</Text>
            {scanning ? <Spinner size={28} />
              : <Button primary label="Open Sources" onPress={() => focusKey('tab:sources')} autoFocus />}
          </View>
        ) : null}
        {rows ? (
          <ScrollView revealAlign="start" revealMargin={0} className="absolute left-0 w-screen" style={{top: px(ROWS_Y), bottom: 0}}>
            {cw.length ? <ContinueRow items={cw} onFocusItem={onFocusItem} onOpen={resume} /> : null}
            <VirtualList data={rows} keyExtractor={row => row.key} renderItem={renderRow} itemHeight={ROW_H} rowGap={0} />
            <View style={{height: px(720 - ROWS_Y - ROW_H)}} />
          </ScrollView>
        ) : <View className="absolute left-0 right-0 items-center" style={{top: px(ROWS_Y + 80)}}><Spinner /></View>}
        <View className="absolute left-0 bottom-0 w-screen h-[64px] bg-gradient-to-t from-ink to-transparent" />
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Open'], ['square', 'Options'], ['triangle', 'Search'], ['shoulders', 'Tabs']]} />
        </View>
      </View>
    </FocusScope>
  );
}
