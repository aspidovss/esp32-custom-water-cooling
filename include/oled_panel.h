#pragma once
#include "oled_canvas.h"

extern char bleKey[17];
IPAddress activeIP();
void recoverNetwork();

OledCanvas oledFrame;
uint8_t oledSent[sizeof(oledFrame.bytes)] = {};
bool oledReady = false;
bool panelEdit = false, panelMenu = false, panelCaseFan = false;
uint8_t panelZone = 0, panelMenuItem = 0, encoderState = 0;

Fan &panelFan() { return panelCaseFan ? enclosure : radiator; }

uint8_t readEncoder() {
    return (digitalRead(config::encoderA) << 1) | digitalRead(config::encoderB);
}

void initPanel() {
    pinMode(config::encoderA, INPUT_PULLUP);
    pinMode(config::encoderB, INPUT_PULLUP);
    pinMode(config::encoderButton, INPUT_PULLUP);
    encoderState = readEncoder();
    if (!Wire.begin(config::oledSda, config::oledScl, 100000)) return;
    Wire.setTimeOut(10);
    Wire.beginTransmission(config::oledAddress);
    oledReady = Wire.endTransmission() == 0;
    if (oledReady) oled.begin(&Adafruit128x64, config::oledAddress);
}

void loadPanelSettings() {
    if (!storageReady) return;
    const uint8_t layout = storage.getUChar("oledRotate", 0);
    oledFrame.rotation = layout <= 2 ? layout : 0;
    panelCaseFan = storage.getBool("oledCaseFan", false);
}

bool setPanelRotation(uint8_t layout) {
    if (layout == oledFrame.rotation) return true;
    if (!storageReady || storage.putUChar("oledRotate", layout) != 1) return false;
    oledFrame.rotation = layout;
    return true;
}

void drawPanelMenu() {
    const char *layout[] = {"LAYOUT H", "LAYOUT V1", "LAYOUT V2"};
    const char *options[] = {layout[oledFrame.rotation], panelCaseFan ? "FAN CASE" : "FAN RAD", "BACK"};
    oledFrame.center(oledFrame.width()/2, 4, "SETTINGS");
    for (unsigned i = 0; i < 3; ++i) {
        const int y = 16 + 14*i;
        if (panelMenuItem == i) oledFrame.box(0, y, oledFrame.width(), 12);
        oledFrame.center(oledFrame.width()/2, y+2, options[i]);
    }
}

void drawPanelStatus(uint32_t now) {
    auto &fb = oledFrame;
    const bool vertical = fb.rotation != 0;
    char ip[16], uptime[8], pwm[8], pump[8], key[17];
    const uint32_t minutes = esp_timer_get_time()/60000000ULL;
    const unsigned long hours = minutes/60;
    if (hours < 100) {
        snprintf(uptime, sizeof(uptime), "%02lu:%02lu", hours, static_cast<unsigned long>(minutes%60));
    } else {
        snprintf(uptime, sizeof(uptime), "%02lud%02lu", min(hours/24, 99UL), hours%24);
    }
    const IPAddress address = activeIP();
    if (uint32_t(address)) {
        snprintf(ip, sizeof(ip), "%u.%u.%u.%u", unsigned(address[0]), unsigned(address[1]),
                 unsigned(address[2]), unsigned(address[3]));
    } else {
        strcpy(ip, "NO IP");
    }
    snprintf(key, sizeof(key), "%s", bleKey[0] ? bleKey : accessKey);
    Fan &fan = panelFan();
    const bool fanEdit = panelEdit && panelZone == 1;
    const bool pumpEdit = panelEdit && panelZone == 2;
    snprintf(pwm, sizeof(pwm), "%u%%", unsigned(fanEdit ? fan.target : fan.applied));
    if (pumpUsesPwm() && (pumpOn || pumpEdit))
        snprintf(pump, sizeof(pump), "%u%%", unsigned(pumpEdit ? pumpDrive.target : pumpDrive.applied));
    else
        strcpy(pump, pumpOn ? "ON" : "OFF");

    unsigned fanPhase = fan.applied ? now/110 : 0, dropPhase = now/125;
    if (!vertical) {
        if (panelZone == 0) fb.box(0,0,128,18);
        fb.text(3,2,ip);
        fb.text(95,2,uptime);
        fb.text(3,10,"BLE");
        fb.text(27,10,key);
        fb.box(0,19,63,45);
        fb.box(65,19,63,45);
        if (panelZone == 1) fb.text(55,21,">");
        if (panelZone == 2) fb.text(120,21,">");
        fb.text(4,21,panelCaseFan ? "CASE" : "FAN");
        fb.text(69,21,"PUMP");
        if (fanEdit) fb.text(35,21,"SET");
        if (pumpEdit) fb.text(105,21,"SET");
        fb.fan(31,40,fanPhase);
        fb.drop(96,28,pumpOn,dropPhase);
        fb.center(31,55,pwm);
        fb.center(96,55,pump);
    } else {
        if (panelZone == 0) fb.box(0,0,64,48);
        fb.text(2,2,uptime);
        fb.text(38,2,"MENU");
        if (strlen(ip) > 10) {
            char *split = strchr(ip,'.');
            if (split) split = strchr(split+1,'.');
            if (split) {
                char first[16];
                const size_t length = split - ip;
                memcpy(first, ip, length);
                first[length] = 0;
                fb.text(2,10,first);
                fb.text(2,18,split);
            }
        } else fb.text(2,10,ip);
        fb.text(2,26,"BLE");
        if (strlen(key) > 8) fb.text(2,40,key+8);
        key[8] = 0;
        fb.text(2,33,key);
        fb.box(0,49,64,37);
        fb.box(0,88,64,40);
        if (panelZone == 1) fb.text(56,55,">");
        if (panelZone == 2) fb.text(56,95,">");
        fb.fan(15,67,fanPhase);
        fb.text(31,55,panelCaseFan ? "CASE" : "FAN");
        fb.text(31,65,pwm);
        if (fanEdit) fb.text(31,75,"SET");
        fb.drop(15,94,pumpOn,dropPhase);
        fb.text(31,95,"PUMP");
        fb.text(31,105,pump);
        if (pumpEdit) fb.text(31,115,"SET");
    }
}

