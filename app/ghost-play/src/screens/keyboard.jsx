// Text entry with the controller: a field above a key grid. URLs and e-mail addresses get their own
// row of shortcuts, passwords stay hidden until Square shows them. Triangle deletes, R2 adds a space,
// L1/R1 move the cursor and Options finishes. The caller gets the text through params.onDone.
import {memo, useCallback, useEffect, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, Icon, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {appEvents} from '../app/events.js';
import {keepPrivate} from '../data/private.js';
import {Hints} from '../../ui.jsx';

const LETTERS = ['1234567890', 'qwertyuiop', 'asdfghjkl\'', 'zxcvbnm,.-'];
const SYMBOLS = ['1234567890', '!@#$%^&*()', '-_=+[]{};:', '/\\?<>|~`"\''];
const EXTRAS = {
  url: ['https://', 'http://', 'www.', '.com', '.net', '/', ':', '.', '192.168.'],
  email: ['@', '.com', '@gmail.com', '@outlook.com', '.', '_', '-'],
  number: [],
  text: [],
  password: [],
};
const KEY_W = 82, GAP = 8;

// The field holds one line. Of a longer text it shows the part around the cursor, going by about how
// wide each letter is; the field cuts what is left over.
const letterWidth = ch => (/[ijlIft.,:;'|!()[\]/ -]/.test(ch) ? 8 : /[mwMW@%]/.test(ch) ? 21 : /[A-Z•]/.test(ch) ? 16 : 13);
function around(text, cursor, room) {
  let from = cursor, to = cursor, used = 0;
  while (from > 0 && used < room * 0.75) used += letterWidth(text[--from]);
  while (to < text.length && used < room) used += letterWidth(text[to++]);
  while (from > 0 && used < room) used += letterWidth(text[--from]);
  return [`${from > 0 ? '…' : ''}${text.slice(from, cursor)}`, `${text.slice(cursor, to)}${to < text.length ? '…' : ''}`];
}

const Key = memo(function Key({label, icon, width = KEY_W, onPress, active, autoFocus}) {
  const [focused, setFocused] = useState(false);
  const lit = focused || active;
  return (
    <View onPress={onPress} autoFocus={autoFocus} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className={active && !focused
        ? 'h-[54px] rounded-xl bg-raised border-2 border-accent items-center justify-center'
        : 'h-[54px] rounded-xl bg-panel/75 border-2 border-line items-center justify-center focused:bg-accent focused:border-accent-hi'}
      style={{width: px(width)}}>
      {icon ? <Icon name={icon} size={22} color={lit ? COLOR.white : COLOR.soft} />
        : <Text className={focused ? 'font-heavy text-[20px] text-white' : 'font-semi text-[20px] text-soft'}>{label}</Text>}
    </View>
  );
});

export function KeyboardScreen({params, hide, covered}) {
  const nav = useNav();
  const {title, kind = 'text', onDone} = params;
  const [value, setValue] = useState(params.value || '');
  const [cursor, setCursor] = useState((params.value || '').length);
  const [shift, setShift] = useState(false);
  const [symbols, setSymbols] = useState(kind === 'number');
  const [reveal, setReveal] = useState(kind !== 'password');

  const insert = useCallback(text => {
    setValue(v => v.slice(0, cursor) + text + v.slice(cursor));
    setCursor(c => c + text.length);
    setShift(false);
  }, [cursor]);
  const erase = useCallback(() => {
    if (!cursor) return;
    setValue(v => v.slice(0, cursor - 1) + v.slice(cursor));
    setCursor(c => c - 1);
  }, [cursor]);
  // Text typed on the phone (companion) replaces what is here while this keyboard is on top.
  useEffect(() => {
    if (covered || hide) return undefined;
    return appEvents.on('companion-text', text => { setValue(text); setCursor(text.length); });
  }, [covered, hide]);
  const done = useCallback(() => { nav.pop(); onDone?.(value.trim() === value ? value : value.trim()); }, [nav, onDone, value]);

  const onAction = useCallback(action => {
    if (action === 'triangle') { erase(); return true; }
    if (action === 'r2') { insert(' '); return true; }
    if (action === 'l1') { setCursor(c => Math.max(0, c - 1)); return true; }
    if (action === 'r1') { setCursor(c => Math.min(value.length, c + 1)); return true; }
    if (action === 'square' && kind === 'password') { setReveal(r => !r); return true; }
    if (action === 'options') { done(); return true; }
    return false;
  }, [erase, insert, value.length, kind, done]);

  const rows = symbols ? SYMBOLS : LETTERS;
  const shown = reveal ? value : '•'.repeat(value.length);
  const width = 10 * KEY_W + 9 * GAP;
  const [before, after] = around(shown, cursor, width - 90);
  return (
    <FocusScope autoFocus trap focusKey="keyboard" inert={covered} onBack={() => { nav.pop(); return true; }} onAction={onAction}>
      <View className={hide ? 'hidden' : 'absolute inset-0 items-center'}>
        <View style={{width: px(width), marginTop: px(70)}} className="gap-[14px]">
          <Text className="font-heavy text-[26px] text-snow">{title}</Text>
          <View className="h-[64px] rounded-2xl bg-panel/75 border-2 border-accent flex-row items-center px-[20px] overflow-hidden">
            <Text numberOfLines={1} className="font-semi text-[22px] text-snow">{before}</Text>
            <View className="w-[3px] h-[30px] bg-accent-hi mx-[2px]" />
            <Text numberOfLines={1} className="font-semi text-[22px] text-snow">{after}</Text>
            {!value ? <Text className="font-mid text-[20px] text-muted">{params.placeholder || ''}</Text> : null}
          </View>
          {EXTRAS[kind]?.length ? (
            <View className="flex-row flex-wrap" style={{gap: px(GAP)}}>
              {EXTRAS[kind].map(text => <Key key={text} label={text} width={text.length > 4 ? 120 : 82} onPress={() => insert(text)} />)}
            </View>
          ) : null}
          <View style={{gap: px(GAP)}}>
            {rows.map((row, r) => (
              <View key={r} className="flex-row" style={{gap: px(GAP)}}>
                {[...row].map((ch, i) => {
                  const out = shift ? ch.toUpperCase() : ch;
                  return <Key key={i} label={out} autoFocus={r === 1 && i === 0} onPress={() => insert(out)} />;
                })}
              </View>
            ))}
            <View className="flex-row" style={{gap: px(GAP)}}>
              <Key label={shift ? 'ABC' : 'abc'} active={shift} width={KEY_W + 30} onPress={() => setShift(s => !s)} />
              <Key label={symbols ? 'ABC' : '#+='} width={KEY_W + 30} onPress={() => setSymbols(s => !s)} />
              <Key icon="space" width={KEY_W * 3 + GAP * 2 + 20} onPress={() => insert(' ')} />
              <Key icon="backspace" width={KEY_W + 30} onPress={erase} />
              {kind === 'password' ? <Key icon={reveal ? 'eyeoff' : 'eye'} onPress={() => setReveal(r => !r)} /> : null}
              <Key icon="check" width={kind === 'password' ? KEY_W + 50 : KEY_W * 2 + GAP + 50} active onPress={done} />
            </View>
          </View>
        </View>
        <Hints items={[['triangle', 'Delete'], ['r2', 'Space'], ['shoulders', 'Cursor'],
          ...(kind === 'password' ? [['square', reveal ? 'Hide' : 'Show']] : []), ['circle', 'Cancel']]} />
      </View>
    </FocusScope>
  );
}

/** Opens the keyboard and resolves with the text, or null when the user backs out. What is typed stays
 * out of the log and of reports, unless it is written to be read (shared). */
export function askText(nav, {title, value = '', kind = 'text', placeholder = '', shared = false}) {
  return new Promise(resolve => {
    let answered = false;
    nav.push('keyboard', {title, value, kind, placeholder, onDone: text => { answered = true; if (!shared) keepPrivate(text); resolve(text); }});
    askText.cancel = () => { if (!answered) resolve(null); };
  });
}
