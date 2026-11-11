// Artwork at the size it is drawn. Addons hand out TMDB's `original` files
// (often 4K and several MB); decoding those on the console costs far more
// than the screen can show, so TMDB URLs are rewritten to a sized variant.
const TMDB = /^(https?:\/\/image\.tmdb\.org\/t\/p\/)([^/]+)(\/.+)$/;
const SIZES = {poster: 'w342', backdrop: 'w1280', logo: 'w500', still: 'w500', cast: 'w185'};

// images.metahub.space answers some posters with WebP, which the interface
// can't decode; live.metahub.space has the same paths as JPEG.
const METAHUB = /^https?:\/\/images\.metahub\.space\//;

export function art(url, kind) {
  if (!url) return '';
  const match = TMDB.exec(url);
  return match ? `${match[1]}${SIZES[kind] || 'w500'}${match[3]}` : url.replace(METAHUB, 'https://live.metahub.space/');
}
