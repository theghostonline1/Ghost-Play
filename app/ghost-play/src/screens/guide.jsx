// One channel's guide: yesterday to tomorrow. The programme on now plays live; one that has ended
// plays from the channel's catch-up when the playlist offers it.
import {memo, useEffect, useState} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {COLOR, Icon, Spinner, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {catchupUrl, guide} from '../data/sources.js';
import {playFile} from '../app/player.jsx';
import {toast} from '../app/events.js';
import {Hints} from '../../ui.jsx';

const LEFT = 56, ROW_H = 72, WIDTH = 1280 - 2 * LEFT;
const hhmm = t => { const d = new Date(t * 1000); return `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}`; };

const Row = memo(function Row({p, now, catchup, onPress}) {
  const live = p.start <= now && p.stop > now, past = p.stop <= now;
  return (
    <View onPress={onPress} focusable autoFocus={live}
      className={live ? 'flex-row items-center gap-[18px] px-[18px] rounded-2xl bg-raised border-2 border-accent focused:border-accent-hi'
        : 'flex-row items-center gap-[18px] px-[18px] rounded-2xl bg-panel border-2 border-line focused:border-accent-hi'}
      style={{width: px(WIDTH), height: px(ROW_H)}}>
      <Text className="w-[120px] font-heavy text-[16px] text-snow">{`${hhmm(p.start)} – ${hhmm(p.stop)}`}</Text>
      <View className="flex-1 gap-[4px]">
        <Text numberOfLines={1} className="font-semi text-[16px] text-snow">{p.title}</Text>
        {p.desc ? <Text numberOfLines={1} className="font-mid text-[13px] text-muted">{p.desc}</Text> : null}
      </View>
      {live ? <Icon name="tv" size={20} color={COLOR.accent} /> : past && catchup ? <Icon name="replay" size={20} color={COLOR.soft} /> : null}
    </View>
  );
});

export function GuideScreen({params, hide, covered}) {
  const nav = useNav();
  const {entry, source} = params;
  const channel = entry.channel;
  const [list, setList] = useState(null);
  const now = Math.floor(Date.now() / 1000);
  useEffect(() => {
    guide(channel.playlist, channel, now - 86400, now + 86400).then(setList);
  }, []); // eslint-disable-line react-hooks/exhaustive-deps
  const catchup = Boolean(channel.catchup);
  const play = p => {
    if (p.start <= now && p.stop > now) { nav.pop(); playFile(nav, entry, source.name); return; }
    if (p.stop > now) { toast('Not on yet'); return; }
    if (!catchup || now - p.start > (channel.catchupDays || 1) * 86400) { toast('This channel keeps no recordings of that'); return; }
    const url = catchupUrl(channel, p.start, p.stop - p.start);
    if (!url) { toast('This channel keeps no recordings of that'); return; }
    playFile(nav, {...entry, url, channel: null, name: `${entry.name} · ${p.title}`, live: false}, source.name);
  };
  return (
    <FocusScope autoFocus restoreFocus focusKey="guide" inert={covered} onBack={() => nav.pop()}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink'}>
        <View className="absolute top-[40px] flex-row items-center gap-[14px]" style={{left: px(LEFT)}}>
          <Icon name="tv" size={30} color={COLOR.accent} />
          <Text className="font-heavy text-[28px] text-snow">{entry.name}</Text>
        </View>
        {!list ? <View className="absolute inset-0 items-center justify-center"><Spinner /></View>
          : list.length ? (
            <ScrollView className="absolute bottom-0" style={{top: px(110), left: px(LEFT - 4), right: 0}}>
              <View style={{paddingLeft: px(4), paddingTop: px(4)}}>
                <VirtualList data={list} keyExtractor={p => `${p.start}`} itemHeight={ROW_H} rowGap={8}
                  renderItem={({item}) => <Row p={item} now={now} catchup={catchup} onPress={() => play(item)} />} />
              </View>
              <View className="h-[200px]" />
            </ScrollView>
          ) : (
            <View className="absolute" style={{left: px(LEFT), top: px(140)}}>
              <Text className="font-heavy text-[22px] text-snow">The guide has nothing for this channel</Text>
            </View>
          )}
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', catchup ? 'Watch' : 'Watch live'], ['circle', 'Back']]} />
        </View>
      </View>
    </FocusScope>
  );
}
