// The phone/PC companion and casting (DLNA) as the interface sees them: the engine's server queues
// what arrives (gp_companion.cpp) and this drains it a few times a second: remote buttons, text for
// the keyboard on screen, links to play, cast commands and subtitle files.
import {useEffect} from 'react';
import {useNav} from '../ui/nav.jsx';
import {appEvents, toast} from './events.js';
import {call, hasEngine} from '../data/native.js';
import {addTorrent} from '../data/sources.js';
import {closePlayer, player, seekBy, seekTo, togglePause} from '../data/engine.js';
import {playFile} from './player.jsx';
import {prefs} from '../settings.js';
import {keepPrivate} from '../data/private.js';

const KEYS = new Set(['up', 'down', 'left', 'right', 'confirm', 'back', 'l1', 'r1', 'l2', 'r2', 'triangle', 'square', 'options']);

export async function openLink(nav, url, title) {
  keepPrivate(url, title);
  if (/^magnet:|\.torrent(\?|$)/i.test(url)) {
    try {
      await addTorrent(url);
      nav.push('browse', {source: {id: 'torrents', provider: 'torrents', name: 'Torrents', icon: 'magnet'}});
    } catch (e) { toast(e?.message || String(e), {error: true}); }
    return;
  }
  if (player.get().open) closePlayer();
  playFile(nav, {name: title || decodeURIComponent(url.split('/').pop().split('?')[0]) || url, url}, 'Link');
}

export function startCompanion(on) {
  if (!hasEngine) return null;
  try { return call(on ? 'companion.start' : 'companion.stop'); } catch { return null; }
}

export function CompanionHost() {
  const nav = useNav();
  useEffect(() => {
    if (!hasEngine) return undefined;
    if (prefs.companion !== false) startCompanion(true);
    const id = setInterval(() => {
      let events = [];
      try { events = call('companion.poll'); } catch { return; }
      for (const e of events) {
        if (e.type === 'key') {
          const playing = player.get().open;
          if (e.action === 'playpause') { if (playing) togglePause(); }
          else if (e.action === 'seekback') { if (playing) seekBy(-10); }
          else if (e.action === 'seekfwd') { if (playing) seekBy(30); }
          else if (e.action === 'stop') { if (playing) globalThis.__ps5ReactDispatch?.('back'); }
          else if (KEYS.has(e.action)) globalThis.__ps5ReactDispatch?.(e.action);
        } else if (e.type === 'text') {
          if (!appEvents.emit('companion-text', e.text)) toast('Open a text field on the TV, then send again');
        } else if (e.type === 'open') {
          if (e.from === 'dlna') toast(`Casting ${e.title || 'from your phone'}`);
          openLink(nav, e.url, e.title);
        } else if (e.type === 'play') { if (player.get().state === 'paused') togglePause(); }
        else if (e.type === 'pause') { if (player.get().state === 'playing') togglePause(); }
        else if (e.type === 'stop') { if (player.get().open) globalThis.__ps5ReactDispatch?.('back'); }
        else if (e.type === 'seek') { if (player.get().open) seekTo(e.position); }
        else if (e.type === 'sub') {
          player.set({externalSubs: [...(player.get().externalSubs || []), {url: e.path, lang: 'und', label: e.name}]});
          try { call('player.addSub', {url: e.path, label: e.name}); } catch { /* added on the next open */ }
          toast(`${e.name} added`);
        } else if (e.type === 'paired') toast('Phone paired');
      }
    }, 200);
    return () => clearInterval(id);
  }, [nav]);
  return null;
}
