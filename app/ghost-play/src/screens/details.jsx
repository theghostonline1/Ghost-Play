// A title's page: the poster beside what it is (facts, the file's formats, the story), one action
// that plays it from the preferred copy (resuming where it was left), Copies for choosing another,
// then a series' seasons and episodes, and the cast.
import {memo, useCallback, useEffect, useMemo, useState} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {Ambient, Art, Button, COLOR, Icon, PosterCard, ProgressBar, SectionTitle, Segmented, Spinner, Tag, px, qualityTags} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {episodeProgress, isInProgress, isWatched, loadAll, loadMeta, cachedMeta, loadTitleState, nextEpisode, setWatched,
  toggleLibrary} from '../data/engine.js';
import {appEvents, failed, toast} from '../app/events.js';
import {quickPlay} from '../app/player.jsx';
import {episodeCode, remainingLabel, runtimeLabel} from '../format.js';
import {Hints} from '../../ui.jsx';

const LEFT = 56, TOP = 60, POSTER_W = 232, POSTER_H = 348, GUTTER = 44;
const INFO_X = LEFT + POSTER_W + GUTTER, INFO_W = 1280 - INFO_X - 56;
const isSeries = type => ['series', 'tv', 'anime'].includes(String(type || '').toLowerCase());

const EpisodeRow = memo(function EpisodeRow({video, progress, watched, onPress, autoFocus}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} autoFocus={autoFocus} focusKey={`ep-${video.id}`}
      onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[84px] px-[20px] gap-[20px] rounded-2xl bg-panel/75 border-2 border-line focused:border-accent-hi focused:bg-raised"
      style={{width: px(1280 - 2 * LEFT)}}>
      <Text className={focused ? 'w-[40px] font-heavy text-[24px] text-accent-hi' : 'w-[40px] font-heavy text-[24px] text-muted'}>{String(video.episode)}</Text>
      <View className="flex-1 gap-[4px]">
        <Text numberOfLines={1} className="font-semi text-[16px] text-snow">{video.title}</Text>
        {video.overview ? <Text numberOfLines={1} className="font-inter text-[13px] text-soft">{video.overview}</Text> : null}
      </View>
      {progress?.fraction > 0 ? <View className="w-[140px]"><ProgressBar fraction={progress.fraction} /></View> : null}
      {video.runtime ? <Text className="w-[60px] text-right font-mid text-[14px] text-muted">{runtimeLabel(Math.max(1, Math.round(video.runtime / 60)))}</Text> : null}
      <View className="w-[24px] items-center">
        {watched ? <Icon name="check" size={20} color={COLOR.accent} /> : null}
      </View>
    </View>
  );
});

function CastChip({person}) {
  return (
    <View focusable className="h-[52px] px-[16px] justify-center rounded-2xl bg-panel/75 border-2 border-line focused:border-accent-hi">
      <Text numberOfLines={1} className="font-semi text-[14px] text-snow">{person.name}</Text>
      {person.character ? <Text numberOfLines={1} className="font-mid text-[12px] text-muted">{person.character}</Text> : null}
    </View>
  );
}

