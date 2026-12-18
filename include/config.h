#pragma once

#include <Arduino.h>

namespace config {
constexpr uint8_t pumpRelay = 25;
constexpr uint8_t pumpPwm = 16;
constexpr bool pumpPwmInverted = false;
constexpr uint8_t pumpMinimum = 60;
constexpr uint8_t legacyPumpMinimum = 70;
constexpr uint8_t fanRelay = 26;
constexpr uint8_t fanPwm = 27;
constexpr uint8_t casePwm = 23;
constexpr uint8_t enclosureDht11 = 14;  // Reserved for the enclosure sensor DATA line.
constexpr uint8_t irRx = 32;
constexpr uint8_t irTx = 33;
constexpr uint8_t oledSda = 21;
constexpr uint8_t oledScl = 22;
constexpr uint8_t oledAddress = 0x3C;
constexpr uint8_t encoderA = 18;
constexpr uint8_t encoderB = 19;
constexpr uint8_t encoderButton = 13;

// Set these to match the signals at the ESP32 pins, including any external driver.
constexpr bool pumpRelayActiveLow = true;
constexpr bool fanRelayActiveLow = true;
constexpr bool fanPwmInverted = false;
constexpr bool casePwmInverted = false;
constexpr bool irTxInverted = false;

constexpr uint32_t fanPwmHz = 1000;
constexpr uint32_t relaySettleMs = 50;
constexpr uint32_t fanBoostMs = 2000;
constexpr uint32_t fanRampMs = 1500;
constexpr uint8_t radiatorMinimum = 50;
constexpr uint8_t caseMinimum = 40;
constexpr uint8_t radiatorDefault = 70;
constexpr uint8_t caseDefault = 65;
constexpr uint16_t irCarrierKhz = 38;
constexpr uint8_t irSlots = 21;
constexpr uint32_t irLearnMs = 15000;
constexpr uint16_t irDefaultFrames = 3;
constexpr uint16_t irDefaultGapMs = 60;
constexpr bool enableBluetooth = true;
}

#if __has_include("wifi_local.h")
#include "wifi_local.h"
#else
constexpr char wifiSsid[] = "";
constexpr char wifiPassword[] = "";
#endif

