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

.scr-bar{display:grid;grid-template-columns:repeat(4,1fr);gap:6px;margin-top:10px}
@media(max-width:480px){.scr-bar{grid-template-columns:repeat(2,1fr)}}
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
.smart-grid{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-top:6px}
@media(max-width:480px){.smart-grid{grid-template-columns:repeat(2,1fr)}}
.sm-btn{display:flex;align-items:center;justify-content:center;gap:6px;padding:11px 8px;border-radius:12px;border:1px solid var(--bd);background:var(--card2);color:var(--tx);font-size:13px;font-weight:700;cursor:pointer;transition:.16s;font-family:inherit}
.sm-btn:hover{border-color:var(--bdh);transform:translateY(-1px)}
.sm-btn.on{background:rgba(52,211,153,.18);border-color:var(--ok);color:#fff}
.tm-row{display:flex;flex-wrap:wrap;gap:6px;align-items:center;margin-top:8px}
.tm-val{font-size:20px;font-weight:800;color:var(--warn);font-variant-numeric:tabular-nums;margin-right:auto}
.sub-lbl{font-size:11px;text-transform:uppercase;letter-spacing:.6px;color:var(--mut);margin:10px 0 5px;font-weight:700}
.pill-bar{display:grid;grid-template-columns:repeat(auto-fit,minmax(100px,1fr));gap:6px}
.pill-btn{padding:7px 6px;border-radius:10px;border:1px solid var(--bd);background:var(--card2);color:var(--mut);font-size:11.5px;font-weight:600;cursor:pointer;font-family:inherit;transition:.15s;text-align:center}
.pill-btn:hover{border-color:var(--bdh);color:var(--tx)}
.pill-btn.on{background:rgba(56,189,248,.22);border-color:var(--acc);color:#fff}
.info-grid{display:grid;grid-template-columns:repeat(2,1fr);gap:7px;margin-top:8px}
.info-tile{display:flex;align-items:center;justify-content:space-between;padding:8px 10px;border-radius:10px;background:rgba(9,13,24,.6);border:1px solid var(--bd)}
.info-tile span{font-size:12px;color:var(--mut)}.info-tile b{font-size:14px;color:var(--acc);font-variant-numeric:tabular-nums}
.hist-bar{display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:6px;margin:12px 0 6px}
.hist-grp{display:flex;gap:4px}
.hist-tab{padding:4px 9px;border-radius:8px;border:1px solid var(--bd);background:var(--card2);color:var(--mut);font-size:11.5px;font-weight:600;cursor:pointer;font-family:inherit}
.hist-tab.on{background:rgba(56,189,248,.2);border-color:var(--acc);color:#fff}
#histcv{width:100%;height:148px;display:block;border-radius:11px;background:rgba(7,11,22,.72);border:1px solid var(--bd)}
.adv-row{display:flex;flex-wrap:wrap;align-items:center;gap:6px;margin-bottom:9px;font-size:12.5px;color:#cbd5e1}
.shot-img{width:100%;border-radius:11px;border:1px solid var(--bd);display:block;background:#000;cursor:crosshair}
.todo-row{display:flex;align-items:center;gap:8px;padding:7px 10px;border-radius:10px;background:rgba(9,13,24,.55);border:1px solid var(--bd);margin-bottom:6px;font-size:13.5px}
.todo-row.done span{text-decoration:line-through;color:var(--mut)}
.todo-row span{flex:1;cursor:pointer}
.todo-add{display:flex;gap:6px;margin-top:8px}
.todo-add input{flex:1;padding:8px 10px;font-size:13.5px}
)CSS";
static const char DASHBOARD[] PROGMEM = R"HTML(<!doctype html><html lang="ru"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>SKYCAST</title><link rel="icon" href="/favicon.ico"><link rel="stylesheet" href="/style.css"></head><body><main class="wrap">
<div class="topbar"><div class="brand"><img src="/skycast.jpg" width="64" height="64" alt="SKYCAST"><span class="dot"></span></div><div class="badges"><span class="badge" id="ver">v…</span><span class="badge" id="signal">Wi-Fi</span><span class="badge" id="mqtt">MQTT …</span><button class="badge" id="reboot" aria-label="Перезагрузка">⏻</button></div></div>
<div class="hero"><div class="bigclock" id="clock">--:--:--</div><div class="sub" id="date"></div></div>
<div class="pillrow"><span class="pill" id="current">Сейчас · —</span><span class="pill" id="kpbadge" style="display:none">Kp —</span><span class="pill" id="airbadge" style="display:none">🌬 —</span><span class="pill" id="finbadge" style="display:none">💱 —</span></div>
<div class="card"><div class="card-h"><span class="card-t">🖥 Экраны и управление</span><button class="chip-btn" onclick="openShot()" style="padding:5px 10px;font-size:12px">📷 Экран / Тач</button></div><div class="scr-bar" id="screens"></div><div class="sub-lbl">🎨 Стиль главного экрана погоды</div><div class="pill-bar" id="wxthemes"></div><div class="sub-lbl">✨ Стиль остальных экранов</div><div class="pill-bar" id="uithemes"></div><div class="sub-lbl">🕒 Раскладка экрана часов</div><div class="pill-bar" id="clklays"></div><div class="act-row"><button class="chip-btn" onclick="command('screen')">⏭ След. экран</button><button class="chip-btn" onclick="command('weather')">🔄 Погода</button><button class="chip-btn" id="awaybtn" onclick="toggleAway()">🌙 Никого нет</button><button class="chip-btn" id="dndbtn" onclick="command('dnd',-1)">🔕 DND</button><button class="chip-btn" id="redbtn" onclick="command('red',-1)">🔴 Ночь</button><button class="chip-btn" id="lockbtn" onclick="command('lock',-1)">🔒 Замок</button><button class="chip-btn" onclick="command('drawer')">⬇ Шторка</button><button class="chip-btn" onclick="command('morning')">☀ Утро</button><button class="chip-btn" onclick="command('speak')">🔊 Голос</button><button class="chip-btn" onclick="command('fireworks')">🎆 Салют</button><button class="chip-btn" onclick="command('ios_night',-1)">🍎 iOS Ночь</button><a class="chip-btn" href="/settings/v4">✨ v4</a><a class="chip-btn" href="/sd">💾 SD</a><a class="chip-btn" href="/logs">📜 Лог</a></div><div class="br-row"><span>💡 Яркость</span><input id="brightness" aria-label="Яркость" type="range" min="5" max="100" disabled><span class="br-val" id="level">—</span></div></div>
<div class="card" id="shotcard" style="display:none"><div class="card-h"><span class="card-t">📷 Живой экран + Удалённый тач (800×480)</span><div class="hist-grp"><button class="hist-tab" onclick="refreshShot()">🔄 Обновить</button><a class="hist-tab" id="shotdl" href="/api/screenshot" download="skycast_screen.bmp">⬇ BMP</a><button class="hist-tab" onclick="el('shotcard').style.display='none'">✕</button></div></div><div class="hint" style="margin:0 0 8px">👆 Нажмите в любую точку изображения, чтобы отправить касание прямо на экран станции.</div><img id="shotimg" class="shot-img" alt="Экран SKYCAST"><div class="sub" id="shotst" style="margin-top:6px"></div></div>
<div class="card"><div class="card-h"><span class="card-t">🏡 Умный дом и таймер</span><a class="badge" href="/settings/smart">⚙ кнопки и плитки</a></div><div class="smart-grid" id="smartgrid"></div><div class="info-grid" id="smartinfo" style="display:none"></div><div class="tm-row" id="timerbar"><span class="tm-val" id="tmval">⏱ —</span><button class="chip-btn" onclick="startTimer(5)">5м</button><button class="chip-btn" onclick="startTimer(10)">10м</button><button class="chip-btn" onclick="startTimer(15)">15м</button><button class="chip-btn" onclick="startTimer(30)">30м</button><button class="chip-btn" onclick="stopTimer()">⏹</button></div></div>
<div class="card"><div class="card-h"><span class="card-t">📋 Дела и заметка дня</span><div class="hist-grp"><button class="hist-tab" onclick="todoAct('clear')">🧹 Очистить вып.</button><a class="hist-tab" href="/settings/v3">⚙ v3</a></div></div><div class="todo-add" style="margin-top:0;margin-bottom:8px"><input id="pininp" type="text" maxlength="95" placeholder="📌 Закреплённая заметка на главном экране..."><button class="chip-btn" onclick="savePin()">📌</button></div><div id="todolist"></div><div class="todo-add"><input id="todoinp" type="text" maxlength="95" placeholder="Новое дело или покупка..." onkeydown="if(event.key==='Enter')addTodo()"><button class="chip-btn" onclick="addTodo()">➕</button></div></div>
<div class="card"><div class="card-h"><span class="card-t">🌡 Микроклимат и график 24 ч</span><span class="badge" id="status" role="status">Подключение…</span></div><div class="stat3"><div class="box"><b id="temp">—</b><small>Дом</small></div><div class="box"><b id="humidity">—</b><small>Влажность</small></div><div class="box"><b id="pressure">—</b><small>Давление</small></div></div><div class="hist-bar"><div class="hist-grp" id="histm"><button class="hist-tab on" onclick="setHistM(0)">Темп</button><button class="hist-tab" onclick="setHistM(1)">Влажн</button><button class="hist-tab" onclick="setHistM(2)">Давл</button></div><div class="hist-grp" id="histh"><button class="hist-tab" onclick="setHistH(6)">6ч</button><button class="hist-tab" onclick="setHistH(12)">12ч</button><button class="hist-tab on" onclick="setHistH(24)">24ч</button></div></div><canvas id="histcv" width="580" height="148"></canvas></div>
<div class="card"><div class="card-h"><span class="card-t" id="place">🌤 Погода</span><span class="badge" id="outside">—</span></div><div class="adv-row" id="advice" style="display:none"></div><div class="fc3" id="forecast"></div></div>
<div class="card"><div class="card-h"><span class="card-t">🚌 Транспорт</span><span class="badge" id="busstatus">—</span></div><div id="buslist"></div><div class="stop-row"><input id="stop0" type="text" placeholder="Остановка 1"><input id="stop1" type="text" placeholder="Остановка 2"><input id="stop2" type="text" placeholder="Остановка 3"><div class="stop-row" style="flex-direction:row;gap:8px"><input id="bushost" type="text" placeholder="https://host или 192.168.1.1" style="flex:2"><input id="busport" type="number" placeholder="8080" style="flex:1">
<input id="buscity" type="text" placeholder="город (yar)" style="flex:1"></div>
<button class="chip-btn" onclick="saveStops()">💾 Сохранить остановки</button></div></div>
<div class="card net"><div class="netico">📶</div><div><div class="t" id="ssid">Wi-Fi</div><div class="s" id="address"></div></div><div class="bars" id="bars"></div></div>
<nav class="nav"><a href="/">🏠 Дашборд</a><a href="/settings">⚙ Настройки</a><a href="/settings/v4">✨ Модули v4</a><a href="/settings/v3">✨ v3</a><a href="/sd">💾 SD-карта</a><a href="/logs">📜 Журнал</a><a href="/settings/smart">🏡 Умный дом</a><a href="/settings/integrations">📡 Интеграции</a><a href="/settings/sensors">🌡 Датчики</a><a href="/settings/telegram">✉ Telegram</a><a href="/update">🔄 Прошивка</a></nav></main>
<script>
const el=id=>document.getElementById(id);
const show=(id,value)=>{const x=el(id);if(x)x.textContent=value;};
const fmt=(n,unit)=>Number.isFinite(n)?Math.round(n)+unit:'—';
const modes=[
 ['main','🌤','Погода'],['clock','🕒','Часы'],['clock_wx','🌦','Часы+пог.'],['clock_pro','🕰','Часы Pro'],
 ['home','🏠','Дома'],['info','📅','Сводка'],['bus','🚌','Транспорт'],['smart','🏡','Умный дом'],
 ['rooms','🌡','Комнаты'],['hourly','⏱','24ч+Астро'],['calendar','📆','Календарь'],['alarms','⏰','Будильники'],
 ['media','🎵','Медиа'],['photo','🖼','Фоторамка'],['notes','📋','Дела'],['air','🌬','Воздух/УФ'],
 ['cam','📹','Камера'],['lamp','🕯','Ночник'],['net','🌐','Сеть/Бат.'],['radar','🌧','Радар'],
 ['plan','🗺','План комн.'],['habits','🐾','Привычки'],['finance','💱','Валюты'],['qr','📶','QR Wi-Fi'],
 ['doodle','✏','Записка'],['focus','🍅','Помодоро'],
 ['shop','🛒','Покупки'],['family','👨‍👩‍👧','Кто дома'],['energy','⚡','Энергия'],['schedule','📅','Планы/ЖКХ'],
 ['climate','🌡','Климат HA'],['world','🌍','Мир/Рекорды'],['diag','🩺','Диагност.']
];
const wxThemes=['Классика','Живое Небо','PRO','Открытка','Умный дашб.','iOS StandBy'];
const uiThemes=['Атмосферное стекло','Живой фон','OLED-кабина'];
const clkLays=['Снизу','Сверху','Стрелки','Отрывной','Никси ИН-14','Словами'];
async function command(name,value=0){
  try{
    const r=await fetch('/api/cmd?c='+name+'&v='+value);
    if(!r.ok)throw Error();
    setTimeout(refresh,400);
  }catch{show('status','Команда не отправлена')}
}
async function pressSmart(i){
  try{const r=await fetch('/api/smart/press?i='+i,{method:'POST'});if(r.ok)setTimeout(refreshSmart,350);}catch{}
}
async function startTimer(m){
  try{await fetch('/api/timer?m='+m,{method:'POST'});setTimeout(refreshSmart,300);}catch{}
}
async function stopTimer(){
  try{await fetch('/api/timer?action=stop',{method:'POST'});setTimeout(refreshSmart,300);}catch{}
}
function openShot(){el('shotcard').style.display='';refreshShot();}
function refreshShot(){
  const img=el('shotimg');show('shotst','Загрузка BMP с дисплея…');
  img.onload=()=>show('shotst','Обновлено: '+new Date().toLocaleTimeString('ru-RU')+' (клик по экрану = тач)');
  img.onerror=()=>show('shotst','Ошибка загрузки скриншота');
  img.src='/api/screenshot?t='+Date.now();
}
el('shotimg').onclick=async e=>{
  const img=el('shotimg'),r=img.getBoundingClientRect();
  if(!r.width||!r.height)return;
  const x=Math.max(0,Math.min(799,Math.round((e.clientX-r.left)/r.width*800)));
  const y=Math.max(0,Math.min(479,Math.round((e.clientY-r.top)/r.height*480)));
  show('shotst','👆 Отправка касания ('+x+', '+y+')…');
  try{
    await fetch('/api/touch?x='+x+'&y='+y,{method:'POST'});
    setTimeout(refreshShot,550);setTimeout(refresh,700);
  }catch{show('shotst','Ошибка удалённого тачскрина');}
};
let awayState=false;
async function toggleAway(){
  try{
    await fetch('/api/away?v='+(awayState?0:1),{method:'POST'});
    setTimeout(refresh,400);
  }catch{}
}
async function todoAct(act,i=0,t=''){
  try{
    const body=new URLSearchParams({act,i:String(i),t});
    await fetch('/api/todo',{method:'POST',body});
    setTimeout(refreshV3,250);
  }catch{}
}
function addTodo(){const inp=el('todoinp');const v=(inp.value||'').trim();if(!v)return;inp.value='';todoAct('add',0,v);}
function savePin(){const inp=el('pininp');todoAct('pin',0,(inp.value||'').trim());}
async function refreshV3(){
  try{
    const r=await fetch('/api/v3',{cache:'no-store'});if(!r.ok)return;
    const v=await r.json();
    if(el('pininp')&&document.activeElement!==el('pininp'))el('pininp').value=v.pin||'';
    const tl=el('todolist');tl.replaceChildren();
    const arr=v.todos||[];
    if(!arr.length){const e=document.createElement('div');e.className='sub';e.textContent='Список дел пуст — добавьте ниже или через Telegram /todo';tl.append(e);}
    arr.forEach((it,idx)=>{
      const row=document.createElement('div');row.className='todo-row'+(it.d?' done':'');
      const ck=document.createElement('button');ck.className='hist-tab';ck.textContent=it.d?'☑':'☐';ck.onclick=()=>todoAct('toggle',idx);
      const sp=document.createElement('span');sp.textContent=it.t;sp.onclick=()=>todoAct('toggle',idx);
      const dl=document.createElement('button');dl.className='hist-tab';dl.textContent='✕';dl.onclick=()=>todoAct('del',idx);
      row.append(ck,sp,dl);tl.append(row);
    });
  }catch{}
}
modes.forEach(([name,icon,label])=>{
  const b=document.createElement('button');b.className='scr-btn';
  const i=document.createElement('b');i.textContent=icon;b.append(i,label);
  b.onclick=()=>command(name);el('screens').append(b);
});
wxThemes.forEach((lbl,idx)=>{
  const b=document.createElement('button');b.className='pill-btn';b.textContent=lbl;
  b.onclick=()=>command('wxtheme',idx);el('wxthemes').append(b);
});
uiThemes.forEach((lbl,idx)=>{
  const b=document.createElement('button');b.className='pill-btn';b.textContent=lbl;
  b.onclick=()=>command('uitheme',idx);el('uithemes').append(b);
});
clkLays.forEach((lbl,idx)=>{
  const b=document.createElement('button');b.className='pill-btn';b.textContent=lbl;
  b.onclick=()=>command('clklay',idx);el('clklays').append(b);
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
let histM=0,histH=24;
function setHistM(m){histM=m;Array.from(el('histm').children).forEach((b,i)=>b.classList.toggle('on',i===m));refreshHist();}
function setHistH(h){histH=h;const hs=[6,12,24];Array.from(el('histh').children).forEach((b,i)=>b.classList.toggle('on',hs[i]===h));refreshHist();}
async function refreshHist(){
 try{
  const r=await fetch('/api/history?m='+histM+'&h='+histH,{cache:'no-store'});if(!r.ok)return;
  const d=await r.json();drawHist(d);
 }catch{}
}
function drawHist(d){
 const cv=el('histcv');if(!cv)return;const ctx=cv.getContext('2d'),W=cv.width,H=cv.height;
 ctx.clearRect(0,0,W,H);
 const pts=d.points||[],cols=['#fbbf24','#38bdf8','#34d399'],col=cols[d.metric||0]||'#38bdf8';
 ctx.font='12px sans-serif';
 if(pts.length<2){
  ctx.fillStyle='#8b9bb4';ctx.textAlign='center';
  ctx.fillText('Накопление истории датчика (шаг 5 мин)…',W/2,H/2+4);return;
 }
 const padL=44,padR=14,padT=16,padB=24,gW=W-padL-padR,gH=H-padT-padB;
 let mn=Infinity,mx=-Infinity;
 pts.forEach(p=>{if(p[1]<mn)mn=p[1];if(p[1]>mx)mx=p[1];});
 if(mx-mn<0.5){mn-=0.5;mx+=0.5;}
 const rng=mx-mn,t0=pts[0][0],t1=pts[pts.length-1][0],ts=Math.max(1,t1-t0);
 ctx.strokeStyle='rgba(148,163,184,.16)';ctx.lineWidth=1;
 for(let g=0;g<=3;g++){
  const y=padT+g*gH/3;ctx.beginPath();ctx.moveTo(padL,y);ctx.lineTo(W-padR,y);ctx.stroke();
  const val=(mx-g*rng/3).toFixed(d.metric===0?1:0);
  ctx.fillStyle='#8b9bb4';ctx.textAlign='right';ctx.fillText(val,padL-6,y+4);
 }
 const xy=p=>[padL+(p[0]-t0)/ts*gW,padT+(mx-p[1])/rng*gH];
 const gr=ctx.createLinearGradient(0,padT,0,padT+gH);
 gr.addColorStop(0,col+'55');gr.addColorStop(1,col+'00');
 ctx.beginPath();pts.forEach((p,i)=>{const [x,y]=xy(p);if(i)ctx.lineTo(x,y);else ctx.moveTo(x,y);});
 ctx.lineTo(xy(pts[pts.length-1])[0],padT+gH);ctx.lineTo(xy(pts[0])[0],padT+gH);ctx.closePath();
 ctx.fillStyle=gr;ctx.fill();
 ctx.beginPath();pts.forEach((p,i)=>{const [x,y]=xy(p);if(i)ctx.lineTo(x,y);else ctx.moveTo(x,y);});
 ctx.strokeStyle=col;ctx.lineWidth=2.5;ctx.stroke();
 const lp=xy(pts[pts.length-1]);ctx.fillStyle=col;ctx.beginPath();ctx.arc(lp[0],lp[1],4,0,Math.PI*2);ctx.fill();
 ctx.fillStyle='#8b9bb4';ctx.textAlign='left';ctx.fillText('-'+d.hours+' ч',padL,H-7);
 ctx.textAlign='center';ctx.fillText((d.name||'')+': '+mn.toFixed(1)+' … '+mx.toFixed(1)+' '+(d.unit||''),padL+gW/2,H-7);
 ctx.textAlign='right';ctx.fillText('сейчас',W-padR,H-7);
}
const icons={'01':'☀️','02':'🌤','03':'🌥','04':'☁️','09':'🌧','10':'🌦','11':'⛈','13':'❄️','50':'🌫'};
async function refreshSmart(){
 try{
  const r=await fetch('/api/smart',{cache:'no-store'});if(!r.ok)return;
  const s=await r.json();
  const g=el('smartgrid');g.replaceChildren();
  (s.buttons||[]).forEach(btn=>{
   const b=document.createElement('button');b.className='sm-btn'+(btn.on?' on':'');
   b.style.borderTop='3px solid '+(btn.color||'#38bdf8');
   b.textContent=btn.label||('Кнопка '+(btn.i+1));
   b.onclick=()=>pressSmart(btn.i);
   g.appendChild(b);
  });
  const ig=el('smartinfo');const infos=(s.info||[]).filter(x=>x.label);
  if(infos.length){
   ig.style.display='';ig.replaceChildren();
   infos.forEach(inf=>{
    const d=document.createElement('div');d.className='info-tile';
    const l=document.createElement('span');l.textContent=inf.label;
    const v=document.createElement('b');v.textContent=inf.has?(inf.val+(inf.unit?' '+inf.unit:'')):'—';
    d.append(l,v);ig.appendChild(d);
   });
  }else ig.style.display='none';
  const t=s.timer||{};
  if(t.ringing)show('tmval','🔔 ГОТОВО!');
  else if(t.running){const mm=String(Math.floor(t.rem_s/60)).padStart(2,'0'),ss=String(t.rem_s%60).padStart(2,'0');show('tmval','⏱ '+mm+':'+ss);}
  else show('tmval','⏱ Таймер');
 }catch{}
}
async function refresh(){
 try{
  const r=await fetch('/api/state',{cache:'no-store'});if(!r.ok)throw Error();
  const d=await r.json(),w=d.weather,h=d.sensors.home||{},m=d.sensors.main||{},u=d.display;
  show('ver','v'+(d.version||'?'));
  const connected=u.mqtt.startsWith('подключено');
  show('mqtt',connected?'MQTT ✓':u.mqtt==='выключено'?'MQTT выкл':'MQTT …');
  el('mqtt').title=u.mqtt;el('mqtt').className=connected?'badge ok':'badge';
  synced=u.epoch>1600000000;offset=u.epoch*1000-Date.now();zone=u.zone;tick();
  if(!synced)show('date','Время не синхронизировано');
  show('signal',u.rssi+' dBm');el('signal').className='badge ok';show('ssid',u.ssid);show('address',location.host+' • '+u.rssi+' dBm'+(u.wx_src?' • '+u.wx_src:''));
  el('bars').replaceChildren();for(let i=0;i<4;i++){const bar=document.createElement('i');bar.style.height=(8+3*i)+'px';bar.className=i<1+(u.rssi>-75)+(u.rssi>-67)+(u.rssi>-55)?'on':'';el('bars').append(bar)}
  Array.from(el('screens').children).forEach((b,i)=>b.classList.toggle('on',i===u.mode));
  Array.from(el('wxthemes').children).forEach((b,i)=>b.classList.toggle('on',i===u.wx_theme));
  if(el('uithemes'))Array.from(el('uithemes').children).forEach((b,i)=>b.classList.toggle('on',i===(u.ui_theme||0)));
  Array.from(el('clklays').children).forEach((b,i)=>b.classList.toggle('on',i===u.clock_layout));
  awayState=!!u.away;if(el('awaybtn')){el('awaybtn').classList.toggle('on',awayState);el('awaybtn').textContent=awayState?'☀ Вкл. экран':'🌙 Никого нет';}
  const v4=d.v4||{};
  if(el('dndbtn'))el('dndbtn').classList.toggle('on',!!v4.dnd);
  if(el('redbtn'))el('redbtn').classList.toggle('on',!!v4.red_night);
  if(el('lockbtn'))el('lockbtn').classList.toggle('on',!!v4.child_lock);
  const v3=d.v3||{};
  const ab=el('airbadge');
  if(Number.isFinite(v3.aqi)||Number.isFinite(v3.co2)){
   ab.style.display='';
   let s='🌬';if(Number.isFinite(v3.aqi))s+=' AQI '+v3.aqi;if(Number.isFinite(v3.co2))s+=' · CO2 '+v3.co2;
   ab.textContent=s;
  }else ab.style.display='none';
  const fb=el('finbadge');
  if(Number.isFinite(v3.usd)||Number.isFinite(v3.btc)){
   fb.style.display='';
   let s='💱';if(Number.isFinite(v3.usd))s+=' $ '+v3.usd.toFixed(1)+'₽';if(Number.isFinite(v3.btc))s+=' · BTC $'+Math.round(v3.btc);
   fb.textContent=s;
  }else fb.style.display='none';
  el('brightness').disabled=false;if(document.activeElement!==el('brightness')){el('brightness').value=u.brightness;show('level',u.brightness+'%')}
  show('status','онлайн');show('temp',fmt(h.temp,'°'));show('humidity',fmt(h.humidity,'%'));show('pressure',(h.pressure_hpa||m.pressure_hpa)?fmt((h.pressure_hpa||m.pressure_hpa)*0.750062,' мм'):fmt(w.pressure_mmhg,' мм'));
  show('place','🌤 Погода · '+u.city);show('outside',fmt(w.temp,'°'));show('current','Сейчас · '+u.city+' '+fmt(w.temp,'°')+' • '+fmt(w.pressure_mmhg,' мм')+' • '+fmt(w.humidity,'%'));
  const kb=el('kpbadge');
  if(Number.isFinite(w.kp)){
   kb.style.display='';const st=w.kp>=5?'буря':w.kp>=4?'возбужд.':'спокойно';
   kb.textContent='🧲 Kp '+w.kp.toFixed(1)+' · '+st;
   kb.style.borderColor=w.kp>=5?'rgba(248,113,113,.55)':w.kp>=4?'rgba(251,191,36,.5)':'rgba(52,211,153,.4)';
  }else kb.style.display='none';
  const adv=el('advice');
  if(w.advice){adv.style.display='';adv.textContent='💡 '+w.advice;}else adv.style.display='none';
  el('forecast').replaceChildren();['Сегодня','Завтра','+2 дня'].forEach((label,i)=>{
   const day=w.days[i]||{},box=document.createElement('div');box.className='fc-day';
   for(const [cls,t] of [['d',label],['ico',icons[String(day.icon).slice(0,2)]||'—'],['tp',fmt(day.tmin,'°')+' / '+fmt(day.tmax,'°')]]){
    const row=document.createElement('div');row.className=cls;row.textContent=t;box.append(row)
   }el('forecast').append(box)
  });
  if(el('bushost')&&document.activeElement!==el('bushost')&&u.bushost)el('bushost').value=u.bushost;
  if(el('busport')&&document.activeElement!==el('busport')&&u.busport)el('busport').value=u.busport;
  if(el('buscity')&&document.activeElement!==el('buscity')&&u.buscity)el('buscity').value=u.buscity;
  renderBus(d);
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
refresh();setTimeout(refreshSmart,220);setTimeout(refreshV3,480);setTimeout(refreshHist,750);setInterval(refresh,5000);setInterval(refreshSmart,3000);setInterval(refreshV3,15000);setInterval(refreshHist,30000);setInterval(tick,1000);
</script></body></html>)HTML";