export function DetailsScreen({params, hide, covered}) {
  const nav = useNav();
  const [meta, setMeta] = useState(() => cachedMeta(params.type, params.id));
  const [error, setError] = useState('');
  const [state, setState] = useState(null);
  const [season, setSeason] = useState(null);
  const [progress, setProgress] = useState(new Map());
  const [more, setMore] = useState([]);
  const series = isSeries(params.type);

  const loadState = useCallback(async current => {
    if (!current) return;
    setState(await loadTitleState(current).catch(() => null));
    if (isSeries(current.type)) setProgress(episodeProgress(current));
  }, []);

  useEffect(() => {
    let live = true;
    loadMeta(params.type, params.id).then(full => { if (live) { setMeta(full); loadState(full); } })
      .catch(e => { if (live) setError(failed('details', e)); });
    return () => { live = false; };
  }, [params.type, params.id, loadState]);
  useEffect(() => appEvents.on('progress', () => loadState(meta)), [meta, loadState]);
  // More like this: the library's other titles, those sharing the most genres first.
  useEffect(() => {
    if (!meta) return;
    const genres = new Set(meta.genres || []);
    loadAll().then(all => setMore(all.filter(item => item.id !== meta.id)
      .map(item => ({item, score: (cachedMeta(item.type, item.id)?.genres || []).filter(g => genres.has(g)).length}))
      .sort((a, b) => b.score - a.score).slice(0, 12).map(entry => entry.item))).catch(() => {});
  }, [meta]);

  const upNext = useMemo(() => (meta && series ? nextEpisode(meta, state) : null), [meta, series, state]);
  useEffect(() => {
    if (!meta || !series || season != null) return;
    setSeason(upNext?.season ?? meta.seasons[0] ?? null);
  }, [meta, series, season, upNext]);

  const play = useCallback(() => { if (meta) quickPlay(nav, meta, series ? upNext : null); }, [meta, nav, series, upNext]);
  const copies = useCallback(() => {
    if (!meta) return;
    const video = series ? upNext : null;
    nav.push('streams', {type: meta.type, id: meta.id, name: meta.name, videoId: video ? video.id : meta.id,
      season: video?.season ?? null, episode: video?.episode ?? null, episodeTitle: video?.title || ''});
  }, [meta, nav, series, upNext]);
  const library = useCallback(async () => {
    const saved = await toggleLibrary(meta);
    setState(current => ({...(current || {}), saved}));
    appEvents.emit('library');
    toast(saved ? 'Saved' : 'Removed from Saved');
  }, [meta]);
  const watched = useCallback(async () => {
    await setWatched(meta.id, !state?.watchedKeys?.has('title'));
    appEvents.emit('progress');
    loadState(meta);
  }, [meta, state, loadState]);

  const playLabel = (() => {
    if (series && upNext) {
      const inProgress = progress.get(upNext.id)?.fraction > 0;
      return `${inProgress ? 'Resume' : 'Play'} ${episodeCode(upNext.season, upNext.episode)}`;
    }
    const resume = state?.resume;
    return isInProgress(resume) ? `Resume  ·  ${remainingLabel(resume.positionMs, resume.durationMs)}` : 'Play';
  })();

  const episodes = meta && series && season != null ? meta.videos.filter(video => video.season === season) : [];
  const q = meta?.q;
  const facts = meta ? [meta.year, runtimeLabel(meta.runtime), ...(meta.genres || []).slice(0, 3)].filter(Boolean).join('  ·  ') : '';

  return (
    <FocusScope autoFocus restoreFocus focusKey={`details-${params.id}`} inert={covered} onBack={() => nav.pop()}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <Ambient uri={meta?.background} tone={meta?.tone} />
        {!meta ? (
          <View className="absolute inset-0 items-center justify-center gap-[14px]">
            {error ? <Text className="font-heavy text-[22px] text-snow">{error}</Text> : <Spinner />}
          </View>
        ) : (
          <ScrollView revealAlign="start" revealMargin={24} className="absolute inset-0">
            <View scrollAnchor className="w-screen h-[440px]">
              <View className="absolute rounded-3xl bg-raised"
                style={{left: px(LEFT), top: px(TOP), width: px(POSTER_W), height: px(POSTER_H)}}>
                <Art uri={meta.poster} tone={meta.tone} kind="poster" style={{borderRadius: px(24)}} />
                <View className="absolute top-[10px] left-[10px] flex-row gap-[4px]">
                  {qualityTags(q).map(tag => <Tag key={tag}>{tag}</Tag>)}
                </View>
              </View>
              <View className="absolute gap-[14px]" style={{left: px(INFO_X), top: px(TOP + 6), width: px(INFO_W)}}>
                <Text numberOfLines={2} className="font-heavy text-[44px] leading-[50px] text-snow tracking-[-0.5px]">{meta.name}</Text>
                {facts ? <Text className="font-mid text-[15px] text-soft">{facts}</Text> : null}
                {q ? (
                  <View className="flex-row gap-[6px]">
                    {[q.res === '2160p' ? '2160p · 4K' : q.res, q.res || q.video ? q.hdr || 'SDR' : q.hdr, q.video, q.audio].filter(Boolean).map(tag => (
                      <View key={tag} className="h-[28px] px-[10px] justify-center rounded-lg bg-panel/75 border border-line">
                        <Text className="font-semi text-[13px] text-snow">{tag}</Text>
                      </View>
                    ))}
                  </View>
                ) : null}
                {meta.description ? <Text numberOfLines={3} className="font-inter text-[16px] leading-[24px] text-snow/90 w-[760px]">{meta.description}</Text> : null}
                {meta.director ? <Text className="font-mid text-[14px] text-muted">{`Directed by ${meta.director}`}</Text> : null}
              </View>
              <View className="absolute flex-row items-center gap-[12px]" style={{left: px(INFO_X), top: px(TOP + POSTER_H - 56)}}>
                <Button primary label={playLabel} onPress={play} autoFocus focusKey="details-play" />
                <Button icon="layers" label="Copies" onPress={copies} focusKey="details-copies" />
                <Button icon={state?.saved ? 'check' : 'star'} label={state?.saved ? 'Saved' : 'Save'} onPress={library} />
                {!series ? <Button icon={state?.watchedKeys?.has('title') ? 'eye' : 'eyeOff'}
                  label={state?.watchedKeys?.has('title') ? 'Watched' : 'Unwatched'} onPress={watched} /> : null}
              </View>
            </View>
            {series && meta.seasons.length ? (
              <View scrollAnchor className="w-screen gap-[14px] pb-[26px]" style={{paddingLeft: px(LEFT)}}>
                <View className="flex-row items-center gap-[20px]">
                  <SectionTitle title="Episodes" count={episodes.length} />
                  {meta.seasons.length > 1 ? (
                    <Segmented options={meta.seasons.map(n => ({value: n, label: n ? `Season ${n}` : 'Specials'}))} value={season}
                      onPick={setSeason} pickOnFocus keyPrefix="season" width={104} />
                  ) : null}
                </View>
                {episodes.map(video => (
                  <EpisodeRow key={video.id} video={video} progress={progress.get(video.id)}
                    watched={state?.watchedKeys?.has(`${video.season}:${video.episode}`)} onPress={() => quickPlay(nav, meta, video)} />
                ))}
              </View>
            ) : null}
            {meta.cast?.length ? (
              <View scrollAnchor className="w-screen gap-[12px] pb-[26px]" style={{paddingLeft: px(LEFT)}}>
                <SectionTitle title="Cast" />
                <View className="flex-row flex-wrap gap-[10px]" style={{width: px(1280 - 2 * LEFT)}}>
                  {meta.cast.slice(0, 16).map((person, i) => <CastChip key={`${person.name}-${i}`} person={person} />)}
                </View>
              </View>
            ) : null}
            {more.length ? (
              <View scrollAnchor className="w-screen gap-[6px] pb-[26px]">
                <View style={{paddingLeft: px(LEFT)}}><SectionTitle title="More like this" /></View>
                <ScrollView horizontal revealAlign="start" revealMargin={10} className="flex-row"
                  style={{marginLeft: px(LEFT - 10), height: px(198 + 20), paddingLeft: px(10), paddingTop: px(10),
                    paddingRight: px(1280 - LEFT - 132), gap: px(16)}}>
                  {more.map(item => (
                    <PosterCard key={item.id} item={item} watched={isWatched(item.id)} focusKey={`more-${item.id}`}
                      onPress={() => nav.push('details', {type: item.type, id: item.id, name: item.name})} />
                  ))}
                </ScrollView>
              </View>
            ) : null}
            <View className="h-[200px]" />
          </ScrollView>
        )}
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Select'], ['circle', 'Back']]} />
        </View>
      </View>
    </FocusScope>
  );
}
