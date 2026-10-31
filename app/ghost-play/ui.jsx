// Ghost Stream's shared pieces, in Ghost Play's purple: the mark and wordmark, the demo badge,
// time formatting, controller hints, the focus light and the page motion. The screens' other
// building blocks are in src/ui/kit.jsx.
import {useEffect} from 'react';
import {View, Text, Image, Animated, Easing, useAnimatedValue, transitions} from '@ps5-react/core';
import markSmall from './assets/mark-small.png';
import btnCross from './assets/btn-cross.png';
import btnCircle from './assets/btn-circle.png';
import btnTriangle from './assets/btn-triangle.png';
import btnSquare from './assets/btn-square.png';
import {BUTTON, SMALL_MARK} from './art.js';

// Small boxes fade and rise as their page or screen arrives; the full-screen containers only translate.
export const rise = {
  hidden: {opacity: 0, y: 12},
  shown: {opacity: 1, y: 0, transition: transitions.panel},
  gone: {opacity: 0, transition: transitions.exit},
};

export function Mark() {
  return <Image source={markSmall} style={{width: SMALL_MARK, height: SMALL_MARK}} />;
}

export function Wordmark({big}) {
  return big
    ? <Text className="font-heavy text-[44px] text-snow tracking-[-0.5px]">Ghost Play</Text>
    : <Text className="font-heavy text-[20px] text-snow">Ghost Play</Text>;
}

// Every item, track and number is made up until P2 wires the player engine.
export function DemoBadge() {
  return (
    <View className="h-[30px] px-3 justify-center rounded-full border border-accent/60">
      <Text className="font-semi text-[12px] text-accent-hi tracking-[2px]">DEMO DATA</Text>
    </View>
  );
}

export function clock(seconds) {
  const s = Math.max(0, Math.floor(seconds));
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  const ss = String(s % 60).padStart(2, '0');
  return h ? `${h}:${String(m).padStart(2, '0')}:${ss}` : `${m}:${ss}`;
}

export function minutes(seconds) {
  const m = Math.round(seconds / 60);
  return m >= 60 ? `${Math.floor(m / 60)}h ${m % 60}m` : `${m}m`;
}

// Controller glyphs: hints read as buttons, not sentences. The face buttons are baked (gen_art.py)
// so the mark sits dead centre; a font's × sits off centre in the ring.
const shoulder = 'h-[22px] px-[5px] rounded-md border-2 border-soft justify-center';
const pair = (a, b) => (
  <View className="flex-row gap-1">
    <View className={shoulder}><Text className="font-semi text-[11px] text-soft">{a}</Text></View>
    <View className={shoulder}><Text className="font-semi text-[11px] text-soft">{b}</Text></View>
  </View>
);
const GLYPHS = {
  cross: <Image source={btnCross} style={{width: BUTTON, height: BUTTON}} />,
  circle: <Image source={btnCircle} style={{width: BUTTON, height: BUTTON}} />,
  triangle: <Image source={btnTriangle} style={{width: BUTTON, height: BUTTON}} />,
  square: <Image source={btnSquare} style={{width: BUTTON, height: BUTTON}} />,
  shoulders: pair('L1', 'R1'),
  triggers: pair('L2', 'R2'),
  l2: <View className={shoulder}><Text className="font-semi text-[11px] text-soft">L2</Text></View>,
  r2: <View className={shoulder}><Text className="font-semi text-[11px] text-soft">R2</Text></View>,
};

/** items: [glyph, label] pairs, glyph one of cross, circle, triangle, square, shoulders, triggers, l2, r2. */
export function Hints({items}) {
  return (
    <View className="flex-row items-center gap-7">
      {items.map(([name, label]) => (
        <View key={name} className="flex-row items-center gap-2">
          {GLYPHS[name]}
          <Text className="font-inter text-[14px] text-soft">{label}</Text>
        </View>
      ))}
    </View>
  );
}

// The PS5-style focus light running around a focused element's border. Mount it only on the
// focused element, so one light runs at a time; radius is in render px.
export function FocusLight({color, radius}) {
  const phase = useAnimatedValue(0);
  useEffect(() => {
    const run = Animated.loop(Animated.timing(phase, {toValue: 1, duration: 2400, easing: Easing.linear}));
    run.start();
    return () => run.stop();
  }, []); // eslint-disable-line react-hooks/exhaustive-deps
  return (
    <Animated.View pointerEvents="none" style={{position: 'absolute', left: 0, top: 0, right: 0, bottom: 0,
      borderRadius: radius, borderSweepColor: color, borderSweepWidth: 4, borderSweepLength: 0.35,
      borderSweepPhase: phase}} />
  );
}

export const LIGHT = '#efeaff';
