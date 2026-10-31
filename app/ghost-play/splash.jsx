// Splash (Ghost Stream's): the purple plate is on screen from the first frame (sce_sys/pic1.png is
// that frame), the play-face ghost materialises on it, one light crosses the plate, the wordmark
// rises. About 1.6 s; any button skips.
import {useEffect, useRef} from 'react';
import {View, Text, Image, motion, useController} from '@ps5-react/core';
import plate from './assets/splash-plate.png';
import ghost from './assets/splash-ghost.png';
import corners from './assets/splash-corners.png';
import {SPLASH} from './art.js';
import {Wordmark} from './ui.jsx';

export const SPLASH_MS = 1600;
const SKIP_AFTER_MS = 150;  // ignore a button still held from launching the title

const PX = 1920 / 1280;     // render px per logical px: motion x/y are logical, style boxes are render px
const {plate: P, ghost: G} = SPLASH;
const GROUP_W = 600;
const BAND = 54;            // light band width, render px

const appear = {type: 'tween', duration: 0.24, ease: 'easeOut', delay: 0.08};
const sweep = {type: 'tween', duration: 0.5, ease: 'easeInOut', delay: 0.3};
const word = {type: 'tween', duration: 0.3, ease: 'easeOut', delay: 0.45};

// Leaving, the content moves left and the centre group fades: never fade the full-screen node.
const screen = {shown: {x: 0}, gone: {x: -24, transition: {type: 'tween', duration: 0.2, ease: 'easeIn'}}};
const group = {shown: {opacity: 1}, gone: {opacity: 0, transition: {type: 'tween', duration: 0.16, ease: 'easeIn'}}};

const box = (left, top, width, height) => ({position: 'absolute', left, top, width, height});

export function Splash({onDone}) {
  const shown = useRef(Date.now());
  useEffect(() => {
    const id = setTimeout(onDone, SPLASH_MS);
    return () => clearTimeout(id);
  }, [onDone]);
  useController(() => {
    if (Date.now() - shown.current > SKIP_AFTER_MS) onDone();
  });

  return (
    <motion.View className="absolute inset-0" variants={screen} initial="shown" animate="shown" exit="gone">
      <motion.View variants={group} className="items-center" style={box((1920 - GROUP_W) / 2, P.top, GROUP_W)}>
        <View style={{width: P.size, height: P.size}}>
          <Image source={plate} style={box(0, 0, P.size, P.size)} />
          {/* The ghost fades in as it floats up into place; a small box, so the fade is cheap. */}
          <motion.View style={box(G.left, G.top, G.width, G.height)}
            initial={{opacity: 0, y: 8}} animate={{opacity: 1, y: 0}} transition={appear}>
            <Image source={ghost} style={{width: G.width, height: G.height}} />
          </motion.View>
          {/* The light is clipped to the plate's rectangle; the corner mask on top repaints the
              rounded corners in the background colour, so it never shows outside the plate. */}
          <View className="overflow-hidden" style={box(0, 0, P.size, P.size)}>
            <motion.View className="bg-gradient-to-r from-transparent via-white/35 to-transparent"
              style={box(0, -40, BAND, P.size + 80)}
              initial={{x: -BAND / PX - 30, rotate: 16}} animate={{x: (P.size + BAND) / PX + 10, rotate: 16}}
              transition={sweep} />
          </View>
          <Image source={corners} style={box(0, 0, P.size, P.size)} />
        </View>
        <motion.View className="mt-[26px]" initial={{opacity: 0, y: 8}} animate={{opacity: 1, y: 0}} transition={word}>
          <Wordmark big />
        </motion.View>
      </motion.View>
      <motion.View className="absolute bottom-[36px] left-0 right-0 items-center"
        initial={{opacity: 0}} animate={{opacity: 0.7}} transition={{duration: 0.4, delay: 0.9}}>
        <Text className="font-semi text-[12px] text-muted tracking-[3px]">THEGHOSTONLINE</Text>
      </motion.View>
    </motion.View>
  );
}
