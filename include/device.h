#pragma once
#if CWC_LEGACY
#include "settings_ui.h"
#endif
struct Network {
    uint8_t mode;
    char ssid[33], password[64];
} network{}, candidate{};
bool webRunning, trying, restartPending, applyPending, scanPending;
uint32_t networkRevision, attemptAt, applyAt;
const char *result = "ready";
bool stationOnline() {
    return (WiFi.getMode() & WIFI_STA) && WiFi.status()==WL_CONNECTED && uint32_t(WiFi.localIP())!=0;
}
IPAddress activeIP() {
    if (stationOnline()) return WiFi.localIP();
    if (WiFi.getMode() & WIFI_AP) return WiFi.softAPIP();
    return IPAddress(0,0,0,0);
}
bool saveNetwork(const Network &n) {
    if (!storageReady || storage.putBytes("network",&n,sizeof(n)) != sizeof(n)) return false;
    network=n;
    return true;
}
void applyNetwork() {
    applyPending=false;
    scanPending=false;
    WiFi.scanDelete();
    const Network &n=trying ? candidate : network;
    if (!n.mode) {
        if (webRunning) web.stop();
        webRunning=false;
        WiFi.mode(WIFI_OFF);
    } else {
        if (WiFi.getMode() & WIFI_STA) WiFi.disconnect(false,true);
        const bool ap=trying || n.mode==2;
        WiFi.mode(ap ? WIFI_AP_STA : WIFI_STA);
        if (ap) WiFi.softAP(deviceName,accessKey);
        WiFi.setAutoReconnect(n.ssid[0]!=0);
        if (n.ssid[0]) WiFi.begin(n.ssid,n.password);
        if (!webRunning) web.begin();
        webRunning=true;
        Serial.printf("Wi-Fi %s AP: %s\n",deviceName,WiFi.softAPIP().toString().c_str());
    }
    attemptAt=millis();
    ++networkRevision;
}
void scheduleApply() { applyPending=true; applyAt=millis(); }
bool changeMode(uint8_t mode) {
    Network n=network;
    n.mode=mode;
    if (!saveNetwork(n)) return false;
    trying=false;
    result="ready";
    applyNetwork();
    return mode ? WiFi.getMode()!=WIFI_OFF : WiFi.getMode()==WIFI_OFF;
}
void recoverNetwork() {
    if (!changeMode(2)) { network.mode=2; trying=false; applyNetwork(); }
}
String quoted(const String &s) {
    String out="\"";
    for (unsigned i=0;i<s.length();++i) {
        char c=s[i];
        if (c=='"' || c=='\\') out+='\\';
        if (uint8_t(c)>=32) out+=c;
    }
    return out+'"';
}
struct Outputs {
    uint8_t pump,rad,box,rt,bt,simulation;
};
Outputs snapshot() {
#if !CWC_LEGACY
    return {pumpOn,radiator.on,caseRequestOn,radiator.target,caseRequestPwm,emulation};
#else
    return {pumpOn,radiator.on,enclosure.on,radiator.target,enclosure.target,emulation};
#endif
}
void restore(const Outputs &o) {
    if (o.simulation!=emulation || o.rt>100 || o.bt>100) return;
    setFanTarget(radiator,o.rt);
    setPump(o.pump);
    setFan(radiator,o.rad);
#if CWC_LEGACY
    setFanTarget(enclosure,o.bt);
    setFan(enclosure,o.box);
#else
    requestEnclosure(o.box && caseMode != CaseMode::Sensor, o.bt);
#endif
}
void initDevice() {
    WiFi.persistent(false);
    if (!storageReady || storage.getBytesLength("network")!=sizeof(network) ||
        storage.getBytes("network",&network,sizeof(network))!=sizeof(network) ||
        network.mode>2 || network.ssid[32] || network.password[63]) {
        network={2,{},{}};
        strlcpy(network.ssid,wifiSsid,sizeof(network.ssid));
        strlcpy(network.password,wifiPassword,sizeof(network.password));
    }
    Outputs o{};
    if (storageReady && storage.getBytesLength("resume")==sizeof(o) &&
        storage.getBytes("resume",&o,sizeof(o))==sizeof(o)) {
        restore(o);
        storage.remove("resume");
    }
    applyNetwork();
}
void tickDevice() {
    static uint32_t previousIP;
    static bool checked;
    const uint32_t now=millis();
    if (!checked && now>5000) {
        checked=true;
        esp_ota_img_states_t state;
        if (esp_ota_get_state_partition(esp_ota_get_running_partition(),&state)==ESP_OK &&
            state==ESP_OTA_IMG_PENDING_VERIFY) {
            if (storageReady && radiator.ready && enclosure.ready) esp_ota_mark_app_valid_cancel_rollback();
            else esp_ota_mark_app_invalid_rollback_and_reboot();
        }
    }
    if (applyPending && now-applyAt>=350) { applyNetwork(); return; }
    if (trying && !applyPending) {
        bool ok=stationOnline() && WiFi.SSID()==candidate.ssid && uint32_t(WiFi.localIP());
        if (ok || now-attemptAt>25000) {
            trying=false;
            bool saved=ok && saveNetwork(candidate);
            result=saved ? "saved" : "failed";
            if (!saved) applyNetwork();
            else if (network.mode==1) WiFi.mode(WIFI_STA);
            ++networkRevision;
        }
    }
    if (uint32_t(activeIP())!=previousIP) { previousIP=uint32_t(activeIP()); ++networkRevision; }
}
bool allowed() {
    if (!webAuthorized()) return false;
    if (web.header("X-Controller-Command")=="1") return true;
    web.send(403,"text/plain","header");
    return false;
}
void info() {
    if (!webAuthorized()) return;
    String json="{\"version\":\"" CWC_VERSION "\",\"build\":\"";
    json+=CWC_LEGACY?"legacy":(emulation?"emulation":"hardware");
    json+="\",\"ssid\":"+quoted(network.ssid)+",\"mode\":"+String(network.mode);
    json+=",\"ip\":"+quoted(activeIP().toString())+",\"ap\":"+quoted(deviceName);
    json+=",\"connected\":"+String(stationOnline())+",\"rssi\":"+String(WiFi.RSSI());
    json+=",\"uptime\":"+String(millis()/1000)+",\"heap\":"+String(ESP.getFreeHeap());
    json+=",\"result\":"+quoted(result);
#if !CWC_LEGACY

    json+=",\"webUser\":"+quoted(identity.user);
#endif
    json+="}";
    web.send(200,"application/json",json);
}
void configure() {
    if (!allowed()) return;
    String action=web.arg("action");
    if (trying || applyPending || WiFi.scanComplete()==WIFI_SCAN_RUNNING)
        return web.send(409,"text/plain","busy");
    candidate=network;
    String mode=web.arg("mode");
    if (mode!="1" && mode!="2") return web.send(400,"text/plain","mode");
    candidate.mode=mode.toInt();
    if (action=="join") {
        String s=web.arg("ssid"), p=web.arg("password");
        if (!s.length() || s.length()>32 || p.length()>63 || (p.length() && p.length()<8))
            return web.send(400,"text/plain","SSID / password");
        memset(candidate.ssid,0,sizeof(candidate.ssid));
        memset(candidate.password,0,sizeof(candidate.password));
        s.toCharArray(candidate.ssid,sizeof(candidate.ssid));
        p.toCharArray(candidate.password,sizeof(candidate.password));
        trying=true;
        result="joining";
    } else {
        if (action=="forget") candidate={2,{},{}};
        else if (action!="mode" || (candidate.mode==1 && !candidate.ssid[0]))
            return web.send(400,"text/plain","SSID");
        if (!saveNetwork(candidate)) return web.send(500,"text/plain","NVS");
        result="ready";
    }
    web.send(202,"text/plain","OK");
    scheduleApply();
}
void scan() {
    if (!allowed()) return;
    if (trying || applyPending) return web.send(409,"text/plain","busy");
    int n=scanPending ? WiFi.scanComplete() : WiFi.scanNetworks(true);
    scanPending=n==WIFI_SCAN_RUNNING;
    if (scanPending) return web.send(202,"text/plain","wait");
    if (n<0) return web.send(503,"text/plain","scan");
    String list="[";
    for (int i=0;i<n && i<40;++i) {
        if (i) list+=',';
        list+=quoted(WiFi.SSID(i));
    }
    WiFi.scanDelete();
    web.send(200,"application/json",list+"]");
}

