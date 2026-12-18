#pragma once
// Shared by both profiles. No plaintext credentials or packet payloads in diagnostics.
BLEServer *bleServer;
std::atomic<uint32_t> received{0}, dropped{0};
uint32_t sent, rejected, lastRx;
uint8_t lastOpcode;
bool resetting;
bool blePaused;
std::atomic<bool> advertising{false};
std::atomic<uint32_t> advFailures{0};
uint32_t advertiseAt,resetAt;
char bleKey[17];
struct WifiTransfer {
    uint8_t challenge[12], bytes[129];
    size_t count;
    uint32_t started;
    bool active;
} transfer{};
uint32_t wifiOwner;

void clearSession() {
    transfer={};
    wifiOwner=0;
#if CWC_LEGACY
    pendingColor=0;
#else
    authorized=pendingChallenge=false;
#endif
}

void resetBle() {
    clearSession();
    received=0; dropped=0; sent=rejected=lastRx=lastOpcode=0;
    if (!bleServer) return;
    advFailures=0;
    xQueueReset(inbox);
    if (connection.load() & 1) {
        resetting=true;
        resetAt=millis();
        bleServer->disconnect(bleServer->getConnId());
    } else {
        BLEDevice::getAdvertising()->stop();
        advertising=false;
        advertiseAt=millis()-2750;
    }
}

bool setBlePaused(bool paused) {
    if (!bleServer || !inbox) return false;
    blePaused=paused;
    if (paused) {
        clearSession();
        xQueueReset(inbox);
    } else advertiseAt=millis()-2750;
    return true;
}

bool restoreBleDefaults() {
    if (!storageReady || !bleServer || resetting) return false;
    if (storage.isKey("bleKey") && !storage.remove("bleKey")) return false;
    memcpy(bleKey, accessKey, sizeof(bleKey));
    blePaused=false;
    resetBle();
    return true;
}

void bleRoutes() {
#if !CWC_LEGACY
    web.on("/api/ble/key",HTTP_POST,[](){
        if (!allowed()) return;
        if (!bleServer || !bleKey[0]) {
            web.send(503,"text/plain","BLE unavailable");
            return;
        }
        web.send(200,"text/plain",bleKey);
    });
#endif
    web.on("/api/ble",HTTP_GET,[](){
        if (!webAuthorized()) return;
        bool linked=connection.load() & 1;
        String s="{\"name\":";
        s+=quoted(bluetoothName);
        s+=",\"advertising\":"+String(advertising.load())+",\"advErrors\":"+String(advFailures.load());
        s+=",\"connected\":"+String(linked)+",\"custom\":"+String(strcmp(bleKey,accessKey)!=0);
        s+=",\"rx\":"+String(received.load())+",\"tx\":"+String(sent);
        s+=",\"dropped\":"+String(dropped.load())+",\"rejected\":"+String(rejected);
        s+=",\"opcode\":"+String(lastOpcode)+",\"age\":"+String(lastRx?(millis()-lastRx)/1000:0);
#if CWC_LEGACY
        s+=",\"profile\":\"Mk1\"";
#else
        s+=",\"paused\":"+String(blePaused);
        s+=",\"profile\":\"CWC\",\"authorized\":"+String(linked && !blePaused && session==connection.load() && authorized);
#endif
        web.send(200,"application/json",s+"}");
    });
    web.on("/api/ble",HTTP_POST,[](){
        if (!allowed()) return;
        String op=web.arg("action");
        if (!bleServer) return web.send(409,"text/plain","BLE unavailable");
#if !CWC_LEGACY
        if (op=="resume" || op=="disconnect") {
            if (!setBlePaused(op=="disconnect")) return web.send(409,"text/plain","BLE unavailable");
            return web.send(200,"text/plain","OK");
        }
#endif
        if (resetting) return web.send(409,"text/plain","BLE unavailable");
        if (op=="reset") {
            if (!restoreBleDefaults()) return web.send(500,"text/plain","NVS");
            return web.send(200,"text/plain","OK");
        }
        if (op=="key") {
            if (!storageReady) return web.send(500,"text/plain","NVS");
            String next=web.arg("key");
            if (next.length()!=16 || strspn(next.c_str(),"0123456789abcdefABCDEF")!=16)
                return web.send(400,"text/plain","16 hex characters");
            if (storage.putString("bleKey",next)!=16) return web.send(500,"text/plain","NVS");
            next.toCharArray(bleKey,sizeof(bleKey));
        } else if (op!="disconnect") return web.send(400,"text/plain","action");
        resetBle();
        web.send(200,"text/plain","OK");
    });
}

