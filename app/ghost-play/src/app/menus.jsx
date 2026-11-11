// A card's options (Square on a poster or a Continue Watching card): open the title,
// start over, remove from Continue Watching, library and watched toggles.
import {useEffect, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, Icon} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {appEvents, toast} from './events.js';
import {cachedMeta, isSaved, isWatched, removeFromContinueWatching, setWatched, toggleLibrary} from '../data/engine.js';
import {quickPlay} from './player.jsx';

export function openItemMenu(target) {
  appEvents.emit('menu', target);
}

async function buildActions({item, cw}, nav) {
  const saved = isSaved(item.id);
  const watched = isWatched(item.id);
  const actions = [{icon: 'info', label: 'Go to details', run: () => nav.push('details', {type: item.type, id: item.id,
    name: item.name, poster: item.poster, background: item.background})}];
  if (cw) {
    actions.push({icon: 'replay', label: 'Start from beginning', run: () => {
      const meta = cachedMeta(cw.type, cw.id) || cw;
      const video = cw.videoId ? (meta.videos || []).find(entry => entry.id === cw.videoId) || null : null;
      quickPlay(nav, meta, video, {fromStart: true});
    }});
    actions.push({icon: 'close', label: 'Remove from Continue Watching', run: async () => {
      await removeFromContinueWatching(cw);
      appEvents.emit('progress');
      toast('Removed from Continue Watching');
    }});
  }
  actions.push({icon: saved ? 'check' : 'star', label: saved ? 'Remove from Saved' : 'Save',
    run: async () => {
      const now = await toggleLibrary(item);
      appEvents.emit('library');
      toast(now ? 'Saved' : 'Removed from Saved');
    }});
  if (item.type === 'movie') {
    actions.push({icon: watched ? 'eyeOff' : 'eye', label: watched ? 'Mark as unwatched' : 'Mark as watched',
      run: async () => {
        await setWatched(item.id, !watched);
        appEvents.emit('progress');
        appEvents.emit('library');
      }});
  }
  return actions;
}

/** A menu of explicit actions ({icon, label, run}) under a title. */
export function openMenu(title, actions) {
  appEvents.emit('menu', {item: {name: title}, actions});
}

export function MenuHost() {
  const nav = useNav();
  const [menu, setMenu] = useState(null);
  useEffect(() => appEvents.on('menu', async target => {
    const actions = target.actions || await buildActions(target, nav).catch(() => []);
    if (actions.length) setMenu({target, actions});
  }), [nav]);
  if (!menu) return null;
  const close = () => { setMenu(null); return true; };
  return (
    <FocusScope autoFocus focusKey="item-menu" onBack={close} trap>
      <View className="absolute inset-0 bg-ink/70 items-center justify-center">
        <View className="w-[440px] p-[16px] gap-[6px] rounded-3xl bg-panel/75 border border-line">
          <Text numberOfLines={1} className="font-heavy text-[20px] text-snow px-[10px] pt-[4px] pb-[8px]">{menu.target.item.name}</Text>
          {menu.actions.map((action, index) => (
            <MenuRow key={action.label} action={action} autoFocus={index === 0}
              onPress={async () => { setMenu(null); try { await action.run(); } catch (e) { toast(e?.message || String(e), {error: true}); } }} />
          ))}
        </View>
      </View>
    </FocusScope>
  );
}

function MenuRow({action, autoFocus, onPress}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} autoFocus={autoFocus} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[50px] px-[14px] gap-[14px] rounded-xl border-2 border-transparent focused:border-accent-hi focused:bg-raised">
      <Icon name={action.icon} size={20} color={focused ? COLOR.accent : COLOR.muted} />
      <Text className={focused ? 'font-semi text-[15px] text-snow' : 'font-mid text-[15px] text-soft'}>{action.label}</Text>
    </View>
  );
}
