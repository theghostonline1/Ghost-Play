// Signing in without typing: the service's device code (Real-Debrid, Premiumize, Trakt), PIN
// (AllDebrid, SIMKL, Plex) or Quick Connect (Jellyfin), entered on a phone or PC while this page
// waits. The same page shows the companion address for anything that needs a keyboard: a link to
// play, a share's address, an API key.
import {useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {Button, COLOR, Icon, Spinner} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {accountInfo, pollSignIn, startSignIn} from '../data/engine.js';
import {appEvents, toast} from '../app/events.js';
import {call} from '../data/native.js';

// The companion page's address on this console (ui/gp_companion.cpp), e.g. 192.168.1.20:7961.
function companionAddress() {
  try { return call('companion.info')?.address || ''; } catch { return ''; }
}

function CodeCard({url, code}) {
  return (
    <View className="w-[620px] p-[32px] gap-[22px] rounded-3xl bg-panel border border-line">
      <View className="flex-row items-center gap-[12px]">
        <Icon name="phone" size={26} color={COLOR.accent} />
        <Text className="font-heavy text-[22px] text-snow">{url}</Text>
      </View>
      <View className="h-[96px] rounded-2xl bg-ink border-2 border-accent items-center justify-center">
        <Text className="font-heavy text-[44px] text-snow tracking-[6px]">{code}</Text>
      </View>
    </View>
  );
}

export function SignInScreen({params, hide, covered}) {
  const nav = useNav();
  const {service} = params;
  const [info, setInfo] = useState(null);
  const started = useRef(Date.now());

  useEffect(() => {
    if (service === 'companion') return undefined;
    let live = true;
    startSignIn(service, params.extra).then(result => { if (live) setInfo(result); }).catch(e => toast(e?.message || String(e), {error: true}));
    const poll = async () => {
      while (live) {
        const state = await pollSignIn(service, started.current).catch(() => 'waiting');
        if (!live) return;
        if (state === 'done') {
          toast(`Signed in to ${accountInfo(service)?.name || service}`);
          appEvents.emit('accounts');
          nav.pop();
          return;
        }
      }
    };
    poll();
    return () => { live = false; };
  }, [service]); // eslint-disable-line react-hooks/exhaustive-deps

  const companion = service === 'companion';
  return (
    <FocusScope autoFocus restoreFocus focusKey={`signin-${service}`} inert={covered} onBack={() => nav.pop()}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink items-center justify-center gap-[28px]'}>
        <Text className="font-heavy text-[30px] text-snow">
          {companion ? params.kind || 'Open a link' : info ? `Sign in to ${info.name}` : 'Sign in'}
        </Text>
        {companion ? <CodeCard url="On your phone or PC" code={companionAddress() || 'Turn on Settings > Remote'} />
          : info ? <CodeCard url={info.url} code={info.code} /> : <Spinner size={34} />}
        {!companion && info ? (
          <View className="flex-row items-center gap-[12px]">
            <Spinner size={20} />
            <Text className="font-mid text-[15px] text-soft">Waiting for the code</Text>
          </View>
        ) : null}
        <Button icon={companion ? 'check' : 'close'} label={companion ? 'Done' : 'Cancel'} onPress={() => nav.pop()} autoFocus />
      </View>
    </FocusScope>
  );
}
