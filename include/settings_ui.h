#pragma once
const char settingsUi[] PROGMEM=R"UI(
<!doctype html><html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>CWC · Настройки</title>
<style>
*{box-sizing:border-box}body{background:#edf3f7;color:#163347;font:16px/1.5 system-ui;margin:0 auto;padding:20px;max-width:660px}
section{background:white;border-radius:16px;padding:20px;margin:16px 0}h1,h2{margin:8px 0}h2{font-size:20px}
input,button,select{font:inherit;border:1px solid #b6c8d2;border-radius:9px;padding:9px;max-width:100%;margin:5px 0}
input,select,progress{width:100%}button{background:#e8f4f3;color:#075c5a;cursor:pointer}button:disabled{opacity:.5}
.primary{background:#076c69;color:white}a{color:#006663}output{display:block;color:#894320;overflow-wrap:anywhere}
small{display:block;color:#456174}#notice{position:sticky;bottom:5px;background:#fff3d4;padding:8px;border-radius:8px}#notice:empty{display:none}
</style><a href="/">← Управление охлаждением</a><h1>Настройки CWC1.0</h1>
<div id="summary">Подключение…</div>
<section><h2>Wi-Fi · 2,4 ГГц</h2><p id="link"></p>
<label>Режим<select id="mode"><option value="2">Домашняя сеть + точка доступа</option><option value="1">Только домашняя сеть</option></select></label>
<button id="applyMode">Применить режим</button>
<p><label>Название сети<input id="ssid" list="found" maxlength="32" autocomplete="off"></label>
<datalist id="found"></datalist><button id="scan">Найти сети</button>
<select id="networks" hidden aria-label="Доступные сети"></select></p>
<label>Пароль новой сети<input type="password" id="pass" autocomplete="new-password" maxlength="63"></label>
<small>Оставьте пустым только для открытой сети. Если подключение не удастся за 25 секунд, вернутся прежние настройки.</small>
<button class="primary" id="join">Подключиться</button> <button id="forget">Забыть сеть</button>
<output id="connection"></output>
)UI"
#if !CWC_LEGACY
R"UI(<small>В Standard полное отключение Wi-Fi доступно через BLE. Для восстановления точки доступа удерживайте кнопку энкодера 10 секунд.</small></section>
<section><h2>Bluetooth · диагностика</h2>
<p id="bleLink">Проверка…</p><small id="bleCounters"></small>
<p id="bleAccess"></p>
<button id="bleDisconnect">Разорвать соединение</button>
<details><summary>Ключ и сброс Bluetooth</summary>
<label>Новый ключ BLE<input type="password" id="bleSecret" autocomplete="new-password" maxlength="16" placeholder="16 символов 0–9, a–f, A–F"></label>
<button id="bleSave">Сохранить ключ BLE</button>
<button id="bleReset">Сбросить Bluetooth</button>
<small>Сброс вернёт исходный Access key для BLE и очистит счётчики. Подключение прервётся. Помпа, вентиляторы, Wi-Fi, веб-пароль и ИК-записи сохранятся. Клиент может подключиться повторно.</small>
</details></section>
)UI"
#else
R"UI(<small>Полное отключение Wi-Fi доступно через BLE. Для восстановления точки доступа удерживайте кнопку энкодера 10 секунд.</small></section>
)UI"
#endif
R"UI(<section><h2>Обновление прошивки</h2>
<p id="variant"></p><input type="file" id="image" accept=".bin" aria-label="Файл OTA">
<small>При загрузке включатся помпа и оба канала обдува на 100%. При перезагрузке охлаждение кратковременно прервётся. Убедитесь, что контур заполнен и оборудование не зависит от охлаждения. Не отключайте питание.</small>
<button class="primary" id="flash">Обновить</button><progress hidden id="bar" max="100"></progress></section>
<section><h2>Резервная копия</h2><small>ИК-клавиши и уставки ШИМ. Пароли и ключ доступа в файл не входят. При импорте записанные клавиши заменяются по номерам.</small>
<button id="backup">Скачать JSON</button><input id="file" type="file" accept=".json" aria-label="Копия настроек"><button id="restore">Восстановить</button></section>
<section><h2>Обслуживание</h2><button id="restart">Перезагрузить</button> <button id="reset">Заводской сброс</button></section>
<output role="status" id="notice"></output>
<script>
const el=id=>document.getElementById(id), say=s=>el('notice').textContent=s;
let info,busy=false;
async function api(url,data){
 const r=await fetch('/api/'+url,data?{method:'POST',headers:{'X-Controller-Command':'1'},body:new URLSearchParams(data)}:{cache:'no-store'});
 const t=await r.text();if(!r.ok)throw Error(t||r.status);return t;
}
async function refresh(){
 if(busy)return;
 try{
 const v=JSON.parse(await api('device'));
 if(!info)el('mode').value=v.mode;
 info=v;
)UI"
#if !CWC_LEGACY
R"UI( const b=JSON.parse(await api('ble'));
 el('bleLink').textContent=b.name+' · '+(b.connected?'подключено':b.advertising?'идёт объявление BLE':'ожидание объявления')+
   (b.profile==='CWC'&&b.connected?(b.authorized?' · вход выполнен':' · ожидается ключ'):'');
 el('bleCounters').textContent='Получено: '+b.rx+' · Уведомления: '+b.tx+ ' · Ошибки объявления: '+b.advErrors+' · Потери: '+b.dropped+' · Ошибки ключа или настройки: '+b.rejected+
   (b.age>=0&&b.opcode?' · Последний код 0x'+b.opcode.toString(16).padStart(2,'0')+', '+b.age+' с назад':'');
 el('bleAccess').textContent=(b.custom?'Отдельный ключ BLE. ':'Используется Access key. ')+
   (b.profile==='Mk1'?'Ключ нужен для настройки Wi-Fi. Управление Mk1 открыто.':'Ключ используется для входа в OUWCC и настройки Wi-Fi.');
)UI"
#endif
R"UI( el('summary').textContent='Версия '+v.version+' · '+v.build+' · '+v.uptime+' с работы · свободно '+Math.round(v.heap/1024)+' КиБ RAM';
 el('link').textContent=(v.connected?v.ssid+' · '+v.rssi+' дБм':'Нет подключения к роутеру')+' · '+v.ip+(v.mode==2?' · точка '+v.ap:'');
 el('variant').textContent='Выберите cooler-'+v.build+'-ota.bin из доверенного источника.';
 el('connection').textContent=({joining:'Проверяем сеть…',saved:'Подключено и сохранено',failed:'Ошибка подключения или записи. Возвращены прежние настройки.'})[v.result]||'';
 }catch{el('connection').textContent='Нет связи. Проверьте сеть и IP-адрес на дисплее или через BLE.'}
}
function action(id,fn){el(id).onclick=async()=>{
 if(busy||!info)return;busy=true;say('');
 document.querySelectorAll('button').forEach(b=>b.disabled=true);
 try{await fn()}catch(e){say('Ошибка: '+e.message)}finally{busy=false;document.querySelectorAll('button').forEach(b=>b.disabled=false)}
}}
)UI"
#if !CWC_LEGACY
R"UI(for(const [id,op] of [['bleDisconnect','disconnect'],['bleReset','reset'],['bleSave','key']]) action(id,async()=>{
 const data={action:op};
 if(op==='key'){
  data.key=el('bleSecret').value;
  if(!/^[a-fA-F0-9]{16}$/.test(data.key))throw Error('Введите 16 шестнадцатеричных символов');
 }
 if(!confirm((op==='reset'?'Вернуть исходный ключ Bluetooth? ':op==='key'?'Заменить ключ Bluetooth? ':'')+'Соединение BLE будет прервано.'))return;
 await api('ble',data);el('bleSecret').value='';say('Готово. Для подключения заново выберите устройство.');
});
)UI"
#endif
R"UI(action('scan',async()=>{
 say('Поиск сетей…');let s;
 do{s=await api('scan',{});if(s==='wait')await new Promise(r=>setTimeout(r,700))}while(s==='wait');
 const list=[...new Set(JSON.parse(s).filter(Boolean))],box=el('networks');
 box.replaceChildren(new Option('Выберите сеть',''),...list.map(x=>new Option(x,x)));
 box.hidden=false;box.onchange=()=>el('ssid').value=box.value;say('Найдено сетей: '+list.length);
});
for(const [id,op] of [['applyMode','mode'],['forget','forget'],['join','join']]) action(id,async()=>{
 if(op==='forget'&&!confirm('Забыть домашнюю сеть и оставить точку доступа?'))return;
 const data={action:op,mode:el('mode').value};
 if(op==='join')Object.assign(data,{ssid:el('ssid').value,password:el('pass').value});
 await api('network',data);el('pass').value='';if(op==='forget')el('mode').value=2;
 say('Команда принята. При смене сети откройте новый адрес с дисплея или из BLE.');
});
action('flash',async()=>{
 const file=el('image').files[0];
 if(!file||file.size>0x1f0000||file.size<1024||new Uint8Array(await file.slice(0,1).arrayBuffer())[0]!==233)throw Error('Выберите файл OTA для ESP32');
 if(!confirm('Запустить помпу и вентиляторы, обновить прошивку и перезагрузить плату?'))return;
 const data=new FormData();data.append('firmware',file);
 await new Promise((ok,fail)=>{
 const x=new XMLHttpRequest();x.open('POST','/api/update');x.setRequestHeader('X-Controller-Command','1');
 x.upload.onprogress=e=>{if(e.lengthComputable){el('bar').hidden=false;el('bar').value=100*e.loaded/e.total}};
 x.onerror=()=>fail(Error('Связь прервана'));x.onload=()=>x.status===200?ok():fail(Error(x.responseText));x.send(data);
 });
 say('Образ принят. После перезагрузки проверьте версию.');setTimeout(()=>location.reload(),10000);
});
action('restart',async()=>{if(confirm('После перезагрузки нагрузки будут выключены. Продолжить?')){await api('restart',{});say('Перезагрузка…')}});
action('reset',async()=>{if(prompt('Будут удалены сеть, ключ и ИК-записи. Введите RESET. Новый ключ доступен через USB.')==='RESET'){await api('reset',{confirm:'RESET'});say('Сброс. Получите новый ключ через USB.')}});
action('backup',async()=>{
 const state=JSON.parse(await api('status')),keys={};
 for(let i=0;i<state.slots.length;i++)if(state.slots[i])keys[i+1]=await api('key?slot='+(i+1));
 const blob=new Blob([JSON.stringify({format:'CWC1',build:info.build,pwm:state.pwm,box:state.casePwm,keys})],{type:'application/json'});
 const a=document.createElement('a');a.href=URL.createObjectURL(blob);a.download='CWC-backup.json';a.click();setTimeout(()=>URL.revokeObjectURL(a.href),5000);
});
action('restore',async()=>{
 const f=el('file').files[0];if(!f||f.size>120000)throw Error('Выберите JSON');
 const v=JSON.parse(await f.text());
 if(v.format!=='CWC1'||v.build!==info.build||!Number.isInteger(v.pwm)||v.pwm<50||v.pwm>100||
 !Number.isInteger(v.box)||v.box<40||v.box>100||!v.keys)throw Error('Несовместимый файл');
 const entries=Object.entries(v.keys);
 for(const [k,h] of entries)if(!/^([1-9]|1[0-9]|2[01])$/.test(k)||typeof h!=='string'||
 !(v.build==='emulation'?h==='sim':/^([a-f0-9]{4}){6,1024}$/.test(h)))throw Error('Клавиша '+k);
 if(!confirm('Применить уставки и восстановить клавиши: '+entries.length+'?'))return;
 for(const [slot,data] of entries)await api('key',{slot,data});
 await api('command',{command:'pwm '+v.pwm});await api('command',{command:'casepwm '+v.box});say('Восстановлено');
});
refresh();setInterval(refresh,3000);
</script></html>)UI";
