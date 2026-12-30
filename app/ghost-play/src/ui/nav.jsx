// Screens as a stack. Pages under the top one stay mounted (hidden, focus
// inert), so Back lands on the same item with the same scroll. The root
// sections are the top bar's tabs; Home stays mounted under the others so
// returning to it is instant. While the player is the top page nothing below
// it draws, so the video under the interface shows.
import backdrop from '../../assets/backdrop.png';
import {createContext, useCallback, useContext, useLayoutEffect, useMemo, useRef, useState} from 'react';
import {View, FocusScope, Image} from '@ps5-react/core';
import {focusKey} from './focus.jsx';

const NavContext = createContext(null);
export const useNav = () => useContext(NavContext);

export const TABS = ['home', 'library', 'sources', 'search', 'settings'];

// Where the player was goes into the log: the first thing to know about a crash.
const went = (name, params) => console.log(`screen: ${name}${params?.kind ? ` ${params.kind}` : params?.service ? ` ${params.service}` : ''}`);

export function Navigator({screens, initialTab = 'home', onTabChange, chrome, children}) {
  const ids = useRef(0);
  const [tab, setTab] = useState(initialTab);
  const [pages, setPages] = useState([]);
  // Going back focuses what the uncovered layer last had focused. The focus engine's own fallback
  // (nearest element to the closed page's focus) runs later and then finds focus already placed.
  const restore = useRef(false);

  const push = useCallback((name, params = {}) => {
    went(name, params);
    setPages(stack => [...stack, {name, params, key: `${name}-${++ids.current}`}]);
  }, []);
  const pop = useCallback(() => {
    restore.current = true;
    went('back');
    setPages(stack => stack.slice(0, -1));
    return true;
  }, []);
  const replace = useCallback((name, params = {}) => {
    went(name, params);
    setPages(stack => [...stack.slice(0, -1), {name, params, key: `${name}-${++ids.current}`}]);
  }, []);
  const popTo = useCallback(predicate => {
    restore.current = true;
    setPages(stack => {
      for (let i = stack.length - 1; i >= 0; i--) if (predicate(stack[i])) return stack.slice(0, i + 1);
      return [];
    });
  }, []);
  const selectTab = useCallback(next => {
    went(next);
    setPages([]);
    setTab(next);
    onTabChange?.(next);
  }, [onTabChange]);

  const nav = useMemo(() => ({push, pop, replace, popTo, selectTab, tab, depth: pages.length}),
    [push, pop, replace, popTo, selectTab, tab, pages.length]);

  useLayoutEffect(() => {
    if (!restore.current) return;
    restore.current = false;
    focusKey(`layer-${pages.length}`);
  }, [pages]);

  const covered = pages.length > 0;
  const video = pages.length > 0 && pages[pages.length - 1].name === 'player';
  const Tab = screens[tab];
  const Home = screens.home;
  // L1/R1 move between the tabs from anywhere on a main screen (focusing a tab opens it).
  const onAction = useCallback(action => {
    if (covered || (action !== 'l1' && action !== 'r1')) return false;
    const next = TABS[(TABS.indexOf(tab) + (action === 'r1' ? 1 : TABS.length - 1)) % TABS.length];
    return focusKey(`tab:${next}`);
  }, [covered, tab]);
  return (
    <NavContext.Provider value={nav}>
      <View className={video ? 'absolute inset-0' : 'absolute inset-0 bg-ink'}>
        {/* Ghost Stream's lit rose and violet backdrop, under every screen (they're see-through now). */}
        {video ? null : <Image source={backdrop} className="absolute left-0 top-0 w-screen h-screen" />}
        <FocusScope focusKey="layer-0" onAction={onAction}>
          {/* Home under the other tabs keeps its rows, art and focus. */}
          <Home hide={tab !== 'home' || covered} covered={tab !== 'home' || covered} active={tab === 'home'} />
          {tab !== 'home' ? <Tab hide={covered} covered={covered} active /> : null}
          {!covered && chrome ? chrome(tab, selectTab) : null}
        </FocusScope>
        {pages.map((page, index) => {
          const Page = screens[page.name];
          const top = index === pages.length - 1;
          return Page ? (
            <FocusScope key={page.key} focusKey={`layer-${index + 1}`}>
              <Page params={page.params} hide={!top} covered={!top} depth={index + 1} />
            </FocusScope>
          ) : null;
        })}
        {children}
      </View>
    </NavContext.Provider>
  );
}
