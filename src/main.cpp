// GlucoCube: Nocturne/Nightscout glucose on the ESP8266 "Smart Weather Clock".
//
// Start-up: no WiFi settings -> setup hotspot with the settings
// page. Otherwise join WiFi, set the clock over NTP (TLS needs it), then poll the site shortly
// after each expected 5-minute reading, and redraw when data, time or view changes.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <time.h>

#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>

#include "Board.h"
#include "Display.h"
#include "NightscoutClient.h"
#include "Portal.h"
#include "Schedule.h"
#include "Settings.h"

namespace {

enum class Phase : uint8_t { Setup, Connecting, WaitingForClock, Running };

Phase phase = Phase::Connecting;
ReadingBuffer readings;
ScreenState screen;
String ipText;
String line1Text;
String hotspotText;
char hotspotQr[80];
nightscout::Result lastResult = nightscout::Result::Ok;
bool haveResult = false;
bool credentialsRejected = false;   // stop polling until the settings change, instead of hammering the site
uint32_t connectStartedMs = 0;
bool fallbackShown = false;
uint32_t wifiLostMs = 0;        // when WiFi dropped after having been connected (0 = connected)
bool lostHotspotOpen = false;   // the setup hotspot was opened because WiFi stayed down
uint32_t lastWifiRetryMs = 0;
uint16_t wifiRetries = 0;       // since power-on, for the status page
uint32_t nextFetchMs = 0;
uint32_t lastFullFetchMs = 0;
bool dirty = true;
int lastDrawnMinute = -1;
int appliedBrightness = -1;  // what the schedule last set
uint32_t previewUntil = 0;   // a brightness preview from the settings page is showing
constexpr uint32_t PREVIEW_MS = 15 * 1000UL;

constexpr uint32_t WIFI_FALLBACK_MS = 3 * 60 * 1000UL;  // still offline after this: also open the setup hotspot
constexpr uint32_t FULL_REFRESH_MS = 30 * 60 * 1000UL;  // refill gaps in the 3-hour history
constexpr uint32_t RETRY_MS = 60 * 1000UL;
constexpr uint32_t WIFI_RETRY_MS = 60 * 1000UL;  // start joining afresh this often while offline
constexpr int64_t READING_INTERVAL = 5 * 60;
constexpr int64_t READING_DELAY = 20;  // allow for the upload to reach the site
constexpr int64_t MAX_WAIT = 6 * 60;   // never go longer than this without checking

int64_t utcNow() { return (int64_t)time(nullptr); }

// "glucocube-57d9dd": unique per device (the chip ID, the last 3 bytes of the MAC), so several
// units on one network each answer at their own <name>.local.
String deviceName() {
    const uint32_t id = ESP.getChipId();
    char buf[24];
    snprintf(buf, sizeof buf, "glucocube-%06x", (unsigned)id);
    return String(buf);
}
bool clockSet() { return utcNow() > 1700000000; }  // after Nov 2023: NTP has answered

String statusJson() {
    JsonDocument doc;
    doc["version"] = GLUCOCUBE_VERSION;
    doc["board"] = GTV_BOARD_NAME;
    doc["wifi"] = WiFi.status() == WL_CONNECTED ? String("on ") + WiFi.SSID() : String("not connected");
    doc["ip"] = ipText;
    doc["hostname"] = deviceName() + ".local";
    doc["rssi"] = WiFi.RSSI();
    doc["wifiRetries"] = wifiRetries;
    doc["source"] = !settings.hasSource() ? "not set up" : haveResult ? nightscout::describe(lastResult) : "starting";
    if (!readings.empty()) {
        doc["sgv"] = readings.latest().mgdl;
        doc["readingAgeSeconds"] = utcNow() - readings.latest().epoch;
    }
    doc["brightnessNow"] = appliedBrightness;
    doc["freeHeap"] = ESP.getFreeHeap();
    doc["maxBlock"] = ESP.getMaxFreeBlockSize();
    doc["resetReason"] = ESP.getResetReason();
    doc["resetInfo"] = ESP.getResetInfo();
    const nightscout::Diag& d = nightscout::lastDiag();
    JsonObject last = doc["lastRequest"].to<JsonObject>();
    last["http"] = d.httpStatus;
    last["readings"] = d.readings;
    last["sslError"] = d.sslError;
    last["tlsBuffer"] = d.tlsBuffer;
    last["heapBefore"] = d.heapBefore;
    last["maxBlockBefore"] = d.maxBlockBefore;
    last["tookMs"] = d.tookMs;
    doc["uptimeSeconds"] = millis() / 1000;
    String out;
    serializeJson(doc, out);
    return out;
}

void showMessage(ScreenMode mode, const char* title, const char* l1, const char* l2, const char* l3) {
    screen.mode = mode;
    screen.title = title;
    screen.line1 = l1;
    screen.line2 = l2;
    screen.line3 = l3;
    screen.qr = "";
    dirty = true;
}

// How to get onto the setup hotspot, for the screens shown while it is open.
void showHotspot(ScreenMode mode, const char* title) {
    hotspotText = settings.hotspotPassword;
    showMessage(mode, title, "WiFi: GlucoCube-Setup", hotspotText.c_str(), "http://192.168.4.1");
    // Without room for it (it always fits today) the screen is simply drawn without a code.
    if (wifiQrText(portal::SETUP_SSID, hotspotText.c_str(), hotspotQr, sizeof hotspotQr)) screen.qr = hotspotQr;
}

void startSetup() {
    phase = Phase::Setup;
    portal::begin(true, statusJson);
    showHotspot(ScreenMode::Setup, "Welcome to GlucoCube");
}

void startWifi() {
    phase = Phase::Connecting;
    WiFi.mode(WIFI_STA);
    WiFi.hostname(deviceName());
    WiFi.begin(settings.wifiSsid.c_str(), settings.wifiPassword.c_str());
    connectStartedMs = millis();
    line1Text = String("Joining ") + settings.wifiSsid;
    showMessage(ScreenMode::Connecting, "Connecting", line1Text.c_str(), "", "");
}

// When the next reading should be available: 5 minutes after the latest one, plus a little.
uint32_t msUntilNextReading() {
    if (readings.empty() || !clockSet()) return RETRY_MS;
    const int64_t due = readings.latest().epoch + READING_INTERVAL + READING_DELAY;
    const int64_t wait = due - utcNow();
    if (wait <= 0) return 30 * 1000UL;        // overdue: check every 30 s
    return (uint32_t)((wait < MAX_WAIT ? wait : MAX_WAIT) * 1000);
}

void fetchIfDue() {
    if (credentialsRejected || !settings.hasSource()) return;
    if ((int32_t)(millis() - nextFetchMs) < 0) return;

    const bool full = readings.empty() || millis() - lastFullFetchMs >= FULL_REFRESH_MS;
    const size_t before = readings.size();
    const int64_t latestBefore = readings.empty() ? 0 : readings.latest().epoch;
    display::releaseBuffer();  // gives TLS room for the full 16 KB receive buffer
    const nightscout::Result r = nightscout::fetch(settings, full ? (int)MAX_READINGS : 3, readings);
    dirty = true;  // redraw (and take the drawing buffer back)
    lastResult = r;
    haveResult = true;

    if (r == nightscout::Result::Ok) {
        if (full) lastFullFetchMs = millis();
        readings.dropOlderThan(utcNow() - HISTORY_SECONDS - 60);
        if (readings.size() != before || (!readings.empty() && readings.latest().epoch != latestBefore)) dirty = true;
        nextFetchMs = millis() + msUntilNextReading();
        if (readings.empty()) {
            showMessage(ScreenMode::Waiting, "No recent readings", "The site has no data from", "the last 3 hours.",
                        ipText.c_str());
            nextFetchMs = millis() + RETRY_MS;
        } else {
            screen.mode = ScreenMode::Glucose;
        }
    } else if (r == nightscout::Result::BadCredentials) {
        credentialsRejected = true;
        showMessage(ScreenMode::Error, "Token refused", "Check the site and", "token in settings:",
                    ipText.c_str());
    } else {
        // Keep showing the last readings; they turn gray when they get old.
        nextFetchMs = millis() + RETRY_MS;
        if (readings.empty()) {
            showMessage(ScreenMode::Waiting, "Waiting for data", nightscout::describe(r), "Retrying every minute",
                        ipText.c_str());
        }
    }
}

// The WiFi stack can stop trying on its own (seen after a router blocked and unblocked the clock),
// so start over now and then. Not while someone is on the setup hotspot: joining another network
// would interrupt them.
void retryWifi(uint32_t downSinceMs) {
    if (millis() - downSinceMs < WIFI_RETRY_MS || millis() - lastWifiRetryMs < WIFI_RETRY_MS) return;
    if (WiFi.softAPgetStationNum() > 0) return;
    lastWifiRetryMs = millis();
    wifiRetries++;
    WiFi.disconnect();
    WiFi.begin(settings.wifiSsid.c_str(), settings.wifiPassword.c_str());
}

// After start-up: if WiFi stays down for WIFI_FALLBACK_MS, open the setup hotspot (while still
// retrying the saved network), so a changed router or password
// can be fixed from a phone. Returns true while WiFi is up.
bool watchWifi() {
    if (WiFi.status() == WL_CONNECTED) {
        if (wifiLostMs != 0) {
            wifiLostMs = 0;
            ipText = String("http://") + WiFi.localIP().toString();  // the router may hand out a new address
            line1Text = String("Connected to ") + settings.wifiSsid;
            if (lostHotspotOpen) {
                lostHotspotOpen = false;
                portal::stopHotspot();
                if (!readings.empty()) {
                    screen.mode = ScreenMode::Glucose;
                    screen.qr = "";
                    dirty = true;
                } else {
                    showMessage(ScreenMode::Waiting, "WiFi is back", line1Text.c_str(), "Settings at", ipText.c_str());
                }
                nextFetchMs = millis();
            }
        }
        return true;
    }
    if (wifiLostMs == 0) wifiLostMs = millis() | 1;
    retryWifi(wifiLostMs);
    if (!lostHotspotOpen && millis() - wifiLostMs > WIFI_FALLBACK_MS) {
        lostHotspotOpen = true;
        portal::begin(true, statusJson);
        showHotspot(ScreenMode::Error, "WiFi lost");
    }
    return false;
}

void onConnected() {
    portal::stopHotspot();  // in case the fallback hotspot was opened while WiFi was down
    ipText = String("http://") + WiFi.localIP().toString();
    MDNS.begin(deviceName().c_str());
    MDNS.addService("http", "tcp", 80);
    portal::begin(false, statusJson);
    configTime(settings.timezone.c_str(), "pool.ntp.org", "time.nist.gov");
    phase = Phase::WaitingForClock;
    line1Text = String("Connected to ") + settings.wifiSsid;
    showMessage(ScreenMode::Waiting, "Setting the clock", line1Text.c_str(), "Settings at", ipText.c_str());
}

void updateClockFields() {
    screen.now = utcNow();
    screen.clockValid = clockSet();
    if (screen.clockValid) {
        time_t t = (time_t)screen.now;
        struct tm local;
        localtime_r(&t, &local);
        screen.hour = local.tm_hour;
        screen.minute = local.tm_min;
    }
}

uint8_t scheduledBrightness() {
    // A code that someone is meant to scan must be readable, also at night.
    if (*screen.qr) return settings.brightness > 50 ? settings.brightness : 50;
    if (settings.nightDim && screen.clockValid &&
        inDailyWindow(screen.hour * 60 + screen.minute, settings.nightStart, settings.nightEnd)) {
        return settings.nightBrightness;
    }
    return settings.brightness;
}

void applyBrightnessSchedule() {
    if (previewUntil != 0) {
        if ((int32_t)(millis() - previewUntil) < 0) return;
        previewUntil = 0;
        appliedBrightness = -1;  // preview over: put the scheduled level back
    }
    const int target = scheduledBrightness();
    if (target != appliedBrightness) {
        appliedBrightness = target;
        display::setBrightness((uint8_t)target);
    }
}

void onBrightnessChanged(int previewLevel) {
    if (previewLevel >= 0) {
        display::setBrightness((uint8_t)previewLevel);
        previewUntil = millis() + PREVIEW_MS;
    } else {
        previewUntil = 0;
        appliedBrightness = -1;
        applyBrightnessSchedule();
    }
}

}  // namespace

