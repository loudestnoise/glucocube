// Host tests for the glucose model and the Nightscout parser: make -C test/host test
#include <cstdio>
#include <cstring>

#include "Glucose.h"
#include "Hotspot.h"
#include "NightscoutParse.h"
#include "Schedule.h"
#include "WebGuard.h"

static int failures = 0;
#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);     \
            failures++;                                                \
        }                                                              \
    } while (0)

static void testTrends() {
    CHECK(trendFromName("Flat") == Trend::Flat);
    CHECK(trendFromName("DoubleDown") == Trend::DoubleDown);
    CHECK(trendFromName("Sideways") == Trend::None);
    CHECK(trendFromNumber(4) == Trend::Flat);
    CHECK(trendFromNumber(42) == Trend::None);
}

static void testLevelsAndFormat() {
    Limits l;
    CHECK(levelOf(50, l) == Level::UrgentLow);
    CHECK(levelOf(55, l) == Level::UrgentLow);
    CHECK(levelOf(69, l) == Level::Low);
    CHECK(levelOf(70, l) == Level::InRange);
    CHECK(levelOf(180, l) == Level::InRange);
    CHECK(levelOf(181, l) == Level::High);
    CHECK(levelOf(250, l) == Level::UrgentHigh);
    char b[8];
    formatGlucose(123, Units::MgDl, b, sizeof b);
    CHECK(strcmp(b, "123") == 0);
    formatGlucose(100, Units::MmolL, b, sizeof b);
    CHECK(strcmp(b, "5.6") == 0);
    formatGlucose(39, Units::MgDl, b, sizeof b);
    CHECK(strcmp(b, "LOW") == 0);
    formatGlucose(401, Units::MmolL, b, sizeof b);
    CHECK(strcmp(b, "HIGH") == 0);
}

static void testBuffer() {
    ReadingBuffer rb;
    for (int i = 0; i < 50; i++) rb.add({1000 + i * 300, (int16_t)(100 + i), Trend::Flat});
    CHECK(rb.size() == MAX_READINGS);
    CHECK(rb[0].epoch == 1000 + 10 * 300);
    CHECK(rb.latest().mgdl == 149);
    // Out-of-order and duplicate readings.
    ReadingBuffer b2;
    CHECK(b2.add({600, 120, Trend::Flat}));
    CHECK(b2.add({0, 100, Trend::Flat}));
    CHECK(b2.add({300, 110, Trend::Flat}));
    CHECK(!b2.add({300, 111, Trend::Flat}));
    CHECK(b2.size() == 3 && b2[1].mgdl == 111 && b2[0].epoch == 0 && b2[2].epoch == 600);
    b2.dropOlderThan(300);
    CHECK(b2.size() == 2 && b2[0].epoch == 300);

    char d[10];
    CHECK(formatDelta(b2, Units::MgDl, d, sizeof d) && strcmp(d, "+9") == 0);
    ReadingBuffer gap;
    gap.add({0, 100, Trend::Flat});
    gap.add({900, 130, Trend::Flat});
    CHECK(!formatDelta(gap, Units::MgDl, d, sizeof d));
    ReadingBuffer mm;
    mm.add({0, 100, Trend::Flat});
    mm.add({300, 94, Trend::Flat});
    CHECK(formatDelta(mm, Units::MmolL, d, sizeof d) && strcmp(d, "-0.3") == 0);
}

static void testNightscoutParsing() {
    const int64_t now = 1703182800;  // just after the sample readings
    const char* body =
        "[{\"_id\":\"a\",\"type\":\"sgv\",\"sgv\":131,\"date\":1703182452000,\"direction\":\"FortyFiveUp\"},"
        "{\"sgv\":120,\"date\":1703182152000.0,\"direction\":\"NOT COMPUTABLE\",\"noise\":1},"
        "{\"sgv\":99,\"direction\":\"Flat\"},"
        "{\"mbg\":99,\"date\":1703181852000}]";
    ReadingBuffer rb;
    CHECK(nightscout::parseEntries(body, rb, now) == 2);
    CHECK(rb.size() == 2);
    CHECK(rb[0].epoch == 1703182152 && rb[0].mgdl == 120 && rb[0].trend == Trend::NotComputable);
    CHECK(rb.latest().mgdl == 131 && rb.latest().trend == Trend::FortyFiveUp);
    CHECK(nightscout::parseEntries("{\"status\":401}", rb, now) == -1);
    CHECK(nightscout::parseEntries("[{\"sgv\":1", rb, now) == -1);
    CHECK(nightscout::parseEntries("[]", rb, now) == 0);
    CHECK(nightscout::trendFromDirection("RATE OUT OF RANGE") == Trend::RateOutOfRange);
    CHECK(nightscout::trendFromDirection("NONE") == Trend::None);
}

