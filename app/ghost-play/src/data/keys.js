// Client ids of the services that only talk to registered apps. Each is registered by whoever
// builds Ghost Play (trakt.tv/oauth/applications, simkl.com/settings/developer); a service whose id
// is empty is left out of the interface rather than shown broken.
export const KEYS = {
  traktId: '',
  traktSecret: '',
  simklId: '',
};
// Real-Debrid's published client id for open-source apps (device flow without a secret of our own).
export const REAL_DEBRID_OPEN_SOURCE_ID = 'X245A4XAIBGVM';
// AllDebrid identifies apps by an agent name, no registration.
export const ALLDEBRID_AGENT = 'GhostPlay';
// Plex identifies a device by any stable id the app makes up.
export const PLEX_PRODUCT = 'Ghost Play';
