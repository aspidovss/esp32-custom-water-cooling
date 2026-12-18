#include <Arduino.h>
#include <BLEDevice.h>
#include <BLE2902.h>
#include <atomic>
#include <mbedtls/md.h>
#include <mbedtls/gcm.h>
#include <mbedtls/platform_util.h>
#include <IRrecv.h>
#include <IRsend.h>
#include <IRutils.h>
#include <Preferences.h>
#include <SSD1306Ascii.h>
#include <SSD1306AsciiWire.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>
#include <driver/gpio.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <memory>

#include <esp_ota_ops.h>
#include "config.h"
#ifndef CWC_LEGACY
#define CWC_LEGACY 0
#endif
#if CWC_LEGACY
#define CWC_VERSION "1.4.0-legacy"
#else
#define CWC_VERSION "2.0.0"
#include "enclosure_dht.h"
#include <mbedtls/base64.h>
#include <mbedtls/pkcs5.h>
#endif
extern "C" bool verifyRollbackLater() { return true; }
#if CWC_LEGACY
#include "web_ui.h"
#else
#include <cwc_pages.h>
#endif

namespace {
#ifndef COOLER_EMULATION
#define COOLER_EMULATION 0
#endif
constexpr bool emulation = COOLER_EMULATION != 0;
static_assert(config::irSlots <= 32, "Emulation storage uses one bit per slot");
constexpr uint8_t pwmBits = 8;
constexpr uint16_t maxDuty = (1U << pwmBits) - 1;
constexpr uint16_t irBufferSize = 1024;
constexpr uint32_t maxIrFrameUs = 350000;

WebServer web(80);

Preferences storage;
bool storageReady = false;
#include "pin_map.h"
IRrecv &receiver() {
    static IRrecv instance(activePins[irRx], irBufferSize, 50);
    return instance;
}
IRsend &transmitter() {
    static IRsend instance(activePins[irTxPin], config::irTxInverted);
    return instance;
}
SSD1306AsciiWire oled;

std::atomic<uint32_t> connection{0};
std::atomic<bool> uploadLocked{false};
bool pumpOn = false;
#if !CWC_LEGACY
bool simulateFlow = true;
#endif
struct StartupTiming {
    uint16_t boostMs = config::fanBoostMs;
    uint16_t rampMs = config::fanRampMs;
};

struct Fan {
    uint8_t pin;
    uint8_t channel;
    bool inverted;
    uint8_t minimum;
    uint8_t maximum = 100;
    uint8_t target;
    uint16_t frequencyHz;
    StartupTiming timing, activeTiming;
    bool ready = false;
    bool on = false;
    uint8_t applied = 0;
    uint32_t started = 0;