void flushPanelChunk() {
    constexpr unsigned chunk = 16;
    static unsigned cursor = 0;
    for (unsigned i = 0; i < sizeof(oledSent)/chunk; ++i) {
        const unsigned offset = cursor;
        cursor = (cursor+chunk) % sizeof(oledSent);
        if (!memcmp(oledSent + offset, oledFrame.bytes + offset, chunk)) continue;
        const uint8_t col = offset % 128;
        Wire.beginTransmission(config::oledAddress);
        Wire.write(uint8_t(0x00));
        Wire.write(uint8_t(0xB0 | (offset/128)));
        Wire.write(uint8_t(col & 0x0F));
        Wire.write(uint8_t(0x10 | (col >> 4)));
        if (Wire.endTransmission() != 0) return;
        Wire.beginTransmission(config::oledAddress);
        Wire.write(uint8_t(0x40));
        Wire.write(oledFrame.bytes + offset, chunk);
        if (Wire.endTransmission() == 0) memcpy(oledSent + offset, oledFrame.bytes + offset, chunk);
        return;
    }
}

void turnPanel(int direction) {
    if (panelMenu) panelMenuItem = (panelMenuItem + 3 + direction) % 3;
    else if (!panelEdit) panelZone = (panelZone + 3 + direction) % 3;
    else if (panelZone == 1 || (panelZone == 2 && pumpUsesPwm())) {
        Fan &drive = panelZone == 1 ? panelFan() : pumpDrive;
        setFanTarget(drive, constrain(int(drive.target) + 5*direction, 0, 100));
    }
}

void clickPanel() {
    if (panelMenu) {
        if (panelMenuItem == 0) {
            setPanelRotation((oledFrame.rotation + 1) % 3);
        } else if (panelMenuItem == 1) {
            panelCaseFan = !panelCaseFan;
            if (storageReady) storage.putBool("oledCaseFan", panelCaseFan);
        } else panelMenu = false;
    } else if (panelEdit) panelEdit = false;
    else if (panelZone == 0) { panelMenu = true; panelMenuItem = 0; }
    else if (panelZone == 2 && !pumpUsesPwm()) setPump(!pumpOn);
    else panelEdit = true;
}

void updatePanel(uint32_t now) {
    if (emulation) return;
    static const int8_t steps[16] = {0, 1, -1, 0, -1, 0, 0, 1, 1, 0, 0, -1, 0, -1, 1, 0};
    static int8_t movement = 0;
    const uint8_t next = readEncoder();
    if ((encoderState ^ next) == 3) movement = 0;
    else movement += steps[(encoderState << 2) | next];
    encoderState = next;
    if (abs(movement) >= 4) {
        turnPanel(movement > 0 ? 1 : -1);
        movement = 0;
    }

    static bool lastReading = false, buttonDown = false, pressed = false;
    static uint32_t changed = 0, pressedAt = 0;
    const bool reading = digitalRead(config::encoderButton) == LOW;
    if (reading != lastReading) { lastReading = reading; changed = now; }
    if (reading != buttonDown && now - changed >= 30) {
        buttonDown = reading;
        if (buttonDown) { pressed = true; pressedAt = now; }
        else if (pressed) {
            pressed = false;
            if (now - pressedAt < 650) clickPanel();
            else if (!panelMenu && panelZone == 1 && panelFan().ready) setFan(panelFan(), !panelFan().on);
            else if (!panelMenu && panelZone == 2) setPump(!pumpOn);
        }
    }
    if (pressed && now - pressedAt >= 10000) {
        pressed = false;
        recoverNetwork();
    }
    if (!oledReady) return;
    static uint32_t lastDraw = 0;
    if (now - lastDraw >= 100) {
        lastDraw = now;
        memset(oledFrame.bytes, 0, sizeof(oledFrame.bytes));
        if (panelMenu) drawPanelMenu();
        else drawPanelStatus(now);
    }
    flushPanelChunk();
}
