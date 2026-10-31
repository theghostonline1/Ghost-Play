import * as S from '../../ghost-play/src/data/servers.js';
const server = S.servers().find(s => s.kind === 'jellyfin');
const id = (await (await fetch(`${server.url}/Users/${server.userId}/Items?searchTerm=Llamigos&Recursive=true`, {headers: {Authorization: `MediaBrowser Token="${server.token}"`}})).json()).Items[0].Id;
for (const q of [`ApiKey=${server.token}`, `api_key=${server.token}`]) {
  const u = `${server.url}/Videos/${id}/master.m3u8?${q}&MediaSourceId=${id}&VideoCodec=h264&AudioCodec=aac&PlaySessionId=x1&DeviceId=d1`;
  const r = await fetch(u); console.log(q.split('=')[0], r.status, (await r.text()).slice(0, 60).replace(/\n/g, ' '));
}
const pb = await fetch(`${server.url}/Items/${id}/PlaybackInfo?UserId=${server.userId}`, {method: 'POST', headers: {Authorization: `MediaBrowser Token="${server.token}"`, 'Content-Type': 'application/json'}, body: JSON.stringify({DeviceProfile: {MaxStreamingBitrate: 8000000, TranscodingProfiles: [{Container: 'ts', Type: 'Video', VideoCodec: 'h264', AudioCodec: 'aac', Protocol: 'hls'}]}, EnableDirectPlay: false, EnableDirectStream: false})});
const info = await pb.json(); console.log('PlaybackInfo', pb.status, info.MediaSources?.[0]?.TranscodingUrl?.slice(0, 120), info.ErrorCode);