    Fan(uint8_t pin, uint8_t channel, bool inverted, uint8_t minimum, uint8_t target,
        uint16_t frequencyHz = config::fanPwmHz)
        : pin(pin), channel(channel), inverted(inverted), minimum(minimum), target(target),
          frequencyHz(frequencyHz) {}
};
Fan radiator(config::fanPwm, 0, config::fanPwmInverted, config::radiatorMinimum, config::radiatorDefault);
// Arduino-ESP32 2.x assigns one LEDC timer to each pair of channels.
Fan enclosure(config::casePwm, CWC_LEGACY ? 1 : 2, config::casePwmInverted, config::caseMinimum, config::caseDefault);

Fan pumpDrive(config::pumpPwm, 4, config::pumpPwmInverted,
              CWC_LEGACY ? config::legacyPumpMinimum : config::pumpMinimum, 100,
              CWC_LEGACY ? config::fanPwmHz : 20000);
enum class DriveMode : uint8_t { Relay, Mosfet, RelayMosfet };
using PumpMode = DriveMode;
DriveMode radiatorMode = DriveMode::RelayMosfet;
bool radiatorUsesPwm() { return radiatorMode != DriveMode::Relay; }
bool radiatorUsesRelay() { return radiatorMode != DriveMode::Mosfet; }
bool relayOnly(const Fan &fan) { return &fan == &radiator && !radiatorUsesPwm(); }
uint8_t radiatorDuty() { return radiatorUsesPwm() ? radiator.applied : (radiator.on ? 100 : 0); }
PumpMode pumpMode = PumpMode::Relay;
bool pumpRelaySettling = false;
uint32_t pumpRelayStarted = 0;
#if !CWC_LEGACY
constexpr uint16_t startupTimingMaxMs = 10000;
constexpr uint16_t pwmFrequencyMinHz = 100;

uint16_t pwmFrequencyMaxHz(const Fan &drive) {
    return &drive == &pumpDrive ? 30000 : 20000;
}

bool validStartupTiming(const StartupTiming &timing) {
    return timing.boostMs <= startupTimingMaxMs && timing.rampMs <= startupTimingMaxMs;
}

const char *startupTimingKey(const Fan &drive) {
    if (&drive == &radiator) return "radTiming";
    if (&drive == &enclosure) return "caseTiming";
    return "pumpTiming";
}

const char *pwmFrequencyKey(const Fan &drive) {
    if (&drive == &radiator) return "radFreqHz";
    if (&drive == &enclosure) return "caseFreqHz";
    return "pumpFreqHz";
}

bool applyPwmFrequency(const Fan &drive, uint16_t frequency) {
    return drive.ready && (emulation || ledcChangeFrequency(drive.channel, frequency, pwmBits) != 0);
}
#endif

bool pumpUsesPwm() { return pumpMode != PumpMode::Relay; }
const char *modeName(DriveMode mode) {
    switch (mode) {
        case PumpMode::Mosfet: return "mosfet";
        case PumpMode::RelayMosfet: return "relay-mosfet";
        default: return "relay";
    }
}
bool savePumpPwm(uint8_t minimum, uint8_t maximum, uint8_t target) {
    if (!storageReady) return false;
#if CWC_LEGACY
    const uint16_t settings = (uint16_t(minimum) << 8) | target;
    if (storage.putUShort("pumpPwmCfg", settings) != sizeof(settings)) return false;
#else
    const uint32_t settings = (uint32_t(minimum) << 16) | (uint32_t(maximum) << 8) | target;
    if (storage.putUInt("pumpRangeCfg", settings) != sizeof(settings)) return false;
#endif
    pumpDrive.minimum = minimum;
    pumpDrive.maximum = maximum;
    pumpDrive.target = target;
    return true;
}

bool occupied[config::irSlots] = {};
uint8_t learningSlot = 0;
uint32_t learnStarted = 0;
const char *irStatus = "idle";
uint8_t irKey = 0;
struct IrTransmission {
    uint16_t pulses[irBufferSize];
    uint16_t length = 0;
    uint16_t count = 0;
    uint16_t sent = 0;
    uint16_t duration = 0;
    uint16_t gap = 0;
    uint32_t frameMs = 0;
    uint32_t started = 0;
    uint32_t nextFrameAt = 0;
    bool active = false;
} irTx;
char deviceName[24];
char accessKey[24];

void setRelay(uint8_t pin, bool activeLow, bool on) {
    if (emulation) return;
    gpio_set_level(static_cast<gpio_num_t>(pin), on != activeLow);
}

void initRelay(uint8_t pin, bool activeLow) {
    setRelay(pin, activeLow, false);
    pinMode(pin, OUTPUT);
}

void writePwm(Fan &fan, uint8_t percent) {
    // Includes the OTA full-speed path. Relay-only wiring bypasses the MOSFET.
    if (relayOnly(fan)) percent=0;
    if (!fan.ready) return;
    if (!emulation && fan.applied != percent) {
        const uint16_t duty = (percent * maxDuty + 50) / 100;
        ledcWrite(fan.channel, fan.inverted ? maxDuty - duty : duty);
    }
    fan.applied = percent;
}

void initFan(Fan &fan) {
    if (emulation) {
        fan.ready = true;
        return;
    }
    gpio_set_level(static_cast<gpio_num_t>(fan.pin), fan.inverted);
    pinMode(fan.pin, OUTPUT);
    fan.ready = ledcSetup(fan.channel, fan.frequencyHz, pwmBits) != 0;
    if (fan.ready) {
        ledcWrite(fan.channel, fan.inverted ? maxDuty : 0);
        ledcAttachPin(fan.pin, fan.channel);
    }
}

uint32_t startupHoldMs(const Fan &fan) {
    return fan.activeTiming.boostMs + (&fan == &radiator && radiatorUsesRelay() ? config::relaySettleMs : 0);
}

void setFan(Fan &fan, bool on) {
    if (fan.on == on) return;
    if (on) {
        if (&fan != &pumpDrive) fan.activeTiming = fan.timing;
        const bool boost = startupHoldMs(fan) || fan.activeTiming.rampMs;
        writePwm(fan, fan.target && boost ? fan.maximum : fan.target);
        if (&fan == &radiator && radiatorUsesRelay()) setRelay(activePins[fanRelay], config::fanRelayActiveLow, true);
        fan.started = millis();
    } else {
        if (&fan == &radiator && radiatorUsesRelay()) setRelay(activePins[fanRelay], config::fanRelayActiveLow, false);
        writePwm(fan, 0);
    }
    fan.on = on;
}

void setFanTarget(Fan &fan, uint8_t target) {
    const uint8_t next = constrain(target, fan.minimum, fan.maximum);
    if (fan.on && !fan.target && next) fan.started = millis();
    fan.target = next;
}

void updateFan(Fan &fan, uint32_t now) {
    if (!fan.on || relayOnly(fan)) return;
    if (!fan.target) {
        writePwm(fan, 0);
        return;
    }
    const uint32_t elapsed = now - fan.started;
    const uint32_t hold = startupHoldMs(fan);
    if (elapsed < hold) {
        writePwm(fan, fan.maximum);
        return;
    }

    const uint32_t rampElapsed = elapsed - hold;
    const uint32_t rampMs = fan.activeTiming.rampMs;
    const uint8_t target = fan.target;
    if (!rampMs || rampElapsed >= rampMs) {
        writePwm(fan, target);
        return;
    }
    writePwm(fan, fan.maximum - ((fan.maximum - target) * rampElapsed) / rampMs);
}

#if !CWC_LEGACY
EnclosureDht enclosureSensor(config::enclosureDht11);
int enclosureDeciC = -1;
enum class CaseMode : uint8_t { Standard, Sensor, Combined };
CaseMode caseMode = CaseMode::Standard;
bool caseRequestOn = false, thermalDemand = false;
uint8_t caseRequestPwm = config::caseDefault;
uint8_t caseStartC = 30, caseFullC = 45;

int thermalDuty() {
    if (caseMode == CaseMode::Standard || enclosureDeciC < 0) {
        thermalDemand = false;
        return caseMode == CaseMode::Standard ? 0 : enclosure.maximum;
    }
    const int start = caseStartC * 10, full = caseFullC * 10;
    thermalDemand = enclosureDeciC >= start - (thermalDemand ? 10 : 0);
    if (!thermalDemand) return 0;
    if (enclosureDeciC >= full) return enclosure.maximum;
    const int low = max(1, int(enclosure.minimum));
    return low + (enclosure.maximum - low) * max(0, enclosureDeciC - start) / (full - start);
}

void controlEnclosure() {
    if (!enclosure.ready || uploadLocked) return;
    caseRequestPwm = constrain(caseRequestPwm, enclosure.minimum, enclosure.maximum);
    const int thermal = thermalDuty();
    const bool manual = caseMode != CaseMode::Sensor && caseRequestOn;
    const bool on = manual || thermal > 0;
    const int target = on ? max(thermal, manual ? int(caseRequestPwm) : 0) : caseRequestPwm;
    setFanTarget(enclosure, target);
    setFan(enclosure, on);
}

void requestEnclosure(bool on, uint8_t duty) {
    caseRequestOn = on;
    caseRequestPwm = duty;
    controlEnclosure();
}

void updateEnclosureSensor() {
    static uint32_t lastReadUs;
    if (emulation || uploadLocked || micros() - lastReadUs < 2000000UL) return;
    lastReadUs = micros();
    enclosureDeciC = enclosureSensor.readDeciC();
    controlEnclosure();
}
#endif

void startPumpDrive() {
    setFan(pumpDrive, true);
}

bool setPump(bool on) {
    if (on == pumpOn) return true;
    if (on && pumpUsesPwm() && !pumpDrive.ready) return false;
    if (on) pumpDrive.activeTiming = pumpDrive.timing;
    if (!on) {
        pumpRelaySettling = false;
        setFan(pumpDrive, false);
        setRelay(activePins[pumpRelay], config::pumpRelayActiveLow, false);
    } else if (pumpMode == PumpMode::RelayMosfet) {
        setRelay(activePins[pumpRelay], config::pumpRelayActiveLow, true);
        pumpRelayStarted = millis();
        pumpRelaySettling = true;
    } else if (pumpMode == PumpMode::Mosfet) {
        startPumpDrive();
    } else {
        setRelay(activePins[pumpRelay], config::pumpRelayActiveLow, true);
    }
    pumpOn = on;
    return true;
}

void updatePump(uint32_t now) {
    if (pumpRelaySettling) {
        if (now - pumpRelayStarted < config::relaySettleMs) return;
        pumpRelaySettling = false;
        startPumpDrive();
        return;
    }
    updateFan(pumpDrive, now);
}

#if CWC_LEGACY
bool oledReady = false;
uint8_t panelSelection = 0;
uint8_t encoderState = 0;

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
    if (oledReady) {
        oled.begin(&Adafruit128x64, config::oledAddress);
        oled.setFont(System5x7);
        oled.clear();
    }
}

