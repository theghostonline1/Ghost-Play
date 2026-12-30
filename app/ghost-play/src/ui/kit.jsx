// Ghost Play's building blocks, in the Ghost Stream family look: dark panels with hairline edges,
// a purple ring and a small lift on whatever has focus, the running light on the main action,
// and gliding pills for choices. Class sizes are logical px (1280 wide); numbers in a style are
// render px, so they go through px().
import {memo, useEffect, useRef, useState} from 'react';
import {View, Text, Image, Svg, Path, Circle, FocusScope, motion, AnimatePresence, transitions,
  useIsFocused} from '@ps5-react/core';
import {art} from '../artwork.js';
import {ICONS} from '../../icons.js';
import {FocusLight} from '../../ui.jsx';
import playBadge from '../../assets/play-badge.png';

export const S = 1920 / 1280;
export const px = v => Math.round(v * S);
export const COLOR = {ink: '#0d0c16', snow: '#f4f2fa', soft: '#d0cce6', muted: '#9b97b8', accent: '#ff7a9d',
  white: '#ffffff', good: '#4cc38a', live: '#ff3b5c'};
export const LIGHT = '#efeaff';
export const CONTENT_X = 56;   // the screens' left edge, logical px
export const CONTENT_Y = 104;  // below the top bar

const ALIAS = {add: 'plus', eyeOff: 'eyeoff', chevronRight: 'chevron', history: 'clock'};

/** A baked icon (gen_art.py) in any colour; size in logical px. */
export const Icon = memo(function Icon({name, size = 24, color = COLOR.snow}) {
  const icon = ICONS[ALIAS[name] || name] || ICONS.info;
  return <Image source={icon[size > 26 ? 1 : 0]} style={{width: px(size), height: px(size), tintColor: color}} />;
});

/**
 * The main action is Ghost Stream's Start button in purple (gradient, play badge, running light);
 * the others are quiet panel buttons that take the purple ring.
 */
export function Button({icon, label, onPress, primary, autoFocus, focusKey, onFocus}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} autoFocus={autoFocus} focusKey={focusKey}
      onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => setFocused(false)}
      className={primary ? 'flex-row items-center h-[56px] pl-[10px] pr-[24px] gap-[12px] rounded-2xl bg-gradient-to-r from-accent to-accent-lo focused:from-[#b7a6ff] focused:to-accent-hi'
        : 'flex-row items-center h-[56px] px-[20px] gap-[10px] rounded-2xl bg-raised border-2 border-line focused:border-accent-hi focused:bg-lifted'}>
      {primary ? <Image source={playBadge} style={{width: 54, height: 54}} />
        : icon ? <Icon name={icon} size={20} color={focused ? COLOR.snow : COLOR.soft} /> : null}
      <Text className={primary ? 'font-heavy text-[17px] text-white' : focused ? 'font-semi text-[16px] text-snow'
        : 'font-semi text-[16px] text-soft'}>{label}</Text>
      {primary && focused ? <FocusLight color={LIGHT} radius={24} /> : null}
    </View>
  );
}

// Ghost Stream's segmented control: every choice in view, a purple pill glides to the chosen one.
// With pickOnFocus the choice follows focus (filters); otherwise Cross picks (settings).
function SegmentLabel({text, selected}) {
  const focused = useIsFocused();
  return (
    <Text focused={focused} className={selected ? 'font-semi text-[15px] text-white'
      : 'font-semi text-[15px] text-muted focused:text-snow'}>{text}</Text>
  );
}

export function Segmented({options, value, onPick, width = 112, pickOnFocus, keyPrefix = 'seg', autoFocus}) {
  const index = Math.max(0, options.findIndex(option => option.value === value));
  return (
    <FocusScope wrap restoreFocus={false}>
      <View className="self-start relative flex-row gap-1 p-1 rounded-full bg-ink border border-line">
        <motion.View className="absolute top-1 left-1 h-9 rounded-full bg-gradient-to-r from-accent to-accent-lo"
          style={{width: px(width)}} initial={false} animate={{x: index * (width + 4)}} transition={transitions.focus} />
        {options.map((option, i) => (
          <View key={String(option.value)} focusKey={`${keyPrefix}:${option.value}`} autoFocus={autoFocus && i === index}
            onPress={() => onPick(option.value)} onFocus={pickOnFocus ? () => onPick(option.value) : undefined}
            style={{width: px(width)}}
            className="h-9 items-center justify-center rounded-full border-2 border-transparent focused:border-snow">
            <SegmentLabel text={option.label} selected={option.value === value} />
          </View>
        ))}
      </View>
    </FocusScope>
  );
}

