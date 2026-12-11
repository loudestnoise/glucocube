#include "Render.h"

#include <math.h>
#include <qrcode.h>
#include <string.h>

namespace {

constexpr int16_t W = 240;
constexpr int16_t H = 240;

// RGB565
constexpr uint16_t BLACK = 0x0000;
constexpr uint16_t WHITE = 0xFFFF;
constexpr uint16_t GRAY = 0x8410;
constexpr uint16_t DIM = 0x4208;
constexpr uint16_t FAINT = 0x2104;
constexpr uint16_t GREEN = 0x07E0;
constexpr uint16_t YELLOW = 0xFFE0;
constexpr uint16_t RED = 0xF800;
constexpr uint16_t ORANGE = 0xFD20;
constexpr uint16_t BAND = 0x0140;      // dark green: the target range on the graph
constexpr uint16_t BAND_EDGE = 0x0300;

// Layout of the value-and-graph view.
constexpr int16_t TOP_BAR_H = 26;
constexpr int16_t GRAPH_TOP = 132;
constexpr int16_t GRAPH_BOTTOM = 236;
constexpr int16_t GRAPH_LEFT = 4;
constexpr int16_t GRAPH_RIGHT = 235;

uint16_t levelColor(Level l) {
    switch (l) {
        case Level::UrgentLow:
        case Level::UrgentHigh:
            return RED;
        case Level::Low:
        case Level::High:
            return YELLOW;
        default:
            return GREEN;
    }
}

// Everything below works in screen coordinates; this turns them into band coordinates.
struct Band {
    Adafruit_GFX& g;
    U8G2_FOR_ADAFRUIT_GFX& u8;
    int16_t top;
    int16_t height;

    bool touches(int16_t y0, int16_t y1) const { return y1 >= top && y0 < top + height; }
    int16_t y(int16_t screenY) const { return screenY - top; }

    void fillRect(int16_t x, int16_t yy, int16_t w, int16_t h, uint16_t c) {
        if (touches(yy, yy + h)) g.fillRect(x, y(yy), w, h, c);
    }
    void hline(int16_t x, int16_t yy, int16_t w, uint16_t c) {
        if (touches(yy, yy + 1)) g.drawFastHLine(x, y(yy), w, c);
    }
    void vline(int16_t x, int16_t yy, int16_t h, uint16_t c) {
        if (touches(yy, yy + h)) g.drawFastVLine(x, y(yy), h, c);
    }
    void dot(int16_t x, int16_t yy, int16_t r, uint16_t c) {
        if (touches(yy - r, yy + r + 1)) g.fillCircle(x, y(yy), r, c);
    }
    void triangle(float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c) {
        const float lo = fminf(y0, fminf(y1, y2)), hi = fmaxf(y0, fmaxf(y1, y2));
        if (!touches((int16_t)lo, (int16_t)hi + 1)) return;
        g.fillTriangle(lroundf(x0), y(lroundf(y0)), lroundf(x1), y(lroundf(y1)), lroundf(x2), y(lroundf(y2)), c);
    }