void drawPanelLine(uint8_t row, const char *line) {
    static char previous[6][24] = {};
    if (!strcmp(previous[row], line)) return;
    snprintf(previous[row], sizeof(previous[row]), "%s", line);
    oled.setCursor(0, row);
    oled.print(line);
    oled.clearToEOL();
}

void recoverNetwork();
void updatePanel(uint32_t now) {
    if (emulation) return;
    static const int8_t steps[16] = {0, 1, -1, 0, -1, 0, 0, 1, 1, 0, 0, -1, 0, -1, 1, 0};
    static int8_t movement = 0;
    const uint8_t next = readEncoder();
    if ((encoderState ^ next) == 3) movement = 0;
    else movement += steps[(encoderState << 2) | next];
    encoderState = next;
    if (abs(movement) >= 4) {
        if (panelSelection) {
            Fan &fan = panelSelection == 1 ? radiator : enclosure;
            const int target = int(fan.target) + (movement > 0 ? 5 : -5);
            setFanTarget(fan, constrain(target, 0, 100));
        }
        movement = 0;
    }

    static bool lastReading = false;
    static bool buttonDown = false;
    static bool pressed = false;
    static uint32_t changed = 0;
    static uint32_t pressedAt = 0;
    const bool reading = digitalRead(activePins[encoderButton]) == LOW;
    if (reading != lastReading) {
        lastReading = reading;
        changed = now;
    }
    if (reading != buttonDown && now - changed >= 30) {
        buttonDown = reading;
        if (buttonDown) {
            pressed = true;
            pressedAt = now;
        } else if (pressed) {
            pressed = false;
            if (now - pressedAt < 650) panelSelection = (panelSelection + 1) % 3;
            else if (!panelSelection) setPump(!pumpOn);
            else {
                Fan &fan = panelSelection == 1 ? radiator : enclosure;
                if (fan.ready) setFan(fan, !fan.on);
            }
        }
    }

    if (pressed && now - pressedAt >= 10000) {
        pressed = false;
        recoverNetwork();
    }
    static uint32_t lastDraw = 0;
    if (!oledReady || now - lastDraw < 150) return;
    lastDraw = now;
    char line[24];
    snprintf(line, sizeof(line), "%c Pump: %s", panelSelection == 0 ? '>' : ' ', pumpOn ? "ON" : "OFF");
    drawPanelLine(0, line);
    snprintf(line, sizeof(line), "%c Rad %3u/%3u%%", panelSelection == 1 ? '>' : ' ',
             unsigned(radiator.applied), unsigned(radiator.target));
    drawPanelLine(1, line);
    snprintf(line, sizeof(line), "%c Case%3u/%3u%%", panelSelection == 2 ? '>' : ' ',
             unsigned(enclosure.applied), unsigned(enclosure.target));
    drawPanelLine(2, line);
    drawPanelLine(3, "Click: select");
    drawPanelLine(4, "Hold: on/off");
    String ip = WiFi.status()==WL_CONNECTED ? WiFi.localIP().toString() :
        (WiFi.getMode() & WIFI_AP ? WiFi.softAPIP().toString() : String("WiFi OFF / offline"));
    drawPanelLine(5, ip.c_str());
}

#else
#include "oled_panel.h"
#endif

void slotKey(uint8_t slot, char (&key)[8]) {
    snprintf(key, sizeof(key), "ir%u", static_cast<unsigned>(slot));
}

bool validFrame(const uint16_t *pulses, size_t count) {
    if (count < 6 || count > irBufferSize) return false;
    uint32_t total = 0;
    for (size_t i = 0; i < count; ++i) total += pulses[i];
    return total > 0 && total <= maxIrFrameUs;
}

void updateIr() {
    if (!learningSlot) return;
    if (millis() - learnStarted >= config::irLearnMs) {
        learningSlot = 0;
        irStatus = "timeout";
        if (!emulation) receiver().disableIRIn();
        return;
    }
    if (emulation) return;

    decode_results result{};
    if (!receiver().decode(&result)) return;
    if (result.overflow || result.repeat || result.rawlen < 7) {
        receiver().resume();
        return;
    }

    const size_t count = getCorrectedRawLength(&result);
    std::unique_ptr<uint16_t[]> pulses(resultToRawArray(&result));
    if (pulses && !validFrame(pulses.get(), count)) {
        receiver().resume();
        return;
    }

    receiver().disableIRIn();
    char key[8];
    slotKey(learningSlot, key);
    const size_t bytes = count * sizeof(uint16_t);
    if (pulses && storage.putBytes(key, pulses.get(), bytes) == bytes) {
        occupied[learningSlot - 1] = true;
        irStatus = "saved";
    } else {
        irStatus = "failed";
    }
    learningSlot = 0;
}

