#pragma once
#include "oled_canvas.h"

extern char bleKey[17];
extern bool blePaused, authorized;
extern BLEServer *bleServer;
extern uint32_t session;
bool setBlePaused(bool paused);
bool restoreBleDefaults();
IPAddress activeIP();
bool stationOnline();
void recoverNetwork();

OledCanvas oledFrame;
uint8_t oledSent[sizeof(oledFrame.bytes)] = {};
bool oledReady = false;
bool panelEdit = false, panelMenu = false, panelCaseFan = false;
enum class BleMenu { Closed, Controls, ConfirmReset, Error, Done };
BleMenu bleMenu = BleMenu::Closed;
uint8_t panelZone = 0, panelMenuItem = 0, encoderState = 0;

Fan &panelFan() { return panelCaseFan ? enclosure : radiator; }

uint8_t readEncoder() {
    return (digitalRead(activePins[encoderA]) << 1) | digitalRead(activePins[encoderB]);
}

void initPanel() {
    pinMode(activePins[encoderA], INPUT_PULLUP);
    pinMode(activePins[encoderB], INPUT_PULLUP);
    pinMode(activePins[encoderButton], INPUT_PULLUP);
    encoderState = readEncoder();
    if (!Wire.begin(activePins[oledSda], activePins[oledScl], 100000)) return;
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

void drawOptions(const char *title, const char *const options[], unsigned count) {
    oledFrame.center(oledFrame.width()/2, 4, title);
    for (unsigned i = 0; i < count; ++i) {
        const int y = 16 + 12*i;
        if (panelMenuItem == i) oledFrame.box(0, y, oledFrame.width(), 12);
        oledFrame.center(oledFrame.width()/2, y+2, options[i]);
    }
}

void drawPanelMenu() {
    if (bleMenu == BleMenu::Controls) {
        const char *actions[] = {blePaused ? "TURN ON" : "TURN OFF", "RESET BLE", "BACK"};
        return drawOptions("BLUETOOTH", actions, 3);
    }
    if (bleMenu == BleMenu::ConfirmReset) {
        const char *actions[] = {"CANCEL", "RESET"};
        drawOptions("RESET BLE?", actions, 2);
        oledFrame.center(oledFrame.width()/2, 45, "RESET KEY");
        oledFrame.center(oledFrame.width()/2, 55, "+ BLE ON");
        return;
    }
    if (bleMenu == BleMenu::Error || bleMenu == BleMenu::Done) {
        const char *actions[] = {"OK"};
        return drawOptions(bleMenu == BleMenu::Done ? "BLE RESET" : "BLE ERROR", actions, 1);
    }
    const char *layout[] = {"LAYOUT H", "LAYOUT V1", "LAYOUT V2"};
    const char *options[] = {layout[oledFrame.rotation], panelCaseFan ? "FAN CASE" : "FAN RAD", "BLUETOOTH", "BACK"};
    drawOptions("SETTINGS", options, 4);
}

void drawBluetooth(int x, int y) {
    if (!bleServer || blePaused) {
        oledFrame.text(x,y,"OFF");
        return;
    }
    const uint8_t rows[] = {4, 6, 21, 14, 21, 6, 4};
    for (int row = 0; row < 7; ++row) {
        for (int col = 0; col < 5; ++col)
            if (rows[row] & (16 >> col)) oledFrame.pixel(x+col, y+row);
    }
    const uint32_t link = connection.load();
    if (link & 1) oledFrame.text(x+8, y, authorized && session == link ? "+" : "?");
}

void drawWifi(int x, int y) {
    if (stationOnline()) {
        const uint16_t arcs[] = {0x07c, 0x183, 0, 0x038, 0x044, 0, 0x010};
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 9; ++col)
                if (arcs[row] & (1 << col)) oledFrame.pixel(x+1+col, y+row);
    } else if (WiFi.getMode() & WIFI_AP) {
        oledFrame.text(x,y,"AP");
    } else {
        oledFrame.text(x+3,y,"X");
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
    snprintf(pwm, sizeof(pwm), "%u%%", unsigned(fanEdit ? (panelCaseFan ? caseRequestPwm : fan.target) : fan.applied));
    if (relayOnly(fan)) strcpy(pwm,fan.on?"ON":"OFF");
    if (pumpUsesPwm() && (pumpOn || pumpEdit))
        snprintf(pump, sizeof(pump), "%u%%", unsigned(pumpEdit ? pumpDrive.target : pumpDrive.applied));
    else
        strcpy(pump, pumpOn ? "ON" : "OFF");

    unsigned fanPhase = (relayOnly(fan) ? fan.on : fan.applied) ? now/110 : 0, dropPhase = now/125;
    const char *fanLabel = "FAN";
    if (panelCaseFan) {
        fanLabel = caseMode == CaseMode::Combined ? "MIX" : caseMode == CaseMode::Sensor ? "AUTO" : "CASE";
    }
    char temperature[8] = "-- C";
    if (enclosureDeciC >= 0)
        snprintf(temperature, sizeof(temperature), "%d.%dC", enclosureDeciC/10, enclosureDeciC%10);
    if (!vertical) {
        if (panelZone == 0) fb.box(0,0,128,28);
        fb.text(3,1,ip);
        fb.text(96,1,uptime);
        fb.text(3,9,"KEY");
        fb.text(27,9,key);
        drawBluetooth(4,18);
        drawWifi(30,18);
        fb.text(57,18,"CASE");
        fb.text(87,18,temperature);
        fb.box(0,29,63,35);
        fb.box(65,29,63,35);
        if (panelZone == 1) fb.text(55,31,">");
        if (panelZone == 2) fb.text(120,31,">");
        fb.fan(14,46,fanPhase);
        fb.drop(79,35,pumpOn,dropPhase);
        fb.text(29,35,fanEdit ? "SET" : fanLabel);
        fb.text(94,35,pumpEdit ? "SET" : "PUMP");
        fb.text(29,48,pwm);
        fb.text(94,48,pump);
    } else {
        if (panelZone == 0) fb.box(0,0,64,58);
        fb.text(2,2,uptime);
        fb.text(38,2,"MENU");
        if (uint32_t(address)) fb.portraitIp(13, ip);
        else fb.center(32,13,ip);
        drawBluetooth(2,26);
        drawWifi(49,26);
        if (strlen(key) > 8) fb.text(8,42,key+8);
        key[8] = 0;
        fb.text(8,34,key);
        fb.center(32,50,temperature);
        fb.box(0,59,64,34);
        fb.box(0,94,64,34);
        if (panelZone == 1) fb.text(56,62,">");
        if (panelZone == 2) fb.text(56,97,">");
        fb.fan(15,76,fanPhase);
        fb.text(30,66,fanEdit ? "SET" : fanLabel);
        fb.text(30,79,pwm);
        fb.drop(15,99,pumpOn,dropPhase);
        fb.text(30,101,pumpEdit ? "SET" : "PUMP");
        fb.text(30,114,pump);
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
    if (panelMenu) {
        const int count = bleMenu == BleMenu::Closed ? 4 : bleMenu == BleMenu::Controls ? 3 :
                          bleMenu == BleMenu::ConfirmReset ? 2 : 1;
        panelMenuItem = (panelMenuItem + count + direction) % count;
    }
    else if (!panelEdit) panelZone = (panelZone + 3 + direction) % 3;
    else if (panelZone == 1 || (panelZone == 2 && pumpUsesPwm())) {
        if (panelZone == 1 && panelCaseFan) {
            requestEnclosure(caseRequestOn, constrain(int(caseRequestPwm) + 5*direction, 0, 100));
            return;
        }
        Fan &drive = panelZone == 1 ? panelFan() : pumpDrive;
        setFanTarget(drive, constrain(int(drive.target) + 5*direction, 0, 100));
    }
}

void clickPanel() {
    if (!panelMenu && panelZone == 1 && panelCaseFan && caseMode == CaseMode::Sensor) return;
    if (panelMenu) {
        if (bleMenu == BleMenu::Controls) {
            if (panelMenuItem == 0) {
                if (setBlePaused(!blePaused)) {
                    bleMenu = BleMenu::Closed;
                    panelMenu = false;
                } else bleMenu = BleMenu::Error;
            } else if (panelMenuItem == 1) {
                bleMenu = BleMenu::ConfirmReset;
                panelMenuItem = 0;
            } else bleMenu = BleMenu::Closed;
        } else if (bleMenu != BleMenu::Closed) {
            if (bleMenu == BleMenu::ConfirmReset && panelMenuItem == 1)
                bleMenu = restoreBleDefaults() ? BleMenu::Done : BleMenu::Error;
            else bleMenu = BleMenu::Controls;
            panelMenuItem = 0;
        } else if (panelMenuItem == 0) {
            setPanelRotation((oledFrame.rotation + 1) % 3);
        } else if (panelMenuItem == 1) {
            panelCaseFan = !panelCaseFan;
            if (storageReady) storage.putBool("oledCaseFan", panelCaseFan);
        } else if (panelMenuItem == 2) {
            bleMenu = BleMenu::Controls;
            panelMenuItem = 0;
        } else panelMenu = false;
    } else if (panelEdit) panelEdit = false;
    else if (panelZone == 0) { panelMenu = true; panelMenuItem = 0; }
    else if (panelZone == 1 && relayOnly(panelFan())) setFan(radiator,!radiator.on);
    else if (panelZone == 2 && !pumpUsesPwm()) setPump(!pumpOn);
    else panelEdit = true;
}

void updatePanel(uint32_t now) {
    if (emulation) return;
    if (panelZone == 1 && (relayOnly(panelFan()) || (panelCaseFan && caseMode == CaseMode::Sensor))) panelEdit = false;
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
    const bool reading = digitalRead(activePins[encoderButton]) == LOW;
    if (reading != lastReading) { lastReading = reading; changed = now; }
    if (reading != buttonDown && now - changed >= 30) {
        buttonDown = reading;
        if (buttonDown) { pressed = true; pressedAt = now; }
        else if (pressed) {
            pressed = false;
            if (now - pressedAt < 650) clickPanel();
            else if (!panelMenu && panelZone == 1 && (panelFan().ready || relayOnly(panelFan())) && !(panelCaseFan && caseMode == CaseMode::Sensor))
            {
                if (panelCaseFan) requestEnclosure(!caseRequestOn, caseRequestPwm);
                else setFan(radiator, !radiator.on);
            }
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
