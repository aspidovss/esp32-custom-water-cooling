#pragma once
// Only the Mk1 protocol is exposed without authentication. No CWC admin commands.
uint8_t pendingColor = 0;

constexpr uint8_t legacyDuty(unsigned speed) {
    return speed == 0 ? 0 : config::radiatorMinimum +
        ((speed-1)*(100-config::radiatorMinimum)+49)/99;
}
static_assert(legacyDuty(0)==0 && legacyDuty(1)==config::radiatorMinimum &&
              legacyDuty(100)==100, "Mk1 fan mapping");

uint8_t nearestColor(int r, int g, int b) {
    // Slots 10..21 follow the physical remote. Map to the closest learned key.
    static const uint8_t colors[][3] = {
        {255,0,0}, {0,255,0}, {90,0,160},
        {255,220,0}, {255,128,0}, {255,40,65},
        {255,60,0}, {0,0,255}, {135,0,255},
        {230,0,95}, {0,150,90}, {255,255,255}
    };
    int best=INT_MAX;
    uint8_t slot=0;
    for (unsigned i=0; i<sizeof(colors)/sizeof(colors[0]); ++i) {
        if (!occupied[9+i]) continue;
        int dr=r-colors[i][0], dg=g-colors[i][1], db=b-colors[i][2];
        int distance=dr*dr+dg*dg+db*db;
        if (distance<best) { best=distance; slot=10+i; }
    }
    return slot;
}

void processPacket(Packet &packet) {
    const auto p=packet.data;
    if (packet.size==2 && !memcmp(p,"sw",2)) {
        uint8_t version[]="MCU F/W Version: 1.1";
        notifyCwc(version,sizeof(version)-1);
        return;
    }
    if (packet.size!=8 || p[0]!=0xfe || p[7]!=0xef || p[2]>1) return;
    const bool enabled=p[2];
    switch (p[1]) {
        case 0x1b:
            if (enabled && p[3]>100) return;
            if (enabled && p[3]) {
                if (!radiator.ready) return;
                radiator.target=legacyDuty(p[3]);
            }
            setFan(radiator,enabled && p[3]);
            break;
        case 0x1c:
            if (!enabled || p[4]<=3) setPump(enabled);
            break;
        case 0x31: case 0x32: {
            uint8_t meter[]={0xfe,p[1],0,uint8_t(pumpOn ? 2 : 0),0xef};
            notifyCwc(meter,sizeof(meter));
            break;
        }
        case 0x1e:
            if (learningSlot) return;
            pendingColor=enabled ? nearestColor(p[3],p[4],p[5]) : (occupied[2] ? 3 : 0);
            break;
        default:
            // SYSTEM / LINE_OFF and link loss preserve the current cooling state.
            break;
    }
}