const char *startIr(uint8_t slot, uint16_t count, uint16_t duration, uint16_t gap) {
    if (learningSlot) return "learning";
    if (irTx.active) return "sending";
    if (!storageReady) return "storage";
    if (!occupied[slot - 1]) return "empty";
    irTx.frameMs = 67;
    if (!emulation) {
        char key[8];
        slotKey(slot, key);
        const size_t bytes = storage.getBytesLength(key);
        const size_t length = bytes / sizeof(uint16_t);
        if (!bytes || bytes % sizeof(uint16_t) || length > irBufferSize ||
            storage.getBytes(key, irTx.pulses, bytes) != bytes || !validFrame(irTx.pulses, length)) {
            return "storage";
        }
        irTx.length = length;
        uint32_t us = 0;
        for (size_t i = 0; i < length; ++i) us += irTx.pulses[i];
        irTx.frameMs = (us + 999) / 1000;
    }
    irKey = slot;
    irTx.sent = 0;
    irTx.count = count;
    irTx.duration = duration;
    irTx.gap = gap;
    irTx.nextFrameAt = millis();
    irTx.active = true;
    irStatus = "sending";
    return nullptr;
}

void updateIrTransmission() {
    if (!irTx.active) return;
    const uint32_t now = millis();
    if (int32_t(now - irTx.nextFrameAt) < 0) return;
    if (!irTx.sent) irTx.started = now;
    else if (irTx.duration && now - irTx.started + irTx.frameMs > irTx.duration) {
        irTx.active = false;
        irStatus = "sent";
        return;
    }

    if (!emulation) transmitter().sendRaw(irTx.pulses, irTx.length, config::irCarrierKhz);
    ++irTx.sent;
    const uint32_t finished = emulation ? now + irTx.frameMs : millis();
    irTx.nextFrameAt = finished + irTx.gap;
    if ((!irTx.duration && irTx.sent >= irTx.count) ||
        (irTx.duration && irTx.nextFrameAt - irTx.started + irTx.frameMs > irTx.duration)) {
        irTx.active = false;
        irStatus = "sent";
    }
}

uint32_t simulationSlots() {
    if (storage.isKey("simKeys")) return storage.getUInt("simKeys", 0);
    return storage.getUChar("simSlots", 0);
}

template <typename Number>
bool parseNumber(const String &value, unsigned maximum, Number &result, size_t maxDigits = 3) {
    if (value.isEmpty() || value.length() > maxDigits) return false;
    unsigned number = 0;
    for (size_t i = 0; i < value.length(); ++i) {
        const char c = value[i];
        if (c < '0' || c > '9') return false;
        number = number * 10 + c - '0';
    }
    if (number > maximum) return false;
    result = number;
    return true;
}

const char *parseIrSend(const String &args) {
    const int first = args.indexOf(' ');
    uint8_t slot;
    if (!parseNumber(first < 0 ? args : args.substring(0, first), config::irSlots, slot) || !slot) {
        return "command";
    }
    if (first < 0) return startIr(slot, config::irDefaultFrames, 0, config::irDefaultGapMs);

    const int second = args.indexOf(' ', first + 1);
    const int third = second < 0 ? -1 : args.indexOf(' ', second + 1);
    if (third < 0) return "command";
    const String mode = args.substring(first + 1, second);
    const String amountText = args.substring(second + 1, third);
    const String gapText = args.substring(third + 1);
    const auto decimal = [](const String &value) -> unsigned {
        if (value.isEmpty() || value.length() > 5) return 0;
        unsigned result = 0;
        for (unsigned i = 0; i < value.length(); ++i) {
            if (value[i] < '0' || value[i] > '9') return 0;
            result = result * 10 + value[i] - '0';
        }
        return result;
    };
    const unsigned amount = decimal(amountText);
    const unsigned gap = decimal(gapText);
    if (gap < 30 || gap > 500) return "irrange";
    if (mode == "count" && amount >= 1 && amount <= 50) return startIr(slot, amount, 0, gap);
    if (mode == "time" && amount >= 100 && amount <= 10000) return startIr(slot, 0, amount, gap);
    return "irrange";
}

