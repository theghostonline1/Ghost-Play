// Sends links to Ghost Play's companion server on the PS5 (http://<console>:7961/api/open).
const MENUS = [
  {id: 'link', title: 'Play link on Ghost Play', contexts: ['link']},
  {id: 'video', title: 'Play video on Ghost Play', contexts: ['video', 'audio']},
  {id: 'page', title: 'Play this page on Ghost Play', contexts: ['page']},
];

chrome.runtime.onInstalled.addListener(() => {
  for (const m of MENUS) chrome.contextMenus.create(m);
  chrome.storage.local.get(['address', 'token'], s => { if (!s.address || !s.token) chrome.runtime.openOptionsPage(); });
});

function notify(message) {
  chrome.notifications.create({type: 'basic', iconUrl: 'icon128.png', title: 'Ghost Play', message});
}

async function send(url) {
  const {address, token} = await chrome.storage.local.get(['address', 'token']);
  if (!address || !token) { chrome.runtime.openOptionsPage(); return; }
  try {
    const r = await fetch(`http://${address}/api/open`, {method: 'POST', headers: {'X-Ghost-Token': token, 'Content-Type': 'application/json'},
      body: JSON.stringify({url})});
    if (r.status === 401) { notify('Pair again in the extension options'); chrome.runtime.openOptionsPage(); return; }
    notify(r.ok ? 'Sent to Ghost Play' : `Ghost Play answered ${r.status}`);
  } catch (e) {
    notify('Ghost Play is not reachable. Is it open on the PS5?');
  }
}

chrome.contextMenus.onClicked.addListener((info, tab) => {
  send(info.menuItemId === 'link' ? info.linkUrl : info.menuItemId === 'video' ? info.srcUrl : tab.url);
});
chrome.action.onClicked.addListener(tab => send(tab.url));