// WebServer parses a complete multipart request synchronously in handleClient().
struct UploadState {
    const esp_partition_t *part;
    esp_ota_handle_t handle;
    Outputs before;
    bool started, writing, valid;
} ota{};
const char buildMarker[] = 
#if CWC_LEGACY
    "CWC1.0/esp32/legacy/ota-v1";
#elif COOLER_EMULATION
    "CWC1.0/esp32/emulation/ota-v1";
#else
    "CWC1.0/esp32/hardware/ota-v1";
#endif
bool matchingImage(size_t size) {
    const void *data;
    spi_flash_mmap_handle_t mapping;
    if (esp_partition_mmap(ota.part,0,size,SPI_FLASH_MMAP_DATA,&data,&mapping)!=ESP_OK) return false;
    bool ok=memmem(data,size,buildMarker,sizeof(buildMarker)-1)!=nullptr;
    spi_flash_munmap(mapping);
    return ok;
}
void cleanupUpload() {
    if (!ota.started || restartPending) return;
    if (ota.writing) esp_ota_abort(ota.handle);
    restore(ota.before);
    ota={};
    uploadLocked=false;
#if !CWC_LEGACY
    controlEnclosure();
#endif
}
void uploadChunk() {
    auto &file=web.upload();
    if (file.status==UPLOAD_FILE_START) {
        if (ota.started) { ota.valid=false; return; }
        if (!webLogin() || web.header("X-Controller-Command")!="1" ||
            trying || applyPending || !storageReady || irTx.active || learningSlot ||
            file.name!="firmware" || !file.filename.endsWith(".bin")) return;
        uploadLocked=true;
        ota.started=true;
        ota.before=snapshot();
        setPump(true);
        if (pumpUsesPwm() && pumpOn) {
            if (pumpRelaySettling) {
                const uint32_t elapsed = millis() - pumpRelayStarted;
                if (elapsed < config::relaySettleMs) delay(config::relaySettleMs - elapsed);
                updatePump(millis());
            }
            pumpDrive.started = millis();
            writePwm(pumpDrive, pumpDrive.maximum);
        }
        setFan(radiator,true);
        setFan(enclosure,true);
        writePwm(radiator,radiator.maximum);
        writePwm(enclosure,enclosure.maximum);
        ota.part=esp_ota_get_next_update_partition(nullptr);
        ota.writing=ota.part && esp_ota_begin(ota.part,OTA_WITH_SEQUENTIAL_WRITES,&ota.handle)==ESP_OK;
    } else if (file.status==UPLOAD_FILE_WRITE && ota.writing && file.currentSize) {
        if (esp_ota_write(ota.handle,file.buf,file.currentSize)!=ESP_OK) {
            esp_ota_abort(ota.handle);
            ota.writing=false;
        }
    } else if (file.status==UPLOAD_FILE_END && ota.writing) {
        ota.writing=false;
        ota.valid=esp_ota_end(ota.handle)==ESP_OK && matchingImage(file.totalSize);
    } else if (file.status==UPLOAD_FILE_ABORTED) cleanupUpload();
}
void finishUpload() {
    if (!allowed()) return;
    if (!ota.valid || storage.putBytes("resume",&ota.before,sizeof(Outputs))!=sizeof(Outputs))
        return web.send(400,"text/plain","Invalid image, busy or NVS error");
    if (esp_ota_set_boot_partition(ota.part)!=ESP_OK) {
        storage.remove("resume");
        return web.send(500,"text/plain","Boot partition error");
    }
    restartPending=true;
    web.send(200,"text/plain","OK");
}
void transferKey() {
    const bool write=web.method()==HTTP_POST;
    if (write ? !allowed() : !webAuthorized()) return;
    int slot=web.arg("slot").toInt();
    if (slot<1 || slot>config::irSlots || !storageReady || learningSlot || irTx.active)
        return web.send(400,"text/plain","slot / busy");
    char key[8];
    slotKey(slot,key);
    auto pulses=irTx.pulses;
    if (!write) {
        if (!occupied[slot-1]) return web.send(404,"text/plain","empty");
        if (emulation) return web.send(200,"text/plain","sim");
        size_t bytes=storage.getBytes(key,pulses,sizeof(irTx.pulses));
        if (!validFrame(pulses,bytes/2)) return web.send(500,"text/plain","bad data");
        String data;
        data.reserve(bytes*2);
        for (size_t i=0;i<bytes/2;i++) {
            char hex[5]; snprintf(hex,sizeof(hex),"%04x",pulses[i]); data+=hex;
        }
        return web.send(200,"text/plain",data);
    }
    String data=web.arg("data");
    bool ok=false;
    if (emulation) {
        ok=data=="sim" && storage.putUInt("simKeys",simulationSlots()|(1UL<<(slot-1)))==4;
    } else {
        size_t n=data.length()/4;
        if (data.length()%4 || n>irBufferSize || strspn(data.c_str(),"0123456789abcdef")!=data.length())
            return web.send(400,"text/plain","hex");
        for (size_t i=0;i<n;++i) {
            char h[5]={};
            memcpy(h,data.c_str()+i*4,4);
            pulses[i]=strtoul(h,nullptr,16);
        }
        ok=validFrame(pulses,n) && storage.putBytes(key,pulses,n*2)==n*2;
    }
    if (ok) occupied[slot-1]=true;
    web.send(ok?200:400,"text/plain",ok?"OK":"key");
}
void deviceRoutes() {
    web.on("/api/key",HTTP_GET,transferKey);
    web.on("/api/key",HTTP_POST,transferKey);
    web.on("/api/reset",HTTP_POST,[](){
        if (!allowed()) return;
        if (web.arg("confirm")!="RESET" || !storageReady || !storage.clear())
            return web.send(400,"text/plain","reset");
        restartPending=true;
        web.send(200,"text/plain","OK");
    });
    web.on("/settings",HTTP_GET,[](){
#if !CWC_LEGACY
        const char *settingsUi=russianWeb()?settingsUiRU:settingsUiEN;
#endif
        if (webAuthorized()) web.send_P(200,"text/html; charset=utf-8",settingsUi);
    });
    web.on("/api/device",HTTP_GET,info);
    web.on("/api/network",HTTP_POST,configure);
    web.on("/api/scan",HTTP_POST,scan);
    web.on("/api/update",HTTP_POST,finishUpload,uploadChunk);
    web.on("/api/restart",HTTP_POST,[](){
        if (!allowed()) return;
        restartPending=true;
        web.send(200,"text/plain","OK");
    });
}