// Both interfaces use the same commands and update the same outputs.
const char *execute(const String &command) {
#if !CWC_LEGACY
    if (command.startsWith("casetemp ")) {
        const int split = command.indexOf(' ', 11);
        uint8_t start, full;
        if (split < 0 || command[9] < '0' || command[9] > '2' || command[10] != ' ' ||
            !parseNumber(command.substring(11, split), 49, start) ||
            !parseNumber(command.substring(split + 1), 50, full) || start >= full) return "caseThresholds";
        const CaseMode mode = CaseMode(command[9] - '0');
        if (mode != CaseMode::Standard && !enclosure.ready) return "pwm";
        const uint32_t settings = (uint32_t(mode) << 16) | (start << 8) | full;
        if (!storageReady || storage.putUInt("caseTemp", settings) != sizeof(settings)) return "storage";
        if (mode == CaseMode::Sensor) caseRequestOn = false;
        caseMode = mode;
        caseStartC = start;
        caseFullC = full;
        controlEnclosure();
        return nullptr;
    }
    if (caseMode == CaseMode::Sensor && (command == "case on" || command == "case off" ||
                     command.startsWith("casepwm "))) return "caseAuto";
    if (command == "flow simulation on" || command == "flow simulation off") {
        const bool enabled = command.endsWith(" on");
        if (simulateFlow == enabled) return nullptr;
        if (!storageReady || storage.putBool("simulateFlow", enabled) != 1) return "storage";
        simulateFlow = enabled;
        return nullptr;
    }
    if (command.startsWith("oledrotate ")) {
        const String value = command.substring(11);
        uint8_t layout;
        if (value.length() != 1 || !parseNumber(value, 2, layout)) return "oledOrientation";
        return setPanelRotation(layout) ? nullptr : "storage";
    }
#endif
    if (command == "status") return nullptr;
    if (command == "irstop") {
        if (learningSlot && !emulation) receiver().disableIRIn();
        if (learningSlot || irTx.active) irStatus = "stopped";
        learningSlot = 0;
        irTx.active = false;
        return nullptr;
    }
    if (command == "sample") {
        if (!emulation) return "command";
        updateIr();
        if (!learningSlot) return "idle";
        const uint32_t mask = simulationSlots() | (uint32_t(1) << (learningSlot - 1));
        if (storage.putUInt("simKeys", mask) != sizeof(mask)) {
            irStatus = "failed";
            learningSlot = 0;
            return "storage";
        }
        occupied[learningSlot - 1] = true;
        learningSlot = 0;
        irStatus = "saved";
        return nullptr;
    }
    if (command == "pump on" || command == "pump off") {
        return setPump(command == "pump on") ? nullptr : "pwm";
    }
    if (command == "fans on" || command == "fans off" ||
        command == "case on" || command == "case off") {
        Fan &fan = command.startsWith("fans") ? radiator : enclosure;
        const bool on = command.endsWith(" on");
        if (on && !fan.ready && !relayOnly(fan)) return "pwm";
#if !CWC_LEGACY
        if (&fan == &enclosure) {
            requestEnclosure(on, caseRequestPwm);
            return nullptr;
        }
#endif
        setFan(fan, on);
        return nullptr;
    }

    uint8_t value;
#if !CWC_LEGACY
    if (command.startsWith("fans mode ")) {
        const String mode=command.substring(10);
        DriveMode next;
        if (mode=="relay") next=DriveMode::Relay;
        else if (mode=="mosfet") next=DriveMode::Mosfet;
        else if (mode=="relay-mosfet") next=DriveMode::RelayMosfet;
        else return "command";
        if (next==radiatorMode) return nullptr;
        if (radiator.on) return "fansRunning";
        if (next!=DriveMode::Relay && !radiator.ready) return "pwm";
        if (!storageReady || storage.putUChar("radMode",uint8_t(next))!=1) return "storage";
        setRelay(activePins[fanRelay],config::fanRelayActiveLow,false);
        writePwm(radiator,0);
        radiatorMode=next;
        return nullptr;
    }
    if (!radiatorUsesPwm() && (command.startsWith("pwm ") || command.startsWith("fanrange ") ||
        command.startsWith("fansfreq ") || command.startsWith("fanstime "))) return "fansRelay";
#endif
    if (command.startsWith("pump mode ")) {
        const String mode = command.substring(10);
        PumpMode next;
        if (mode == "relay") next = PumpMode::Relay;
        else if (mode == "mosfet") next = PumpMode::Mosfet;
#if !CWC_LEGACY
        else if (mode == "relay-mosfet") next = PumpMode::RelayMosfet;
#endif
        else return "command";
        if (next == pumpMode) return nullptr;
        if (pumpOn) return "pumpRunning";
        if (next != PumpMode::Relay && !pumpDrive.ready) return "pwm";
#if CWC_LEGACY
        if (!storageReady || storage.putBool("pumpMosfet", next != PumpMode::Relay) != 1) return "storage";
#else
        if (!storageReady || storage.putUChar("pumpMode", uint8_t(next)) != 1) return "storage";
#endif
        pumpMode = next;
        return nullptr;
    }
#if !CWC_LEGACY
    const bool pumpFrequency = command.startsWith("pumpfreq ");
    const bool radiatorFrequency = command.startsWith("fansfreq ");
    if (pumpFrequency || radiatorFrequency || command.startsWith("casefreq ")) {
        Fan &drive = pumpFrequency ? pumpDrive : (radiatorFrequency ? radiator : enclosure);
        uint16_t frequency;
        if (!parseNumber(command.substring(9), pwmFrequencyMaxHz(drive), frequency, 5) ||
            frequency < pwmFrequencyMinHz) return pumpFrequency ? "pumpFrequency" : "pwmFrequency";
        if (!drive.ready || (pumpFrequency && !pumpUsesPwm())) return "pwm";
        if (pumpFrequency ? pumpOn : drive.on) return "pwmFrequencyRunning";
        if (frequency == drive.frequencyHz) return nullptr;
        if (!storageReady) return "storage";
        if (!applyPwmFrequency(drive, frequency)) return "pwm";
        if (storage.putUShort(pwmFrequencyKey(drive), frequency) != sizeof(frequency)) {
            drive.ready = applyPwmFrequency(drive, drive.frequencyHz);
            return "storage";
        }
        drive.frequencyHz = frequency;
        return nullptr;
    }
    const bool pumpTiming = command.startsWith("pumptime ");
    const bool radiatorTiming = command.startsWith("fanstime ");
    if (pumpTiming || radiatorTiming || command.startsWith("casetime ")) {
        Fan &drive = pumpTiming ? pumpDrive : (radiatorTiming ? radiator : enclosure);
        if (!drive.ready || (pumpTiming && !pumpUsesPwm())) return "pwm";
        const int separator = command.indexOf(' ', 9);
        if (separator < 0) return "startupTime";
        StartupTiming next;
        if (!parseNumber(command.substring(9, separator), startupTimingMaxMs, next.boostMs, 5) ||
            !parseNumber(command.substring(separator + 1), startupTimingMaxMs, next.rampMs, 5)) return "startupTime";
        if (next.boostMs == drive.timing.boostMs && next.rampMs == drive.timing.rampMs) return nullptr;
        const uint32_t timing = (uint32_t(next.boostMs) << 16) | next.rampMs;
        if (!storageReady || storage.putUInt(startupTimingKey(drive), timing) != sizeof(timing)) return "storage";
        drive.timing = next;
        return nullptr;
    }
    if (command.startsWith("pumprange ")) {
        if (!pumpUsesPwm() || !pumpDrive.ready) return "pwm";
        const int separator = command.indexOf(' ', 10);
        uint8_t minimum, maximum;
        if (separator < 0 || !parseNumber(command.substring(10, separator), 100, minimum) ||
            !parseNumber(command.substring(separator + 1), 100, maximum) ||
            minimum < 1 || minimum > maximum) return "pumpRange";
        if (minimum == pumpDrive.minimum && maximum == pumpDrive.maximum) return nullptr;
        return savePumpPwm(minimum, maximum, constrain(pumpDrive.target, minimum, maximum))
            ? nullptr : "storage";
    }
#endif
    if (command.startsWith("pumpmin ") && parseNumber(command.substring(8), 100, value)) {
        if (!pumpUsesPwm() || !pumpDrive.ready) return "pwm";
        if (!value || value > pumpDrive.maximum) return "pumpRange";
        if (pumpDrive.minimum == value) return nullptr;
        return savePumpPwm(value, pumpDrive.maximum, max(value, pumpDrive.target)) ? nullptr : "storage";
    }
    if (command.startsWith("pumppwm ") && parseNumber(command.substring(8), 100, value)) {
        if (!pumpUsesPwm() || !pumpDrive.ready) return "pwm";
        if (value < pumpDrive.minimum || value > pumpDrive.maximum) return "pumpRange";
        if (pumpDrive.target == value) return nullptr;
        return savePumpPwm(pumpDrive.minimum, pumpDrive.maximum, value) ? nullptr : "storage";
    }
#if !CWC_LEGACY
    const bool radiatorLimit = command.startsWith("fanrange ");
    if (radiatorLimit || command.startsWith("caserange ")) {
        const unsigned start = radiatorLimit ? 9 : 10;
        const int separator = command.indexOf(' ', start);
        uint8_t minimum, maximum;
        if (separator < 0 || !parseNumber(command.substring(start, separator), 100, minimum) ||
            !parseNumber(command.substring(separator + 1), 100, maximum) ||
            maximum == 0 || minimum > maximum) return "fanRange";
        Fan &fan = radiatorLimit ? radiator : enclosure;
        if (fan.minimum == minimum && fan.maximum == maximum) return nullptr;
        const uint16_t range = (uint16_t(minimum) << 8) | maximum;
        const char *key = radiatorLimit ? "radRange" : "caseRange";
        if (!storageReady || storage.putUShort(key, range) != sizeof(range)) return "storage";
        fan.minimum = minimum;
        fan.maximum = maximum;
        setFanTarget(fan, fan.target);
        if (&fan == &enclosure) controlEnclosure();
        return nullptr;
    }
#endif
    if ((command.startsWith("pwm ") && parseNumber(command.substring(4), 100, value)) ||
        (command.startsWith("casepwm ") && parseNumber(command.substring(8), 100, value))) {
        Fan &fan = command.startsWith("pwm ") ? radiator : enclosure;
        if (!fan.ready) return "pwm";
#if !CWC_LEGACY
        if (&fan == &enclosure) {
            requestEnclosure(caseRequestOn, value);
            return nullptr;
        }
#endif
        setFanTarget(fan, value);
        return nullptr;
    }
    if (command.startsWith("learn ") &&
        parseNumber(command.substring(6), config::irSlots, value) && value > 0) {
        if (!storageReady) return "storage";
        if (learningSlot) return "learning";
        if (irTx.active) return "sending";
        learningSlot = value;
        irKey = value;
        irTx.sent = 0;
        learnStarted = millis();
        irStatus = "waiting";
        if (!emulation) receiver().enableIRIn();
        return nullptr;
    }
    if (command.startsWith("send ")) return parseIrSend(command.substring(5));
    return "command";
}

