// Send a report (Settings > About, and the player when something won't play): what went wrong, a note,
// and the files that go along with their sizes. What is listed is what is sent: the logs are read and
// blanked when the page opens. The number that comes back is for Discord.
import {useCallback, useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {Button, COLOR, Icon, Spinner, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {askText} from './keyboard.jsx';
import {Hints} from '../../ui.jsx';
import {failed, toast} from '../app/events.js';
import {NOTE_MAX, PROBLEMS, gather, lastReport, sendReport, weigh} from '../data/report.js';

const LEFT_W = 520, RIGHT_W = 600;
const size = n => (n >= 1048576 ? `${(n / 1048576).toFixed(1)} MB` : n >= 1024 ? `${Math.round(n / 1024)} KB` : `${n} B`);

function Problem({problem, chosen, onPick, autoFocus}) {
  return (
    <View focusKey={`report-${problem.key}`} autoFocus={autoFocus} onPress={() => onPick(problem.key)}
      className="flex-row items-center h-[52px] px-[18px] gap-[14px] rounded-2xl bg-panel/75 border-2 border-line focused:border-accent-hi focused:bg-raised"
      style={{width: px(LEFT_W)}}>
      <Icon name={problem.icon} size={20} color={chosen ? COLOR.accent : COLOR.muted} />
      <Text className={chosen ? 'flex-1 font-semi text-[16px] text-snow' : 'flex-1 font-semi text-[16px] text-soft'}>{problem.label}</Text>
      {chosen ? (
        <View className="w-[24px] h-[24px] rounded-full bg-accent items-center justify-center">
          <Icon name="check" size={16} color={COLOR.white} />
        </View>
      ) : <View className="w-[24px] h-[24px] rounded-full border-2 border-line" />}
    </View>
  );
}

function Item({item, on, onToggle}) {
  return (
    <View onPress={item.fixed ? undefined : () => onToggle(item.key)} focusKey={item.fixed ? undefined : `report-item-${item.key}`}
      className="flex-row items-center h-[44px] px-[12px] gap-[12px] rounded-xl border-2 border-transparent focused:border-accent-hi focused:bg-raised">
      <View className={on ? 'w-[22px] h-[22px] rounded-md bg-accent items-center justify-center' : 'w-[22px] h-[22px] rounded-md border-2 border-line'}>
        {on ? <Icon name="check" size={14} color={COLOR.white} /> : null}
      </View>
      <Text className={on ? 'flex-1 font-semi text-[15px] text-snow' : 'flex-1 font-semi text-[15px] text-muted'}>{item.label}</Text>
      {item.fixed ? <Text className="font-mid text-[13px] text-muted">Always</Text> : null}
      <Text className="w-[70px] text-right font-mid text-[13px] text-soft">{size(item.bytes)}</Text>
    </View>
  );
}

export function ReportScreen({params, hide, covered}) {
  const nav = useNav();
  const [problem, setProblem] = useState(params.problem || null);
  const [note, setNote] = useState('');
  const [logs, setLogs] = useState({step: 'reading'});   // reading | ready {firmware, items} | failed {error}
  const [off, setOff] = useState(() => new Set());
  const [state, setState] = useState({step: 'idle'});    // idle | sending | sent {id} | failed {error}
  const [slow, setSlow] = useState(false);
  const live = useRef(true);
  const last = useRef(lastReport());

  const readLogs = useCallback(() => {
    setLogs({step: 'reading'});
    gather().then(({firmware, items}) => ({step: 'ready', firmware, items: items.map(item => ({...item, bytes: weigh(item.text)}))}),
      e => ({step: 'failed', error: failed('report', e)})).then(next => { if (live.current) setLogs(next); });
  }, []);
  useEffect(() => { live.current = true; readLogs(); return () => { live.current = false; }; }, [readLogs]);

  const toggle = key => setOff(set => { const next = new Set(set); if (next.has(key)) next.delete(key); else next.add(key); return next; });
  const editNote = async () => {
    const text = await askText(nav, {title: 'What happened?', value: note, placeholder: 'What you did and what you saw', shared: true});
    if (text != null) setNote(text.slice(0, NOTE_MAX));
  };
  const send = async () => {
    if (!problem) { toast('Pick what went wrong first'); focusKey(`report-${PROBLEMS[0].key}`); return; }
    setState({step: 'sending'});
    let next;
    try {
      const id = await sendReport({problem, note, firmware: logs.firmware, items: logs.items.filter(item => item.fixed || !off.has(item.key))});
      next = {step: 'sent', id};
      if (!live.current) toast(`Report ${id} is sent. Post the number on Discord`);
    } catch (e) {
      next = {step: 'failed', error: e.message};
      if (!live.current) toast(e.message, {error: true});
    }
    if (live.current) setState(next);
  };

  useEffect(() => {
    if (state.step === 'sent') focusKey('report-done');
    setSlow(false);
    if (state.step !== 'sending') return undefined;
    const id = setTimeout(() => setSlow(true), 5000);   // without a network it takes half a minute to give up
    return () => clearTimeout(id);
  }, [state.step]);

  const sending = state.step === 'sending';
  return (
    <FocusScope autoFocus restoreFocus focusKey="screen-report" inert={covered} onBack={() => nav.pop()}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <View className="absolute gap-[8px]" style={{left: px(64), top: px(64), width: px(LEFT_W)}}>
          <View className="flex-row items-center gap-[14px] h-[52px]">
            <Icon name="send" size={28} color={COLOR.accent} />
            <Text className="font-heavy text-[28px] text-snow">Send a report</Text>
          </View>
          <FocusScope restoreFocus>
            <View className="gap-[8px]">
              {PROBLEMS.map((entry, i) => <Problem key={entry.key} problem={entry} chosen={problem === entry.key} onPick={setProblem}
                autoFocus={problem ? problem === entry.key : i === 0} />)}
              <View focusKey="report-note" onPress={editNote}
                className="flex-row items-center h-[72px] px-[18px] gap-[14px] rounded-2xl bg-panel/75 border-2 border-line focused:border-accent-hi focused:bg-raised"
                style={{width: px(LEFT_W)}}>
                <Icon name="subs" size={20} color={note ? COLOR.accent : COLOR.muted} />
                <Text numberOfLines={2} className={note ? 'flex-1 font-mid text-[15px] leading-[20px] text-snow' : 'flex-1 font-semi text-[16px] text-soft'}>
                  {note || 'Add a note'}
                </Text>
                {note ? null : <Text className="font-mid text-[14px] text-muted">Optional</Text>}
              </View>
            </View>
          </FocusScope>
        </View>
        <View className="absolute gap-[16px]" style={{left: px(64 + LEFT_W + 32), top: px(124), width: px(RIGHT_W)}}>
          <View className="p-[14px] gap-[4px] rounded-2xl bg-panel/75" style={{width: px(RIGHT_W)}}>
            <Text className="px-[12px] pb-[4px] font-semi text-[16px] text-snow">What goes along</Text>
            {logs.step === 'reading' ? (
              <View className="flex-row items-center gap-[12px] h-[44px] px-[12px]">
                <Spinner size={20} />
                <Text className="font-mid text-[15px] text-soft">Reading the logs</Text>
              </View>
            ) : logs.step === 'failed' ? (
              <Text numberOfLines={3} className="px-[12px] pb-[6px] font-mid text-[15px] leading-[21px] text-soft">{logs.error}</Text>
            ) : logs.items.map(item => <Item key={item.key} item={item} on={item.fixed || !off.has(item.key)} onToggle={toggle} />)}
          </View>
          <Text className="font-mid text-[14px] leading-[20px] text-soft" style={{width: px(RIGHT_W)}}>
            Only the developer can read it. Addresses, logins and the names of your files are taken out first.
          </Text>
          {state.step === 'sent' ? (
            <View className="p-[20px] gap-[6px] rounded-2xl bg-panel border-2 border-good" style={{width: px(RIGHT_W)}}>
              <View className="flex-row items-center gap-[12px]">
                <Icon name="check" size={24} color={COLOR.good} />
                <Text className="font-heavy text-[26px] text-snow">{`Report ${state.id} is sent`}</Text>
              </View>
              <Text className="font-mid text-[15px] text-soft">Post this number in #ghost-play on Discord to hear back about it.</Text>
              <View className="flex-row pt-[8px]"><Button icon="check" label="Done" focusKey="report-done" onPress={() => nav.pop()} /></View>
            </View>
          ) : (
            <View className="gap-[12px]" style={{width: px(RIGHT_W)}}>
              <View className="flex-row items-center gap-[16px] h-[56px]">
                {logs.step === 'failed' ? <Button icon="refresh" label="Read the logs again" focusKey="report-again" onPress={readLogs} />
                  : <Button icon="send" label={sending ? 'Sending' : 'Send report'} focusKey="report-send"
                    onPress={() => { if (!sending && logs.step === 'ready') send(); }} />}
                {sending ? <Spinner size={24} /> : null}
                {sending && slow ? <Text className="font-mid text-[14px] text-muted">Still trying to reach theghostonline.dev</Text> : null}
                {!sending && state.step === 'idle' && last.current ? <Text className="font-mid text-[14px] text-muted">{`Your last one was report ${last.current}`}</Text> : null}
              </View>
              {state.step === 'failed' ? (
                <View className="flex-row items-center gap-[12px]" style={{width: px(RIGHT_W)}}>
                  <Icon name="warning" size={20} color={COLOR.live} />
                  <Text numberOfLines={3} className="flex-1 font-semi text-[15px] leading-[21px] text-snow">{state.error}</Text>
                </View>
              ) : null}
            </View>
          )}
        </View>
        <View className="absolute right-[56px] bottom-[18px]"><Hints items={[['cross', 'Select'], ['circle', 'Back']]} /></View>
      </View>
    </FocusScope>
  );
}