static void testFutureReadings() {
    const int64_t now = 1703182800;
    ReadingBuffer rb;
    // newest first: a day ahead, one second past the limit, exactly at the limit, current
    const char* body =
        "[{\"sgv\":300,\"date\":1703269200000},{\"sgv\":200,\"date\":1703183101000},"
        "{\"sgv\":140,\"date\":1703183100000},{\"sgv\":120,\"date\":1703182800000}]";
    CHECK(nightscout::parseEntries(body, rb, now) == 2);
    CHECK(rb.size() == 2);
    CHECK(rb.latest().mgdl == 140);

    ReadingBuffer only;
    CHECK(nightscout::parseEntries("[{\"sgv\":300,\"date\":1703269200000}]", only, now) == 0);
    CHECK(only.empty());
}

static void testHotspotPassword() {
    CHECK(hotspotPasswordValid(DEFAULT_HOTSPOT_PASSWORD));
    CHECK(hotspotPasswordValid("12345678"));
    CHECK(hotspotPasswordValid("1234567890123456"));
    CHECK(!hotspotPasswordValid("1234567"));
    CHECK(!hotspotPasswordValid("12345678901234567"));
    CHECK(!hotspotPasswordValid("abcdefg\n"));
    CHECK(!hotspotPasswordValid(""));

    // A made password is valid, uses only the easy-to-read characters, and follows the random bytes.
    uint8_t next = 0;
    char a[HOTSPOT_PASSWORD_LENGTH + 1], b[HOTSPOT_PASSWORD_LENGTH + 1];
    makeHotspotPassword(a, [&] { return next++; });
    CHECK(strlen(a) == HOTSPOT_PASSWORD_LENGTH);
    CHECK(hotspotPasswordValid(a));
    CHECK(strcmp(a, "abcdefghjkmn") == 0);
    CHECK(strcmp(a, DEFAULT_HOTSPOT_PASSWORD) != 0);
    next = 20;
    makeHotspotPassword(b, [&] { return next++; });
    CHECK(strcmp(b, "xyz23456789a") == 0);  // 31 is skipped, not folded onto another character
    makeHotspotPassword(b, [&] { return (uint8_t)(next += 37); });
    CHECK(strcmp(a, b) != 0);
    for (size_t i = 0; i < HOTSPOT_PASSWORD_LENGTH; i++) CHECK(strchr("0o1li", b[i]) == nullptr);
}

static void testWifiQrText() {
    char out[80];
    CHECK(wifiQrText("GlucoCube-Setup", "abcd2345wxyz", out, sizeof out));
    CHECK(strcmp(out, "WIFI:T:WPA;S:GlucoCube-Setup;P:abcd2345wxyz;;") == 0);
    CHECK(wifiQrText("n", "a;b:c,d\\e\"f", out, sizeof out));
    CHECK(strcmp(out, "WIFI:T:WPA;S:n;P:a\\;b\\:c\\,d\\\\e\\\"f;;") == 0);
    // The longest hotspot password, every character escaped, still fits a version 4 code.
    CHECK(wifiQrText("GlucoCube-Setup", ";;;;;;;;;;;;;;;;", out, sizeof out));
    CHECK(strlen(out) <= 78);
    char small[20];
    CHECK(!wifiQrText("GlucoCube-Setup", "abcd2345wxyz", small, sizeof small));
    CHECK(small[0] == '\0');
}

static void testPasswordRules() {
    CHECK(plainText("correct horse", ADMIN_PASSWORD_MIN, ADMIN_PASSWORD_MAX));
    CHECK(plainText("1234567890", ADMIN_PASSWORD_MIN, ADMIN_PASSWORD_MAX));
    CHECK(!plainText("123456789", ADMIN_PASSWORD_MIN, ADMIN_PASSWORD_MAX));
    CHECK(!plainText("", ADMIN_PASSWORD_MIN, ADMIN_PASSWORD_MAX));
    CHECK(!plainText("line\nbreak-here", ADMIN_PASSWORD_MIN, ADMIN_PASSWORD_MAX));
    CHECK(!plainText("p\xc3\xa4ssword-long", ADMIN_PASSWORD_MIN, ADMIN_PASSWORD_MAX));
    char longest[ADMIN_PASSWORD_MAX + 2];
    memset(longest, 'x', sizeof longest);
    longest[ADMIN_PASSWORD_MAX] = '\0';
    CHECK(plainText(longest, ADMIN_PASSWORD_MIN, ADMIN_PASSWORD_MAX));
    longest[ADMIN_PASSWORD_MAX] = 'x';
    longest[ADMIN_PASSWORD_MAX + 1] = '\0';
    CHECK(!plainText(longest, ADMIN_PASSWORD_MIN, ADMIN_PASSWORD_MAX));

    // The pause after wrong passwords: short for a few mistakes, then growing, never unbounded.
    CHECK(wrongPasswordWaitMs(0) == 0);
    CHECK(wrongPasswordWaitMs(1) == 2000);
    CHECK(wrongPasswordWaitMs(3) == 2000);
    CHECK(wrongPasswordWaitMs(4) == 4000);
    CHECK(wrongPasswordWaitMs(8) == 64000);
    CHECK(wrongPasswordWaitMs(255) == 64000);
    CHECK(wrongPasswordWaitMs(4000000000u) == 64000);
}

