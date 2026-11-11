// The top of every main screen (Ghost Stream's): the mark and wordmark, the tab pill that glides to
// the open tab, then the clock. Focusing a tab opens it, Cross or Down enters it; L1/R1 switch
// tabs from anywhere. Tab screens never take focus on their own, so moving along the tabs stays there.
import {memo, useCallback, useEffect, useState} from 'react';
import {View, Text, FocusScope, motion, transitions} from '@ps5-react/core';
import {DemoBadge, Mark, Wordmark} from '../../ui.jsx';
import {DEMO, usePlayer} from '../data/engine.js';
import {wallClock} from '../format.js';
import {focusKey} from './focus.jsx';
import {TABS, useNav} from './nav.jsx';
import {MiniPlayer} from '../app/music.jsx';
import {BackupChip} from './backup_chip.jsx';

const LABELS = {home: 'Home', library: 'Library', sources: 'Sources', search: 'Search', settings: 'Settings'};
const STEP = 120 + 8;  // w-[120px] tabs, gap-2

function Clock() {
  const [now, setNow] = useState(() => wallClock());
  useEffect(() => {
    const id = setInterval(() => setNow(wallClock()), 15000);
    return () => clearInterval(id);
  }, []);
  return <Text className="font-semi text-[18px] text-soft">{now}</Text>;
}

export const TopBar = memo(function TopBar({tab, onSelect}) {
  const nav = useNav();
  const minimized = usePlayer(s => s.open && s.minimized);
  const [focused, setFocused] = useState(null);
  const leave = useCallback(key => {
    setTimeout(() => setFocused(current => (current === key ? null : current)), 0);
  }, []);
  const index = Math.max(0, TABS.indexOf(tab));
  return (
    <View className="absolute left-[56px] right-[56px] top-[26px] h-[52px] flex-row items-center gap-[14px]">
      <Mark />
      <Wordmark />
      <View className="w-[18px]" />
      <FocusScope focusKey="tabs" wrap>
        <View className="relative flex-row gap-2 p-1 rounded-full bg-panel/75 border border-line">
          <motion.View className="absolute top-1 left-1 w-[120px] h-10 rounded-full bg-raised border-2 border-accent-hi"
            initial={false} animate={{x: index * STEP, opacity: focused ? 1 : 0.5}} transition={transitions.focus} />
          {TABS.map(key => (
            <View key={key} focusKey={`tab:${key}`} onFocus={() => { setFocused(key); onSelect(key); }} onBlur={() => leave(key)}
              onPress={() => focusKey(`screen-${key}`)} nextFocusDown={`screen-${key}`}
              nextFocusRight={key === TABS[TABS.length - 1] && minimized ? 'mini-player' : undefined}
              className="w-[120px] h-10 items-center justify-center">
              <Text className={key === tab ? 'font-semi text-[16px] text-snow' : 'font-semi text-[16px] text-muted'}>{LABELS[key]}</Text>
            </View>
          ))}
        </View>
      </FocusScope>
      <View className="flex-1" />
      {DEMO ? <DemoBadge /> : null}
      <BackupChip />
      <MiniPlayer onOpen={() => nav.push('player', {})} />
      <Clock />
    </View>
  );
});
