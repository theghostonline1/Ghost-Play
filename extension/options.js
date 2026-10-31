const $ = id => document.getElementById(id);
chrome.storage.local.get(['address'], s => { if (s.address) $('address').value = s.address; });
$('pair').onclick = async () => {
  const address = $('address').value.trim().replace(/^https?:\/\//, '').replace(/\/$/, '');
  try {
    const r = await fetch(`http://${address}/api/pair`, {method: 'POST', body: JSON.stringify({pin: $('pin').value.trim()})});
    const j = await r.json();
    if (!j.token) { $('msg').textContent = 'That code is not right.'; return; }
    await chrome.storage.local.set({address, token: j.token});
    $('msg').textContent = 'Paired. Right-click a link or video to play it on the PS5.';
  } catch (e) { $('msg').textContent = 'Ghost Play is not reachable at that address.'; }
};
