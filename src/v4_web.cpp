#include "v4_data.h"
#include "web_psram.h"
#include "config.h"
#include "settings.h"
#include "integrations.h"
#include "telegram.h"
#include "audio_engine.h"
#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include <SD.h>

static String escH(const String& s) {
  String o; o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else if (c == '\'') o += "&#39;";
    else o += c;
  }
  return o;
}

static bool safeSdPath(const String& p) {
  if (!p.startsWith("/")) return false;
  if (p.indexOf("..") >= 0) return false;
  if (p.length() > 96) return false;
  return true;
}

static String buildNav(const char* active) {
  String h;
  h += "<nav class='nav'>"
       "<a href='/'>🏠 Дашборд</a>"
       "<a href='/settings'>⚙ Настройки</a>"
       "<a href='/settings/v4'"; if (strcmp(active, "v4") == 0) h += " class='active'"; h += ">✨ Модули v4</a>"
       "<a href='/settings/v3'>✨ v3</a>"
       "<a href='/sd'"; if (strcmp(active, "sd") == 0) h += " class='active'"; h += ">💾 SD-карта</a>"
       "<a href='/logs'"; if (strcmp(active, "logs") == 0) h += " class='active'"; h += ">📜 Журнал</a>"
       "<a href='/update'>🔄 OTA и бэкап</a>"
       "</nav>";
  return h;
}

