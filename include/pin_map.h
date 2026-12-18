#pragma once
// Stable order shared by NVS and /api/pins. Append only with a new storage key.
enum Signal { pumpRelay, pumpPwm, fanRelay, fanPwm, casePwm, enclosureDht11,
              irRx, irTxPin, oledSda, oledScl, encoderA, encoderB, encoderButton, signalCount };
struct PinMap {
    uint8_t values[signalCount]={
        config::pumpRelay,config::pumpPwm,config::fanRelay,config::fanPwm,config::casePwm,
        config::enclosureDht11,config::irRx,config::irTx,config::oledSda,config::oledScl,
        config::encoderA,config::encoderB,config::encoderButton
    };
    uint8_t &operator[](int i) { return values[i]; }
    bool valid() const {
        uint64_t used=0;
        for (auto pin:values) {
            if (!allowedPin(pin) || (used & (1ULL<<pin))) return false;
            used|=1ULL<<pin;
        }
        return true;
    }
    static bool allowedPin(int n) {
        for (auto p:choices) if (p==n) return true;
        return false;
    }
    // ESP32 30-pin: avoid flash, boot straps, serial console and input-only pads.
    static constexpr uint8_t choices[]={13,14,16,17,18,19,21,22,23,25,26,27,32,33};
};
constexpr uint8_t PinMap::choices[];
PinMap activePins;
#if !CWC_LEGACY
PinMap savedPins;
const char pinKey[]="gpioMap1";
bool pendingPins() { return memcmp(activePins.values,savedPins.values,signalCount)!=0; }

void loadPins() {
    if (!storageReady) return;
    PinMap stored;
    if (storage.getBytesLength(pinKey)==sizeof(stored) &&
        storage.getBytes(pinKey,&stored,sizeof(stored))==sizeof(stored) && stored.valid())
        activePins=stored;
    else {
        int old=storage.getUShort("dhtCfg",0)>>8;
        if (old==14 || old==17) activePins[enclosureDht11]=old;
    }
    savedPins=activePins;
}

String pinList(const uint8_t *pins,size_t length) {
    String out="[";
    for (size_t i=0;i<length;++i) {
        if (i) out+=',';
        out+=int(pins[i]);
    }
    return out+"]";
}
#endif