String statusJson() {
    String json;
    json.reserve(560);
    json = "{\"emulation\":";
    json += emulation ? "true" : "false";
    if (CWC_LEGACY) json += ",\"legacy\":true";
    json += String(",\"bleConnected\":") + ((connection.load() & 1) ? "true" : "false");
    json += ",\"pump\":";
    json += pumpOn ? "true" : "false";
    json += String(",\"pumpMode\":\"") + modeName(pumpMode) + "\"";
#if !CWC_LEGACY
    json += String(",\"fansMode\":\"") + modeName(radiatorMode) + "\"";
    json += ",\"oledRotation\":" + String(oledFrame.rotation);
    json += ",\"caseTemperatureC\":";
    json += enclosureDeciC < 0 ? String("null") : String(enclosureDeciC / 10.0f, 1);
    json += ",\"caseMode\":" + String(uint8_t(caseMode));
    json += ",\"caseRequestPwm\":" + String(caseRequestPwm);
    json += caseRequestOn ? ",\"caseRequestOn\":true" : ",\"caseRequestOn\":false";
    json += caseMode == CaseMode::Sensor ? ",\"caseAuto\":true" : ",\"caseAuto\":false";
    json += ",\"caseStartC\":" + String(caseStartC) + ",\"caseFullC\":" + String(caseFullC);
    json += ",\"flowMeasured\":false";
    json += simulateFlow ? ",\"simulateFlow\":true" : ",\"simulateFlow\":false";
    json += ",\"pumpFrequencyHz\":" + String(pumpDrive.frequencyHz);
    json += ",\"fansFrequencyHz\":" + String(radiator.frequencyHz);
    json += ",\"fansBoostMs\":" + String(radiator.timing.boostMs);
    json += ",\"fansRampMs\":" + String(radiator.timing.rampMs);
    json += radiator.ready ? ",\"fansPwmReady\":true" : ",\"fansPwmReady\":false";
    json += ",\"caseFrequencyHz\":" + String(enclosure.frequencyHz);
    json += ",\"caseBoostMs\":" + String(enclosure.timing.boostMs);
    json += ",\"caseRampMs\":" + String(enclosure.timing.rampMs);
    json += enclosure.ready ? ",\"casePwmReady\":true" : ",\"casePwmReady\":false";
#endif
    json += ",\"pumpPwm\":" + String(pumpDrive.target);
    json += ",\"pumpApplied\":" + String(pumpDrive.applied);
    json += ",\"pumpMinimum\":" + String(pumpDrive.minimum);
    json += ",\"pumpMaximum\":" + String(pumpDrive.maximum);
    json += ",\"pumpBoostMs\":" + String(pumpDrive.timing.boostMs);
    json += ",\"pumpRampMs\":" + String(pumpDrive.timing.rampMs);
    json += pumpDrive.ready ? ",\"pumpPwmReady\":true" : ",\"pumpPwmReady\":false";
    json += ",\"fans\":";
    json += radiator.on ? "true" : "false";
    json += ",\"pwm\":";
    json += String(radiator.target);
    json += ",\"applied\":";
    json += String(radiatorDuty());
    json += ",\"minPwm\":";
    json += String(radiator.minimum);
    json += ",\"maxPwm\":" + String(radiator.maximum);
    json += ",\"caseFan\":";
    json += enclosure.on ? "true" : "false";
    json += ",\"casePwm\":";
    json += String(enclosure.target);
    json += ",\"caseApplied\":";
    json += String(enclosure.applied);
    json += ",\"caseMinPwm\":";
    json += String(enclosure.minimum);
    json += ",\"caseMaxPwm\":" + String(enclosure.maximum);
    json += ",\"ir\":\"";
    json += irStatus;
    json += "\",\"irKey\":";
    json += String(irKey);
    json += ",\"irSent\":";
    json += String(irTx.sent);
    json += ",\"slots\":[";
    for (uint8_t i = 0; i < config::irSlots; ++i) {
        if (i) json += ',';
        json += occupied[i] ? "true" : "false";
    }
    json += "]}";
    return json;
}

