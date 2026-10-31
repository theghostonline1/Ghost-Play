// The library: saved titles as a poster grid, with a kind filter and a sort that apply as focus
// moves across them. Square on a poster opens its options.
import {useCallback, useEffect, useMemo, useState} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {Button, PosterCard, Segmented, Spinner, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {isWatched, libraryScanning, loadLibrary} from '../data/engine.js';
import {appEvents} from '../app/events.js';
import {openItemMenu} from '../app/menus.jsx';

const LEFT = 56, TOP = 100, LIFT = 10, CARD_W = 128, CARD_H = 192, COL_GAP = 18, ROW_GAP = 22;
const COLUMNS = Math.floor((1280 - 2 * LEFT + COL_GAP) / (CARD_W + COL_GAP));
const FILTERS = [{value: 'all', label: 'All'}, {value: 'movie', label: 'Movies'}, {value: 'series', label: 'Shows'},
  {value: 'saved', label: 'Saved'}];
const SORTS = [{value: 'recent', label: 'Recent'}, {value: 'name', label: 'A to Z'}, {value: 'year', label: 'Year'}];

export function LibraryScreen({hide, covered}) {
  const nav = useNav();
  const [items, setItems] = useState(null);
  const [filter, setFilter] = useState('all');
  const [sort, setSort] = useState('recent');
  const [focused, setFocused] = useState(null);
  const refresh = useCallback(() => loadLibrary().then(setItems).catch(() => setItems([])), []);
  // While the console scans its drives, the list fills in as the scan ends.
  useEffect(() => {
    if (!libraryScanning()) return undefined;
    const id = setInterval(() => { if (!libraryScanning()) { clearInterval(id); refresh(); } }, 2000);
    return () => clearInterval(id);
  }, [items, refresh]);
  useEffect(() => { refresh(); }, [refresh]);
  useEffect(() => appEvents.on('library', refresh), [refresh]);

  const visible = useMemo(() => {
    const list = (items || []).filter(item => filter === 'all' || (filter === 'saved' ? item.saved : item.type === filter));
    if (sort === 'name') return [...list].sort((a, b) => a.name.localeCompare(b.name));
    if (sort === 'year') return [...list].sort((a, b) => (b.year || 0) - (a.year || 0));
    return [...list].sort((a, b) => (b.added || 0) - (a.added || 0));
  }, [items, filter, sort]);
  const open = useCallback(item => nav.push('details', {type: item.type, id: item.id, name: item.name}), [nav]);
  const renderItem = useCallback(({item, index}) => (
    <PosterCard item={item} width={CARD_W} height={CARD_H} focusKey={`lib-${index}`} watched={isWatched(item.id)}
      onPress={() => open(item)} onFocus={() => setFocused(item)} />
  ), [open]);
  const onAction = useCallback(action => {
    if ((action === 'square' || action === 'options') && focused) { openItemMenu({item: focused}); return true; }
    return false;
  }, [focused]);

  return (
    <FocusScope restoreFocus focusKey="screen-library" inert={covered} onAction={onAction}
      onBack={() => { focusKey('tab:library'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink'}>
        <View className="absolute flex-row items-center gap-[16px]" style={{left: px(LEFT), top: px(TOP)}}>
          <Segmented options={FILTERS} value={filter} onPick={setFilter} pickOnFocus keyPrefix="filter" width={100} />
          <Segmented options={SORTS} value={sort} onPick={setSort} pickOnFocus keyPrefix="sort" width={100} />
          {items ? <Text className="font-semi text-[15px] text-muted">{`${visible.length} ${visible.length === 1 ? 'title' : 'titles'}`}</Text> : null}
        </View>
        {!items ? <View className="absolute inset-0 items-center justify-center"><Spinner /></View> : visible.length ? (
          <ScrollView className="absolute bottom-0" style={{top: px(TOP + 56), left: px(LEFT - LIFT), right: 0}}>
            <View style={{paddingLeft: px(LIFT), paddingTop: px(LIFT)}}>
              <VirtualList key={`${filter}:${sort}`} data={visible} keyExtractor={item => item.id} renderItem={renderItem}
                numColumns={COLUMNS} itemHeight={CARD_H} rowGap={ROW_GAP} columnGap={COL_GAP} />
            </View>
            <View className="h-[200px]" />
          </ScrollView>
        ) : (
          <View className="absolute gap-[18px]" style={{left: px(LEFT), top: px(TOP + 110)}}>
            <Text className="font-heavy text-[24px] text-snow">{filter === 'saved' ? 'Nothing saved yet' : 'No videos found'}</Text>
            <Button icon="layers" label="Browse sources" onPress={() => focusKey('tab:sources')} />
          </View>
        )}
      </View>
    </FocusScope>
  );
}
