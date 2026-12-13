// Host test of the actual packet handler. No BLE adapter or live outputs needed.
#include <stdint.h>
#include <limits.h>
#include <string.h>
#include <assert.h>

namespace config { constexpr unsigned radiatorMinimum=50; }
struct Packet { uint32_t session; uint8_t size, data[20]; };
struct Fan { bool ready, on; uint8_t target; } radiator{true,false,70};
bool occupied[21],pumpOn;
uint8_t pendingColor,learningSlot,notification[20];
size_t length;
void setPump(bool on) { pumpOn=on; }
void setFan(Fan &fan,bool on) { fan.on=on; }
void notifyCwc(uint8_t *p,size_t n) {
    assert(n<=sizeof(notification));
    length=n;
    memcpy(notification,p,n);
}
#include "../include/legacy_mk1.h"

void send(uint8_t cmd,uint8_t en=0,uint8_t a=0,uint8_t b=0,uint8_t c=0) {
    Packet frame={1,8,{0xfe,cmd,en,a,b,c,0,0xef}};
    processPacket(frame);
}
int main() {
    Packet sw={1,2,{'s','w'}};
    processPacket(sw);
    assert(length==20 && !memcmp(notification,"MCU F/W Version: 1.2",20));
    send(0x32);
    assert(length==5 && notification[3]==0);
    for (int v=0;v<=3;v++) {
        send(0x1c,1,60,v);
        send(0x32);
        assert(pumpOn && length==5 && !memcmp(notification,"\xfe\x32\x00\x02\xef",5));
        send(0x1c);
        assert(!pumpOn);
    }
    send(0x1b,1,1);
    assert(radiator.on && radiator.target==50);
    for (int i=2;i<=100;i++) {
        unsigned before=radiator.target;
        send(0x1b,1,i);
        assert(radiator.on && radiator.target>=before && radiator.target<=100);
        if (i==50) assert(radiator.target==75);
    }
    assert(radiator.target==100);
    send(0x1b,1,0);
    assert(!radiator.on);
    send(0x1b,1,101);
    assert(!radiator.on);
    send(0x1b,1,50);
    send(0x1c,1,60,1);
    send(0x19,0,1);
    send(0x38);
    send(0x46,1,0);
    send(0x4a,1,0xa5);
    Packet bad={1,8,{0xfe,0x1c,0,0,0,0,0,0}};
    processPacket(bad);
    bad.size=7;
    bad.data[7]=0xef;
    processPacket(bad);
    assert(pumpOn && radiator.on && radiator.target==75);
    send(0x1b);
    assert(!radiator.on);
    send(0x1e,1,255);
    assert(!pendingColor);
    occupied[2]=occupied[9]=occupied[10]=true;
    send(0x1e,1,245,8,2);
    assert(pendingColor==10);
    send(0x1e,1,0,254,1);
    assert(pendingColor==11);
    send(0x1e);
    assert(pendingColor==3);
    return 0;
}