static PsramHtml buildV4SettingsPage(const String& notice) {
  V4Flags fl; v4FlagsGet(fl);
  V4EnergyCfg ec; V4EnergyLive el; v4EnergyGet(ec, el);
  V4Sticker sk; v4StickerGet(sk);

  PsramHtml h;
  h.reserve(32768);
  h += "<!DOCTYPE html><html lang='ru'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
       "<title>SKYCAST v4.2 — Новые модули</title><link rel='stylesheet' href='/style.css'>"
       "<style>.row2{display:grid;grid-template-columns:1fr 1fr;gap:8px}.row3{display:grid;grid-template-columns:1fr 1fr 1fr;gap:6px}"
       "@media(max-width:480px){.row2,.row3{grid-template-columns:1fr}}.sm-in{padding:7px 9px!important;font-size:13px!important}"
       ".ok{background:#1d4d2b;border-radius:10px;padding:10px;margin:10px 0}</style></head><body><main class='wrap'>";
  h += buildNav("v4");
  h += "<h1>✨ Модули SKYCAST v4.2</h1>";
  if (notice.length()) h += "<div class='ok'>" + escH(notice) + "</div>";

  // 0A) iOS StandBy, Ночная шторка и Dynamic Island
  h += "<form method='POST' action='/settings/v4'>";
  h += "<div class='card'><div class='card-h'><span class='card-t'>🍎 iOS StandBy, Ночная шторка и Dynamic Island</span>"
       "<button type='button' class='hist-tab' onclick=\"fetch('/api/cmd?c=wxtheme&v=5').then(()=>fetch('/api/cmd?c=main'))\">▶ Включить iOS</button></div>";
  h += "<div class='field'><label class='lbl'>Подстиль темы iOS StandBy (также переключается тапом по часам)</label><select name='iosSt'>"
       "<option value='0'" + String(fl.iosStyle == 0 ? " selected" : "") + ">1 · iOS StandBy · Стекло</option>"
       "<option value='1'" + String(fl.iosStyle == 1 ? " selected" : "") + ">2 · iOS Lock Screen (4 виджета)</option>"
       "<option value='2'" + String(fl.iosStyle == 2 ? " selected" : "") + ">3 · iOS StandBy · Ночь (OLED)</option>"
       "</select></div>";
  h += "<label class='chk'><span>🌙 Автопереход в iOS StandBy Ночь (касание будит на 30 с)</span><input type='checkbox' name='iosNA'" + String(fl.iosNightAuto ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<label class='chk'><span>🟠 Янтарный цвет ночи (вместо красного iOS)</span><input type='checkbox' name='iosAm'" + String(fl.iosNightAmber ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<label class='chk'><span>🏝 Dynamic Island (живая капсула: таймер, автобус ≤5м, стикер, речь)</span><input type='checkbox' name='dynI'" + String(fl.dynamicIslandEn ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<div class='act-row'><button type='button' class='chip-btn' onclick=\"fetch('/api/cmd?c=ios_night&v=-1')\">🌙 Тест Ночь iOS</button>"
       "<button type='button' class='chip-btn' onclick=\"fetch('/api/cmd?c=ios_style&v=-1')\">🔄 Сменить стиль iOS</button></div></div>";

  // 0B) Голосовой брифинг через динамик
  char vmT[8], veT[8];
  snprintf(vmT, sizeof(vmT), "%02u:%02u", fl.voiceMornH, fl.voiceMornM);
  snprintf(veT, sizeof(veT), "%02u:%02u", fl.voiceEveH, fl.voiceEveM);
  h += "<div class='card'><div class='card-h'><span class='card-t'>🔊 Голосовой брифинг через динамик (Wi-Fi TTS)</span>"
       "<button type='button' class='hist-tab' onclick=\"fetch('/api/cmd?c=speak')\">🔊 Озвучить сейчас</button></div>";
  h += "<p class='hint'>Работает по Wi-Fi даже без SD-карты. В тихие часы (DND) расписание молчит, ручной запуск работает всегда.</p>";
  h += "<label class='chk'><span>☀ Утренний брифинг (погода, улица, дом, совет, автобус)</span><input type='checkbox' name='vmE'" + String(fl.voiceMornEn ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<label class='chk'><span>🌙 Вечерний брифинг (прогноз на завтра)</span><input type='checkbox' name='veE'" + String(fl.voiceEveEn ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<div class='row2'><div class='field'><label class='lbl'>Время утреннего брифинга</label><input type='time' name='vmT' value='" + String(vmT) + "'></div>"
       "<div class='field'><label class='lbl'>Время вечернего брифинга</label><input type='time' name='veT' value='" + String(veT) + "'></div></div>";
  h += "<label class='chk'><span>⏰ Озвучивать сводку после выключения будильника</span><input type='checkbox' name='vAlm'" + String(fl.voiceAfterAlarm ? " checked" : "") + "><span class='sw'></span></label>";
  h += "</div>";

  // 0C) Праздничный экран-заставка «Фейерверк»
  char fwF[8], fwT[8];
  snprintf(fwF, sizeof(fwF), "%02u:%02u", fl.fwFromMin / 60, fl.fwFromMin % 60);
  snprintf(fwT, sizeof(fwT), "%02u:%02u", fl.fwTillMin / 60, fl.fwTillMin % 60);
  h += "<div class='card'><div class='card-h'><span class='card-t'>🎆 Праздничный экран «Фейерверк» (чёрный фон)</span>"
       "<button type='button' class='hist-tab' onclick=\"fetch('/api/cmd?c=fireworks')\">🎆 Запустить сейчас</button></div>";
  h += "<label class='chk'><span>Включить автозапуск фейерверка по праздникам (в 00:00)</span><input type='checkbox' name='fwE'" + String(fl.fwEn ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<div class='row2'><div class='field'><label class='lbl'>Длительность показа (сек)</label><input type='number' min='10' max='240' name='fwDur' value='" + String(fl.fwDurSec) + "'></div>"
       "<div class='field'><label class='lbl'>Своя надпись (2-я строка)</label><input type='text' name='fwCap' maxlength='47' value='" + escH(fl.fwCaption) + "' placeholder='С Новым годом!'></div></div>";
  h += "<label class='chk'><span>🕒 Ограничить показ окном времени суток</span><input type='checkbox' name='fwTE'" + String(fl.fwTimeOn ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<div class='row2'><div class='field'><label class='lbl'>Показывать с</label><input type='time' name='fwFr' value='" + String(fwF) + "'></div>"
       "<div class='field'><label class='lbl'>до</label><input type='time' name='fwTl' value='" + String(fwT) + "'></div></div>";
  h += "<div class='line-block'><div class='line-title'>Какие праздники включают салют:</div>";
  for (int i = 0; i < V4_HOLIDAY_PRESET_COUNT; i++) {
    bool on = (fl.fwMask & (1U << i)) != 0;
    h += "<label class='chk'><span>" + String(V4_HOLIDAY_PRESETS[i].label) + "</span><input type='checkbox' name='fwh" + String(i) + "'" + String(on ? " checked" : "") + "><span class='sw'></span></label>";
  }
  h += "</div></div>";

  // 1) Быстрые режимы: DND, Защита от детей, Красный ночной фильтр, Авто-бэкап, Умные алерты
  h += "<div class='card'><div class='card-h'><span class='card-t'>🌙 Режимы, DND, Замок и Красный фильтр</span></div>";
  h += "<label class='chk'><span>🔕 Не беспокоить (ручной)</span><input type='checkbox' name='dndM'" + String(fl.dndManual ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<label class='chk'><span>🔕 Тихие часы по расписанию</span><input type='checkbox' name='dndS'" + String(fl.dndSchedEn ? " checked" : "") + "><span class='sw'></span></label>";
  char t1[8], t2[8];
  snprintf(t1, sizeof(t1), "%02d:%02d", fl.dndStartMin / 60, fl.dndStartMin % 60);
  snprintf(t2, sizeof(t2), "%02d:%02d", fl.dndEndMin / 60, fl.dndEndMin % 60);
  h += "<div class='row2'><div class='field'><label class='lbl'>Начало тихих часов</label><input type='time' name='dndB' value='" + String(t1) + "'></div>"
       "<div class='field'><label class='lbl'>Конец тихих часов</label><input type='time' name='dndE' value='" + String(t2) + "'></div></div>";
  h += "<label class='chk'><span>🔒 Защита от детей (блокировка тачскрина)</span><input type='checkbox' name='lock'" + String(fl.childLock ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<div class='field'><label class='lbl'>PIN разблокировки (4 цифры, пусто = удержание 3 сек)</label>"
       "<input type='text' name='pin' maxlength='4' pattern='[0-9]{0,4}' value='" + escH(fl.childPin) + "' placeholder='например 1234'></div>";
  h += "<label class='chk'><span>🔴 Красный ночной фильтр («режим кабины»)</span><input type='checkbox' name='redM'" + String(fl.redManual ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<label class='chk'><span>🔴 Включать красный фильтр автоматически ночью</span><input type='checkbox' name='redN'" + String(fl.redAutoNight ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<label class='chk'><span>💾 Авто-бэкап настроек в Telegram (раз в неделю, Вс 04:00)</span><input type='checkbox' name='tgB'" + String(fl.tgAutoBackupEn ? " checked" : "") + "><span class='sw'></span></label>";
  h += "</div>";

  // 2) Расписание экранов по времени суток
  h += "<div class='card'><div class='card-h'><span class='card-t'>🕒 Расписание экранов по времени суток</span></div>";
  h += "<label class='chk'><span>Включить расписание Утро / День / Ночь</span><input type='checkbox' name='schE'" + String(fl.schedEn ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<p class='hint'>Утро: Погода, 24ч, Транспорт, Планы, Покупки. День: общая карусель из /settings. Ночь: Погода, Часы, Дома.</p>";
  const char* pNm[3] = {"Утро (часы)", "День (часы)", "Ночь (часы)"};
  for (int i = 0; i < V4_SCHED_PERIODS; i++) {
    h += "<div class='row2'><div class='field'><label class='lbl'>" + String(pNm[i]) + " с</label><input type='number' min='0' max='23' name='ps" + String(i) + "' value='" + String(fl.periods[i].startH) + "'></div>"
         "<div class='field'><label class='lbl'>до</label><input type='number' min='0' max='23' name='pe" + String(i) + "' value='" + String(fl.periods[i].endH) + "'></div></div>";
  }
  h += "</div>";

  // 3) Умные метео- и домашние алерты
  h += "<div class='card'><div class='card-h'><span class='card-t'>🚨 Умные метео- и домашние алерты</span></div>";
  h += "<label class='chk'><span>📉 Скачок давления за 3 ч</span><input type='checkbox' name='apE'" + String(fl.alertPresEn ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<div class='field'><label class='lbl'>Порог скачка давления (мм рт. ст.)</label><input type='number' min='2' max='15' name='apM' value='" + String(fl.alertPresMm) + "'></div>";
  h += "<label class='chk'><span>❄️ Вечернее предупреждение о заморозках / гололёде</span><input type='checkbox' name='afE'" + String(fl.alertFrostEn ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<label class='chk'><span>🪟 Окно открыто в холод (MQTT HA)</span><input type='checkbox' name='awE'" + String(fl.alertWinEn ? " checked" : "") + "><span class='sw'></span></label>";
  h += "<div class='field'><label class='lbl'>MQTT-топик датчика окна (on/open)</label><input type='text' name='awT' value='" + escH(fl.alertWinTopic) + "' placeholder='home/window/state'></div>";
  h += "<div class='row2'><div class='field'><label class='lbl'>Если на улице ниже (°C)</label><input type='number' step='0.5' name='awC' value='" + String(fl.alertWinColdC, 1) + "'></div>"
       "<div class='field'><label class='lbl'>Открыто дольше (мин)</label><input type='number' min='1' max='120' name='awM' value='" + String(fl.alertWinMin) + "'></div></div>";
  h += "</div>";

  // 4) Семейный стикер
  h += "<div class='card'><div class='card-h'><span class='card-t'>📌 Семейный стикер на экране</span></div>";
  h += "<p class='hint'>Также отправляется из Telegram командой <code>/note Текст стикера</code>. На станции есть кнопка «Прочитано» с ответом в Telegram.</p>";
  h += "<div class='row2'><div class='field'><label class='lbl'>От кого</label><input type='text' name='skS' maxlength='27' value='" + escH(sk.active ? sk.sender : "") + "' placeholder='Мама'></div>"
       "<div class='field'><label class='lbl'>Текст стикера (пусто = убрать)</label><input type='text' name='skT' maxlength='139' value='" + escH(sk.active ? sk.text : "") + "' placeholder='Суп на плите!'></div></div>";
  h += "</div>";

  // 5) «Кто дома» (HA person.* MQTT)
  h += "<div class='card'><div class='card-h'><span class='card-t'>👨‍👩‍👧‍👦 Кто дома (до 6 человек, MQTT HA)</span></div>";
  for (int i = 0; i < V4_FAMILY_MAX; i++) {
    V4FamilyMember fm; v4FamilyGet(i, fm);
    h += "<div class='line-block'><div class='row3'>"
         "<input class='sm-in' type='text' name='fn" + String(i) + "' maxlength='23' value='" + escH(fm.name) + "' placeholder='Имя #" + String(i + 1) + "'>"
         "<input class='sm-in' type='text' name='fs" + String(i) + "' maxlength='79' value='" + escH(fm.stateTopic) + "' placeholder='топик статуса (home/away)'>"
         "<input class='sm-in' type='text' name='fb" + String(i) + "' maxlength='79' value='" + escH(fm.battTopic) + "' placeholder='топик батареи (%)'>"
         "</div></div>";
  }
  h += "</div>";

  // 6) Электричество и счётчики
  h += "<div class='card'><div class='card-h'><span class='card-t'>⚡ Электричество и счётчики ЖКХ (MQTT HA)</span></div>";
  h += "<div class='row2'>"
       "<div class='field'><label class='lbl'>Топик мощности (Вт)</label><input class='sm-in' type='text' name='ept' value='" + escH(ec.powerTopic) + "' placeholder='home/energy/power'></div>"
       "<div class='field'><label class='lbl'>Топик кВт·ч за сегодня</label><input class='sm-in' type='text' name='edt' value='" + escH(ec.kwhDayTopic) + "' placeholder='home/energy/day'></div>"
       "<div class='field'><label class='lbl'>Топик кВт·ч за месяц</label><input class='sm-in' type='text' name='emt' value='" + escH(ec.kwhMonTopic) + "' placeholder='home/energy/month'></div>"
       "<div class='field'><label class='lbl'>Холодная вода (м³)</label><input class='sm-in' type='text' name='ecw' value='" + escH(ec.coldWaterTopic) + "'></div>"
       "<div class='field'><label class='lbl'>Горячая вода (м³)</label><input class='sm-in' type='text' name='ehw' value='" + escH(ec.hotWaterTopic) + "'></div>"
       "<div class='field'><label class='lbl'>Газ (м³)</label><input class='sm-in' type='text' name='egs' value='" + escH(ec.gasTopic) + "'></div>"
       "<div class='field'><label class='lbl'>Тариф (руб / кВт·ч)</label><input class='sm-in' type='number' step='0.01' name='etr' value='" + String(ec.tariffRub, 2) + "'></div>"
       "<div class='field'><label class='lbl'>Алерт пика нагрузки (Вт, 0=выкл)</label><input class='sm-in' type='number' name='epk' value='" + String(ec.peakAlertW) + "'></div>"
       "</div></div>";

  // 7) Климат / Термостат HA (до 2 зон)
  h += "<div class='card'><div class='card-h'><span class='card-t'>🌡 Климат / Термостаты HA (до 2 зон)</span></div>";
  for (int i = 0; i < V4_CLIMATE_MAX; i++) {
    V4Climate cl; v4ClimateGet(i, cl);
    h += "<div class='line-block'><div class='line-title'>Зона " + String(i + 1) + "</div><div class='row2'>"
         "<input class='sm-in' type='text' name='cn" + String(i) + "' maxlength='23' value='" + escH(cl.name) + "' placeholder='Название (Гостиная)'>"
         "<input class='sm-in' type='text' name='cct" + String(i) + "' value='" + escH(cl.curTempTopic) + "' placeholder='Топик тек. T'>"
         "<input class='sm-in' type='text' name='ctt" + String(i) + "' value='" + escH(cl.targetTopic) + "' placeholder='Топик уставки T'>"
         "<input class='sm-in' type='text' name='cmt" + String(i) + "' value='" + escH(cl.modeTopic) + "' placeholder='Топик режима'>"
         "<input class='sm-in' type='text' name='cst" + String(i) + "' value='" + escH(cl.cmdTempTopic) + "' placeholder='Команда уставки T'>"
         "<input class='sm-in' type='text' name='csm" + String(i) + "' value='" + escH(cl.cmdModeTopic) + "' placeholder='Команда режима'>"
         "</div></div>";
  }
  h += "</div>";

  // 8) Обратный отсчёт до событий (до 6)
  h += "<div class='card'><div class='card-h'><span class='card-t'>⏳ Обратный отсчёт до событий (до 6)</span></div>";
  for (int i = 0; i < V4_COUNTDOWN_MAX; i++) {
    V4Countdown cd; v4CountdownGet(i, cd);
    char dval[16] = "";
    if (cd.year >= 2000 && cd.month >= 1 && cd.day >= 1) snprintf(dval, sizeof(dval), "%04u-%02u-%02u", cd.year, cd.month, cd.day);
    h += "<div class='row2' style='margin-bottom:6px'>"
         "<input class='sm-in' type='text' name='cdt" + String(i) + "' maxlength='35' value='" + escH(cd.title) + "' placeholder='Событие (Отпуск, ДР...)'>"
         "<input class='sm-in' type='date' name='cdd" + String(i) + "' value='" + String(dval) + "'>"
         "</div>";
  }
  h += "</div>";

  // 9) Регулярные платежи (до 8)
  h += "<div class='card'><div class='card-h'><span class='card-t'>💳 Регулярные платежи по числам месяца (до 8)</span></div>";
  for (int i = 0; i < V4_BILL_MAX; i++) {
    V4Bill bl; v4BillGet(i, bl);
    h += "<div class='row3' style='margin-bottom:6px'>"
         "<input class='sm-in' type='text' name='bt" + String(i) + "' maxlength='31' value='" + escH(bl.title) + "' placeholder='ЖКХ / Интернет'>"
         "<input class='sm-in' type='number' min='0' max='31' name='bd" + String(i) + "' value='" + String(bl.dueDay) + "' placeholder='Число (1..31)'>"
         "<input class='sm-in' type='number' min='0' name='ba" + String(i) + "' value='" + String(bl.amountRub) + "' placeholder='Сумма, руб'>"
         "</div>";
  }
  h += "</div>";

  // 10) Недельное расписание (Пн–Вс)
  h += "<div class='card'><div class='card-h'><span class='card-t'>📅 Недельное расписание (Пн–Вс)</span></div>";
  const char* dNm[7] = {"Понедельник", "Вторник", "Среда", "Четверг", "Пятница", "Суббота", "Воскресенье"};
  for (int i = 0; i < 7; i++) {
    char wk[96]; v4WeekGet(i, wk, sizeof(wk));
    h += "<div class='field'><label class='lbl'>" + String(dNm[i]) + "</label>"
         "<input class='sm-in' type='text' name='wk" + String(i) + "' maxlength='95' value='" + escH(wk) + "' placeholder='Секции, кружки, дела...'></div>";
  }
  h += "</div>";

  // 11) Мировое время (до 4 городов)
  h += "<div class='card'><div class='card-h'><span class='card-t'>🌍 Мировое время (до 4 городов)</span></div>";
  for (int i = 0; i < V4_WORLD_MAX; i++) {
    V4WorldCity wc; v4WorldGet(i, wc);
    h += "<div class='row3' style='margin-bottom:6px;align-items:center'>"
         "<label class='chk' style='border:0;padding:0'><span>Вкл</span><input type='checkbox' name='we" + String(i) + "'" + String(wc.enabled ? " checked" : "") + "><span class='sw'></span></label>"
         "<input class='sm-in' type='text' name='wn" + String(i) + "' maxlength='23' value='" + escH(wc.name) + "' placeholder='Город'>"
         "<input class='sm-in' type='number' step='0.5' min='-12' max='14' name='wz" + String(i) + "' value='" + String((float)wc.tzHalfHours * 0.5f, 1) + "' placeholder='UTC±ч'>"
         "</div>";
  }
  h += "</div>";

  h += "<button type='submit' class='primary'>💾 Сохранить все модули v4</button></form>";

  // Список покупок (быстрый редактор)
  h += "<div class='card'><div class='card-h'><span class='card-t'>🛒 Семейный список покупок</span>"
       "<button class='hist-tab' onclick=\"shopAct('clear')\">🧹 Очистить купленное</button></div>"
       "<div id='shoplist'></div>"
       "<div class='todo-add'><input id='shopinp' type='text' maxlength='95' placeholder='Молоко, хлеб, яблоки (можно через запятую)...' onkeydown=\"if(event.key==='Enter')addShop()\">"
       "<button class='chip-btn' onclick='addShop()'>➕</button></div></div>";
  h += "<script>async function shopAct(act,i=0,t=''){await fetch('/api/v4/shop',{method:'POST',body:new URLSearchParams({act,i:String(i),t})});loadShop();}"
       "function addShop(){const inp=document.getElementById('shopinp');const v=inp.value.trim();if(!v)return;inp.value='';shopAct('add',0,v);}"
       "async function loadShop(){const r=await fetch('/api/v4/shop');if(!r.ok)return;const d=await r.json();const box=document.getElementById('shoplist');box.replaceChildren();"
       "if(!d.items.length){box.innerHTML='<div class=hint>Список пуст — добавьте ниже или в Telegram /buy молоко, хлеб</div>';return;}"
       "d.items.forEach((it,idx)=>{const row=document.createElement('div');row.className='todo-row'+(it.b?' done':'');"
       "const ck=document.createElement('button');ck.className='hist-tab';ck.textContent=it.b?'☑':'☐';ck.onclick=()=>shopAct('toggle',idx);"
       "const sp=document.createElement('span');sp.textContent=it.t;sp.onclick=()=>shopAct('toggle',idx);"
       "const dl=document.createElement('button');dl.className='hist-tab';dl.textContent='✕';dl.onclick=()=>shopAct('del',idx);"
       "row.append(ck,sp,dl);box.append(row);});}loadShop();</script>";
  h += "</main></body></html>";
  return h;
}

static String buildSdPage() {
  String h;
  h.reserve(6000);
  h += "<!DOCTYPE html><html lang='ru'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
       "<title>SD-карта — SKYCAST</title><link rel='stylesheet' href='/style.css'>"
       "<style>.f-row{display:flex;align-items:center;gap:8px;padding:8px 10px;border-radius:10px;background:rgba(9,13,24,.55);border:1px solid var(--bd);margin-bottom:6px;font-size:13.5px}"
       ".f-nm{flex:1;word-break:break-all}.f-sz{color:var(--mut);font-size:12px;white-space:nowrap}</style></head><body><main class='wrap'>";
  h += buildNav("sd");
  h += "<h1>💾 Менеджер SD-карты</h1>";
  if (!audioSdReady()) {
    h += "<div class='card'><div class='card-h'><span class='card-t'>SD-карта не обнаружена</span></div>"
         "<p class='hint'>Вставьте карту microSD (FAT32) с папками <code>/photos</code>, <code>/alarms</code>, <code>/ambient</code>, <code>/22</code> и перезагрузите станцию.</p></div>";
  } else {
    h += "<div class='card'><div class='card-h'><span class='card-t'>📂 Папки на SD-карте</span>"
         "<button class='hist-tab' onclick=\"fetch('/api/sd/stop',{method:'POST'})\">⏹ Стоп звук</button></div>"
         "<div class='act-row' style='margin-top:0'>"
         "<button class='chip-btn' onclick=\"openDir('/')\">/</button>"
         "<button class='chip-btn' onclick=\"openDir('/photos')\">/photos</button>"
         "<button class='chip-btn' onclick=\"openDir('/alarms')\">/alarms</button>"
         "<button class='chip-btn' onclick=\"openDir('/ambient')\">/ambient</button>"
         "<button class='chip-btn' onclick=\"openDir('/22')\">/22</button>"
         "<button class='chip-btn' onclick=\"openDir('/12')\">/12</button>"
         "</div><div class='sub' id='curdir' style='margin:10px 0'>Текущая папка: /</div>"
         "<div id='flist'>Загрузка...</div></div>";

    h += "<div class='card'><div class='card-h'><span class='card-t'>⬆ Загрузить файл в текущую папку</span></div>"
         "<input type='file' id='upf' style='margin-bottom:8px'>"
         "<button class='primary' onclick='uploadFile()'>Загрузить на SD-карту</button>"
         "<div id='upst' class='hint' style='margin-top:8px'></div></div>";

    h += "<script>let curDir='/';"
         "function fmtSz(b){return b>=1048576?(b/1048576).toFixed(1)+' МБ':b>=1024?(b/1024).toFixed(1)+' КБ':b+' Б';}"
         "async function openDir(d){curDir=d;document.getElementById('curdir').textContent='Текущая папка: '+d;"
         "const r=await fetch('/api/sd/list?dir='+encodeURIComponent(d),{cache:'no-store'});"
         "const box=document.getElementById('flist');box.replaceChildren();"
         "if(!r.ok){box.innerHTML='<div class=hint>Папка не найдена (будет создана при загрузке файла)</div>';return;}"
         "const data=await r.json();if(!data.items.length){box.innerHTML='<div class=hint>Папка пуста</div>';return;}"
         "data.items.forEach(it=>{const row=document.createElement('div');row.className='f-row';"
         "const nm=document.createElement('span');nm.className='f-nm';nm.textContent=(it.dir?'📁 ':'📄 ')+it.name;"
         "if(it.dir){nm.style.cursor='pointer';nm.onclick=()=>openDir((curDir==='/'?'':curDir)+'/'+it.name);}"
         "const sz=document.createElement('span');sz.className='f-sz';sz.textContent=it.dir?'папка':fmtSz(it.size);"
         "row.append(nm,sz);"
         "if(!it.dir){const p=(curDir==='/'?'':curDir)+'/'+it.name;"
         "if(/\\.(mp3|wav)$/i.test(it.name)){const pb=document.createElement('button');pb.className='hist-tab';pb.textContent='▶';pb.onclick=()=>fetch('/api/sd/play?p='+encodeURIComponent(p),{method:'POST'});row.append(pb);}"
         "const dl=document.createElement('button');dl.className='hist-tab';dl.textContent='🗑';dl.onclick=async()=>{if(!confirm('Удалить '+it.name+'?'))return;await fetch('/api/sd/delete?p='+encodeURIComponent(p),{method:'POST'});openDir(curDir);};row.append(dl);}"
         "box.append(row);});}"
         "async function uploadFile(){const f=document.getElementById('upf').files[0];if(!f)return;"
         "const st=document.getElementById('upst');st.textContent='Загрузка '+f.name+'...';"
         "const fd=new FormData();fd.append('file',f,f.name);"
         "const r=await fetch('/api/sd/upload?dir='+encodeURIComponent(curDir),{method:'POST',body:fd});"
         "st.textContent=r.ok?'Готово: '+f.name:'Ошибка загрузки ('+r.status+')';if(r.ok)openDir(curDir);}"
         "openDir('/');</script>";
  }
  h += "</main></body></html>";
  return h;
}

static String buildLogsPage() {
  String h;
  h.reserve(4000);
  h += "<!DOCTYPE html><html lang='ru'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
       "<title>Журнал событий — SKYCAST</title><link rel='stylesheet' href='/style.css'>"
       "<style>.logbox{background:#050810;border:1px solid var(--bd);border-radius:12px;padding:10px;max-height:65vh;overflow:auto;font-family:ui-monospace,monospace;font-size:12.5px;line-height:1.5}"
       ".ll{padding:2px 0;border-bottom:1px solid rgba(148,163,184,.08)}.lt{color:#64748b;margin-right:8px}.lc{display:inline-block;min-width:52px;font-weight:700;margin-right:6px;color:#38bdf8}"
       ".lc.ALERT{color:#f87171}.lc.TG{color:#34d399}.lc.MQTT{color:#c084fc}.lc.WX{color:#fbbf24}.lc.BOOT{color:#f472b6}</style></head><body><main class='wrap'>";
  h += buildNav("logs");
  h += "<h1>📜 Живой журнал событий (PSRAM)</h1>"
       "<div class='card'><div class='act-row' style='margin-top:0;margin-bottom:10px' id='cats'>"
       "<button class='chip-btn on' onclick=\"setCat('',this)\">Все</button>"
       "<button class='chip-btn' onclick=\"setCat('BOOT',this)\">BOOT</button>"
       "<button class='chip-btn' onclick=\"setCat('WX',this)\">WX</button>"
       "<button class='chip-btn' onclick=\"setCat('MQTT',this)\">MQTT</button>"
       "<button class='chip-btn' onclick=\"setCat('TG',this)\">TG</button>"
       "<button class='chip-btn' onclick=\"setCat('ALERT',this)\">ALERT</button>"
       "<button class='chip-btn' onclick=\"setCat('UI',this)\">UI</button>"
       "<button class='chip-btn' onclick=\"clearLogs()\" style='margin-left:auto'>🗑 Очистить</button>"
       "</div><div class='logbox' id='logbox'>Загрузка...</div></div>"
       "<script>let curCat='';function setCat(c,b){curCat=c;document.querySelectorAll('#cats .chip-btn').forEach(x=>x.classList.remove('on'));if(b)b.classList.add('on');loadLogs();}"
       "async function clearLogs(){await fetch('/api/logs/clear',{method:'POST'});loadLogs();}"
       "async function loadLogs(){try{const r=await fetch('/api/logs'+(curCat?'?cat='+curCat:''),{cache:'no-store'});if(!r.ok)return;"
       "const d=await r.json();const box=document.getElementById('logbox');box.replaceChildren();"
       "if(!d.lines.length){box.innerHTML='<div class=hint>Записей пока нет</div>';return;}"
       "d.lines.slice().reverse().forEach(ln=>{const row=document.createElement('div');row.className='ll';"
       "const t=document.createElement('span');t.className='lt';t.textContent=ln.t;"
       "const c=document.createElement('span');c.className='lc '+ln.c;c.textContent=ln.c;"
       "const m=document.createElement('span');m.textContent=ln.m;row.append(t,c,m);box.append(row);});}catch{}}"
       "loadLogs();setInterval(loadLogs,3000);</script></main></body></html>";
  return h;
}

static bool parseHM4(const String& s, uint16_t& outMin) {
  int c = s.indexOf(':');
  if (c < 1) return false;
  int hh = s.substring(0, c).toInt();
  int mm = s.substring(c + 1).toInt();
  if (hh < 0 || hh > 23 || mm < 0 || mm > 59) return false;
  outMin = (uint16_t)(hh * 60 + mm);
  return true;
}

static File s_sdUploadFile;

void v4RegisterWeb(AsyncWebServer& srv) {
  // Страница настроек /settings/v4
  srv.on("/settings/v4", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    buildV4SettingsPage(r->hasParam("ok") ? "Настройки v4 сохранены!" : "").send(r);
  });

  srv.on("/settings/v4", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    auto has = [&](const char* n) { return r->hasParam(n, true); };
    auto P   = [&](const char* n) -> String { return has(n) ? r->getParam(n, true)->value() : String(); };

    V4Flags fl; v4FlagsGet(fl);
    fl.dndManual    = has("dndM");
    fl.dndSchedEn   = has("dndS");
    parseHM4(P("dndB"), fl.dndStartMin);
    parseHM4(P("dndE"), fl.dndEndMin);
    fl.childLock    = has("lock");
    String pin = P("pin"); pin.trim();
    strlcpy(fl.childPin, pin.c_str(), sizeof(fl.childPin));
    fl.redManual    = has("redM");
    fl.redAutoNight = has("redN");
    fl.tgAutoBackupEn = has("tgB");
    fl.schedEn      = has("schE");
    for (int i = 0; i < V4_SCHED_PERIODS; i++) {
      String ks = String("ps") + i, ke = String("pe") + i;
      if (has(ks.c_str())) fl.periods[i].startH = (uint8_t)constrain(P(ks.c_str()).toInt(), 0, 23);
      if (has(ke.c_str())) fl.periods[i].endH   = (uint8_t)constrain(P(ke.c_str()).toInt(), 0, 23);
    }
    fl.alertPresEn  = has("apE");
    if (has("apM")) fl.alertPresMm = (uint8_t)constrain(P("apM").toInt(), 2, 15);
    fl.alertFrostEn = has("afE");
    fl.alertWinEn   = has("awE");
    String awt = P("awT"); awt.trim();
    strlcpy(fl.alertWinTopic, awt.c_str(), sizeof(fl.alertWinTopic));
    if (has("awC")) { String v = P("awC"); v.replace(",", "."); fl.alertWinColdC = v.toFloat(); }
    if (has("awM")) fl.alertWinMin = (uint8_t)constrain(P("awM").toInt(), 1, 120);

    // v4.2: iOS StandBy, Ночная шторка, Dynamic Island, Голосовой брифинг, Фейерверк
    if (has("iosSt")) fl.iosStyle = (uint8_t)constrain(P("iosSt").toInt(), 0, 2);
    fl.iosNightAuto    = has("iosNA");
    fl.iosNightAmber   = has("iosAm");
    fl.dynamicIslandEn = has("dynI");
    fl.voiceMornEn     = has("vmE");
    fl.voiceEveEn      = has("veE");
    fl.voiceAfterAlarm = has("vAlm");
    uint16_t vmMin = 0, veMin = 0;
    if (parseHM4(P("vmT"), vmMin)) { fl.voiceMornH = vmMin / 60; fl.voiceMornM = vmMin % 60; }
    if (parseHM4(P("veT"), veMin)) { fl.voiceEveH  = veMin / 60; fl.voiceEveM  = veMin % 60; }
    fl.fwEn     = has("fwE");
    fl.fwTimeOn = has("fwTE");
    parseHM4(P("fwFr"), fl.fwFromMin);
    parseHM4(P("fwTl"), fl.fwTillMin);
    if (has("fwDur")) fl.fwDurSec = (uint8_t)constrain(P("fwDur").toInt(), 10, 240);
    if (has("fwCap")) {
      String fc = P("fwCap"); fc.trim();
      if (fc.length()) strlcpy(fl.fwCaption, fc.c_str(), sizeof(fl.fwCaption));
    }
    uint16_t fwm = 0;
    for (int i = 0; i < V4_HOLIDAY_PRESET_COUNT; i++) {
      if (has((String("fwh") + i).c_str())) fwm |= (1U << i);
    }
    fl.fwMask = fwm;
    v4FlagsSet(fl);

    // Стикер
    String skT = P("skT"); skT.trim();
    String skS = P("skS"); skS.trim();
    v4StickerSet(skS.c_str(), skT.c_str());

    // Семья
    for (int i = 0; i < V4_FAMILY_MAX; i++) {
      String fn = P((String("fn") + i).c_str()); fn.trim();
      String fs = P((String("fs") + i).c_str()); fs.trim();
      String fb = P((String("fb") + i).c_str()); fb.trim();
      v4FamilySetCfg(i, fn.c_str(), fs.c_str(), fb.c_str());
    }
    // Энергия
    V4EnergyCfg ec; V4EnergyLive el; v4EnergyGet(ec, el);
    auto cpT = [&](const char* k, char* dst, size_t n) { String v = P(k); v.trim(); strlcpy(dst, v.c_str(), n); };
    cpT("ept", ec.powerTopic, sizeof(ec.powerTopic));
    cpT("edt", ec.kwhDayTopic, sizeof(ec.kwhDayTopic));
    cpT("emt", ec.kwhMonTopic, sizeof(ec.kwhMonTopic));
    cpT("ecw", ec.coldWaterTopic, sizeof(ec.coldWaterTopic));
    cpT("ehw", ec.hotWaterTopic, sizeof(ec.hotWaterTopic));
    cpT("egs", ec.gasTopic, sizeof(ec.gasTopic));
    if (has("etr")) { String v = P("etr"); v.replace(",", "."); ec.tariffRub = max(0.0f, v.toFloat()); }
    if (has("epk")) ec.peakAlertW = max(0, (int)P("epk").toInt());
    v4EnergySetCfg(ec);

    // Климат
    for (int i = 0; i < V4_CLIMATE_MAX; i++) {
      V4Climate cl; v4ClimateGet(i, cl);
      cpT((String("cn") + i).c_str(),  cl.name, sizeof(cl.name));
      cpT((String("cct") + i).c_str(), cl.curTempTopic, sizeof(cl.curTempTopic));
      cpT((String("ctt") + i).c_str(), cl.targetTopic, sizeof(cl.targetTopic));
      cpT((String("cmt") + i).c_str(), cl.modeTopic, sizeof(cl.modeTopic));
      cpT((String("cst") + i).c_str(), cl.cmdTempTopic, sizeof(cl.cmdTempTopic));
      cpT((String("csm") + i).c_str(), cl.cmdModeTopic, sizeof(cl.cmdModeTopic));
      v4ClimateSetCfg(i, cl);
    }
    // Обратный отсчёт
    for (int i = 0; i < V4_COUNTDOWN_MAX; i++) {
      String tt = P((String("cdt") + i).c_str()); tt.trim();
      String dd = P((String("cdd") + i).c_str()); dd.trim();
      int y = 0, m = 0, d = 0;
      if (dd.length() >= 8) sscanf(dd.c_str(), "%d-%d-%d", &y, &m, &d);
      if (!tt.length() || y < 2000 || m < 1 || m > 12 || d < 1 || d > 31) v4CountdownSet(i, "", 0, 0, 0);
      else v4CountdownSet(i, tt.c_str(), (uint16_t)y, (uint8_t)m, (uint8_t)d);
    }
    // Платежи
    for (int i = 0; i < V4_BILL_MAX; i++) {
      String tt = P((String("bt") + i).c_str()); tt.trim();
      int dd = P((String("bd") + i).c_str()).toInt();
      int aa = P((String("ba") + i).c_str()).toInt();
      v4BillSet(i, tt.c_str(), (uint8_t)constrain(dd, 0, 31), (uint32_t)max(0, aa));
    }
    // Неделя
    for (int i = 0; i < 7; i++) {
      String w = P((String("wk") + i).c_str()); w.trim();
      v4WeekSet(i, w.c_str());
    }
    // Мировое время
    for (int i = 0; i < V4_WORLD_MAX; i++) {
      bool en = has((String("we") + i).c_str());
      String nm = P((String("wn") + i).c_str()); nm.trim();
      String zs = P((String("wz") + i).c_str()); zs.replace(",", ".");
      int8_t hz = (int8_t)constrain((int)lroundf(zs.toFloat() * 2.0f), -24, 28);
      v4WorldSet(i, en, nm.c_str(), hz);
    }
    r->redirect("/settings/v4?ok=1");
  });

  // API покупок
  srv.on("/api/v4/shop", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    JsonDocument doc;
    JsonArray arr = doc["items"].to<JsonArray>();
    int n = v4ShopCount();
    for (int i = 0; i < n; i++) {
      V4ShopItem it;
      if (v4ShopGet(i, it)) {
        JsonObject o = arr.add<JsonObject>();
        o["t"] = it.text; o["b"] = it.bought;
      }
    }
    String out; serializeJson(doc, out);
    webSendPsram(r, 200, "application/json", out);
  });

  srv.on("/api/v4/shop", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    String act = r->hasParam("act", true) ? r->getParam("act", true)->value() : String();
    int idx    = r->hasParam("i", true)   ? r->getParam("i", true)->value().toInt() : 0;
    String txt = r->hasParam("t", true)   ? r->getParam("t", true)->value() : String();
    if (act == "add") v4ShopAdd(txt.c_str());
    else if (act == "toggle") v4ShopToggle(idx);
    else if (act == "del") v4ShopDelete(idx);
    else if (act == "clear") v4ShopClearBought();
    r->send(200, "application/json", "{\"ok\":true}");
  });

  // Живой журнал событий (/logs, /api/logs, /api/logs/clear)
  srv.on("/logs", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    webSendPsram(r, 200, "text/html; charset=utf-8", buildLogsPage());
  });
  srv.on("/api/logs", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    String cat = r->hasParam("cat") ? r->getParam("cat")->value() : String();
    webSendPsram(r, 200, "application/json; charset=utf-8", v4LogsJson(cat.c_str()));
  });
  srv.on("/api/logs/clear", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    v4LogClear();
    r->send(200, "application/json", "{\"ok\":true}");
  });

  // Веб-менеджер SD-карты (/sd, /api/sd/list, /api/sd/upload, /api/sd/delete, /api/sd/play, /api/sd/stop)
  srv.on("/sd", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    webSendPsram(r, 200, "text/html; charset=utf-8", buildSdPage());
  });

  srv.on("/api/sd/list", HTTP_GET, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    if (!audioSdReady()) { r->send(503, "application/json", "{\"ok\":false,\"error\":\"no sd\"}"); return; }
    String dir = r->hasParam("dir") ? r->getParam("dir")->value() : "/";
    if (!safeSdPath(dir)) { r->send(400, "application/json", "{\"ok\":false}"); return; }
    File root = SD.open(dir);
    if (!root || !root.isDirectory()) {
      if (root) root.close();
      r->send(404, "application/json", "{\"ok\":false,\"items\":[]}");
      return;
    }
    JsonDocument doc;
    doc["ok"] = true;
    JsonArray arr = doc["items"].to<JsonArray>();
    int cnt = 0;
    File entry = root.openNextFile();
    while (entry && cnt < 80) {
      String nm = entry.name();
      int sl = nm.lastIndexOf('/');
      if (sl >= 0) nm = nm.substring(sl + 1);
      if (nm.length() && !nm.startsWith(".")) {
        JsonObject o = arr.add<JsonObject>();
        o["name"] = nm;
        o["dir"]  = entry.isDirectory();
        o["size"] = (uint32_t)entry.size();
        cnt++;
      }
      entry.close();
      entry = root.openNextFile();
    }
    root.close();
    String out; serializeJson(doc, out);
    webSendPsram(r, 200, "application/json", out);
  });

  srv.on("/api/sd/upload", HTTP_POST,
    [](AsyncWebServerRequest* r) {
      if (!integrationsAuth(r)) return;
      r->send(200, "application/json", "{\"ok\":true}");
    },
    [](AsyncWebServerRequest* r, const String& filename, size_t index, uint8_t* data, size_t len, bool final) {
      if ((integrationsPasswordSet() && !integrationsCheckAuth(r)) || !audioSdReady()) return;
      if (index == 0) {
        if (s_sdUploadFile) s_sdUploadFile.close();
        String dir = r->hasParam("dir") ? r->getParam("dir")->value() : "/";
        if (!safeSdPath(dir)) return;
        if (dir != "/" && !SD.exists(dir)) SD.mkdir(dir);
        String fn = filename;
        int sl = fn.lastIndexOf('/'); if (sl >= 0) fn = fn.substring(sl + 1);
        sl = fn.lastIndexOf('\\');    if (sl >= 0) fn = fn.substring(sl + 1);
        String path = (dir == "/" ? String("/") : dir + "/") + fn;
        if (!safeSdPath(path)) return;
        s_sdUploadFile = SD.open(path, FILE_WRITE);
        v4Log("SD", "Загрузка файла %s", path.c_str());
      }
      if (s_sdUploadFile && len > 0) s_sdUploadFile.write(data, len);
      if (final && s_sdUploadFile) s_sdUploadFile.close();
    });

  srv.on("/api/sd/delete", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    if (!audioSdReady()) { r->send(503, "application/json", "{\"ok\":false}"); return; }
    String p = r->hasParam("p") ? r->getParam("p")->value() : String();
    if (!safeSdPath(p) || p == "/") { r->send(400, "application/json", "{\"ok\":false}"); return; }
    bool ok = SD.remove(p);
    if (ok) v4Log("SD", "Удалён файл %s", p.c_str());
    r->send(ok ? 200 : 404, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });

  srv.on("/api/sd/play", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    if (!audioSdReady()) { r->send(503, "application/json", "{\"ok\":false}"); return; }
    String p = r->hasParam("p") ? r->getParam("p")->value() : String();
    if (!safeSdPath(p) || !SD.exists(p)) { r->send(404, "application/json", "{\"ok\":false}"); return; }
    setAudioVolume(g_set.volChimeDay);
    playAudioFile(p);
    v4Log("SD", "Прослушивание %s", p.c_str());
    r->send(200, "application/json", "{\"ok\":true}");
  });

  srv.on("/api/sd/stop", HTTP_POST, [](AsyncWebServerRequest* r) {
    if (!integrationsAuth(r)) return;
    stopAudio();
    r->send(200, "application/json", "{\"ok\":true}");
  });
}
