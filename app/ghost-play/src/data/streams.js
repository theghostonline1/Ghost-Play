// Stream labels from Stremio addons, cleaned for display: addons pad them with invisible
// characters and style them with small capitals and math letters. The addon client (P5) runs
// every label through here.

// Invisible joiners and selectors addons pad their labels with.
const INVISIBLE = /[\u200B-\u200F\u2028-\u202F\u2060-\u2064\uFE0E\uFE0F\u00AD]/g;

// Addons style labels with small capitals and super/subscript letters and
// digits (ᴇɴ, ᴹᵇᵖˢ, ₂₁₆₀): read as the plain characters they stand for.
const STYLED = (() => {
  const map = {};
  const small = 'ᴀʙᴄᴅᴇꜰɢʜɪᴊᴋʟᴍɴᴏᴘǫʀꜱᴛᴜᴠᴡxʏᴢ';
  [...small].forEach((ch, i) => { map[ch] = String.fromCharCode(65 + i); });
  const supUpper = {ᴬ: 'A', ᴮ: 'B', ᴰ: 'D', ᴱ: 'E', ᴳ: 'G', ᴴ: 'H', ᴵ: 'I', ᴶ: 'J', ᴷ: 'K', ᴸ: 'L', ᴹ: 'M', ᴺ: 'N', ᴼ: 'O', ᴾ: 'P', ᴿ: 'R', ᵀ: 'T', ᵁ: 'U', ⱽ: 'V', ᵂ: 'W'};
  const supLower = {ᵃ: 'a', ᵇ: 'b', ᶜ: 'c', ᵈ: 'd', ᵉ: 'e', ᶠ: 'f', ᵍ: 'g', ʰ: 'h', ⁱ: 'i', ʲ: 'j', ᵏ: 'k', ˡ: 'l', ᵐ: 'm', ⁿ: 'n', ᵒ: 'o', ᵖ: 'p', ʳ: 'r', ˢ: 's', ᵗ: 't', ᵘ: 'u', ᵛ: 'v', ʷ: 'w', ˣ: 'x', ʸ: 'y', ᶻ: 'z'};
  Object.assign(map, supUpper, supLower);
  '⁰¹²³⁴⁵⁶⁷⁸⁹'.split('').forEach((ch, i) => { map[ch] = String(i); });
  '₀₁₂₃₄₅₆₇₈₉'.split('').forEach((ch, i) => { map[ch] = String(i); });
  // Symbols no packaged font draws, as the nearest ones that do.
  Object.assign(map, {'\u2329': '\u2039', '\u232A': '\u203A', '\u266C': '\u{1F3B5}', '\u266B': '\u{1F3B5}', '\u266A': '\u{1F3B5}', '\u266F': '#', '\u26C9': '\u{1F3F7}'});
  return map;
})();
const STYLED_RE = new RegExp(`(?:${Object.keys(STYLED).map(k => k.replace(/[\\^$.*+?()[\]{}|-]/g, '\\$&')).join('|')})`, 'gu');

// Mathematical alphanumerics (𝐁𝐨𝐥𝐝, 𝕯𝖔𝖚𝖇𝖑𝖊, 𝟒𝐊) as the plain letters and digits they style: each
// alphabet is 52 letters (A-Z, a-z) from U+1D400; the digit sets are 10 each from U+1D7CE.
function plainMath(text) {
  return text.replace(/[\u{1D400}-\u{1D7FF}]/gu, ch => {
    const cp = ch.codePointAt(0);
    if (cp >= 0x1D7CE) return String((cp - 0x1D7CE) % 10);
    if (cp > 0x1D6A3) return ch;
    const i = (cp - 0x1D400) % 52;
    return String.fromCharCode(i < 26 ? 65 + i : 97 + i - 26);
  });
}

export function cleanLabel(text) {
  if (!text) return '';
  return plainMath(String(text))
    .replace(INVISIBLE, '')
    .replace(STYLED_RE, ch => STYLED[ch])
    .replace(/\u00A0/g, ' ')
    .split('\n')
    .map(line => line.replace(/[ \t]{2,}/g, ' ').trim())
    .filter(Boolean)
    .join('\n');
}

// The request headers an addon asked the player to send (Stremio proxyHeaders).
export function streamHeaders(stream) {
  const request = stream?.behaviorHints?.proxyHeaders?.request;
  return request && typeof request === 'object' ? {...request} : {};
}
