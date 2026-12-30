# Ghost Play

[![Buy Me a Coffee](https://img.shields.io/badge/Buy_Me_a_Coffee-Support_this_project-8466FF?style=for-the-badge&logo=buymeacoffee&logoColor=white)](https://buymeacoffee.com/theghostonline) [![Ko-fi](https://img.shields.io/badge/Ko--fi-8466FF?style=for-the-badge&logo=kofi&logoColor=white)](https://ko-fi.com/theghostonline) [![Discord](https://img.shields.io/badge/Discord-%23ghost--play-8466FF?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/rN3tCeffvj)

A media player for a jailbroken PS5. Your files, shares, media servers, IPTV and
torrents in one app, with 4K HDR decoded on the console's own video hardware.

## What works

**Playing**
- 4K HDR10 and 5.1 on the PS5's video decoder (HEVC, H.264), and a software
  decoder for the rest
- Speed from 0.25x to 4x, audio delay, volume boost, night mode and a 10-band EQ
- AC-3, E-AC-3 and DTS passthrough to your receiver (TrueHD is experimental)
- Deinterlacing, zoom, aspect, FSR or Anime4K upscaling, and the TV's refresh
  rate matched to the video
- Subtitles you can restyle, two at once, an SDH filter and forced-only. Files
  beside the video are picked up by name, and you can search online while it plays
- Skip intro and recap, and Up Next when the credits start
- A-B loop, frame step, bookmarks, previews on the seek bar and a sleep timer

**Your media**
- USB drives, M.2 and internal storage, scanned into a library with posters
- SMB, NFS, SFTP, FTP, FTPS, WebDAV and DLNA
- Jellyfin, Emby and Plex, with resume and watched status kept in sync
- Playlists (M3U, PLS, XSPF) and music with cover art, a queue, shuffle and repeat
- DVD and Blu-ray folders and ISOs, played by title (experimental, no disc
  menus yet). Blu-ray needs your own `KEYDB.cfg`, no keys come with it
- Discs in the PS5's drive or a USB drive: play them and back them up to an
  ISO or `.m2ts` (experimental, see [Disc backups](#disc-backups))

**Online**
- Stremio addons
- Real-Debrid, AllDebrid, Premiumize, TorBox and Debrid-Link
- A built-in torrent engine: magnets and .torrent files play while they download
- IPTV from M3U, Xtream and Stalker, with a TV guide and catch-up
- RSS and Atom feeds

**From your phone or PC**
- Scan the QR code in Settings > Remote for a remote, a keyboard, sending links
  and magnets, and uploading subtitles
- Cast to it from any DLNA app
- A Send to Ghost Play browser extension (`extension/`)

## Requirements

A jailbroken PS5 on 5.50 to 14.42 with an ELF loader on port 9021. Ghost Play's
helper starts on all of those. Tested on 13.60 with Relapse, kstuff, ShadowMount+
and etaHEN. Other firmware isn't tested yet.

## Install

1. Download `Ghost-Play-PPSA99461.zip` from the
   [latest release](https://github.com/theghostonline1/Ghost-Play/releases/latest).
2. Unzip it and copy the `PPSA99461` folder to `/data/homebrew/` on the
   console. ShadowMount+ installs it as a "Ghost Play" tile.
3. Have your ELF loader listening on port 9021. Ghost Play starts its helper,
   `ghostplay-helper.elf`, through it. The helper lets Ghost Play see `/data`
   and USB drives, and only does anything when Ghost Play asks.
4. Start Ghost Play. Your drives are on the Sources tab, and that's where you
   add shares, servers, addons and IPTV too.

For Blu-ray, put your own `KEYDB.cfg` in `/data/ghostplay/aacs/`.

## Using it

| | |
|---|---|
| Cross | open / select |
| Circle | back |
| L1 / R1 | switch tabs |
| Triangle | search (subtitles while playing) |
| Square or Options | more for the focused item (audio while playing) |
| R1 while paused | next frame |

## Disc backups

Experimental. So far it's been tested on the console with a PS5 game disc and with
encrypted test images, not with a retail movie disc. Whether the PS5's drive hands over
a 4K disc's protected video hasn't been tried yet. If it won't, the backup stops and
tells you. Let me know how it goes with yours.

Open Sources > Disc drive, then Back up:

- **Whole disc (.iso)** is an exact copy, still encrypted. You don't need keys to make
  it, and it plays in Ghost Play with your `KEYDB.cfg`.
- **Main feature or another title (.m2ts)** is decrypted with your `KEYDB.cfg`, with every
  audio and subtitle track. You can do this from an ISO later too.

Backups go in a `Discs` folder on a USB drive or internal storage. Use exFAT, FAT32 can't
hold files over 4 GB. The drive reads at 20 to 40 MB/s, so a 66 GB disc takes about 40
minutes. If a backup gets cut short, back up the same disc to the same place and it
carries on.

## Something not working?

Open Settings > About > Send a report. When a video won't play, the page that says so has
a button for it too.

1. Pick what went wrong, and add a note if you like.
2. Look at what goes along: Ghost Play's log, the log from before, the record of the last
   crash, the helper's log, and a list of your changed settings and how many sources of each
   kind you have. You can switch off everything but the first.
3. Send it. You get a number. Post it in [#ghost-play](https://discord.gg/rN3tCeffvj) so I
   know which report is yours.

Only I can read it. Addresses, logins, keys, links and the names of your files are taken out
before it's sent, and nothing is sent until you press the button. If Ghost Play crashed, start
it again and send the report then, the crash is still in the log.

If Ghost Play doesn't start at all, tell me in #ghost-play which firmware you're on.

## Browser extension

In Chrome or Edge, open `chrome://extensions`, turn on Developer mode and load
the `extension` folder. In its options, type the address and code from Settings >
Remote on the PS5. Then right-click any link, video or page to play it on the PS5.

## Building

It builds on a Mac (Apple silicon) against the
[PS5 payload SDK](https://github.com/ps5-payload-dev/sdk) sysroot. The interface
runs on [PS5 React](https://github.com/half144/ps5-react), which
`scripts/get-ps5-react.sh` fetches and patches.

    scripts/get-ps5-react.sh
    cd engine
    export PS5_PAYLOAD_SDK=~/ps5sdk/opt/ps5-payload-sdk
    scripts/build-disc-libs.sh && scripts/build-avformat.sh && scripts/build-avfilter.sh
    scripts/build-native-mac.sh

The three library scripts only need running once. You get
`engine/build-mac/app/PPSA99461/`, and `app/tools/package_app.py <version>` zips it.

The helper only starts on firmware its payload SDK knows. Anywhere else it ends before
`main()` without a word. It needs an SDK that has 14.42, which release v0.50 hasn't (the
SDK's master branch has). If the one with FFmpeg is older, name a newer one for the helper:

    export GP_HELPER_SDK=/path/to/newer/ps5-payload-sdk

The build stops when that SDK or the finished helper lacks a firmware from 5.50 to 14.42
(`engine/tools/payload_firmware.py`). `engine/tools/tests/run.sh` checks the same, and that
the log and a crash's last line reach the file.

`node --import ./app/tools/jstest/register.mjs app/tools/jstest/report.test.mjs` checks that
nothing private is in a report. The version is in `app/ghost-play/src/version.js`,
`app/ghost-play/app.json` and `engine/ui/gp_version.h`, and that test stops when they differ.

Trakt and SIMKL only talk to registered apps, so they stay hidden until you put
your own client ids in `app/ghost-play/src/data/keys.js`.

## Support

If Ghost Play is how you watch on your PS5 now, you can buy me a coffee.

<a href="https://buymeacoffee.com/theghostonline"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-violet.png" alt="Buy Me a Coffee" height="50"></a> <a href="https://ko-fi.com/theghostonline"><img src="https://raw.githubusercontent.com/theghostonline1/.github/main/assets/kofi-button.png" alt="Support on Ko-fi" height="50"></a>

Can't donate? A star or a report from the app (Settings > About) helps too.
Every release gets posted on Discord, and it's the quickest place to get help: [#ghost-play](https://discord.gg/rN3tCeffvj).

## Credits

The interface runs on PS5 React, created by half144 and PS5 React contributors
(https://github.com/half144/ps5-react).

Third-party components and their licences are in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## License

GPL-3.0-or-later, see [LICENSE](LICENSE).

## Disclaimer

Homebrew. Not affiliated with or endorsed by Sony. It plays your own files and
the sources you point it at, and includes no content or keys.
