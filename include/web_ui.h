#pragma once
#include <Arduino.h>

const char webUi[] PROGMEM = R"HTML(
<!doctype html>
<html lang="ru"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Контроллер охлаждения</title>
<style>
body{font:1rem system-ui,sans-serif;background:#f1f5f9;color:#152239;margin:0}
main{max-width:38rem;margin:auto;padding:1.2rem}section{background:white;border:1px solid #d5dfeb;border-radius:.75rem;padding:1rem;margin:1rem 0}
h1{font-size:1.6rem}h2{font-size:1.2rem;margin-top:0}button,select{font:inherit;padding:.45rem .7rem;margin:.2rem;border:1px solid #798aa3;border-radius:.4rem;background:white;color:inherit}
input{vertical-align:middle;max-width:50vw}button:disabled{opacity:.5}#notice{min-height:1.5em}
.remote{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:10px;width:min(100%,19rem);box-sizing:border-box;margin:1rem auto;padding:1.15rem 1rem;background:#fff2eb;border:3px solid #29334a;border-radius:1.75rem}
.remote .key{position:relative;display:grid;place-items:center;justify-self:center;width:100%;max-width:4.7rem;aspect-ratio:1;border:2px solid #3c3650;border-radius:50%;background:var(--face,#fff9f4);color:var(--ink,#18263b);font-weight:650;margin:0;padding:0;cursor:pointer}
.remote .key:focus-visible{outline:3px solid #2468c0;outline-offset:3px}.remote .key.active{outline:3px solid #315d98;outline-offset:2px}
.key .stored{position:absolute;bottom:4%;right:4%;border:1px solid #23482e;background:#e1fae8;color:#23482e;border-radius:50%;width:1.05rem;height:1.05rem;font-size:.73rem;line-height:1rem}
.remote .key:disabled{cursor:default}.ir-controls{display:flex;flex-wrap:wrap;gap:.45rem 1rem;align-items:center}.ir-controls input[type=number]{width:5rem;font:inherit}.ir-controls [hidden]{display:none}
#ir{min-height:1.5em}
</style></head>
<body><main><a href="/settings">Настройки Wi-Fi и обновление · CWC 1.4.0 Legacy</a>
<h1>Контроллер охлаждения</h1>
<p id="mode" role="status">Подключение…</p>
<section><h2>Помпа</h2><p id="pump">Подключение…</p>
<button data-command="pump on">Включить</button><button data-command="pump off">Выключить</button>
<p><label>Режим управления помпой <select id="pumpMode">
<option value="relay">Реле</option>
<option value="mosfet">MOSFET PWM</option>
</select></label></p>
<small>Выключите помпу перед сменой режима. Используйте ШИМ только с совместимой помпой.</small>
<div id="pumpControls" hidden>
<p><label>Минимальный ШИМ (%) <input id="pumpMinimum" type="number" min="1" max="100" step="1" required></label>
<button id="pumpMinimumApply">Сохранить минимум</button></p>
<p><label>PWM <input id="pumpPwm" type="range" min="70" max="100" value="100">
<output id="pumpValue" for="pumpPwm">100%</output></label>
<button id="pumpApply">Применить</button>
<span id="pumpApplied"></span></p></div></section>

<section><h2>Вентиляторы СЖО</h2><p id="fans">Подключение…</p>
<button data-command="fans on">Подать питание</button><button data-command="fans off">Отключить питание</button>
<p><label>ШИМ <input id="pwm" type="range" min="0" max="100" value="0">
<output id="value" for="pwm">0%</output></label>
<button id="apply">Применить</button></p></section>
<section><h2>Кулер корпуса</h2><p id="caseFan">Подключение…</p>
<button data-command="case on">Включить</button><button data-command="case off">Выключить</button>
<p><label>ШИМ <input id="casePwm" type="range" min="40" max="100" value="65">
<output id="caseValue" for="casePwm">65%</output></label>
<button id="caseApply">Применить</button></p></section>
<section><h2>ИК-пульт</h2>
<label><input id="record" type="checkbox"> Режим записи клавиш</label>
<p id="irHint">Выберите записанную клавишу для отправки.</p>
<div class="remote" id="remote" aria-label="21 клавиша ИК-пульта"></div>
<form class="ir-controls" id="irParams" onsubmit="return false">
  <label>Отправлять <select id="irMode"><option value="count">по числу кадров</option>
    <option value="time">по времени</option></select></label>
  <label id="countLabel">Кадров <input id="irCount" type="number" min="1" max="50" value="3" required></label>
  <label id="timeLabel" hidden>Секунд <input id="irSeconds" type="number" min="0.1" max="10" step="0.1" value="1" disabled required></label>
  <label>Пауза, мс <input id="irGap" type="number" min="30" max="500" value="60" required></label>
</form>
<p id="ir" role="status">Подключение…</p>
<button id="sample" hidden>Имитировать сигнал пульта</button>
<button id="irStop" hidden>Остановить</button></section>
<p id="notice" role="status"></p>
</main><script>
const byId = id => document.getElementById(id);
let busy = false, pendingCommand;
const editing = new Set();
const keys = [
  ['On','On','#d92442','#fff'], ['AUTO','AUTO'], ['Off','Off'],
  ['S+','S+'], ['M+','M+'], ['☀ ▲','Яркость +'],
  ['S−','S−'], ['M−','M−'], ['☀ ▼','Яркость −'],
  ['','Красная · ряд 4','#d51d39'], ['','Зелёная · ряд 4','#17624e'], ['','Фиолетовая · ряд 4','#4b2d62'],
  ['','Жёлтая · ряд 5','#efb735'], ['','Оранжевая · ряд 5','#ef762c'], ['','Красная · ряд 5','#f03239'],
  ['','Красно-оранжевая · ряд 6','#e94c2e'], ['','Синяя · ряд 6','#006dba'], ['','Фиолетовая · ряд 6','#3c3270'],
  ['','Малиновая · ряд 7','#bd1954'], ['','Зелёная · ряд 7','#287660'], ['','Белая · ряд 7','#fffdf7']
];
let irState;
const keyButtons = keys.map(([face, name, color, ink], index) => {
  const button = document.createElement('button');
  button.type = 'button';
  button.className = 'key';
  button.textContent = face;
  button.setAttribute('aria-label', name);
  if (color) button.style.setProperty('--face', color);
  if (ink) button.style.setProperty('--ink', ink);
  const mark = button.appendChild(document.createElement('span'));
  mark.textContent = '✓';
  mark.className = 'stored';
  mark.hidden = true;
  button.onclick = () => pressKey(index + 1);
  byId('remote').append(button);
  return {button, mark};
});
const errors = {
  pumpRunning:'Выключите помпу перед сменой режима.',
  pumpRange:'Выберите ШИМ в допустимом диапазоне.',empty:'В этой ячейке нет команды.', learning:'Сначала дождитесь окончания записи.',
  storage:'Хранилище недоступно.', pwm:'Выход ШИМ недоступен.', idle:'Сначала выберите клавишу для записи.',
  sending:'Дождитесь окончания передачи или нажмите «Остановить».',
  irrange:'Укажите 1–50 кадров или 0,1–10 секунд и паузу 30–500 мс.'};
function render(state) {
  byId('mode').textContent = state.emulation ? 'Эмуляция на ESP32 · GPIO не управляются' : 'Управление оборудованием';
  if (state.legacy) byId('mode').textContent += ' · Legacy Mk1 · BLE без ключа';
  byId('mode').textContent += state.bleConnected ? ' · BLE подключено' : ' · BLE без подключения';
  byId('pump').textContent = state.pump ? 'Включена' : 'Выключена';
  byId('pumpMode').value = state.pumpMode;
  byId('pumpMode').disabled = state.pump || !state.pumpPwmReady;
  byId('pumpControls').hidden = state.pumpMode !== 'mosfet';
  byId('pumpPwm').min = state.pumpMinimum;
  if (!editing.has('pumpMinimum')) byId('pumpMinimum').value = state.pumpMinimum;
  if (!editing.has('pumpPwm')) {
    byId('pumpPwm').value = state.pumpPwm;
    byId('pumpValue').textContent = state.pumpPwm + '%';
  }
  byId('pumpApplied').textContent = 'Фактически ' + state.pumpApplied + '%';
  renderFan('fans', 'pwm', 'value', state.fans, state.applied, state.pwm, state.minPwm);
  renderFan('caseFan', 'casePwm', 'caseValue', state.caseFan, state.caseApplied, state.casePwm, state.caseMinPwm);
  irState = state;
  renderRemote();
}
function renderRemote() {
  const recording = byId('record').checked;
  byId('irHint').textContent = recording
    ? 'Выберите клавишу здесь, затем нажмите ту же клавишу на физическом пульте.'
    : 'Выберите записанную клавишу для отправки. Галочка показывает, что ИК-команда сохранена.';
  if (!irState) return;
  const {ir, irKey, irSent, slots, emulation} = irState;
  const active = ir === 'waiting' || ir === 'sending';
  const name = keys[irKey - 1]?.[1] || '';
  keyButtons.forEach(({button, mark}, index) => {
    mark.hidden = !slots[index];
    button.title = keys[index][1] + (slots[index] ? ' · записано' : ' · пусто');
    button.classList.toggle('active', active && index + 1 === irKey);
  });
  byId('sample').hidden = !emulation || ir !== 'waiting';
  byId('irStop').hidden = !active;
  const statuses = {
    idle:'', waiting:emulation ? 'Нажмите «Имитировать сигнал пульта».' : 'Нажмите клавишу на пульте в течение 15 секунд.',
    saved:'Команда сохранена.', timeout:'Время записи истекло.', failed:'Не удалось сохранить команду.',
    sending:'Идёт передача. Кадров: ' + irSent + '.', sent:(emulation ? 'Имитировано кадров: ' : 'Отправлено кадров: ') + irSent + '.',
    stopped:'Остановлено.'
  };
  byId('ir').textContent = statuses[ir] ? name + ' · ' + statuses[ir] : '';
}
function pressKey(slot) {
  if (byId('record').checked) return request('learn ' + slot);
  if (!irState?.slots[slot - 1]) {
    byId('notice').textContent = 'Включите режим записи и запишите эту клавишу.';
    return;
  }
  if (!byId('irParams').reportValidity()) return;
  const mode = byId('irMode').value;
  const amount = mode === 'time' ? Math.round(Number(byId('irSeconds').value) * 1000) : byId('irCount').value;
  request(['send', slot, mode, amount, byId('irGap').value].join(' '));
}
function renderFan(status, input, output, on, applied, target, minimum) {
  byId(status).textContent = (on ? 'Включён' : 'Выключен') + ' · ШИМ ' + applied
    + '% · задано ' + target + '% · диапазон ' + minimum + '–100%';
  byId(input).min = minimum;
  if (!editing.has(input)) {
    byId(input).value = target;
    byId(output).textContent = target + '%';
  }
}
async function request(command) {
  if (busy) {
    if (command) pendingCommand = command;
    return;
  }
  busy = true;
  const buttons = document.querySelectorAll('button');
  if (command) buttons.forEach(button => button.disabled = true);
  try {
    const response = await fetch(command ? '/api/command' : '/api/status', command ? {
      method:'POST', headers:{'X-Controller-Command':'1'}, body:new URLSearchParams({command})
    } : {cache:'no-store'});
    if (!response.ok) {
      const error = await response.text();
      throw new Error(errors[error] || 'Команда не выполнена или нет доступа.');
    }
    render(await response.json());
    if (command || byId('notice').textContent === 'Связь с контроллером потеряна.') {
      byId('notice').textContent = '';
    }
  } catch (error) {
    byId('notice').textContent = command ? error.message : 'Связь с контроллером потеряна.';
  } finally {
    busy = false;
    buttons.forEach(button => button.disabled = false);
    if (pendingCommand) {
      const next = pendingCommand;
      pendingCommand = undefined;
      request(next);
    }
  }
}
document.querySelectorAll('[data-command]').forEach(button => {
  button.onclick = () => request(button.dataset.command);
});
function bindSlider(input, output, apply, command) {
  byId(input).oninput = () => {
    editing.add(input);
    byId(output).textContent = byId(input).value + '%';
  };
  byId(apply).onclick = () => {
    editing.delete(input);
    request(command + ' ' + byId(input).value);
  };
}
byId('pumpMode').onchange = () => {
  editing.delete('pumpPwm');
  request('pump mode ' + byId('pumpMode').value);
};
byId('pumpMinimum').oninput = () => editing.add('pumpMinimum');
byId('pumpMinimumApply').onclick = () => {
  const minimum = byId('pumpMinimum');
  if (!minimum.reportValidity()) return;
  editing.delete('pumpMinimum');
  editing.delete('pumpPwm');
  request('pumpmin ' + minimum.valueAsNumber);
};
bindSlider('pumpPwm', 'pumpValue', 'pumpApply', 'pumppwm');
bindSlider('pwm', 'value', 'apply', 'pwm');
bindSlider('casePwm', 'caseValue', 'caseApply', 'casepwm');
byId('record').onchange = renderRemote;
byId('irStop').onclick = () => request('irstop');
byId('sample').onclick = () => request('sample');
const irFields = ['irMode', 'irCount', 'irSeconds', 'irGap'];
function syncIrMode() {
  const timed = byId('irMode').value === 'time';
  byId('countLabel').hidden = byId('irCount').disabled = timed;
  byId('timeLabel').hidden = byId('irSeconds').disabled = !timed;
}
for (const id of irFields) {
  try {
    const saved = localStorage.getItem('cooler.' + id);
    if (saved !== null) byId(id).value = saved;
  } catch (_) {}
  byId(id).onchange = () => {
    syncIrMode();
    try { localStorage.setItem('cooler.' + id, byId(id).value); } catch (_) {}
  };
}
if (!byId('irMode').value) byId('irMode').value = 'count';
syncIrMode();
request();
setInterval(() => request(), 350);
</script></body></html>
)HTML";
