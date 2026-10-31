// The companion page the console serves at http://<console>:7961/ (gp_companion.cpp).
#pragma once

static const char kCompanionPage[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Ghost Play</title>
<style>
:root{--ink:#100f19;--panel:#1c1a2b;--raised:#26233a;--line:#34304d;--snow:#f4f2fa;--soft:#d2cee6;--muted:#9f9bb8;--accent:#9f88ff;--deep:#5b3df0}
*{box-sizing:border-box}body{margin:0;background:var(--ink);color:var(--snow);font:16px/1.4 -apple-system,system-ui,Segoe UI,Roboto,sans-serif}
main{max-width:520px;margin:0 auto;padding:16px 16px 40px}
h1{font-size:22px;margin:4px 0 16px;display:flex;align-items:center;gap:10px}
h1 span{width:30px;height:30px;border-radius:9px;background:linear-gradient(135deg,#9f88ff,#5b3df0)}
section{background:var(--panel);border:1px solid var(--line);border-radius:18px;padding:14px;margin:0 0 14px}
h2{font-size:13px;font-weight:600;letter-spacing:.06em;text-transform:uppercase;color:var(--muted);margin:0 0 10px}
button,input{font:inherit;color:inherit}
button{background:var(--raised);border:1px solid var(--line);border-radius:12px;padding:12px;cursor:pointer;touch-action:manipulation}
button:active{background:var(--deep)}
.primary{background:var(--deep);border-color:var(--accent)}
input{width:100%;background:var(--ink);border:1px solid var(--line);border-radius:12px;padding:12px}
.row{display:flex;gap:8px}.row>*{flex:1}
.pad{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}
.pad button{height:64px;font-size:20px}
.now{display:flex;justify-content:space-between;gap:10px;color:var(--soft)}
#bar{height:6px;border-radius:3px;background:var(--line);margin-top:8px;overflow:hidden}#bar i{display:block;height:100%;background:var(--accent);width:0}
.hidden{display:none}.note{color:var(--muted);font-size:14px;margin:8px 0 0}
</style></head><body><main>
<h1><span></span>Ghost Play</h1>
<section id="pair" class="hidden"><h2>Pair</h2>
<p class="note">Enter the code shown on the TV in Settings › Remote.</p>
<div class="row" style="margin-top:10px"><input id="pin" inputmode="numeric" maxlength="4" placeholder="Code"><button class="primary" onclick="pair()">Pair</button></div>
<p id="pairmsg" class="note"></p></section>
<div id="app" class="hidden">
<section><h2>Now playing</h2><div class="now"><b id="title">Nothing</b><span id="time"></span></div><div id="bar"><i></i></div>
<div class="row" style="margin-top:12px"><button onclick="key('seekback')">−10 s</button><button class="primary" onclick="key('playpause')">Play / Pause</button><button onclick="key('seekfwd')">+30 s</button></div></section>
<section><h2>Remote</h2><div class="pad">
<button onclick="key('l1')">L1</button><button onclick="key('up')">▲</button><button onclick="key('r1')">R1</button>
<button onclick="key('left')">◀</button><button class="primary" onclick="key('confirm')">✕</button><button onclick="key('right')">▶</button>
<button onclick="key('back')">○</button><button onclick="key('down')">▼</button><button onclick="key('options')">☰</button>
<button onclick="key('square')">□</button><button onclick="key('triangle')">△</button><button onclick="key('stop')">Stop</button></div></section>
<section><h2>Type on the TV</h2><div class="row"><input id="text" placeholder="Text, an address, a password"><button class="primary" onclick="sendText()">Send</button></div>
<p class="note">Goes into the keyboard open on the TV.</p></section>
<section><h2>Play a link</h2><div class="row"><input id="link" placeholder="https://… or magnet:?xt=…"><button class="primary" onclick="sendLink()">Play</button></div></section>
<section><h2>Subtitles</h2><input id="sub" type="file" accept=".srt,.ass,.ssa,.vtt,.sub,.sup,.smi"><p id="submsg" class="note">Added to what is playing now.</p></section>
</div></main>
<script>
let token=localStorage.getItem('gp-token')||'';
const $=id=>document.getElementById(id);
async function api(path,body,type){const r=await fetch(path,{method:body===undefined?'GET':'POST',headers:{'X-Ghost-Token':token,'Content-Type':type||'application/json'},body:body===undefined?undefined:(type?body:JSON.stringify(body))});if(r.status===401){show(false);throw new Error('pair');}return r.json();}
function show(paired){$('pair').classList.toggle('hidden',paired);$('app').classList.toggle('hidden',!paired);}
async function pair(code){const r=await fetch('/api/pair',{method:'POST',body:JSON.stringify({pin:code||$('pin').value})});const j=await r.json();if(j.token){token=j.token;localStorage.setItem('gp-token',token);show(true);}else $('pairmsg').textContent='That code is not right';}
const key=action=>api('/api/key',{action}).catch(()=>{});
function sendText(){api('/api/text',{text:$('text').value}).then(()=>{$('text').value='';});}
function sendLink(){if($('link').value)api('/api/open',{url:$('link').value}).then(()=>{$('link').value='';});}
$('sub').onchange=async e=>{const f=e.target.files[0];if(!f)return;await api('/api/sub?name='+encodeURIComponent(f.name),await f.arrayBuffer(),'application/octet-stream');$('submsg').textContent=f.name+' sent';};
const clock=s=>{s=Math.max(0,Math.floor(s||0));const h=Math.floor(s/3600),m=Math.floor(s/60)%60,x=s%60;return(h?h+':'+String(m).padStart(2,'0'):m)+':'+String(x).padStart(2,'0');};
async function poll(){try{const s=await api('/api/state');$('title').textContent=s.open?(s.title||'Playing'):'Nothing';$('time').textContent=s.open?clock(s.position)+' / '+clock(s.duration):'';document.querySelector('#bar i').style.width=s.open&&s.duration?(100*s.position/s.duration)+'%':'0';}catch(e){}setTimeout(poll,2000);}
const q=new URLSearchParams(location.search).get('pin');
if(q)pair(q).then(()=>history.replaceState(null,'','/'));
fetch('/api/state',{headers:{'X-Ghost-Token':token}}).then(r=>{show(r.status!==401);poll();});
</script></body></html>
)HTML";
