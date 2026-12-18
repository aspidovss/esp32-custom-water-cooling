#pragma once

// SSD1306 page-order bitmap. Rotation is applied when writing each pixel.
struct OledCanvas {
    uint8_t bytes[1024] = {};
    uint8_t rotation = 0;
    int width() const { return rotation ? 64 : 128; }
    int height() const { return rotation ? 128 : 64; }

    void pixel(int x, int y) {
        if (x < 0 || y < 0 || x >= width() || y >= height()) return;
        int px = x, py = y;
        if (rotation == 1) { px = 127 - y; py = x; }
        if (rotation == 2) { px = y; py = 63 - x; }
        bytes[(py / 8) * 128 + px] |= uint8_t(1u << (py % 8));
    }

    void box(int x, int y, int w, int h) {
        for (int i = 0; i < w; ++i) { pixel(x+i,y); pixel(x+i,y+h-1); }
        for (int i = 1; i < h-1; ++i) { pixel(x,y+i); pixel(x+w-1,y+i); }
    }

    // Display-font glyphs are five columns, each seven pixels high.
    void text(int x, int y, const char *s, int step = 6) {
        for (; *s; ++s, x += step) {
            unsigned ch = static_cast<unsigned char>(*s);
            if (ch < 32 || ch > 126) ch = '?';
            for (int dx = 0; dx < 5; ++dx) {
                const uint8_t bits = pgm_read_byte(System5x7 + 6 + (ch - 32) * 5 + dx);
                for (int dy = 0; dy < 7; ++dy)
                    if (bits & (1u << dy)) pixel(x+dx,y+dy);
            }
        }
    }

    void center(int x, int y, const char *s) { text(x - int(strlen(s))*3, y, s); }

    // Three columns per digit, one per dot and one blank between glyphs.
    void portraitIp(int y, const char *address) {
        static constexpr uint8_t digits[10][3] = {
            {0x7f,0x41,0x7f}, {0x42,0x7f,0x40}, {0x79,0x49,0x4f},
            {0x49,0x49,0x7f}, {0x0f,0x08,0x7f}, {0x4f,0x49,0x79},
            {0x7f,0x49,0x79}, {0x01,0x01,0x7f}, {0x7f,0x49,0x7f},
            {0x4f,0x49,0x7f}
        };
        int span = -1;
        for (const char *p = address; *p; ++p) span += *p == '.' ? 2 : 4;
        int x = (width() - span) / 2;
        for (const char *p = address; *p; ++p) {
            if (*p == '.') {
                pixel(x, y+6);
                x += 2;
            } else if (*p >= '0' && *p <= '9') {
                const auto &glyph = digits[*p - '0'];
                for (int col = 0; col < 3; ++col)
                    for (int row = 0; row < 7; ++row)
                        if (glyph[col] & (1 << row)) pixel(x+col, y+row);
                x += 4;
            }
        }
    }

    void fan(int cx, int cy, unsigned phase) {
        static constexpr int8_t cs[] = {16,15,11,6,0,-6,-11,-15,-16,-15,-11,-6,0,6,11,15};
        static constexpr int8_t sn[] = {0,6,11,15,16,15,11,6,0,-6,-11,-15,-16,-15,-11,-6};
        for (int y = -10; y <= 10; ++y) {
            for (int x = -10; x <= 10; ++x) {
                const int r2 = x*x+y*y;
                const int u = x*cs[phase&15]+y*sn[phase&15];
                const int v = y*cs[phase&15]-x*sn[phase&15];
                const int along = abs(u), across = abs(v);
                const bool blade = r2 < 78 && r2 > 8 &&
                    ((u*v >= 0 && along >= 25 && across >= 8 && across < (along+10)/2)
                    || (u*v < 0 && across >= 25 && along >= 8 && along < (across+10)/2));
                if (r2 <= 5 || (r2 >= 91 && r2 <= 110) || blade) pixel(cx+x,cy+y);
            }
        }
    }

    void drop(int cx, int y0, bool on, unsigned phase) {
        static constexpr uint8_t half[] = {0,1,1,2,3,3,4,5,5,6,7,7,8,8,8,8,7,7,6,5,4,2,0};
        for (unsigned y = 0; y < sizeof(half); ++y) {
            const int w = half[y];
            pixel(cx-w,y0+y); pixel(cx+w,y0+y);
            if (!on) continue;
            for (int x = -w+1; x < w; ++x) {
                const int wave = 13 + int((x + 24 + phase) % 8 < 4);
                if (int(y) >= wave) pixel(cx+x,y0+y);
            }
        }
        if (on) pixel(cx + int(phase%5)-2, y0 + 8 + int(phase%3));
    }
};
