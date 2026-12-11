// Renders every screen with the firmware's own drawing code into PPM images: make -C test/host preview
// The screen is drawn in bands, exactly as on the device, so band seams would show up here too.
#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>

#include <cmath>
#include <cstdio>
#include <vector>

#include "Render.h"

static const int BAND_H = 40;  // the firmware's band height
static const int64_t NOW = 1795430000;

static void writePpm(const char* path, const std::vector<uint16_t>& px) {
    FILE* f = fopen(path, "wb");
    fprintf(f, "P6\n240 240\n255\n");
    for (uint16_t c : px) {
        const uint8_t rgb[3] = {(uint8_t)(((c >> 11) & 0x1F) * 255 / 31), (uint8_t)(((c >> 5) & 0x3F) * 255 / 63),
                                (uint8_t)((c & 0x1F) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void render(const char* name, const ScreenState& s) {
    std::vector<uint16_t> screen(240 * 240);
    GFXcanvas16 band(240, BAND_H);
    // Static, like the firmware's: the library leaves some fields unset, and they must start at zero.
    static U8G2_FOR_ADAFRUIT_GFX u8;
    for (int top = 0; top < 240; top += BAND_H) {
        renderBand(band, u8, top, s);
        for (int y = 0; y < BAND_H && top + y < 240; y++) {
            for (int x = 0; x < 240; x++) screen[(top + y) * 240 + x] = band.getBuffer()[y * 240 + x];
        }
    }
    char path[128];
    snprintf(path, sizeof path, "build/%s.ppm", name);
    writePpm(path, screen);
    printf("wrote %s\n", path);
}

// Three hours of readings, one every 5 minutes, ending `ageMin` minutes before NOW.
static ReadingBuffer series(double (*f)(double), Trend trend, int ageMin = 2) {
    ReadingBuffer rb;
    for (int i = 36; i >= 0; i--) {
        const double t = i / 36.0;  // 1 = three hours ago, 0 = latest
        rb.add({NOW - ageMin * 60 - i * 300, (int16_t)lround(f(t)), i == 0 ? trend : Trend::Flat});
    }
    return rb;
}

static ScreenState base(const ReadingBuffer* rb) {
    ScreenState s;
    s.mode = ScreenMode::Glucose;
    s.readings = rb;
    s.now = NOW;
    s.clockValid = true;
    s.hour = 14;
    s.minute = 35;
    return s;
}

int main() {
    ReadingBuffer steady = series([](double t) { return 112 + 14 * sin(t * 7); }, Trend::Flat);
    ReadingBuffer rising = series([](double t) { return t > 0.4 ? 105 + 6 * sin(t * 9) : 105 + (0.4 - t) * 160; },
                                  Trend::FortyFiveUp);
    ReadingBuffer high = series([](double t) { return 150 + (1 - t) * 120; }, Trend::DoubleUp);
    ReadingBuffer falling = series([](double t) { return t > 0.35 ? 140 : 140 - (0.35 - t) * 250; }, Trend::DoubleDown);
    ReadingBuffer low = series([](double t) { return t > 0.2 ? 80 - (1 - t) * 10 : 50 - (0.2 - t) * 60; }, Trend::SingleDown);

    ScreenState s = base(&steady);
    render("01-steady", s);
    s = base(&rising);
    render("02-rising", s);
    s = base(&high);
    render("03-urgent-high", s);
    s = base(&falling);
    render("04-falling", s);
    s = base(&low);
    render("05-urgent-low-LOW", s);

    s = base(&rising);
    s.units = Units::MmolL;
    render("06-mmol", s);

    ReadingBuffer old = series([](double t) { return 125 + 10 * sin(t * 5); }, Trend::Flat, 23);
    s = base(&old);
    render("07-stale", s);

    s = base(&rising);
    s.view = View::LargeValue;
    s.use24h = false;
    render("08-large-view", s);

    s = base(&steady);
    s.view = View::LargeValue;
    render("12-large-steady", s);
    s = base(&falling);
    s.view = View::LargeValue;
    render("13-large-falling", s);
    s = base(&high);
    s.view = View::LargeValue;
    render("14-large-urgent-high", s);
    s = base(&old);
    s.view = View::LargeValue;
    render("15-large-stale", s);
    s = base(&low);
    s.view = View::LargeValue;
    render("16-large-LOW", s);

    s = base(nullptr);
    s.mode = ScreenMode::Setup;
    s.clockValid = false;
    s.title = "Welcome to GlucoCube";
    s.line1 = "WiFi: GlucoCube-Setup";
    s.line2 = "abcd2345wxyz";
    s.line3 = "http://192.168.4.1";
    s.qr = "WIFI:T:WPA;S:GlucoCube-Setup;P:abcd2345wxyz;;";
    render("09-setup", s);
    s.mode = ScreenMode::Error;
    s.title = "Can't join WiFi";
    s.line2 = "a;b:c,d\\e\"f;g:h,";
    s.qr = "WIFI:T:WPA;S:GlucoCube-Setup;P:a\\;b\\:c\\,d\\\\e\\\"f\\;g\\:h\\,;;";
    render("17-hotspot-long", s);

    s = base(nullptr);
    s.mode = ScreenMode::Error;
    s.title = "Token refused";
    s.line1 = "Check the username and";
    s.line2 = "password in settings:";
    s.line3 = "http://192.168.4.47";
    render("10-error", s);

    s = base(nullptr);
    s.mode = ScreenMode::Waiting;
    s.title = "Waiting for data";
    s.line1 = "Connected to HomeWiFi";
    s.line2 = "Settings at";
    s.line3 = "http://192.168.4.47";
    render("11-waiting", s);
    return 0;
}