/** A switch's face (the row around it takes focus). */
export function Switch({on}) {
  return (
    <View className={on ? 'w-[46px] h-[26px] rounded-full p-[3px] bg-accent items-end' : 'w-[46px] h-[26px] rounded-full p-[3px] bg-line items-start'}>
      <View className="w-[20px] h-[20px] rounded-full bg-snow" />
    </View>
  );
}

/** Small facts about a file: 4K, HDR10, Atmos. */
export function Tag({children, strong}) {
  return (
    <View className={strong ? 'h-[22px] px-[7px] justify-center rounded-md bg-accent'
      : 'h-[22px] px-[7px] justify-center rounded-md bg-ink/75 border border-line'}>
      <Text className="font-heavy text-[11px] text-snow">{children}</Text>
    </View>
  );
}

export function SectionTitle({title, count}) {
  return (
    <View className="flex-row items-center gap-[10px] h-[34px]">
      <Text className="font-heavy text-[18px] text-snow">{title}</Text>
      {count ? <Text className="font-semi text-[14px] text-muted">{String(count)}</Text> : null}
    </View>
  );
}

// Art for titles with none (the demo, a file nothing matched): a tone of the house palette.
export function Tone({tone = 0, style}) {
  return (
    <View style={style} className={tone % 8 === 1 ? 'absolute inset-0 bg-gradient-to-br from-[#3b82c4] to-[#1b2a4a]'
      : tone % 8 === 2 ? 'absolute inset-0 bg-gradient-to-br from-[#c2507a] to-[#3a1830]'
        : tone % 8 === 3 ? 'absolute inset-0 bg-gradient-to-br from-[#2f9e8f] to-[#123a36]'
          : tone % 8 === 4 ? 'absolute inset-0 bg-gradient-to-br from-[#d08a3a] to-[#4a2a12]'
            : tone % 8 === 5 ? 'absolute inset-0 bg-gradient-to-br from-[#7a4cc2] to-[#24143e]'
              : tone % 8 === 6 ? 'absolute inset-0 bg-gradient-to-br from-[#4a4f6a] to-[#1c1d2a]'
                : tone % 8 === 7 ? 'absolute inset-0 bg-gradient-to-br from-[#b84a4a] to-[#3a1414]'
                  : 'absolute inset-0 bg-gradient-to-br from-[#ff4d7d] to-[#2a1d6e]'} />
  );
}

/** A title's art, or its tone; style carries its corner radii (render px). */
export function Art({uri, tone, kind = 'backdrop', style}) {
  return uri ? <Image source={{uri: art(uri, kind)}} resizeMode="cover" className="absolute inset-0" style={style} />
    : <Tone tone={tone} style={style} />;
}

const CARD_RADIUS = {borderRadius: px(16)};

/** The focus ring, drawn over a card's art (a border on the card itself sits under it). */
export function Ring({radius = 'rounded-2xl'}) {
  return <View className={radius === 'rounded-3xl' ? 'absolute inset-0 rounded-3xl border-[3px] border-accent-hi'
    : radius === 'rounded-xl' ? 'absolute inset-0 rounded-xl border-[3px] border-accent-hi'
      : 'absolute inset-0 rounded-2xl border-[3px] border-accent-hi'} />;
}

export function qualityTags(q) {
  if (!q) return [];
  const tags = [];
  if (q.res === '2160p') tags.push('4K');
  if (q.hdr === 'Dolby Vision') tags.push('DV');
  else if (q.hdr) tags.push('HDR');
  return tags;
}

// The colour of a title, lit from the top right of the screen behind everything else.
export const Ambient = memo(function Ambient({uri, tone}) {
  return (
    <View className="absolute top-0 right-0 w-[820px] h-[520px]">
      <View className="absolute inset-0 opacity-50"><Art uri={uri} tone={tone} /></View>
      <View className="absolute inset-0 bg-gradient-to-r from-ink from-5% to-transparent" />
      <View className="absolute left-0 bottom-0 w-[820px] h-[300px] bg-gradient-to-t from-ink to-transparent" />
    </View>
  );
});

export function ProgressBar({fraction}) {
  const value = Math.max(0, Math.min(1, Number(fraction || 0)));
  return (
    <View className="h-[4px] rounded-full bg-snow/20 overflow-hidden">
      <View className="h-full rounded-full bg-accent-hi" style={{width: `${Math.round(value * 100)}%`}} />
    </View>
  );
}

