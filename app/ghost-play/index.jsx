// Ghost Play: the media player of theghostonline, Ghost Stream's sibling. Ghost Stream's splash,
// sounds and top bar, then the library, sources, search and settings over the player engine.
import {useCallback, useEffect, useState} from 'react';
import {AppRegistry, Controller, View, AnimatePresence, useNavigationEvents} from '@ps5-react/core';
import {Splash} from './splash.jsx';
import {useInterfaceSounds} from './sounds.js';
import {Navigator} from './src/ui/nav.jsx';
import {TopBar} from './src/ui/topbar.jsx';
import {FocusBridge} from './src/ui/focus.jsx';
import {Toast, useToast} from './src/ui/kit.jsx';
import {HomeScreen} from './src/screens/home.jsx';
import {DetailsScreen} from './src/screens/details.jsx';
import {StreamsScreen} from './src/screens/streams.jsx';
import {SearchScreen} from './src/screens/search.jsx';
import {LibraryScreen} from './src/screens/library.jsx';
import {SourcesScreen, AddSourceScreen} from './src/screens/sources.jsx';
import {BrowseScreen} from './src/screens/browse.jsx';
import {SignInScreen} from './src/screens/signin.jsx';
import {SettingsScreen} from './src/screens/settings.jsx';
import {KeyboardScreen} from './src/screens/keyboard.jsx';
import {FormScreen} from './src/screens/form.jsx';
import {GuideScreen} from './src/screens/guide.jsx';
import {DiscScreen} from './src/screens/disc.jsx';
import {DriveScreen} from './src/screens/drive.jsx';
import {ReportScreen} from './src/screens/report.jsx';
import {MenuHost} from './src/app/menus.jsx';
import {CompanionHost} from './src/app/companion.jsx';
import {PlayerScreen} from './src/app/player.jsx';
import {appEvents} from './src/app/events.js';
import {usePlayer} from './src/data/engine.js';
import {prefs} from './src/settings.js';

const SCREENS = {
  home: HomeScreen, search: SearchScreen, library: LibraryScreen, sources: SourcesScreen, settings: SettingsScreen,
  details: DetailsScreen, streams: StreamsScreen, browse: BrowseScreen, signin: SignInScreen,
  'add-source': AddSourceScreen, player: PlayerScreen, keyboard: KeyboardScreen, form: FormScreen, guide: GuideScreen, disc: DiscScreen, drive: DriveScreen,
  report: ReportScreen,
};

// A light tick on every move and a firmer one on a press, as Game Updater and LZ4 do.
function useHaptics() {
  useNavigationEvents(event => {
    if (!prefs.vibration) return;
    try {
      if (event.type === 'move') Controller.vibrate(0.22, 24);
      else if (event.type === 'press' && event.handled) Controller.vibrate(0.4, 36);
    } catch (err) { /* vibration is a nicety */ }
  });
}

function Shell() {
  const [toast, showToast] = useToast();
  const playing = usePlayer(s => s.open);
  useInterfaceSounds();
  useHaptics();
  useEffect(() => appEvents.on('toast', ({message, error}) => showToast(message, {error})), [showToast]);
  const chrome = useCallback((tab, select) => <TopBar tab={tab} onSelect={select} />, []);
  return (
    <View className={playing ? 'absolute inset-0' : 'absolute inset-0 bg-ink'}>
      <FocusBridge />
      <Navigator screens={SCREENS} chrome={chrome}>
        <MenuHost />
        <CompanionHost />
      </Navigator>
      <Toast toast={toast} />
    </View>
  );
}

function App() {
  const [phase, setPhase] = useState('splash');
  const playing = usePlayer(s => s.open);
  const done = useCallback(() => setPhase('main'), []);
  return (
    <View className={playing ? 'w-screen h-screen' : 'w-screen h-screen bg-ink'}>
      <AnimatePresence mode="wait">
        {phase === 'splash' ? <Splash key="splash" onDone={done} /> : <Shell key="main" />}
      </AnimatePresence>
    </View>
  );
}

AppRegistry.registerComponent('ghost-play', () => App);
