#pragma once
static const char STYLE_CSS[] PROGMEM = R"CSS(
:root{
  --bg:#060913;--card:rgba(15,22,38,.86);--card2:rgba(21,30,52,.78);
  --bd:rgba(130,165,225,.16);--bdh:rgba(56,189,248,.45);
  --tx:#edf2f7;--mut:#8b9bb4;--acc:#38bdf8;--acc2:#6366f1;--ok:#34d399;--warn:#fbbf24;--bad:#f87171;
  --r:16px
}
*{box-sizing:border-box}
html{scroll-behavior:smooth}
body{
  margin:0;padding:14px 12px 40px;color:var(--tx);
  font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Inter,sans-serif;
  background:
    radial-gradient(900px 520px at 12% -8%,rgba(56,189,248,.16),transparent 60%),
    radial-gradient(760px 480px at 92% 4%,rgba(99,102,241,.16),transparent 58%),
    radial-gradient(600px 420px at 50% 105%,rgba(16,185,129,.09),transparent 60%),
    var(--bg);
  min-height:100vh;-webkit-font-smoothing:antialiased
}
a{color:inherit;text-decoration:none}
.wrap{max-width:640px;margin:0 auto}

/* Top bar */
.topbar{display:flex;align-items:center;justify-content:space-between;gap:10px;margin-bottom:14px;flex-wrap:wrap}
.brand{display:flex;align-items:center;gap:9px;font-weight:700;font-size:15px;letter-spacing:.2px}
.dot{width:9px;height:9px;border-radius:50%;background:var(--ok);box-shadow:0 0 10px var(--ok);flex-shrink:0;animation:pulse 2.2s infinite}
.dot.off{background:var(--bad);box-shadow:0 0 8px var(--bad);animation:none}
@keyframes pulse{0%,100%{opacity:1;transform:scale(1)}50%{opacity:.55;transform:scale(.86)}}
.badges{display:flex;align-items:center;gap:6px;flex-wrap:wrap}
.badge{
  display:inline-flex;align-items:center;gap:5px;padding:4px 10px;border-radius:999px;
  font-size:12px;color:var(--mut);background:var(--card);border:1px solid var(--bd);
  backdrop-filter:blur(10px)
}
.badge.ok{color:#a7f3d0;border-color:rgba(52,211,153,.3)}
.badge.warn{color:#fde68a;border-color:rgba(251,191,36,.3)}
.badge.bad{color:#fecaca;border-color:rgba(248,113,113,.3)}

/* Hero clock */
.hero{text-align:center;padding:8px 0 10px}
.bigclock{
  font-size:clamp(42px,11vw,60px);font-weight:800;letter-spacing:1.5px;
  font-variant-numeric:tabular-nums;line-height:1.05;
  background:linear-gradient(180deg,#fff 25%,#93c5fd 100%);
  -webkit-background-clip:text;-webkit-text-fill-color:transparent;
  filter:drop-shadow(0 6px 20px rgba(56,189,248,.18))
}
.sub{color:var(--mut);font-size:13.5px;margin-top:5px}
.pillrow{display:flex;justify-content:center;flex-wrap:wrap;gap:6px;margin:8px 0 14px}
.pill{
  display:inline-flex;align-items:center;gap:6px;padding:6px 13px;border-radius:999px;
  font-size:12.5px;background:var(--card);border:1px solid var(--bd);color:#dbeafe
}

/* Cards */
.card{
  background:var(--card);border:1px solid var(--bd);border-radius:var(--r);
  padding:15px;margin-bottom:12px;backdrop-filter:blur(12px);
  box-shadow:0 10px 30px rgba(0,0,0,.28)
}
.card-h{display:flex;align-items:center;justify-content:space-between;gap:8px;margin-bottom:10px}
.card-t{font-size:13px;font-weight:700;text-transform:uppercase;letter-spacing:.7px;color:#93c5fd}

.scr-bar{display:grid;grid-template-columns:repeat(6,1fr);gap:6px;margin-top:10px}
@media(max-width:520px){.scr-bar{grid-template-columns:repeat(3,1fr)}}
.scr-btn{
  display:flex;flex-direction:column;align-items:center;justify-content:center;gap:2px;
  padding:8px 4px;border-radius:11px;border:1px solid var(--bd);background:var(--card2);
  color:var(--mut);font-size:11.5px;font-weight:600;cursor:pointer;transition:.16s;
  font-family:inherit
}
.scr-btn b{font-size:15px;line-height:1}
.scr-btn:hover{border-color:var(--bdh);color:var(--tx);transform:translateY(-1px)}
.scr-btn.on{
  background:linear-gradient(135deg,rgba(56,189,248,.22),rgba(99,102,241,.22));
  border-color:var(--acc);color:#fff;box-shadow:0 0 16px rgba(56,189,248,.22)
}

/* Quick actions & sliders */
.act-row{display:flex;flex-wrap:wrap;gap:7px;margin-top:10px;align-items:center}
.chip-btn{
  display:inline-flex;align-items:center;gap:6px;padding:7px 12px;border-radius:10px;
  border:1px solid var(--bd);background:var(--card2);color:var(--tx);font-size:12.5px;
  font-weight:600;cursor:pointer;transition:.16s;font-family:inherit
}
.chip-btn:hover{border-color:var(--bdh);background:rgba(56,189,248,.14)}
.chip-btn.on{border-color:var(--ok);color:#a7f3d0;background:rgba(52,211,153,.14)}
.chip-btn:active{transform:scale(.97)}

.br-row{display:flex;align-items:center;gap:12px;margin-top:10px;padding-top:10px;border-top:1px solid var(--bd)}
.br-row span{font-size:12.5px;color:var(--mut);white-space:nowrap}
.br-val{min-width:44px;text-align:right;font-weight:700;color:var(--acc);font-variant-numeric:tabular-nums}

/* Network & stats */
.net{display:flex;align-items:center;gap:12px}
.netico{
  width:38px;height:38px;border-radius:11px;display:grid;place-items:center;font-size:18px;
  background:rgba(56,189,248,.12);border:1px solid rgba(56,189,248,.22);flex-shrink:0
}
.net .t{font-weight:700;font-size:14.5px}
.net .s{font-size:12px;color:var(--mut);margin-top:2px}
.bars{display:flex;align-items:flex-end;gap:2.5px;margin-left:auto;padding-left:6px}
.bars i{display:block;width:4px;border-radius:2px;background:rgba(148,163,184,.25)}
.bars i.on{background:var(--ok);box-shadow:0 0 6px rgba(52,211,153,.5)}

.stat3{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;text-align:center}
.stat3 .box{background:rgba(9,13,24,.55);border:1px solid var(--bd);border-radius:12px;padding:10px 6px}
.stat3 b{display:block;font-size:20px;font-weight:800;font-variant-numeric:tabular-nums}
.stat3 small{display:block;font-size:11px;color:var(--mut);margin-top:2px}
.fc3{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}
.fc-day{background:rgba(9,13,24,.55);border:1px solid var(--bd);border-radius:12px;padding:9px 8px;text-align:center}
.fc-day .d{font-size:11.5px;color:var(--mut);margin-bottom:3px}
.fc-day .ico{font-size:20px;line-height:1.2}
.fc-day .tp{font-size:13.5px;font-weight:700;margin-top:3px;font-variant-numeric:tabular-nums}
.fc-day .tp span{color:var(--mut);font-weight:500}
.rooms-grid{display:grid;grid-template-columns:repeat(2,1fr);gap:8px}
@media(max-width:440px){.rooms-grid{grid-template-columns:1fr}}
.room-box{
  display:flex;align-items:center;justify-content:space-between;gap:8px;
  padding:9px 11px;border-radius:11px;background:rgba(9,13,24,.55);border:1px solid var(--bd)
}
.room-box b{font-size:13.5px;display:block}
.room-box small{font-size:11px;color:var(--mut)}
.room-val{font-size:15px;font-weight:700;color:#bae6fd;text-align:right;font-variant-numeric:tabular-nums}

/* Tiles grid */
.grid2{display:grid;grid-template-columns:repeat(2,1fr);gap:9px;margin-bottom:12px}
@media(max-width:440px){.grid2{grid-template-columns:1fr}}
.tile{
  display:flex;align-items:center;gap:12px;padding:12px 13px;border-radius:var(--r);
  background:var(--card);border:1px solid var(--bd);transition:.18s
}
.tile:hover{border-color:var(--bdh);transform:translateY(-2px);background:rgba(20,30,52,.92)}
.tic{
  width:38px;height:38px;border-radius:11px;display:grid;place-items:center;font-size:18px;
  background:linear-gradient(135deg,rgba(56,189,248,.16),rgba(99,102,241,.16));
  border:1px solid rgba(56,189,248,.22);flex-shrink:0
}
.tile b{display:block;font-size:14px;font-weight:700}
.tile span{display:block;font-size:11.5px;color:var(--mut);margin-top:2px}

/* Navigation bar on subpages */
.nav{display:flex;flex-wrap:wrap;gap:6px;margin-bottom:14px}
.nav a{
  padding:7px 10px;border-radius:10px;background:var(--card);border:1px solid var(--bd);
  font-size:12px;font-weight:600;color:var(--mut);transition:.15s
}
.nav a:hover{border-color:var(--bdh);color:var(--tx)}
.nav a.active{
  background:linear-gradient(135deg,rgba(56,189,248,.24),rgba(99,102,241,.24));
  border-color:var(--acc);color:#fff
}
h1{font-size:21px;font-weight:800;margin:4px 0 12px;letter-spacing:.2px}

/* Forms & custom controls */
.field{margin-bottom:12px}
label.lbl{display:flex;align-items:center;justify-content:space-between;font-size:13px;color:#cbd5e1;font-weight:600;margin-bottom:6px}
label.lbl .val{color:var(--acc);font-variant-numeric:tabular-nums}
input[type=text],input[type=number],input[type=password],select{
  width:100%;padding:10px 12px;border-radius:11px;border:1px solid var(--bd);
  background:rgba(7,11,22,.88);color:var(--tx);font-size:14.5px;font-family:inherit;outline:none;transition:.15s
}
input:focus,select:focus{border-color:var(--acc);box-shadow:0 0 0 3px rgba(56,189,248,.15)}

input[type=range]{
  -webkit-appearance:none;appearance:none;width:100%;height:7px;border-radius:999px;
  background:rgba(148,163,184,.22);outline:none;cursor:pointer
}
input[type=range]::-webkit-slider-thumb{
  -webkit-appearance:none;width:19px;height:19px;border-radius:50%;
  background:linear-gradient(135deg,var(--acc),var(--acc2));border:2px solid #fff;
  box-shadow:0 2px 8px rgba(56,189,248,.5);cursor:pointer
}
input[type=range]::-moz-range-thumb{
  width:19px;height:19px;border-radius:50%;border:2px solid #fff;
  background:linear-gradient(135deg,var(--acc),var(--acc2));cursor:pointer
}

.chk{
  display:flex;align-items:center;justify-content:space-between;gap:12px;
  padding:9px 2px;cursor:pointer;font-size:14px;color:var(--tx);border-bottom:1px solid rgba(130,165,225,.08)
}
.chk:last-of-type{border-bottom:0}
.chk input{position:absolute;opacity:0;width:0;height:0}
.sw{
  position:relative;width:44px;height:24px;border-radius:999px;flex-shrink:0;
  background:rgba(148,163,184,.28);border:1px solid var(--bd);transition:.2s
}
.sw:after{
  content:"";position:absolute;top:2px;left:2px;width:18px;height:18px;border-radius:50%;
  background:#fff;transition:.2s;box-shadow:0 1px 4px rgba(0,0,0,.4)
}
.chk input:checked + .sw{background:linear-gradient(135deg,var(--acc),var(--acc2));border-color:transparent}
.chk input:checked + .sw:after{transform:translateX(20px)}

.color-row{
  display:flex;align-items:center;justify-content:space-between;gap:10px;
  padding:7px 0;border-bottom:1px solid rgba(130,165,225,.08)
}
.color-row:last-of-type{border-bottom:0}
.color-row span{font-size:13.5px;color:#dbeafe}
.color-ctrl{display:flex;align-items:center;gap:8px}
.hex-tag{font-family:ui-monospace,monospace;font-size:12px;color:var(--mut);min-width:60px;text-align:right}
input[type=color]{
  width:46px;height:32px;padding:2px;border-radius:9px;border:1px solid var(--bd);
  background:rgba(7,11,22,.88);cursor:pointer
}

.line-block{
  margin-top:12px;padding:12px;border-radius:13px;
  background:rgba(8,12,24,.6);border:1px solid var(--bd)
}
.line-title{font-size:13px;font-weight:700;color:#93c5fd;margin-bottom:8px;letter-spacing:.3px}
.hint{font-size:12.5px;color:var(--mut);margin:4px 0 10px;line-height:1.45}

/* Buttons */
button.primary,.btn{
  display:inline-flex;align-items:center;justify-content:center;gap:7px;width:100%;
  margin-top:12px;padding:11px 16px;border-radius:12px;border:0;font-size:14.5px;
  font-weight:700;cursor:pointer;font-family:inherit;transition:.16s;text-align:center
}
button.primary{
  background:linear-gradient(135deg,var(--acc),var(--acc2));color:#fff;
  box-shadow:0 8px 22px rgba(56,189,248,.25)
}
button.primary:hover{filter:brightness(1.08);transform:translateY(-1px)}
button.primary:disabled{opacity:.55;cursor:wait}
.btn{background:var(--card2);color:var(--tx);border:1px solid var(--bd)}
.btn:hover{border-color:var(--bdh)}
.btn-danger{background:rgba(248,113,113,.15);border:1px solid rgba(248,113,113,.35);color:#fecaca}

/* WiFi & OTA helpers */
.net-list{display:flex;flex-direction:column;gap:6px;margin-top:10px}
.net-item{
  display:flex;align-items:center;justify-content:space-between;gap:10px;padding:9px 12px;
  border-radius:11px;background:rgba(8,12,24,.65);border:1px solid var(--bd);cursor:pointer;transition:.15s
}
.net-item:hover{border-color:var(--acc);background:rgba(56,189,248,.1)}
.dropzone{
  display:flex;flex-direction:column;align-items:center;justify-content:center;gap:6px;
  padding:22px 14px;border-radius:14px;border:2px dashed rgba(56,189,248,.35);
  background:rgba(8,12,24,.55);text-align:center;cursor:pointer;transition:.16s
}
.dropzone:hover,.dropzone.drag{border-color:var(--acc);background:rgba(56,189,248,.1)}
.prog{height:10px;border-radius:999px;background:rgba(148,163,184,.2);overflow:hidden;margin-top:10px;display:none}
.prog>i{display:block;height:100%;width:0;background:linear-gradient(90deg,var(--acc),var(--ok));transition:width .15s}

/* Список событий календаря */
.ev-row{
  display:flex;align-items:center;gap:10px;padding:9px 12px;margin-bottom:8px;
  border-radius:12px;background:rgba(15,23,42,.72);border:1px solid rgba(148,163,184,.18);
  font-size:13.5px
}
.ev-date{
  flex:0 0 auto;font-weight:800;font-variant-numeric:tabular-nums;color:var(--acc);
  font-size:13px
}
.ev-txt{flex:1 1 auto;color:var(--tx);word-break:break-word}
.ev-del{
  flex:0 0 auto;width:26px;height:26px;border-radius:8px;display:flex;align-items:center;
  justify-content:center;text-decoration:none;color:#fca5a5;background:rgba(248,113,113,.12);
  border:1px solid rgba(248,113,113,.35);font-weight:800;transition:.15s
}
.ev-del:hover{background:rgba(248,113,113,.28);color:#fff}

/* Toast */
.toast{
  position:fixed;left:50%;bottom:22px;transform:translate(-50%,16px);opacity:0;pointer-events:none;
  padding:10px 18px;border-radius:999px;font-size:13.5px;font-weight:700;z-index:99;
  background:#0f172a;border:1px solid rgba(52,211,153,.45);color:#a7f3d0;
  box-shadow:0 12px 30px rgba(0,0,0,.55);transition:.22s
}
.toast.show{opacity:1;transform:translate(-50%,0)}
.toast.err{border-color:rgba(248,113,113,.5);color:#fecaca}
fieldset,.tile{background:var(--card);border:1px solid var(--bd);border-radius:var(--r)}legend{color:var(--acc)}
.bus-row{display:flex;align-items:baseline;gap:8px;padding:7px 0;border-bottom:1px solid var(--bd)}
.bus-row:last-child{border-bottom:0}
.bus-row .num{min-width:42px;font-weight:800;color:var(--acc)}
.bus-row .dst{flex:1;font-size:14px;color:var(--tx)}
.bus-row .eta{font-size:13px;color:var(--ok);white-space:nowrap}
.bus-row .eta.off{color:var(--mut)}
.stop-row{display:flex;flex-direction:column;gap:8px;margin-top:10px}
.stop-row input{width:100%}
)CSS";
static const char DASHBOARD[] PROGMEM = R"HTML(<!doctype html><html lang="ru"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>SKYCAST</title><link rel="icon" href="/favicon.ico"><link rel="stylesheet" href="/style.css"></head><body><main class="wrap">
<div class="topbar"><div class="brand"><img src="/skycast.jpg" width="64" height="64" alt="SKYCAST"><span class="dot"></span></div><div class="badges"><span class="badge" id="signal">Wi-Fi</span><span class="badge" id="mqtt">MQTT …</span><button class="badge" id="reboot" aria-label="Перезагрузка">⏻</button></div></div>
<div class="hero"><div class="bigclock" id="clock">--:--:--</div><div class="sub" id="date"></div></div>
<div class="pillrow"><span class="pill" id="current">Сейчас · —</span></div>
<div class="card"><div class="scr-bar" id="screens"></div><div class="act-row"><button class="chip-btn" onclick="command('screen')">🖼 Следующий экран</button><button class="chip-btn" onclick="command('weather')">🔄 Погода</button></div><div class="br-row"><span>💡 Яркость</span><input id="brightness" aria-label="Яркость" type="range" min="5" max="100" disabled><span class="br-val" id="level">—</span></div></div>
<div class="card"><div class="card-h"><span class="card-t">🌡 Микроклимат</span><span class="badge" id="status" role="status">Подключение…</span></div><div class="stat3"><div class="box"><b id="temp">—</b><small>Дом</small></div><div class="box"><b id="humidity">—</b><small>Влажность</small></div><div class="box"><b id="pressure">—</b><small>Давление</small></div></div></div>
<div class="card"><div class="card-h"><span class="card-t" id="place">🌤 Погода</span><span class="badge" id="outside">—</span></div><div class="fc3" id="forecast"></div></div>
<div class="card"><div class="card-h"><span class="card-t">🚌 Транспорт</span><span class="badge" id="busstatus">—</span></div><div id="buslist"></div><div class="stop-row"><input id="stop0" type="text" placeholder="Остановка 1"><input id="stop1" type="text" placeholder="Остановка 2"><input id="stop2" type="text" placeholder="Остановка 3"><div class="stop-row" style="flex-direction:row;gap:8px"><input id="bushost" type="text" placeholder="https://host или 192.168.1.1" style="flex:2"><input id="busport" type="number" placeholder="8080" style="flex:1">
<input id="buscity" type="text" placeholder="город (yar)" style="flex:1"></div>
<button class="chip-btn" onclick="saveStops()">💾 Сохранить остановки</button></div></div>
<div class="card net"><div class="netico">📶</div><div><div class="t" id="ssid">Wi-Fi</div><div class="s" id="address"></div></div><div class="bars" id="bars"></div></div>
<nav class="nav"><a href="/">🏠 Дашборд</a><a href="/settings">⚙ Настройки</a><a href="/settings/integrations">📡 Интеграции</a><a href="/settings/receive">📥 Приём</a><a href="/settings/sensors">🌡 Датчики</a><a href="/settings/telegram">✉ Telegram</a><a href="/update">🔄 Прошивка</a></nav></main>
<script>
const el=id=>document.getElementById(id);
const show=(id,value)=>el(id).textContent=value;
const fmt=(n,unit)=>Number.isFinite(n)?Math.round(n)+unit:'—';
const modes=[['main','🌤','Погода'],['clock','🕒','Часы'],['clock_wx','🌦','Часы и погода'],['clock_pro','🕰','Часы Pro'],['home','🏡','Дома'],['info','📅','Сводка'],['bus','🚌','Транспорт']];
async function command(name,value=0){
  try{
    const r=await fetch('/api/cmd?c='+name+'&v='+value);
    if(!r.ok)throw Error();
    setTimeout(refresh,400);
   renderBus(d);
 }catch{show('status','Команда не отправлена')}
}
modes.forEach(([name,icon,label])=>{
  const b=document.createElement('button');b.className='scr-btn';
  const i=document.createElement('b');i.textContent=icon;b.append(i,label);
  b.onclick=()=>command(name);el('screens').append(b);
});
el('brightness').oninput=e=>show('level',e.target.value+'%');
el('brightness').onchange=e=>command('brightness',e.target.value);
el('reboot').onclick=()=>{if(confirm('Перезагрузить станцию?'))command('reboot')};
let offset=0,zone=0,synced=false;
function tick(){
 if(!synced)return;
 const time=new Date(Date.now()+offset+zone*3600000);
 show('clock',time.toLocaleTimeString('ru-RU',{timeZone:'UTC'}));
 show('date',time.toLocaleDateString('ru-RU',{weekday:'long',day:'numeric',month:'long',timeZone:'UTC'}));
}
const icons={'01':'☀️','02':'🌤','03':'🌥','04':'☁️','09':'🌧','10':'🌦','11':'⛈','13':'❄️','50':'🌫'};
async function refresh(){
 try{
  const r=await fetch('/api/state',{cache:'no-store'});if(!r.ok)throw Error();
  const d=await r.json(),w=d.weather,h=d.sensors.home||{},m=d.sensors.main||{},u=d.display;
  const connected=u.mqtt.startsWith('подключено');
  show('mqtt',connected?'MQTT ✓':u.mqtt==='выключено'?'MQTT выкл':'MQTT …');
  el('mqtt').title=u.mqtt;el('mqtt').className=connected?'badge ok':'badge';
  synced=u.epoch>1600000000;offset=u.epoch*1000-Date.now();zone=u.zone;tick();
  if(!synced)show('date','Время не синхронизировано');
  show('signal',u.rssi+' dBm');el('signal').className='badge ok';show('ssid',u.ssid);show('address',location.host+' • '+u.rssi+' dBm');
  el('bars').replaceChildren();for(let i=0;i<4;i++){const bar=document.createElement('i');bar.style.height=(8+3*i)+'px';bar.className=i<1+(u.rssi>-75)+(u.rssi>-67)+(u.rssi>-55)?'on':'';el('bars').append(bar)}
  Array.from(el('screens').children).forEach((b,i)=>b.classList.toggle('on',i===u.mode));
  el('brightness').disabled=false;if(document.activeElement!==el('brightness')){el('brightness').value=u.brightness;show('level',u.brightness+'%')}
  show('status','онлайн');show('temp',fmt(h.temp,'°'));show('humidity',fmt(h.humidity,'%'));show('pressure',(h.pressure_hpa||m.pressure_hpa)?fmt((h.pressure_hpa||m.pressure_hpa)*0.750062,' мм'):fmt(w.pressure_mmhg,' мм'));
  show('place','🌤 Погода · '+u.city);show('outside',fmt(w.temp,'°'));show('current','Сейчас · '+u.city+' '+fmt(w.temp,'°')+' • '+fmt(w.pressure_mmhg,' мм')+' • '+fmt(w.humidity,'%'));
  el('forecast').replaceChildren();['Сегодня','Завтра','+2 дня'].forEach((label,i)=>{
   const day=w.days[i]||{},box=document.createElement('div');box.className='fc-day';
   for(const [cls,t] of [['d',label],['ico',icons[String(day.icon).slice(0,2)]||'—'],['tp',fmt(day.tmin,'°')+' / '+fmt(day.tmax,'°')]]){
    const row=document.createElement('div');row.className=cls;row.textContent=t;box.append(row)
   }el('forecast').append(box)
  });
 }catch{show('status','Нет связи')}
}
function renderBus(d){
 const list=el('buslist');list.replaceChildren();
 const items=d.bus||[];
 if(!items.length){const e=document.createElement('div');e.className='sub';e.textContent='Нет данных о рейсах';list.append(e);}
 items.slice(0,6).forEach(r=>{
  const row=document.createElement('div');row.className='bus-row';
  const n=document.createElement('span');n.className='num';n.textContent=r.num||'—';
  const dst=document.createElement('span');dst.className='dst';dst.textContent=r.dest||r.end||r.stop||'';
  const eta=document.createElement('span');eta.className='eta'+(r.live?'':' off');
  eta.textContent=(r.min>=0?r.min+' мин':(r.at||'—'));
  row.append(n,dst,eta);list.append(row);
 });
 const stops=d.bus_stops||[];
 for(let i=0;i<3;i++){const inp=el('stop'+i);if(!inp)continue;const s=stops[i];
  if(s&&document.activeElement!==inp)inp.value=typeof s==='string'?s:(s.name||'');}
 show('busstatus',items.length?items.length+' рейса':'нет рейсов');
}
async function saveStops(){
 try{
  const body=new URLSearchParams({s1:el('stop0').value,s2:el('stop1').value,s3:el('stop2').value,bushost:(el('bushost')||{}).value||'',busport:(el('busport')||{}).value||'',buscity:(el('buscity')||{}).value||''});
  const r=await fetch('/api/bus',{method:'POST',body});
  show('busstatus',r.ok?'сохранено':'ошибка');
  setTimeout(refresh,800);
 }catch{show('busstatus','нет связи')}
}
refresh();setInterval(refresh,5000);setInterval(tick,1000);
</script></body></html>)HTML";
