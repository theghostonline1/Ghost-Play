// Search: a query bar over a two-row alphabet strip, results across the full width below (titles
// as posters, files as rows), live as the query changes; recent searches while it is empty.
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {COLOR, Icon, PosterCard, SectionTitle, Spinner, Tag, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {Hints} from '../../ui.jsx';
import {clearRecentSearches, recentSearches, rememberSearch, search} from '../data/engine.js';
import {openItem, playFile} from '../app/player.jsx';

const LEFT = 56, WIDTH = 1280 - 2 * LEFT;
const LETTERS = 'abcdefghijklmnopqrstuvwxyz'.split('');
const DIGITS = '1234567890'.split('');
const KEY_W = 40, KEY_GAP = 4;
const RESULTS_Y = 316, LIFT = 10, CARD_W = 120, CARD_H = 180;
const DEBOUNCE_MS = 400;

function Key({label, icon, width = KEY_W, onPress, focusKey: key}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} focusKey={key} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="h-[48px] rounded-xl bg-panel/75 border-2 border-line items-center justify-center focused:bg-accent focused:border-accent-hi"
      style={{width: px(width)}}>
      {icon ? <Icon name={icon} size={20} color={focused ? COLOR.white : COLOR.soft} />
        : <Text className={focused ? 'font-heavy text-[18px] text-white' : 'font-semi text-[18px] text-soft'}>{label}</Text>}
    </View>
  );
}

const Strip = memo(function Strip({onKey, onSpace, onDelete, onClear}) {
  return (
    <View className="gap-[8px]">
      <View className="flex-row" style={{gap: px(KEY_GAP)}}>
        {LETTERS.map(key => <Key key={key} label={key} focusKey={`key-${key}`} onPress={() => onKey(key)} />)}
      </View>
      <View className="flex-row" style={{gap: px(KEY_GAP)}}>
        {DIGITS.map(key => <Key key={key} label={key} focusKey={`key-${key}`} onPress={() => onKey(key)} />)}
        <View className="w-[16px]" />
        <Key icon="space" width={124} onPress={onSpace} focusKey="key-space" />
        <Key icon="backspace" width={124} onPress={onDelete} focusKey="key-delete" />
        <Key label="Clear" width={124} onPress={onClear} focusKey="key-clear" />
      </View>
    </View>
  );
});

const FileRow = memo(function FileRow({item, onPress, index}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} focusKey={`file-${index}`} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[60px] px-[18px] gap-[16px] rounded-2xl bg-panel/75 border-2 border-line focused:border-accent-hi focused:bg-raised"
      style={{width: px(WIDTH)}}>
      <Icon name={item.file.type === 'disc' ? 'disc' : item.file.type === 'audio' ? 'music' : 'file'} size={22}
        color={focused ? COLOR.snow : COLOR.accent} />
      <Text numberOfLines={1} className="flex-1 font-semi text-[15px] text-snow">{item.name}</Text>
      <Text numberOfLines={1} className="font-mid text-[13px] text-muted">{item.file.path}</Text>
      {(item.file.tags || []).map(tag => <Tag key={tag}>{tag}</Tag>)}
    </View>
  );
});

function RecentChip({label, icon, onPress}) {
  return (
    <View onPress={onPress} className="flex-row items-center h-[44px] px-[16px] gap-[10px] rounded-2xl bg-panel/75 border-2 border-line focused:border-accent-hi">
      <Icon name={icon} size={18} color={COLOR.muted} />
      <Text className="font-semi text-[15px] text-snow">{label}</Text>
    </View>
  );
}