void setup() {
    Serial.begin(115200);
    settings.load();
    display::begin(settings.panel);

    screen.readings = &readings;
    screen.limits = settings.limits;
    screen.units = settings.units;
    screen.use24h = settings.use24h;
    updateClockFields();
    applyBrightnessSchedule();
    portal::setBrightnessHook(onBrightnessChanged);

    // Settings saved by an older version may have no settings password. Setup mode asks for one,
    // instead of leaving the pages open to the whole network.
    if (!settings.hasWifi() || settings.adminPassword.length() == 0) {
        startSetup();
    } else {
        startWifi();
    }
    display::show(screen);
}

void loop() {
    portal::loop();
    if (portal::restartRequested()) {
        delay(200);
        if (portal::eraseRequested()) {
            Settings::wipeStorage();
            ESP.eraseConfig();  // WiFi details the chip itself may keep
        }
        ESP.restart();
    }

    switch (phase) {
        case Phase::Setup:
            break;
        case Phase::Connecting:
            if (WiFi.status() == WL_CONNECTED) {
                onConnected();
                break;
            }
            retryWifi(connectStartedMs);
            if (!fallbackShown && millis() - connectStartedMs > WIFI_FALLBACK_MS) {
                fallbackShown = true;
                // Keep trying the saved network, and open the hotspot so the settings can be fixed.
                portal::begin(true, statusJson);
                showHotspot(ScreenMode::Error, "Can't join WiFi");
            }
            break;
        case Phase::WaitingForClock:
            if (!watchWifi()) break;
            if (clockSet()) {
                phase = Phase::Running;
                nextFetchMs = millis();
                if (!settings.hasSource()) {
                    showMessage(ScreenMode::Error, "Site not set up", "Enter the site and token", "in settings:",
                                ipText.c_str());
                } else {
                    showMessage(ScreenMode::Waiting, "Waiting for data", line1Text.c_str(), "Settings at",
                                ipText.c_str());
                }
            }
            break;
        case Phase::Running:
            if (watchWifi()) fetchIfDue();  // no fetches while offline: they would only time out
            break;
    }
    MDNS.update();

    static bool testWasActive = false;
    const bool testNow = display::testActive();
    if (testWasActive && !testNow) dirty = true;  // a display test pattern just expired
    testWasActive = testNow;

    updateClockFields();
    applyBrightnessSchedule();
    if (screen.clockValid && screen.minute != lastDrawnMinute) {
        lastDrawnMinute = screen.minute;
        dirty = true;
    }
    if (dirty) {
        dirty = false;
        display::show(screen);
    }
    delay(5);
}