static void testWebGuard() {
    const char* ip = "192.168.1.20";
    const char* name = "glucocube-0a1b2c";
    CHECK(hostIsDevice("192.168.1.20", ip, name));
    CHECK(hostIsDevice("192.168.1.20:80", ip, name));
    CHECK(hostIsDevice("GlucoCube-0A1B2C.local", ip, name));
    CHECK(hostIsDevice("glucocube-0a1b2c", ip, name));
    CHECK(!hostIsDevice("192.168.1.21", ip, name));
    CHECK(!hostIsDevice("192.168.1.200", ip, name));
    CHECK(!hostIsDevice("evil.example.com", ip, name));
    CHECK(!hostIsDevice("glucocube-0a1b2c.example.com", ip, name));
    CHECK(!hostIsDevice("", ip, name));
    CHECK(originIsOwnPage("", ip));
    CHECK(originIsOwnPage("http://192.168.1.20", ip));
    CHECK(!originIsOwnPage("http://evil.example.com", ip));
    CHECK(!originIsOwnPage("https://192.168.1.20", ip));
    CHECK(!originIsOwnPage("null", ip));
}

static void testTimezones() {
    CHECK(timezoneOffered("CST6CDT,M3.2.0,M11.1.0"));
    CHECK(timezoneOffered("UTC0"));
    CHECK(!timezoneOffered("XYZ3"));
    CHECK(!timezoneOffered(""));
}

static void testTokenHeader() {
    CHECK(nightscout::tokenIsBearer("noc_abc123"));
    CHECK(!nightscout::tokenIsBearer("glucocube-0123456789abcdef"));
    CHECK(!nightscout::tokenIsBearer("noc"));
    CHECK(!nightscout::tokenIsBearer(""));

    CHECK(nightscout::tokenValid("noc_abc123"));
    CHECK(nightscout::tokenValid("glucocube-0123456789abcdef"));
    CHECK(!nightscout::tokenValid(""));
    CHECK(!nightscout::tokenValid("abc def"));
    CHECK(!nightscout::tokenValid("abc\r\nX-Injected: 1"));
    CHECK(!nightscout::tokenValid("abc\tdef"));
    char longToken[202];
    memset(longToken, 'a', sizeof longToken);
    longToken[200] = '\0';
    CHECK(nightscout::tokenValid(longToken));
    longToken[200] = 'a';
    longToken[201] = '\0';
    CHECK(!nightscout::tokenValid(longToken));
}

static void testHost() {
    char h[64];
    CHECK(nightscout::normalizeHost("https://Example.com/", h, sizeof h) && strcmp(h, "example.com") == 0);
    CHECK(nightscout::normalizeHost("  example.com:8443 ", h, sizeof h) && strcmp(h, "example.com:8443") == 0);
    CHECK(!nightscout::normalizeHost("http://example.com", h, sizeof h));
    CHECK(!nightscout::normalizeHost("https://example.com/api", h, sizeof h));
    CHECK(!nightscout::normalizeHost("https://user@example.com", h, sizeof h));
    CHECK(!nightscout::normalizeHost("example.com?token=x", h, sizeof h));
    CHECK(!nightscout::normalizeHost("", h, sizeof h));
}

static void testNightWindow() {
    // 22:00-06:00 wraps midnight
    CHECK(inDailyWindow(22 * 60, 22 * 60, 6 * 60));
    CHECK(inDailyWindow(23 * 60 + 59, 22 * 60, 6 * 60));
    CHECK(inDailyWindow(0, 22 * 60, 6 * 60));
    CHECK(inDailyWindow(5 * 60 + 59, 22 * 60, 6 * 60));
    CHECK(!inDailyWindow(6 * 60, 22 * 60, 6 * 60));
    CHECK(!inDailyWindow(12 * 60, 22 * 60, 6 * 60));
    // same-day window 13:00-15:00
    CHECK(inDailyWindow(14 * 60, 13 * 60, 15 * 60));
    CHECK(!inDailyWindow(15 * 60, 13 * 60, 15 * 60));
    CHECK(!inDailyWindow(12 * 60, 13 * 60, 15 * 60));
    // empty window
    CHECK(!inDailyWindow(600, 600, 600));
    CHECK(parseClockMinutes("22:30", -1) == 1350);
    CHECK(parseClockMinutes("06:00", -1) == 360);
    CHECK(parseClockMinutes("6:05", -1) == 365);
    CHECK(parseClockMinutes("24:00", -1) == -1);
    CHECK(parseClockMinutes("12:60", -1) == -1);
    CHECK(parseClockMinutes("12:5", -1) == -1);
    CHECK(parseClockMinutes("", -1) == -1);
    CHECK(parseClockMinutes("abc", -1) == -1);
    CHECK(parseClockMinutes("10:00x", -1) == -1);
}

int main() {
    testNightWindow();
    testTrends();
    testLevelsAndFormat();
    testBuffer();
    testNightscoutParsing();
    testFutureReadings();
    testHotspotPassword();
    testPasswordRules();
    testWifiQrText();
    testWebGuard();
    testTimezones();
    testTokenHeader();
    testHost();
    if (failures == 0) printf("All tests passed.\n");
    return failures == 0 ? 0 : 1;
}