void wifiAck(uint8_t code,uint8_t value=0) {
    uint8_t msg[]={0xb3,code,value};
    notifyCwc(msg,sizeof(msg));
}
void wifiReject(uint8_t code) {
    transfer={};
    ++rejected;
    wifiAck(code);
}

// B0 returns a fresh device challenge. B1 carries ordered fragments of
// client salt || ciphertext || GCM tag. B2 consumes the challenge exactly once.
void provision(const Packet &p) {
    const uint8_t op=p.data[0];
    if (op==0xb0 && p.size==1) {
        if (trying || applyPending || WiFi.scanComplete()==WIFI_SCAN_RUNNING)
            return wifiReject(4);
        transfer={};
        transfer.active=true;
        transfer.started=millis();
        esp_fill_random(transfer.challenge,12);
        uint8_t msg[13]={0xb0};
        memcpy(msg+1,transfer.challenge,12);
        return notifyCwc(msg,sizeof(msg));
    }
    if (!transfer.active || millis()-transfer.started>15000) return wifiReject(2);
    if (op==0xb1 && p.size>=3 && p.data[1]==transfer.count &&
        transfer.count+p.size-2<=sizeof(transfer.bytes)) {
        memcpy(transfer.bytes+transfer.count,p.data+2,p.size-2);
        transfer.count+=p.size-2;
        return wifiAck(0,transfer.count);
    }
    if (op!=0xb2 || p.size!=1 || transfer.count<35) return wifiReject(2);
    transfer.active=false;
    const size_t n=transfer.count-32;
    uint8_t key[32]={}, plain[97]={};
    const uint8_t *salt=transfer.bytes;
    int err=mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
        reinterpret_cast<const uint8_t*>(bleKey),16,salt,16,key);
    mbedtls_gcm_context ctx;
    mbedtls_gcm_init(&ctx);
    if (!err) err=mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,key,256);
    const uint8_t aad[]="CWC-WIFI-1";
    if (!err) err=mbedtls_gcm_auth_decrypt(&ctx,n,transfer.challenge,12,aad,sizeof(aad)-1,
        salt+16+n,16,salt+16,plain);
    mbedtls_gcm_free(&ctx);
    mbedtls_platform_zeroize(key,sizeof(key));
    if (err) return wifiReject(3);
    const size_t ss=plain[1];
    if ((plain[0]!=1 && plain[0]!=2) || !ss || ss>32 || n<2+ss ||
        n-2-ss>63 || (n>2+ss && n-2-ss<8) || memchr(plain+2,0,n-2)) return wifiReject(2);
    if (trying || applyPending || !storageReady || WiFi.scanComplete()==WIFI_SCAN_RUNNING)
        return wifiReject(4);
    candidate={plain[0],{},{}};
    memcpy(candidate.ssid,plain+2,ss);
    memcpy(candidate.password,plain+2+ss,n-2-ss);
    mbedtls_platform_zeroize(plain,sizeof(plain));
    transfer={};
    trying=true;
    result="joining";
    wifiOwner=session;
    scheduleApply();
    wifiAck(1);
}
void provisionStatus() {
    if (wifiOwner==session && wifiOwner && !trying) {
        wifiOwner=0;
        IPAddress ip=activeIP();
        uint8_t msg[]={0xb3,uint8_t(!strcmp(result,"saved")?5:6),network.mode,ip[0],ip[1],ip[2],ip[3]};
        notifyCwc(msg,sizeof(msg));
    }
}
