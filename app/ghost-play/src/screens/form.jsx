// Adding a source that needs an address and maybe a password: one row per field (Cross types it
// with the keyboard), then Connect, which checks the source answers before it is saved.
import {useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {Button, COLOR, Icon, Spinner, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {askText} from './keyboard.jsx';
import {appEvents, toast} from '../app/events.js';
import * as Src from '../data/sources.js';
import * as Servers from '../data/servers.js';
import * as Debrid from '../data/debrid.js';
import {install} from '../data/addons.js';
import {addFeed} from '../data/feeds.js';

const share = kind => ({
  title: Src.SHARE_KINDS[kind].name, icon: Src.SHARE_KINDS[kind].icon,
  fields: [
    {key: 'host', label: 'Server', kind: 'url', placeholder: kind === 'nfs' ? '192.168.0.10' : 'nas.local or 192.168.0.10'},
    {key: 'path', label: kind === 'smb' ? 'Share and folder' : kind === 'nfs' ? 'Export' : 'Folder', placeholder: kind === 'smb' ? 'Media/Films' : kind === 'nfs' ? '/volume1/media' : '/', optional: kind !== 'nfs'},
    ...(kind === 'nfs' ? [] : [{key: 'user', label: 'User name', optional: true}, {key: 'pass', label: 'Password', kind: 'password', optional: true}]),
    {key: 'name', label: 'Name it', optional: true},
  ],
  submit: async v => { await Src.addShare({kind, host: v.host, path: (v.path || '').replace(/^\/+/, kind === 'nfs' ? '/' : ''), user: v.user, pass: v.pass, name: v.name}); },
});

export const FORMS = {
  smb: share('smb'), nfs: share('nfs'), sftp: share('sftp'), ftp: share('ftp'), ftps: share('ftps'), webdav: share('webdav'),
  jellyfin: {title: 'Jellyfin', icon: 'server', fields: [
    {key: 'url', label: 'Server address', kind: 'url', placeholder: 'http://192.168.0.10:8096'},
    {key: 'user', label: 'User name', optional: true}, {key: 'pass', label: 'Password', kind: 'password', optional: true}],
    submit: async (v, nav) => {
      if (!v.user) { nav.replace('signin', {service: 'jellyfin', extra: {url: v.url}}); return 'later'; }
      await Servers.passwordSignIn('jellyfin', v.url, v.user, v.pass || '');
    }},
  emby: {title: 'Emby', icon: 'server', fields: [
    {key: 'url', label: 'Server address', kind: 'url', placeholder: 'http://192.168.0.10:8096'},
    {key: 'user', label: 'User name'}, {key: 'pass', label: 'Password', kind: 'password', optional: true}],
    submit: async v => { await Servers.passwordSignIn('emby', v.url, v.user, v.pass || ''); }},
  m3u: {title: 'IPTV playlist', icon: 'tv', fields: [
    {key: 'url', label: 'Playlist address', kind: 'url', placeholder: 'https://example.com/list.m3u'},
    {key: 'epg', label: 'Guide (XMLTV) address', kind: 'url', optional: true}, {key: 'name', label: 'Name it', optional: true}],
    submit: async v => { await Src.addPlaylist({kind: 'm3u', url: v.url, epg: v.epg, name: v.name}); }},
  xtream: {title: 'Xtream account', icon: 'tv', fields: [
    {key: 'url', label: 'Server address', kind: 'url', placeholder: 'http://provider.example:8080'},
    {key: 'user', label: 'User name'}, {key: 'pass', label: 'Password', kind: 'password'}, {key: 'name', label: 'Name it', optional: true}],
    submit: async v => { await Src.addPlaylist({kind: 'xtream', url: v.url, user: v.user, pass: v.pass, name: v.name}); }},
  stalker: {title: 'MAG portal', icon: 'tv', fields: [
    {key: 'url', label: 'Portal address', kind: 'url', placeholder: 'http://portal.example/c/'},
    {key: 'mac', label: 'MAC address', placeholder: '00:1A:79:00:00:00'}, {key: 'name', label: 'Name it', optional: true}],
    submit: async v => { await Src.addPlaylist({kind: 'stalker', url: v.url, mac: v.mac.toUpperCase(), name: v.name}); }},
  addon: {title: 'Stremio addon', icon: 'addon', fields: [{key: 'url', label: 'Addon address', kind: 'url', placeholder: 'https://…/manifest.json'}],
    submit: async v => { const a = await install(v.url); toast(`${a.manifest.name} installed`); return 'done'; }},
  rss: {title: 'RSS feed', icon: 'rss', fields: [{key: 'url', label: 'Feed address', kind: 'url'}],
    submit: async v => { await addFeed(v.url); }},
  premiumize: {title: 'Premiumize', icon: 'cloud', fields: [{key: 'key', label: `API key (${Debrid.DEBRID.premiumize.keyUrl})`, kind: 'password'}],
    submit: async v => { await Debrid.signInWithKey('premiumize', v.key); }},
  torbox: {title: 'TorBox', icon: 'cloud', fields: [{key: 'key', label: `API key (${Debrid.DEBRID.torbox.keyUrl})`, kind: 'password'}],
    submit: async v => { await Debrid.signInWithKey('torbox', v.key); }},
  debridlink: {title: 'Debrid-Link', icon: 'cloud', fields: [{key: 'key', label: `API key (${Debrid.DEBRID.debridlink.keyUrl})`, kind: 'password'}],
    submit: async v => { await Debrid.signInWithKey('debridlink', v.key); }},
  magnet: {title: 'Torrent', icon: 'magnet', fields: [{key: 'link', label: 'Magnet link or .torrent address', kind: 'url', placeholder: 'magnet:?xt=urn:btih:…'}],
    submit: async v => { const t = await Src.addTorrent(v.link); toast(`${t.name} added`); return 'torrents'; }},
};

function Field({field, value, onPress, autoFocus}) {
  const shown = !value ? (field.optional ? 'Optional' : 'Required') : field.kind === 'password' ? '•'.repeat(Math.min(12, value.length)) : value;
  return (
    <View onPress={onPress} autoFocus={autoFocus}
      className="flex-row items-center h-[60px] px-[20px] gap-[16px] rounded-2xl bg-panel border-2 border-line focused:border-accent-hi focused:bg-raised"
      style={{width: px(760)}}>
      <Text className="w-[260px] font-semi text-[16px] text-soft">{field.label}</Text>
      <Text numberOfLines={1} className={value ? 'flex-1 font-semi text-[16px] text-snow' : 'flex-1 font-mid text-[16px] text-muted'}>{shown}</Text>
      <Icon name="chevron" size={16} color={COLOR.muted} />
    </View>
  );
}

export function FormScreen({params, hide, covered}) {
  const nav = useNav();
  const form = FORMS[params.kind];
  const [values, setValues] = useState(params.values || {});
  const [busy, setBusy] = useState(false);
  const edit = async field => {
    const text = await askText(nav, {title: field.label, value: values[field.key] || '', kind: field.kind || 'text', placeholder: field.placeholder || ''});
    if (text != null) setValues(v => ({...v, [field.key]: text}));
  };
  const missing = form.fields.find(f => !f.optional && !values[f.key]);
  const connect = async () => {
    if (missing) { toast(`${missing.label} is needed`); return; }
    setBusy(true);
    try {
      const outcome = await form.submit(values, nav);
      if (outcome === 'later') return;
      appEvents.emit('sources');
      if (outcome === 'torrents') {
        nav.replace('browse', {source: {id: 'torrents', provider: 'torrents', name: 'Torrents', icon: 'magnet'}});
        return;
      }
      if (outcome !== 'done') toast(`${values.name || form.title} added`);
      nav.pop();
    } catch (e) {
      toast(e?.message || String(e), {error: true});
    } finally {
      setBusy(false);
    }
  };
  return (
    <FocusScope autoFocus restoreFocus focusKey={`form-${params.kind}`} inert={covered} onBack={() => nav.pop()}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink items-center'}>
        <View className="gap-[14px]" style={{marginTop: px(80)}}>
          <View className="flex-row items-center gap-[14px] mb-[10px]">
            <Icon name={form.icon} size={30} color={COLOR.accent} />
            <Text className="font-heavy text-[28px] text-snow">{form.title}</Text>
          </View>
          {form.fields.map((field, i) => <Field key={field.key} field={field} value={values[field.key]} autoFocus={i === 0} onPress={() => edit(field)} />)}
          <View className="flex-row items-center gap-[16px] mt-[10px]">
            <Button icon="check" label="Connect" primary onPress={connect} />
            {busy ? <Spinner size={24} /> : null}
          </View>
        </View>
      </View>
    </FocusScope>
  );
}
