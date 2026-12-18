#pragma once
#include <driver/rmt.h>
#include <freertos/ringbuf.h>

// Only the main loop touches the wire. HTTP and BLE read cached values.
struct EnclosureDht {
    uint8_t pin;
    explicit EnclosureDht(uint8_t p):pin(p){}
    const char *result="waiting";
    uint32_t ok=0, failed=0, timeouts=0, checksums=0;
    int idle=-1, humidity=-1;
    bool response=false;

    static constexpr rmt_channel_t channel=RMT_CHANNEL_4;
    RingbufHandle_t ring=nullptr;
    unsigned bits=0;
    int startMs=25, driven=-1, released=-1, replyUs=-1, pullUp=-1;
    bool installed=false;

    bool configure(int nextPin,int ms,bool simulated) {
        if (nextPin!=pin && !simulated) {
            if (installed && rmt_driver_uninstall(channel)!=ESP_OK) return false;
            gpio_reset_pin(static_cast<gpio_num_t>(pin));
            installed=false;
            ring=nullptr;
            pin=nextPin;
            begin();
        }
        pin=nextPin;
        startMs=ms;
        idle=driven=released=replyUs=humidity=-1;
        response=false;
        bits=0;
        result=ring || simulated?"waiting":"driver";
        return simulated || ring;
    }

    void begin() {
        auto gpio=static_cast<gpio_num_t>(pin);
        gpio_reset_pin(gpio);
        pullUp=-1;
        rmt_config_t cfg=RMT_DEFAULT_CONFIG_RX(gpio,channel);
        cfg.clk_div=80; // 1 us per tick
        cfg.rx_config.idle_threshold=500;
        cfg.rx_config.filter_ticks_thresh=80;
        cfg.rx_config.filter_en=true;
        if (rmt_config(&cfg)!=ESP_OK ||
            gpio_set_level(gpio,1)!=ESP_OK ||
            gpio_set_direction(gpio,GPIO_MODE_INPUT_OUTPUT_OD)!=ESP_OK ||
            (pullUp=(gpio_set_pull_mode(gpio,GPIO_PULLUP_ONLY)==ESP_OK))==0 ||
            !(installed=(rmt_driver_install(channel,1024,0)==ESP_OK)) ||
            rmt_get_ringbuf_handle(channel,&ring)!=ESP_OK)
            result="driver";
    }

    const char *decode(const rmt_item32_t *items,size_t count,uint8_t *bytes) {
        // Ignore the tail of our own LOW and the short HIGH before the reply.
        int low=0, previousHigh=-1;
        for (size_t i=0;i<count*2;++i) {
            const auto &item=items[i/2];
            int width=(i%2)?item.duration1:item.duration0;
            bool high=(i%2)?item.level1:item.level0;
            if (!width) break;
            if (!high) { low=width; continue; }
            if (!response) {
                if (low>=55 && low<=115 && width>=55 && width<=115) {
                    response=true;
                    replyUs=previousHigh;
                }
                previousHigh=width;
                continue;
            }
            if (low<25 || low>85 || width<10 || width>105) return "data_timeout";
            bytes[bits/8]=(bytes[bits/8]<<1) | (width>=48);
            if (++bits==40) return nullptr;
        }
        if (response) return "data_timeout";
        return count>=2?"handshake":"no_response";
    }

    const char *receive(uint8_t *bytes) {
        size_t size=0;
        while (void *old=xRingbufferReceive(ring,&size,0)) vRingbufferReturnItem(ring,old);
        auto gpio=static_cast<gpio_num_t>(pin);
        gpio_set_level(gpio,0);
        delay(startMs);
        driven=gpio_get_level(gpio);
        // Arm hardware before releasing DATA. No CPU polling during the frame.
        auto status=rmt_rx_start(channel,true);
        gpio_set_level(gpio,1);
        if (status!=ESP_OK) return "driver";
        auto *items=static_cast<rmt_item32_t*>(xRingbufferReceive(ring,&size,pdMS_TO_TICKS(12)));
        rmt_rx_stop(channel);
        const char *error=items?decode(items,size/sizeof(*items),bytes):"no_response";
        if (items) vRingbufferReturnItem(ring,items);
        delayMicroseconds(150);
        released=gpio_get_level(gpio);
        return driven==0?error:"drive_failed";
    }

    int readDeciC() {
        if (!ring) { ++failed; result="driver"; return -1; }
        bits=0;
        driven=released=replyUs=-1;
        idle=digitalRead(pin);
        response=false;
        humidity=-1;
        uint8_t b[5]={};
        if (!idle) result="line_low";
        else {
            result=receive(b);
            if (result) {
                if (strcmp(result,"driver") && strcmp(result,"drive_failed")) ++timeouts;
            }
            else if (uint8_t(b[0]+b[1]+b[2]+b[3])!=b[4]) {
                result="checksum";
                ++checksums;
            } else {
                int t=b[2]*10+(b[3]&15);
                if ((b[3]&128) || t>500 || b[0]>100 || (!b[0] && !t))
                    result="range";
                else {
                    result="ok";
                    ++ok;
                    humidity=b[0];
                    return t;
                }
            }
        }
        ++failed;
        return -1;
    }

    String json(bool simulated,int temperature) const {
        String s;
        s.reserve(360);
        s="{\"pin\":";
        s+=pin;
        s+=",\"startMs\":"; s+=startMs;
        s+=",\"lowPhase\":"; s+=driven;
        s+=",\"released\":"; s+=released;
        s+=",\"pullUp\":"; s+=pullUp;
        s+=",\"replyUs\":"; s+=replyUs;
        s+=",\"bits\":"; s+=bits;
        s+=",\"result\":\""; s+=simulated?"emulation":result;
        s+="\",\"idle\":"; s+=idle;
        s+=",\"response\":"; s+=int(response);
        s+=",\"temperature\":"; s+=temperature<0?String("null"):String(temperature/10.f,1);
        s+=",\"humidity\":"; s+=humidity<0?String("null"):String(humidity);
        s+=",\"ok\":"; s+=ok;
        s+=",\"failed\":"; s+=failed;
        s+=",\"timeouts\":"; s+=timeouts;
        s+=",\"checksums\":"; s+=checksums;
        return s+"}";
    }
};
