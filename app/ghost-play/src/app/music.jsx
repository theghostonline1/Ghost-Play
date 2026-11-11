// Music: the now-playing view the player shows for a song (cover, tags, the folder as a queue,
// shuffle and repeat), and the chip in the top bar while it plays on behind the menus. Circle on
// the now-playing view leaves the song playing; the chip brings the view back.
import {memo, useState} from 'react';
import {Image, View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, Icon, Tone, px} from '../ui/kit.jsx';
import {clock} from '../../ui.jsx';
import {cycleRepeat, playTrack, player, seekTo, setMinimized, setShuffle, togglePause, usePlayer} from '../data/engine.js';

const BAR_W = 640;

function Cover({size}) {
  const cover = usePlayer(s => s.music?.cover);
  const tone = usePlayer(s => s.target?.meta?.tone);
  return (
    <View className="rounded-2xl bg-raised items-center justify-center" style={{width: px(size), height: px(size)}}>
      <Tone tone={tone} style={{borderRadius: px(16)}} />
      {cover ? <Image source={{uri: cover}} resizeMode="cover" className="absolute inset-0 rounded-2xl" />
        : <Icon name="music" size={Math.round(size / 3)} color={COLOR.soft} />}
    </View>
  );
}

function Button({icon, label, onPress, on, big, autoFocus, focusKey}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} autoFocus={autoFocus} focusKey={focusKey} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className={`${big ? 'h-[64px] min-w-[64px] rounded-2xl' : 'h-[50px] min-w-[50px] rounded-xl'} flex-row items-center justify-center px-[12px] gap-[8px] border-2 border-transparent focused:bg-accent focused:border-accent-hi ${on ? 'bg-accent/35' : 'bg-snow/10'}`}>
      <Icon name={icon} size={big ? 30 : 22} color={COLOR.white} />
      {focused && label ? <Text className="font-semi text-[14px] text-white pr-[4px]">{label}</Text> : null}
    </View>
  );
}

function Progress() {
  const position = usePlayer(s => s.position);
  const duration = usePlayer(s => s.duration);
  const w = px(BAR_W);
  const done = duration ? Math.max(0, Math.min(1, position / duration)) : 0;
  return (
    <View className="gap-[8px]">
      <View className="h-[6px] rounded-full bg-snow/15" style={{width: w}}>
        <View className="h-[6px] rounded-full bg-accent" style={{width: Math.round(w * done)}} />
      </View>
      <View className="flex-row justify-between" style={{width: w}}>
        <Text className="font-mid text-[14px] text-muted">{clock(position)}</Text>
        <Text className="font-mid text-[14px] text-muted">{duration ? clock(duration) : ''}</Text>
      </View>
    </View>
  );
}

function UpNext() {
  const queue = usePlayer(s => s.queue);
  if (!queue) return null;
  const next = queue.order.slice(queue.pos + 1, queue.pos + 5).map(i => queue.files[i]);
  if (!next.length) return null;
  return (
    <View className="gap-[6px] mt-[18px]">
      <Text className="font-heavy text-[12px] text-muted">UP NEXT</Text>
      {next.map(file => (
        <Text key={file.url} numberOfLines={1} className="font-mid text-[15px] text-soft" style={{width: px(BAR_W)}}>
          {file.name.replace(/\.[^.]+$/, '')}
        </Text>
      ))}
    </View>
  );
}

/** The player's view for a song; `onAudio` opens the sound panel, `onBack` leaves it playing. */
export function NowPlaying({onAudio}) {
  const state = usePlayer(s => s.state);
  const music = usePlayer(s => s.music);
  const name = usePlayer(s => s.target?.meta?.name);
  const queue = usePlayer(s => s.queue);
  const playing = state === 'playing';
  const title = music?.title || name || '';
  const line = [music?.artist, music?.album].filter(Boolean).join('  ·  ');
  const repeat = queue?.repeat || 'off';
  return (
    <View className="absolute inset-0 bg-ink flex-row items-center justify-center gap-[64px]">
      <Cover size={420} />
      <View className="gap-[12px]">
        {queue ? <Text className="font-heavy text-[12px] text-muted">{`${queue.pos + 1} OF ${queue.order.length}`}</Text> : null}
        <Text numberOfLines={2} className="font-heavy text-[34px] text-snow" style={{width: px(BAR_W)}}>{title}</Text>
        {line ? <Text numberOfLines={1} className="font-mid text-[18px] text-soft" style={{width: px(BAR_W)}}>{line}</Text> : null}
        <View className="h-[10px]" />
        <Progress />
        <FocusScope focusKey="music-controls" restoreFocus>
          <View className="flex-row items-center gap-[12px] mt-[10px]">
            <Button icon="prev" label="Previous" onPress={() => playTrack(-1)} />
            <Button big icon={playing ? 'pause' : 'play'} label={playing ? 'Pause' : 'Play'} onPress={togglePause}
              autoFocus focusKey="music-play" />
            <Button icon="next" label="Next" onPress={() => playTrack(1)} />
            <View className="w-[18px]" />
            <Button icon="shuffle" label={queue?.shuffle ? 'Shuffle on' : 'Shuffle'} on={queue?.shuffle} onPress={() => setShuffle(!queue?.shuffle)} />
            <Button icon="repeat" label={{off: 'Repeat', all: 'Repeat all', one: 'Repeat one'}[repeat]} on={repeat !== 'off'}
              onPress={cycleRepeat} />
            <Button icon="audio" label="Sound" onPress={onAudio} />
          </View>
        </FocusScope>
        <UpNext />
      </View>
    </View>
  );
}

/** Seek by the controller's shoulders on the now-playing view. */
export function musicSeek(action) {
  const {position} = player.get();
  if (action === 'left' || action === 'right') { seekTo(position + (action === 'right' ? 10 : -10)); return true; }
  if (action === 'l1') { playTrack(-1); return true; }
  if (action === 'r1') { playTrack(1); return true; }
  return false;
}

/** In the top bar while a song plays behind the menus: Cross brings the player back. */
export const MiniPlayer = memo(function MiniPlayer({onOpen}) {
  const minimized = usePlayer(s => s.open && s.minimized);
  const state = usePlayer(s => s.state);
  const title = usePlayer(s => s.music?.title || s.target?.meta?.name || '');
  const [focused, setFocused] = useState(false);
  if (!minimized) return null;
  return (
    <View focusKey="mini-player" nextFocusLeft="tab:settings" onPress={() => { setMinimized(false); onOpen(); }} onFocus={() => setFocused(true)}
      onBlur={() => setFocused(false)}
      className="flex-row items-center h-10 px-[14px] gap-[10px] rounded-full bg-panel/75 border-2 border-line focused:border-accent-hi focused:bg-raised">
      <Icon name={state === 'playing' ? 'music' : 'pause'} size={18} color={focused ? COLOR.white : COLOR.accent} />
      <Text numberOfLines={1} className="font-semi text-[14px] text-snow" style={{maxWidth: px(260)}}>{title}</Text>
    </View>
  );
});
