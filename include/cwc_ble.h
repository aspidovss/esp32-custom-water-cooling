#pragma once
// Included inside main.cpp's anonymous namespace. Only loop() touches actuators.
struct Packet {
    uint32_t session;
    uint8_t size, data[20];
};
QueueHandle_t inbox;
BLECharacteristic *tx;
uint32_t session;
#if CWC_LEGACY
constexpr char bluetoothName[] = "CoolingSystem LCT21001";
struct LinkCallbacks : BLEServerCallbacks {
    void onConnect(BLEServer *) override { ++connection; }
    void onDisconnect(BLEServer *) override { ++connection; }
};
struct InputCallbacks : BLECharacteristicCallbacks {
    void onWrite(BLECharacteristic *c) override {
        size_t n = c->getLength();
        if (uploadLocked || !n || n > 20) return;
        Packet packet{connection.load(), uint8_t(n), {}};
        memcpy(packet.data, c->getData(), n);
        xQueueSend(inbox, &packet, 0);
    }
};

void startBluetooth() {
    inbox = xQueueCreate(12, sizeof(Packet));
    if (!inbox) return;
    BLEDevice::init(bluetoothName);
    auto server = BLEDevice::createServer();
    server->setCallbacks(new LinkCallbacks());
    auto service = server->createService("6e400001-b5a3-f393-e0a9-e50e24dcca9e");
    auto rx = service->createCharacteristic("6e400002-b5a3-f393-e0a9-e50e24dcca9e",
        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
    rx->setCallbacks(new InputCallbacks());
    tx = service->createCharacteristic("6e400003-b5a3-f393-e0a9-e50e24dcca9e",
        BLECharacteristic::PROPERTY_NOTIFY);
    tx->addDescriptor(new BLE2902());
    service->start();
    auto adv = BLEDevice::getAdvertising();
    adv->addServiceUUID(service->getUUID());
    adv->setScanResponse(true);
    adv->start();
    Serial.printf("BLE: %s\n", bluetoothName);
}

void notifyCwc(uint8_t *bytes, size_t size) {
    if (session != connection.load()) return;
    tx->setValue(bytes, size);
    tx->notify();
}
#include "legacy_mk1.h"
void updateBluetooth() {
    if (!inbox) return;
    static uint32_t changedAt;
    static bool restart;
    uint32_t current = connection.load();
    if (current != session) {
        session = current;
        pendingColor=0;
        restart = !(session & 1);
        changedAt = millis();
    }
    if (restart && millis()-changedAt >= 250) {
        BLEDevice::startAdvertising();
        restart = false;
    }
    Packet packet;
    if (xQueueReceive(inbox, &packet, 0) && packet.session == session &&
        (session & 1) && connection.load() == session) processPacket(packet);
    if (pendingColor && !learningSlot && !irTx.active) {
        startIr(pendingColor, config::irDefaultFrames, 0, config::irDefaultGapMs);
        pendingColor=0;
    }
}

#else
constexpr char bluetoothName[] = "CWC1.0";
bool authorized, pendingChallenge;
uint8_t nonce[16];

void notifyCwc(uint8_t *bytes, size_t size);
#include "ble_settings.h"

struct LinkCallbacks : BLEServerCallbacks {
    void onConnect(BLEServer *) override { advertising=false; ++connection; }
    void onDisconnect(BLEServer *) override { ++connection; }
};
struct InputCallbacks : BLECharacteristicCallbacks {
    void onWrite(BLECharacteristic *c) override {
        ++received;
        size_t n = c->getLength();
        if (uploadLocked || !n || n > 20) { ++dropped; return; }
        Packet packet{connection.load(), uint8_t(n), {}};
        memcpy(packet.data, c->getData(), n);
        if (!xQueueSend(inbox, &packet, 0)) ++dropped;
    }
};

void startBluetooth() {
    String key=storageReady ? storage.getString("bleKey","") : String();
    if (key.length()!=16) key=accessKey;
    key.toCharArray(bleKey,sizeof(bleKey));
    inbox = xQueueCreate(12, sizeof(Packet));
    if (!inbox) return;
    BLEDevice::init(bluetoothName);
    auto server = BLEDevice::createServer();
    bleServer=server;
    server->setCallbacks(new LinkCallbacks());
    auto service = server->createService("6e400001-b5a3-f393-e0a9-e50e24dcca9e");
    auto rx = service->createCharacteristic("6e400002-b5a3-f393-e0a9-e50e24dcca9e",
        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
    rx->setCallbacks(new InputCallbacks());
    tx = service->createCharacteristic("6e400003-b5a3-f393-e0a9-e50e24dcca9e",
        BLECharacteristic::PROPERTY_NOTIFY);
    tx->addDescriptor(new BLE2902());
    service->start();
    auto adv = BLEDevice::getAdvertising();
    BLEDevice::setCustomGapHandler([](esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param){
        if (event==ESP_GAP_BLE_ADV_START_COMPLETE_EVT) {
            advertising=param->adv_start_cmpl.status==ESP_BT_STATUS_SUCCESS;
            if (!advertising) ++advFailures;
        } else if (event==ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT) advertising=false;
    });
    // The full name must fit without a scan response.
    BLEAdvertisementData primary, response;
    primary.setFlags(0x06);
    primary.setName(bluetoothName);
    primary.setCompleteServices(service->getUUID());
    response.setName(bluetoothName);
    adv->setScanResponseData(response);
    adv->setAdvertisementData(primary);
    advertiseAt=millis();
    adv->start();
    Serial.printf("BLE: %s\n", bluetoothName);
}

void notifyCwc(uint8_t *bytes, size_t size) {
    if (session != connection.load()) return;
    ++sent;
    tx->setValue(bytes, size);
    tx->notify();
}
void reply(uint8_t cmd, uint8_t en, uint8_t a=0, uint8_t b=0, uint8_t c=0, uint8_t d=0) {
    uint8_t bytes[] = {0xfe, cmd, en, a, b, c, d, 0xef};
    notifyCwc(bytes, sizeof(bytes));
}

void publishPump(bool force) {
    static uint8_t previous[8];
    const uint8_t flags = (pumpMosfet ? 1 : 0) | (pumpOn ? 2 : 0) | (pumpDrive.ready ? 4 : 0);
    uint8_t packet[] = {0xfe, 0x4b, flags, pumpDrive.minimum, 100, pumpDrive.target,
                        pumpMosfet ? pumpDrive.applied : uint8_t(pumpOn ? 100 : 0), 0xef};
    if (force || memcmp(previous, packet, sizeof(packet))) {
        notifyCwc(packet, sizeof(packet));
        memcpy(previous, packet, sizeof(packet));
    }
}

void publish(bool force) {
    publishPump(false);
    static uint8_t previous[8];
    static uint32_t lastMask = UINT32_MAX;
    uint8_t flags = 1 | (pumpOn << 1) | (radiator.on << 2) | (enclosure.on << 3)
        | (irTx.active << 4) | (bool(learningSlot) << 5) | (emulation << 6);
    uint8_t state[] = {0xfe, 0x43, flags, radiator.target, radiator.applied,
                       enclosure.target, enclosure.applied, 0xef};
    if (force || memcmp(previous, state, sizeof(state))) {
        notifyCwc(state, sizeof(state));
        memcpy(previous, state, sizeof(state));
    }
    uint32_t mask = 0;
    for (unsigned i=0; i<config::irSlots; ++i) if (occupied[i]) mask |= 1UL << i;
    if (force || mask != lastMask) reply(0x45, 1, mask, mask >> 8, mask >> 16, learningSlot);
    lastMask = mask;
}

uint32_t lastNetwork;
void sendNetwork() {
    IPAddress ip = activeIP();
    reply(0x46, network.mode, stationOnline(), bool(WiFi.getMode() & WIFI_AP),
          bool(network.ssid[0]), trying);
    reply(0x47, stationOnline() ? 1 : (WiFi.getMode() & WIFI_AP ? 2 : 0),
          ip[0], ip[1], ip[2], ip[3]);
    lastNetwork = networkRevision;
}
void processPacket(Packet &packet) {
    auto p = packet.data;
    if (packet.size == 2 && !memcmp(p, "sw", 2)) {
        uint8_t version[] = "MCU F/W Version: 1.4";
        notifyCwc(version, sizeof(version)-1);
        return;
    }
    if (packet.size == 1 && p[0] == 0xa0) {
        uint8_t challenge[17] = {0xa0};
        esp_fill_random(nonce, sizeof(nonce));
        memcpy(challenge+1, nonce, sizeof(nonce));
        pendingChallenge = true;
        notifyCwc(challenge, sizeof(challenge));
        return;
    }
    if (packet.size == 17 && p[0] == 0xa1 && pendingChallenge) {
        pendingChallenge = false;
        uint8_t hash[32] = {};
        int mismatch = mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
            reinterpret_cast<const uint8_t *>(bleKey), 16, nonce, sizeof(nonce), hash);
        for (int i=0; i<16; ++i) mismatch |= hash[i] ^ p[i+1];
        authorized = mismatch == 0;
        if (!authorized) ++rejected;
        reply(0xa1, authorized);
        return;
    }
    if (packet.size != 8 || p[0]!=0xfe || p[7]!=0xef) return;
    uint8_t cmd=p[1], en=p[2], a=p[3];
    if (!authorized) return reply(0x7f, cmd, 1);
    if (en>1) return reply(0x7f, cmd, 2);
    switch (cmd) {
        case 0x19: case 0x38: break; // Link management never powers down cooling.
        case 0x1b: case 0x40: {
            Fan &fan = cmd==0x1b ? radiator : enclosure;
            if (en && !fan.ready) return reply(0x7f, cmd, 3);
            if (a>100) return reply(0x7f, cmd, 2);
            if (en) fan.target = max(fan.minimum, a);
            setFan(fan, en);
            break;
        }
        case 0x1c: if (!setPump(en)) return reply(0x7f, cmd, 3); break;
        case 0x31: case 0x32: {
            uint8_t meter[] = {0xfe, cmd, 0, uint8_t(pumpOn ? 2 : 0), 0xef};
            return notifyCwc(meter, sizeof(meter));
        }
        case 0x41: {
            if (!en) { execute("irstop"); break; }
            uint16_t amount = p[4] | (p[5]<<8);
            uint16_t gap = p[6] ? p[6]*10 : config::irDefaultGapMs;
            if (!a || a>config::irSlots || gap<30 || gap>500 ||
                (amount>50 && amount<100) || amount>10000) return reply(0x7f, cmd, 2);
            if (!occupied[a-1]) return reply(0x7f, cmd, 4);
            if (startIr(a, amount ? amount : config::irDefaultFrames,
                        amount>=100 ? amount : 0, gap)) return reply(0x7f, cmd, 5);
            break;
        }
        case 0x46:
            if (en && (a>2 || (a==1 && !network.ssid[0]))) return reply(0x7f, cmd, 2);
            if (en && !changeMode(a)) return reply(0x7f, cmd, 7);
            sendNetwork();
            return;
        case 0x47: sendNetwork(); return;
        case 0x48: reply(cmd, 1, 1, 4, 0, 127); return;
        case 0x49: {
            const size_t n=strlen(network.ssid);
            for (size_t i=0;i==0 || i<n;i+=16) {
                uint8_t bytes[]={0xfe,0x49,uint8_t(i),uint8_t(n),0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
                size_t len=min(size_t(16),n-i);
                memcpy(bytes+4,network.ssid+i,len);
                notifyCwc(bytes,4+len);
            }
            return;
        }
        case 0x4b: publishPump(true); return;
        case 0x4a:
            if (!en || a!=0xa5) return reply(0x7f,cmd,2);
            reply(cmd,1);
            restartPending=true;
            return;
        case 0x42:
            reply(cmd, 1, radiator.minimum, enclosure.minimum, config::fanBoostMs/100, config::fanRampMs/100);
            return;
        case 0x44:
            reply(cmd, 1, config::irSlots, emulation, radiator.ready, enclosure.ready);
            return;
        case 0x43: case 0x45: break;
        default: return reply(0x7f, cmd, 6);
    }
    publish(true);
}


void updateBluetooth() {
    if (!inbox) return;
    uint32_t current=connection.load();
    if (current!=session) {
        session=current;
        clearSession();
        resetting=false;
        advertising=false;
        advertiseAt=millis()-2750;
    }
    if (!(session & 1) && !advertising && millis()-advertiseAt>=3000) {
        advertiseAt=millis();
        BLEDevice::startAdvertising();
    }
    if (resetting) {
        if (millis()-resetAt<3000) return;
        resetting=false;
    }
    provisionStatus();
    Packet packet;
    if (xQueueReceive(inbox, &packet, 0) && packet.session == session &&
        (session & 1) && connection.load() == session) {
        lastRx=millis();
        lastOpcode=packet.data[0]==0xfe && packet.size>1 ? packet.data[1] : packet.data[0];
        if (packet.data[0]>=0xb0 && packet.data[0]<=0xb2) provision(packet);
        else processPacket(packet);
    }
    static uint32_t last;
    if (authorized && millis()-last >= 150) {
        last = millis();
        publish(false);
        if (lastNetwork != networkRevision) sendNetwork();
    }
}
#endif