#if CWC_LEGACY
bool webLogin() { return web.authenticate("admin",accessKey); }
#else
bool allowed();
#include "web_access.h"
#endif
bool webAuthorized() {
    web.sendHeader("Cache-Control", "no-store");
    if (webLogin()) return true;
    web.requestAuthentication();
    return false;
}

#include "device.h"
void startWeb() {
    deviceRoutes();
    const char *headers[] = {"X-Controller-Command","Cookie"};
    web.collectHeaders(headers, 2);
#if !CWC_LEGACY
    web.on("/debug", HTTP_GET, [] {
        if (webAuthorized()) web.send_P(200,"text/html; charset=utf-8",russianWeb()?debugUiRU:debugUiEN);
    });
    web.on("/api/pins", HTTP_GET, [] {
        if (!webAuthorized()) return;
        PinMap defaults;
        web.sendHeader("Cache-Control","no-store");
        String json="{\"active\":"+pinList(activePins.values,signalCount);
        json+=",\"saved\":"+pinList(savedPins.values,signalCount);
        json+=",\"defaults\":"+pinList(defaults.values,signalCount);
        json+=",\"choices\":"+pinList(PinMap::choices,sizeof(PinMap::choices))+"}";
        web.send(200,"application/json",json);
    });
    web.on("/api/pins", HTTP_POST, [] {
        if (!allowed()) return;
        if (uploadLocked || restartPending || !storageReady) return web.send(409,"text/plain","busy");
        PinMap next;
        for (int i=0;i<signalCount;++i) {
            String value=web.arg(String("p")+i);
            long n=value.toInt();
            if (value!=String(n) || !PinMap::allowedPin(n)) return web.send(400,"text/plain","pin");
            next[i]=n;
        }
        if (!next.valid()) return web.send(400,"text/plain","duplicate");
        if (storage.putBytes(pinKey,&next,sizeof(next))!=sizeof(next)) return web.send(500,"text/plain","storage");
        savedPins=next;
        web.send(200,"text/plain",pendingPins()?"pending":"active");
    });
    web.on("/api/debug", HTTP_POST, [] {
        if (!allowed()) return;
        if (uploadLocked || restartPending || !storageReady) return web.send(409,"text/plain","busy");
        String pin=web.arg("pin"), ms=web.arg("ms");
        int duration=ms.toInt();
        if ((!PinMap::allowedPin(pin.toInt()) || pin!=String(pin.toInt())) || duration<18 || duration>40 || String(duration)!=ms)
            return web.send(400,"text/plain","range");
        const int next=pin.toInt();
        const int oldPin=enclosureSensor.pin, oldMs=enclosureSensor.startMs;
        PinMap updated=activePins;
        updated[enclosureDht11]=next;
        if (!updated.valid() || (oldPin!=next && pendingPins())) return web.send(409,"text/plain","pin");
        if (oldPin!=next || oldMs!=duration) {
            enclosureDeciC=-1;
            controlEnclosure();
            if (!enclosureSensor.configure(next,duration,emulation) ||
                storage.putUShort("dhtCfg",(oldPin<<8)|duration)!=2 ||
                (oldPin!=next && storage.putBytes(pinKey,&updated,sizeof(updated))!=sizeof(updated))) {
                enclosureSensor.configure(oldPin,oldMs,emulation);
                storage.putUShort("dhtCfg",(oldPin<<8)|oldMs);
                return web.send(500,"text/plain","config");
            }
            if (oldPin!=next) activePins=savedPins=updated;
        }
        web.send(200,"text/plain","OK");
    });
    web.on("/api/debug", HTTP_GET, [] {
        if (!webAuthorized()) return;
        web.sendHeader("Cache-Control","no-store");
        web.send(200,"application/json",enclosureSensor.json(emulation,enclosureDeciC));
    });
    web.on("/api/login",HTTP_POST,updateWebLogin);
#endif
    web.on("/", HTTP_GET, [] {
#if !CWC_LEGACY
        const char *webUi=russianWeb()?webUiRU:webUiEN;
#endif
        if (webAuthorized()) web.send_P(200, "text/html; charset=utf-8", webUi);
    });
    web.on("/api/status", HTTP_GET, [] {
        if (webAuthorized()) web.send(200, "application/json", statusJson());
    });
    web.on("/api/command", HTTP_POST, [] {
        if (!webAuthorized()) return;
        if (web.header("X-Controller-Command") != "1") {
            web.send(403, "text/plain", "header");
            return;
        }
        const String command = web.arg("command");
        const char *error = command.length() <= 32 ? execute(command) : "command";
        if (error) web.send(400, "text/plain", error);
        else web.send(200, "application/json", statusJson());
    });

}

#include "cwc_ble.h"
}  // namespace