    // Text with its baseline at screen row `baseline`.
    int16_t textWidth(const uint8_t* font, const char* s) {
        u8.setFont(font);
        return u8.getUTF8Width(s);
    }
    void text(const uint8_t* font, int16_t x, int16_t baseline, const char* s, uint16_t c) {
        u8.setFont(font);
        const int16_t asc = u8.getFontAscent(), desc = u8.getFontDescent();
        if (!touches(baseline - asc, baseline - desc + 1)) return;
        u8.setForegroundColor(c);
        u8.setCursor(x, y(baseline));
        u8.print(s);
    }
    void textCentered(const uint8_t* font, int16_t cx, int16_t baseline, const char* s, uint16_t c) {
        text(font, cx - textWidth(font, s) / 2, baseline, s, c);
    }
    void textRight(const uint8_t* font, int16_t right, int16_t baseline, const char* s, uint16_t c) {
        text(font, right - textWidth(font, s), baseline, s, c);
    }
};

// Degrees clockwise from pointing right; NAN when there is no arrow to draw.
float trendAngle(Trend t) {
    switch (t) {
        case Trend::DoubleUp:
        case Trend::SingleUp:
            return -90;
        case Trend::FortyFiveUp:
            return -45;
        case Trend::Flat:
            return 0;
        case Trend::FortyFiveDown:
            return 45;
        case Trend::SingleDown:
        case Trend::DoubleDown:
            return 90;
        default:
            return NAN;
    }
}

// A solid arrow of length `len` centred on (cx, cy).
void arrow(Band& b, float cx, float cy, float len, float deg, uint16_t c) {
    const float a = deg * (float)M_PI / 180.0f;
    const float dx = cosf(a), dy = sinf(a);   // along the arrow
    const float px = -dy, py = dx;            // across it
    const float head = len * 0.5f, headHalf = len * 0.36f, shaftHalf = len * 0.12f;
    const float tipX = cx + dx * len / 2, tipY = cy + dy * len / 2;
    const float tailX = cx - dx * len / 2, tailY = cy - dy * len / 2;
    const float neckX = tipX - dx * head, neckY = tipY - dy * head;
    b.triangle(tailX + px * shaftHalf, tailY + py * shaftHalf, tailX - px * shaftHalf, tailY - py * shaftHalf,
               neckX + px * shaftHalf, neckY + py * shaftHalf, c);
    b.triangle(tailX - px * shaftHalf, tailY - py * shaftHalf, neckX - px * shaftHalf, neckY - py * shaftHalf,
               neckX + px * shaftHalf, neckY + py * shaftHalf, c);
    b.triangle(tipX, tipY, neckX + px * headHalf, neckY + py * headHalf, neckX - px * headHalf, neckY - py * headHalf, c);
}

// One arrow, or two side by side for the double trends.
void trendArrows(Band& b, float cx, float cy, float len, Trend t, uint16_t c) {
    const float deg = trendAngle(t);
    if (isnan(deg)) return;
    if (t == Trend::DoubleUp || t == Trend::DoubleDown) {
        const float gap = len * 0.42f;
        arrow(b, cx - gap, cy, len, deg, c);
        arrow(b, cx + gap, cy, len, deg, c);
    } else {
        arrow(b, cx, cy, len, deg, c);
    }
}

void formatClock(const ScreenState& s, char* out, size_t len) {
    if (!s.clockValid) {
        snprintf(out, len, "--:--");
    } else if (s.use24h) {
        snprintf(out, len, "%02d:%02d", s.hour, s.minute);
    } else {
        const int h = s.hour % 12 == 0 ? 12 : s.hour % 12;
        snprintf(out, len, "%d:%02d %s", h, s.minute, s.hour < 12 ? "AM" : "PM");
    }
}

int ageMinutes(const ScreenState& s) {
    if (!s.clockValid || s.readings == nullptr || s.readings->empty()) return -1;
    const int64_t age = s.now - s.readings->latest().epoch;
    return age < 0 ? 0 : (int)(age / 60);
}

void formatAge(int minutes, char* out, size_t len) {
    if (minutes < 0) {
        snprintf(out, len, " ");
    } else if (minutes == 0) {
        snprintf(out, len, "now");
    } else if (minutes < 60) {
        snprintf(out, len, "%d min ago", minutes);
    } else {
        snprintf(out, len, "%d h ago", minutes / 60);
    }
}

void drawTopBar(Band& b, const ScreenState& s, bool stale) {
    if (!b.touches(0, TOP_BAR_H)) return;
    char clock[12], age[16];
    formatClock(s, clock, sizeof clock);
    b.text(u8g2_font_helvB14_tf, 6, 19, clock, WHITE);
    const int minutes = ageMinutes(s);
    formatAge(minutes, age, sizeof age);
    b.textRight(u8g2_font_helvR12_tf, 234, 18, age, stale ? ORANGE : GRAY);
    b.hline(0, TOP_BAR_H, W, FAINT);
}

// The latest value, in its range color, or gray once it is stale.
void drawValue(Band& b, const ScreenState& s, const uint8_t* digitsFont, const uint8_t* wordFont, int16_t x,
               int16_t baseline, bool centered, bool stale) {
    const Reading& r = s.readings->latest();
    char value[8];
    formatGlucose(r.mgdl, s.units, value, sizeof value);
    const bool word = r.mgdl <= 39 || r.mgdl >= 401;
    const uint8_t* font = word ? wordFont : digitsFont;
    const uint16_t color = stale ? GRAY : levelColor(levelOf(r.mgdl, s.limits));
    if (centered) {
        b.textCentered(font, x, baseline, value, color);
    } else {
        b.text(font, x, baseline, value, color);
    }
    if (stale) {
        // A line through the number, so an old value is never read as current.
        const int16_t w = b.textWidth(font, value);
        const int16_t left = centered ? x - w / 2 : x;
        b.fillRect(left - 4, baseline - 32, w + 8, 4, ORANGE);
    }
}

int16_t graphY(int mgdl, int top, int bottom, int lo, int hi) {
    if (mgdl < lo) mgdl = lo;
    if (mgdl > hi) mgdl = hi;
    return bottom - (int32_t)(mgdl - lo) * (bottom - top) / (hi - lo);
}

void drawGraph(Band& b, const ScreenState& s, int16_t top, int16_t bottom) {
    if (!b.touches(top, bottom + 1)) return;
    const ReadingBuffer& rb = *s.readings;
    int lo = 40, hi = 300;
    for (size_t i = 0; i < rb.size(); i++) {
        if (rb[i].mgdl + 20 > hi) hi = rb[i].mgdl + 20;
    }
    if (hi > 420) hi = 420;

    // Target range band and its edges.
    const int16_t yHigh = graphY(s.limits.high, top, bottom, lo, hi);
    const int16_t yLow = graphY(s.limits.low, top, bottom, lo, hi);
    b.fillRect(GRAPH_LEFT, yHigh, GRAPH_RIGHT - GRAPH_LEFT + 1, yLow - yHigh, BAND);
    for (int16_t x = GRAPH_LEFT; x <= GRAPH_RIGHT; x += 6) {
        b.hline(x, yHigh, 3, BAND_EDGE);
        b.hline(x, yLow, 3, BAND_EDGE);
    }

    // Hour lines, labelled from the right edge (now) back to three hours ago.
    const float pxPerSecond = (float)(GRAPH_RIGHT - GRAPH_LEFT) / HISTORY_SECONDS;
    for (int h = 1; h <= 2; h++) {
        const int16_t x = GRAPH_RIGHT - (int16_t)lroundf(h * 3600 * pxPerSecond);
        for (int16_t yy = top; yy < bottom; yy += 4) b.vline(x, yy, 2, DIM);
        char label[6];
        snprintf(label, sizeof label, "-%dh", h);
        b.textCentered(u8g2_font_helvR08_tf, x, top + 9, label, GRAY);
    }

    // Limit labels on the left, inside the band edges.
    char lim[8];
    formatGlucose(s.limits.high, s.units, lim, sizeof lim);
    b.text(u8g2_font_helvR08_tf, GRAPH_LEFT + 2, yHigh - 2, lim, GRAY);
    formatGlucose(s.limits.low, s.units, lim, sizeof lim);
    b.text(u8g2_font_helvR08_tf, GRAPH_LEFT + 2, yLow + 10, lim, GRAY);

    if (!s.clockValid) return;
    for (size_t i = 0; i < rb.size(); i++) {
        const int64_t age = s.now - rb[i].epoch;
        if (age < 0 || age > HISTORY_SECONDS) continue;
        const int16_t x = GRAPH_RIGHT - (int16_t)lroundf(age * pxPerSecond);
        const int16_t yy = graphY(rb[i].mgdl, top + 3, bottom - 3, lo, hi);
        const bool last = i + 1 == rb.size();
        b.dot(x, yy, last ? 4 : 2, levelColor(levelOf(rb[i].mgdl, s.limits)));
    }
}

void drawValueAndGraph(Band& b, const ScreenState& s) {
    const int minutes = ageMinutes(s);
    const bool stale = minutes >= s.staleMinutes;
    drawTopBar(b, s, stale);

    drawValue(b, s, u8g2_font_logisoso62_tn, u8g2_font_logisoso42_tr, 8, 104, false, stale);
    const char* unit = s.units == Units::MmolL ? "mmol/L" : "mg/dL";
    b.text(u8g2_font_helvR10_tf, 10, 124, unit, GRAY);

    if (!stale) {
        const Reading& r = s.readings->latest();
        const uint16_t c = WHITE;
        trendArrows(b, 196, 66, r.trend == Trend::DoubleUp || r.trend == Trend::DoubleDown ? 40 : 52, r.trend, c);
        char delta[10];
        if (formatDelta(*s.readings, s.units, delta, sizeof delta)) {
            b.textCentered(u8g2_font_helvB14_tf, 196, 122, delta, GRAY);
        }
    }
    drawGraph(b, s, GRAPH_TOP, GRAPH_BOTTOM);
}

void drawLargeValue(Band& b, const ScreenState& s) {
    const int minutes = ageMinutes(s);
    const bool stale = minutes >= s.staleMinutes;
    char clock[12], age[16], delta[10];
    // The large digits font has no letters, so AM/PM is drawn beside it in a text font.
    if (!s.clockValid) {
        snprintf(clock, sizeof clock, "--:--");
    } else {
        snprintf(clock, sizeof clock, "%d:%02d", s.use24h ? s.hour : (s.hour % 12 == 0 ? 12 : s.hour % 12), s.minute);
    }
    const char* ampm = s.use24h || !s.clockValid ? "" : (s.hour < 12 ? "AM" : "PM");
    const int16_t clockW = b.textWidth(u8g2_font_logisoso28_tn, clock);
    const int16_t ampmW = *ampm ? b.textWidth(u8g2_font_helvB12_tf, ampm) + 4 : 0;
    const int16_t clockX = (W - clockW - ampmW) / 2;
    b.text(u8g2_font_logisoso28_tn, clockX, 38, clock, GRAY);
    if (*ampm) b.text(u8g2_font_helvB12_tf, clockX + clockW + 4, 38, ampm, GRAY);

    drawValue(b, s, u8g2_font_logisoso92_tn, u8g2_font_logisoso58_tr, W / 2, 158, true, stale);

    // Arrow and delta share one row above the age line, centred together.
    const Reading& r = s.readings->latest();
    const bool hasDelta = !stale && formatDelta(*s.readings, s.units, delta, sizeof delta);
    const bool doubled = r.trend == Trend::DoubleUp || r.trend == Trend::DoubleDown;
    const int16_t arrowW = doubled ? 58 : 34;
    const int16_t deltaW = hasDelta ? b.textWidth(u8g2_font_helvB18_tf, delta) : 0;
    const int16_t rowW = arrowW + (hasDelta ? 12 + deltaW : 0);
    const int16_t rowX = (W - rowW) / 2;
    if (!stale) trendArrows(b, rowX + arrowW / 2, 194, 30, r.trend, WHITE);
    if (hasDelta) b.text(u8g2_font_helvB18_tf, rowX + arrowW + 12, 203, delta, WHITE);
    formatAge(minutes, age, sizeof age);
    b.textCentered(u8g2_font_helvR12_tf, W / 2, 234, age, stale ? ORANGE : GRAY);
}

void drawMessage(Band& b, const ScreenState& s, uint16_t titleColor) {
    char clock[12];
    formatClock(s, clock, sizeof clock);
    if (s.clockValid) b.textCentered(u8g2_font_helvB14_tf, W / 2, 26, clock, GRAY);
    // Long titles drop to a smaller font so they never run off the screen.
    const uint8_t* titleFont = b.textWidth(u8g2_font_helvB18_tf, s.title) <= W - 8 ? u8g2_font_helvB18_tf
                                                                                    : u8g2_font_helvB14_tf;
    b.textCentered(titleFont, W / 2, 92, s.title, titleColor);
    b.textCentered(u8g2_font_helvR12_tf, W / 2, 134, s.line1, WHITE);
    b.textCentered(u8g2_font_helvR12_tf, W / 2, 158, s.line2, WHITE);
    b.textCentered(u8g2_font_helvB12_tf, W / 2, 190, s.line3, YELLOW);
}

// Version 3 (29 modules) holds 53 bytes and version 4 (33 modules) holds 78, at the lowest error
// correction. The library does not check the length itself.
constexpr size_t QR_V3_BYTES = 53;
constexpr size_t QR_V4_BYTES = 78;

// The setup screen with a code to scan: title, code on a white square, then how to join by hand.
void drawQrMessage(Band& b, const ScreenState& s, uint16_t titleColor) {
    b.textCentered(u8g2_font_helvB14_tf, W / 2, 18, s.title, titleColor);

    const size_t len = strlen(s.qr);
    if (len <= QR_V4_BYTES) {
        const uint8_t version = len <= QR_V3_BYTES ? 3 : 4;
        uint8_t data[137];  // qrcode_getBufferSize(4)
        QRCode qr;
        qrcode_initText(&qr, data, version, ECC_LOW, s.qr);
        constexpr int16_t BOX = 165, BOX_TOP = 24;
        const int16_t scale = BOX / (qr.size + 4);  // at least two white modules on every side
        const int16_t left = (W - qr.size * scale) / 2;
        const int16_t top = BOX_TOP + (BOX - qr.size * scale) / 2;
        b.fillRect((W - BOX) / 2, BOX_TOP, BOX, BOX, WHITE);
        for (uint8_t y = 0; y < qr.size; y++) {
            for (uint8_t x = 0; x < qr.size; x++) {
                if (qrcode_getModule(&qr, x, y)) b.fillRect(left + x * scale, top + y * scale, scale, scale, BLACK);
            }
        }
    }

    b.textCentered(u8g2_font_helvR10_tf, W / 2, 202, s.line1, WHITE);
    b.textCentered(u8g2_font_helvB14_tf, W / 2, 220, s.line2, WHITE);
    b.textCentered(u8g2_font_helvR10_tf, W / 2, 236, s.line3, YELLOW);
}

}  // namespace

void renderBand(Adafruit_GFX& gfx, U8G2_FOR_ADAFRUIT_GFX& u8, int16_t bandTop, const ScreenState& s) {
    gfx.fillScreen(BLACK);
    u8.begin(gfx);
    u8.setFontMode(1);  // transparent background
    u8.setFontDirection(0);
    Band b{gfx, u8, bandTop, gfx.height()};

    switch (s.mode) {
        case ScreenMode::Setup:
            if (*s.qr) {
                drawQrMessage(b, s, GREEN);
            } else {
                drawMessage(b, s, GREEN);
            }
            break;
        case ScreenMode::Connecting:
        case ScreenMode::Waiting:
            drawMessage(b, s, WHITE);
            break;
        case ScreenMode::Error:
            if (*s.qr) {
                drawQrMessage(b, s, ORANGE);
            } else {
                drawMessage(b, s, ORANGE);
            }
            break;
        case ScreenMode::Glucose:
            if (s.readings == nullptr || s.readings->empty()) {
                drawMessage(b, s, WHITE);
            } else if (s.view == View::LargeValue) {
                drawLargeValue(b, s);
            } else {
                drawValueAndGraph(b, s);
            }
            break;
    }
    (void)H;
}