export function SearchScreen({hide, covered}) {
  const nav = useNav();
  const [query, setQuery] = useState('');
  const [rows, setRows] = useState([]);
  const [searching, setSearching] = useState(false);
  const [recent, setRecent] = useState(() => recentSearches());
  const token = useRef(0);
  const timer = useRef(null);

  useEffect(() => {
    clearTimeout(timer.current);
    const text = query.trim();
    if (text.length < 2) { token.current++; setRows([]); setSearching(false); return undefined; }
    setSearching(true);
    timer.current = setTimeout(async () => {
      const mine = ++token.current;
      const result = await search(text).catch(() => []);
      if (mine !== token.current) return;
      setRows(result);
      setSearching(false);
      if (result.length) { rememberSearch(text); setRecent(recentSearches()); }
    }, DEBOUNCE_MS);
    return () => clearTimeout(timer.current);
  }, [query]);

  const onKey = useCallback(key => setQuery(q => (q + key).slice(0, 60)), []);
  const onSpace = useCallback(() => setQuery(q => (q && !q.endsWith(' ') ? `${q} ` : q)), []);
  const onDelete = useCallback(() => setQuery(q => q.slice(0, -1)), []);
  const onClear = useCallback(() => setQuery(''), []);
  const open = useCallback(item => (item.type === 'file' ? playFile(nav, item.file) : openItem(nav, item)), [nav]);

  const onAction = useCallback(action => {
    if (action === 'square') { onDelete(); return true; }
    if (action === 'triangle') { onSpace(); return true; }
    if (action === 'l2') { onClear(); return true; }
    return false;
  }, [onDelete, onSpace, onClear]);

  // Every row of posters (the library's titles, films and series online, what is on your servers), then files.
  const posterRows = rows.filter(row => row.key !== 'files' && row.items?.length);
  const files = rows.find(row => row.key === 'files');
  const empty = query.trim().length < 2;
  return (
    <FocusScope restoreFocus focusKey="screen-search" inert={covered} onAction={onAction}
      onBack={() => { if (query) { onDelete(); return true; } focusKey('tab:search'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <View className="absolute top-[100px] flex-row items-center h-[60px] px-[20px] gap-[14px] rounded-2xl bg-panel/75 border border-line"
          style={{left: px(LEFT), width: px(WIDTH)}}>
          <Icon name="search" size={22} color={COLOR.accent} />
          <Text numberOfLines={1} className={query ? 'flex-1 font-heavy text-[22px] text-snow' : 'flex-1 font-semi text-[20px] text-muted'}>
            {query ? `${query}|` : 'Titles and files'}
          </Text>
          {searching ? <Spinner size={20} /> : null}
          <Hints items={[['square', 'Delete'], ['triangle', 'Space'], ['l2', 'Clear']]} />
        </View>
        <View className="absolute top-[176px]" style={{left: px(LEFT)}}>
          <FocusScope focusKey="keyboard" restoreFocus>
            <Strip onKey={onKey} onSpace={onSpace} onDelete={onDelete} onClear={onClear} />
          </FocusScope>
        </View>
        <ScrollView revealAlign="start" revealMargin={LIFT} className="absolute bottom-0" style={{top: px(RESULTS_Y), left: 0, right: 0}}>
          <View className="gap-[20px] pb-[240px]" style={{paddingLeft: px(LEFT)}}>
            {empty ? (
              recent.length ? (
                <View className="gap-[12px]">
                  <SectionTitle title="Recent" />
                  <View className="flex-row flex-wrap gap-[10px]" style={{width: px(WIDTH)}}>
                    {recent.slice(0, 8).map(text => <RecentChip key={text} label={text} icon="clock" onPress={() => setQuery(text)} />)}
                    <RecentChip label="Clear" icon="trash" onPress={() => { clearRecentSearches(); setRecent([]); }} />
                  </View>
                </View>
              ) : null
            ) : !rows.length && !searching ? (
              <Text className="font-heavy text-[22px] text-snow">Nothing matches</Text>
            ) : null}
            {posterRows.map((row, r) => (
              <View key={row.key} scrollAnchor className="gap-[6px]">
                <SectionTitle title={row.title} count={row.items.length} />
                <ScrollView horizontal revealAlign="start" revealMargin={LIFT} className="flex-row"
                  style={{marginLeft: -px(LIFT), height: px(CARD_H + 2 * LIFT), paddingLeft: px(LIFT), paddingTop: px(LIFT),
                    paddingRight: px(1280 - LEFT - CARD_W), gap: px(14)}}>
                  {row.items.map((item, index) => (
                    <PosterCard key={item.id} item={item} width={CARD_W} height={CARD_H} focusKey={r ? undefined : `result-${index}`}
                      onPress={() => open(item)} />
                  ))}
                </ScrollView>
              </View>
            ))}
            {files ? (
              <View scrollAnchor className="gap-[8px]">
                <SectionTitle title="Files" count={files.items.length} />
                {files.items.map((item, index) => <FileRow key={item.id} item={item} index={index} onPress={() => open(item)} />)}
              </View>
            ) : null}
          </View>
        </ScrollView>
      </View>
    </FocusScope>
  );
}