void setup() {
    storageReady = storage.begin("cooler", false);
#if !CWC_LEGACY
    loadPins();
    radiator.pin=activePins[fanPwm];
    enclosure.pin=activePins[casePwm];
    pumpDrive.pin=activePins[pumpPwm];
    enclosureSensor.pin=activePins[enclosureDht11];
#endif
    if (!emulation) {
        initRelay(activePins[pumpRelay], config::pumpRelayActiveLow);
        initRelay(activePins[fanRelay], config::fanRelayActiveLow);
        transmitter().begin();
    }
    initFan(radiator);
    initFan(enclosure);
    initFan(pumpDrive);
    if (!emulation) initPanel();

    Serial.begin(115200);
    Serial.printf("\nCooler mode: %s\n", emulation ? "emulation" : "hardware");

#if !CWC_LEGACY
    loadPanelSettings();
#endif
#if !CWC_LEGACY
    if (storageReady) {
        for (Fan *drive : {&radiator, &enclosure, &pumpDrive}) {
            const uint16_t frequency = storage.getUShort(pwmFrequencyKey(*drive), drive->frequencyHz);
            if (frequency != drive->frequencyHz && frequency >= pwmFrequencyMinHz &&
                frequency <= pwmFrequencyMaxHz(*drive) && applyPwmFrequency(*drive, frequency)) {
                drive->frequencyHz = frequency;
            }
            const uint32_t fallback = (uint32_t(drive->timing.boostMs) << 16) | drive->timing.rampMs;
            const uint32_t saved = storage.getUInt(startupTimingKey(*drive), fallback);
            StartupTiming timing;
            timing.boostMs = saved >> 16;
            timing.rampMs = saved & 0xFFFF;
            if (validStartupTiming(timing)) drive->timing = timing;
        }
        for (Fan *fan : {&radiator, &enclosure}) {
            const uint16_t fallback = (uint16_t(fan->minimum) << 8) | fan->maximum;
            const uint16_t range = storage.getUShort(fan == &radiator ? "radRange" : "caseRange", fallback);
            const uint8_t minimum = range >> 8, maximum = range & 0xFF;
            if (maximum >= 1 && minimum <= maximum && maximum <= 100) {
                fan->minimum = minimum;
                fan->maximum = maximum;
                fan->target = constrain(fan->target, minimum, maximum);
            }
        }
    }
#endif
    if (storageReady) {
        const PumpMode oldMode = storage.getBool("pumpMosfet", false) ? PumpMode::Mosfet : PumpMode::Relay;
        pumpMode = oldMode;
#if !CWC_LEGACY
        const uint8_t radMode=storage.getUChar("radMode",uint8_t(DriveMode::RelayMosfet));
        if (radMode<=uint8_t(DriveMode::RelayMosfet)) radiatorMode=DriveMode(radMode);
        const uint8_t mode = storage.getUChar("pumpMode", uint8_t(oldMode));
        simulateFlow = storage.getBool("simulateFlow", true);
        if (mode <= uint8_t(PumpMode::RelayMosfet)) pumpMode = PumpMode(mode);
#endif
        const uint16_t settings = storage.getUShort("pumpPwmCfg", (uint16_t(pumpDrive.minimum) << 8) | pumpDrive.target);
        const uint8_t minimum = settings >> 8;
        const uint8_t target = settings & 0xFF;
        if (minimum >= 1 && minimum <= target && target <= 100) {
            pumpDrive.minimum = minimum;
            pumpDrive.target = target;
        }
#if !CWC_LEGACY
        const uint32_t range = storage.getUInt("pumpRangeCfg", 0);
        const uint8_t savedMin = (range >> 16) & 0xFF;
        const uint8_t savedMax = (range >> 8) & 0xFF;
        const uint8_t savedTarget = range & 0xFF;
        if (savedMin >= 1 && savedMin <= savedTarget && savedTarget <= savedMax && savedMax <= 100) {
            pumpDrive.minimum = savedMin;
            pumpDrive.maximum = savedMax;
            pumpDrive.target = savedTarget;
        }
#endif
    }
    if (storageReady) {
        const uint32_t simulationMask = emulation ? simulationSlots() : 0;
        for (uint8_t i = 0; i < config::irSlots; ++i) {
            if (emulation) {
                occupied[i] = (simulationMask & (uint32_t(1) << i)) != 0;
            } else {
                char key[8];
                slotKey(i + 1, key);
                occupied[i] = storage.getBytesLength(key) > 0;
            }
        }
    }

    snprintf(deviceName, sizeof(deviceName), "Cooler-%06lX",
             static_cast<unsigned long>(ESP.getEfuseMac() & 0xFFFFFF));
    const String storedKey = storageReady ? storage.getString("access", "") : String();
    if (storedKey.length() == 16) {
        storedKey.toCharArray(accessKey, sizeof(accessKey));
    } else {
        const auto first = static_cast<unsigned long>(esp_random());
        const auto second = static_cast<unsigned long>(esp_random());
        snprintf(accessKey, sizeof(accessKey), "%08lx%08lx", first, second);
        if (storageReady) storage.putString("access", accessKey);
    }

#if !CWC_LEGACY
    const uint16_t dhtCfg=storageReady?storage.getUShort("dhtCfg",0):0;
    if ((dhtCfg&255)>=18 && (dhtCfg&255)<=40) {

        enclosureSensor.startMs=dhtCfg&255;
    }
    if (!emulation) enclosureSensor.begin();
    if (storageReady) {
        const uint32_t saved = storage.getUInt("caseTemp", 0);
        const uint8_t start = saved >> 8, full = saved;
        if (start < full && full <= 50 && (saved >> 16) <= 2) {
            caseStartC = start;
            caseFullC = full;
            caseMode = CaseMode(saved >> 16);
        }
    }
    controlEnclosure();
    loadWebIdentity();
    Serial.printf("CWC " CWC_VERSION " Web user: %s\nAccess key: %s\n", identity.user, accessKey);
#else
    Serial.printf("CWC " CWC_VERSION " Web user: admin\nAccess key: %s\n", accessKey);
#endif
    startWeb();
    bleRoutes();
    initDevice();
    if (config::enableBluetooth) {
        startBluetooth();
    }
}

void loop() {
    static IPAddress lastStationIp;
    if (WiFi.status() == WL_CONNECTED && WiFi.localIP() != lastStationIp) {
        lastStationIp = WiFi.localIP();
        Serial.printf("Home network: http://%s/\n", lastStationIp.toString().c_str());
    }
    const uint32_t now = millis();
    updateFan(radiator, now);
    updateFan(enclosure, now);
    updatePump(now);
    updatePanel(now);
    updateIr();
#if !CWC_LEGACY
    updateEnclosureSensor();
    serialWebRecovery();
#endif
    tickDevice();
    if (webRunning) web.handleClient();
    cleanupUpload();
    if (restartPending) { delay(400); ESP.restart(); }
    updateBluetooth();
    updateIrTransmission();
    delay(1);
}