// A poster: art (or its tone with the title on a label strip), quality tags, a watched mark. Focus
// lifts it and rings it in purple.
export const PosterCard = memo(function PosterCard({item, onPress, onFocus, autoFocus, focusKey, width = 132, height = 198,
  watched}) {
  const tags = qualityTags(item.q);
  const [focused, setFocused] = useState(false);
  return (
    <motion.View onPress={onPress} onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => setFocused(false)}
      autoFocus={autoFocus} focusKey={focusKey} whileFocus={{y: -8}} transition={transitions.focus}
      className="rounded-2xl bg-raised" style={{width: px(width), height: px(height)}}>
      <Art uri={item.poster} tone={item.tone} kind="poster" style={CARD_RADIUS} />
      {!item.poster ? (
        <View className="absolute left-0 right-0 bottom-0 px-[10px] pt-[8px] pb-[9px] gap-[2px] bg-ink/70 rounded-b-2xl">
          <Text numberOfLines={2} className="font-semi text-[13px] leading-[16px] text-snow">{item.name}</Text>
          {item.year ? <Text className="font-mid text-[11px] text-muted">{String(item.year)}</Text> : null}
        </View>
      ) : null}
      {tags.length ? (
        <View className="absolute top-[7px] left-[7px] flex-row gap-[4px]">
          {tags.map(tag => <Tag key={tag}>{tag}</Tag>)}
        </View>
      ) : null}
      {watched ? (
        <View className="absolute top-[7px] right-[7px] w-[22px] h-[22px] rounded-full bg-accent items-center justify-center">
          <Icon name="check" size={14} color={COLOR.white} />
        </View>
      ) : null}
      {focused ? <Ring /> : null}
    </motion.View>
  );
});

// A wide card: Continue Watching and episodes. Title and progress sit on the art's lower edge.
export const WideCard = memo(function WideCard({image, tone, title, caption, fraction, onPress, onFocus, autoFocus,
  focusKey, width = 300, height = 170}) {
  const [focused, setFocused] = useState(false);
  return (
    <motion.View onPress={onPress} onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => setFocused(false)}
      autoFocus={autoFocus} focusKey={focusKey} whileFocus={{y: -8}} transition={transitions.focus}
      className="rounded-2xl bg-raised" style={{width: px(width), height: px(height)}}>
      <Art uri={image} tone={tone} kind="still" style={CARD_RADIUS} />
      <View className="absolute left-0 right-0 bottom-0 h-[96px] rounded-b-2xl bg-gradient-to-t from-ink to-transparent" />
      <View className="absolute left-[14px] right-[14px] bottom-[12px] gap-[5px]">
        {caption ? <Text numberOfLines={1} className="font-semi text-[11px] text-muted">{caption}</Text> : null}
        <Text numberOfLines={1} className="font-heavy text-[16px] text-snow">{title}</Text>
        {fraction > 0 ? <ProgressBar fraction={fraction} /> : null}
      </View>
      {focused ? <Ring /> : null}
    </motion.View>
  );
});

export function Spinner({size = 32}) {
  return (
    <View className="animate-spin">
      <Svg width={px(size)} height={px(size)} viewBox="0 0 24 24">
        <Circle cx={12} cy={12} r={10} stroke="#ff7a9d33" strokeWidth={2.5} fill="none" />
        <Path d="M12 2a10 10 0 0 1 10 10" stroke="#ff7a9d" strokeWidth={2.5} fill="none" strokeLinecap="round" />
      </Svg>
    </View>
  );
}

// Ghost Stream's toast: a one-line card that pops in bottom right with an accent bar.
export function useToast() {
  const [toast, setToast] = useState(null);
  const timer = useRef(null);
  useEffect(() => () => clearTimeout(timer.current), []);
  const show = (message, {error = false, ms = 2800} = {}) => {
    clearTimeout(timer.current);
    setToast({message, error, key: Date.now()});
    timer.current = setTimeout(() => setToast(null), ms);
  };
  return [toast, show];
}

export function Toast({toast}) {
  return (
    <AnimatePresence>
      {toast ? (
        <motion.View key={toast.key} className="absolute bottom-[40px] right-[48px] w-[380px] py-4 pl-6 pr-4 rounded-2xl
          bg-raised border border-line overflow-hidden"
          initial={{opacity: 0, y: 24}} animate={{opacity: 1, y: 0}}
          exit={{opacity: 0, y: 12, transition: transitions.exit}} transition={transitions.pop}>
          <View className={toast.error ? 'absolute left-0 top-0 bottom-0 w-[4px] bg-live' : 'absolute left-0 top-0 bottom-0 w-[4px] bg-accent'} />
          <Text numberOfLines={2} className="font-semi text-[15px] text-snow">{toast.message}</Text>
        </motion.View>
      ) : null}
    </AnimatePresence>
  );
}

export function Centered({children}) {
  return <View className="absolute inset-0 items-center justify-center gap-[16px]">{children}</View>;
}
