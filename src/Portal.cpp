#include "Portal.h"

#include <ArduinoJson.h>
#include <DNSServer.h>

#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <Updater.h>
#include <WiFiUdp.h>
using WebServerT = ESP8266WebServer;

#include "Display.h"
#include "NightscoutParse.h"
#include "PortalHtml.h"
#include "Schedule.h"
#include "Settings.h"
#include "WebGuard.h"

namespace portal {
namespace {

WebServerT server(80);
DNSServer dns;
bool hotspot = false;
bool restart = false;
bool erase = false;
uint32_t restartAt = 0;
bool updateOk = false;
bool uploadAccepted = false;
uint32_t wrongPasswordMs = 0;  // when the last wrong settings password arrived (0 = none)
uint8_t wrongPasswords = 0;    // wrong ones in a row; forgotten after a quiet spell
constexpr uint32_t WRONG_PASSWORD_FORGET_MS = 10 * 60 * 1000UL;
bool panelUnsaved = false;  // a panel test changed the wiring in use without saving it
String updateError;
std::function<String()> status;
std::function<void(int)> brightnessHook;

// The Host header of this request. Not the core's hostHeader(): that keeps the previous request's
// value when a request has none. Check the length: the core empties a header between requests but
// leaves its old characters.
String requestHost() {
    const String& host = server.header("Host");
    return host.length() ? host : String();
}

// The settings password protects everything once the device is on the home network. On the setup
// hotspot its own WiFi password does that job, so a forgotten settings password can be replaced.
bool addressedToUs() {
    const String host = requestHost();
    const String name = WiFi.hostname();
    return hostIsDevice(host.c_str(), WiFi.localIP().toString().c_str(), name.c_str()) ||
           (hotspot && hostIsDevice(host.c_str(), WiFi.softAPIP().toString().c_str(), name.c_str()));
}

bool fromOwnPage() {
    const String& origin = server.header("Origin");  // check the length, as in requestHost()
    return originIsOwnPage(origin.length() ? origin.c_str() : "", requestHost().c_str());
}

// The right password also clears the count, so earlier typing mistakes cost nothing more.
bool passwordAccepted() {
    if (!server.authenticate("admin", settings.adminPassword.c_str())) return false;
    wrongPasswordMs = 0;
    wrongPasswords = 0;
    return true;
}

// Slows down guessing: no password is checked for a while after a wrong one, and for longer after
// several in a row.
bool waitingAfterWrongPassword() {
    if (wrongPasswordMs == 0) return false;
    const uint32_t since = millis() - wrongPasswordMs;
    if (since >= WRONG_PASSWORD_FORGET_MS) {
        wrongPasswordMs = 0;
        wrongPasswords = 0;
        return false;
    }
    return since < wrongPasswordWaitMs(wrongPasswords);
}

bool allowed() {
    if (!addressedToUs()) {
        if (hotspot) {  // a phone's captive portal check: send it to the settings page
            server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
            server.send(302, "text/plain", "");
        } else {
            server.send(403, "text/plain", "Open GlucoCube by its IP address or .local name.");
        }
        return false;
    }
    if (!fromOwnPage()) {
        server.send(403, "text/plain", "Refused: the request came from another web page.");
        return false;
    }
    if (hotspot) return true;
    if (settings.adminPassword.length() == 0) {
        // Settings from an older version. The clock starts in setup mode then, so this is only a backstop.
        server.send(403, "text/plain", "No settings password is set. Restart the clock and set one from its setup hotspot.");
        return false;
    }
    if (waitingAfterWrongPassword()) {
        server.send(429, "text/plain", "Wrong password. Wait a moment and try again.");
        return false;
    }
    if (passwordAccepted()) return true;
    if (server.hasHeader("Authorization")) {
        wrongPasswordMs = millis() | 1;
        if (wrongPasswords < 255) wrongPasswords++;
    }
    server.requestAuthentication(BASIC_AUTH, "GlucoCube");
    return false;
}

// The pages must not be shown inside another site's page, where it could steer clicks on them.
void sendPage(PGM_P page) {
    if (!allowed()) return;
    server.sendHeader("X-Frame-Options", "DENY");
    server.sendHeader("Content-Security-Policy", "frame-ancestors 'none'");
    server.sendHeader("X-Content-Type-Options", "nosniff");
    server.send_P(200, "text/html", page);
}

void sendSettings() {
    if (!allowed()) return;
    JsonDocument doc;
    doc["ssid"] = settings.wifiSsid;
    doc["site"] = settings.siteHost;
    doc["units"] = static_cast<int>(settings.units);
    doc["h24"] = settings.use24h ? 1 : 0;
    doc["tz"] = settings.timezone;
    doc["bright"] = settings.brightness;
    doc["ndim"] = settings.nightDim ? 1 : 0;
    char hm[6];
    snprintf(hm, sizeof hm, "%02u:%02u", settings.nightStart / 60, settings.nightStart % 60);
    doc["nstart"] = hm;
    snprintf(hm, sizeof hm, "%02u:%02u", settings.nightEnd / 60, settings.nightEnd % 60);
    doc["nend"] = hm;
    doc["nbright"] = settings.nightBrightness;
    doc["ulow"] = settings.limits.urgentLow;
    doc["low"] = settings.limits.low;
    doc["high"] = settings.limits.high;
    doc["uhigh"] = settings.limits.urgentHigh;
    // Passwords never leave the device; the page only learns whether one is stored.
    doc["hasWifiPassword"] = settings.wifiPassword.length() > 0;
    doc["hasToken"] = settings.siteToken.length() > 0;
    doc["hasAdminPassword"] = settings.adminPassword.length() > 0;
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

int intArg(const char* name, int fallback) {
    return server.hasArg(name) && server.arg(name).length() ? server.arg(name).toInt() : fallback;
}

void save() {
    if (!allowed()) return;
    Settings s = settings;
    s.wifiSsid = server.arg("ssid");
    s.wifiSsid.trim();
    if (s.wifiSsid.length() == 0 || s.wifiSsid.length() > 32) {
        server.send(400, "text/plain", "Enter the WiFi network name.");
        return;
    }
    // A saved password is only ever tried on the network it was entered for.
    if (server.arg("wifipw").length()) {
        if (server.arg("wifipw").length() > WIFI_PASSWORD_MAX) {
            server.send(400, "text/plain", "The WiFi password is too long.");
            return;
        }
        s.wifiPassword = server.arg("wifipw");
    } else if (s.wifiSsid != settings.wifiSsid) {
        s.wifiPassword = "";
    }
    String site = server.arg("site");
    site.trim();
    if (site.length()) {
        char host[100];
        if (!nightscout::normalizeHost(site.c_str(), host, sizeof host)) {
            server.send(400, "text/plain", "Enter the site as https://example.com, with no path.");
            return;
        }
        site = host;
    }
    String token = server.arg("token");
    token.trim();
    // A saved token is only ever sent to the site it was entered for.
    if (token.length()) {
        // It is sent as a header, so a line break in it could add headers of its own.
        if (!nightscout::tokenValid(token.c_str())) {
            server.send(400, "text/plain", "The API token has characters a token cannot have, or is too long.");
            return;
        }
        s.siteToken = token;
    } else if (site != s.siteHost) {
        s.siteToken = "";
    }
    s.siteHost = site;
    s.units = intArg("units", 0) == 1 ? Units::MmolL : Units::MgDl;
    s.use24h = intArg("h24", 0) == 1;
    if (timezoneOffered(server.arg("tz").c_str())) s.timezone = server.arg("tz");
    s.brightness = constrain(intArg("bright", s.brightness), 5, 100);
    s.nightDim = intArg("ndim", 0) == 1;
    s.nightStart = parseClockMinutes(server.arg("nstart").c_str(), s.nightStart);
    s.nightEnd = parseClockMinutes(server.arg("nend").c_str(), s.nightEnd);
    s.nightBrightness = constrain(intArg("nbright", s.nightBrightness), 0, 100);
    Limits l;
    l.urgentLow = intArg("ulow", 55);
    l.low = intArg("low", 70);
    l.high = intArg("high", 180);
    l.urgentHigh = intArg("uhigh", 250);
    if (!(l.urgentLow >= 40 && l.urgentLow < l.low && l.low < l.high && l.high < l.urgentHigh && l.urgentHigh <= 400)) {
        server.send(400, "text/plain", "Limits must go up: urgent low < low < high < urgent high.");
        return;
    }
    s.limits = l;
    if (server.arg("adminpw").length()) {
        if (!plainText(server.arg("adminpw").c_str(), ADMIN_PASSWORD_MIN, ADMIN_PASSWORD_MAX)) {
            server.send(400, "text/plain", "The settings password needs 10 to 64 plain characters.");
            return;
        }
        s.adminPassword = server.arg("adminpw");
    }
    if (s.adminPassword.length() == 0) {
        server.send(400, "text/plain", "Choose a settings password.");
        return;
    }
    if (server.arg("appw").length()) {
        if (!hotspotPasswordValid(server.arg("appw").c_str())) {
            server.send(400, "text/plain", "The hotspot password needs 8 to 16 plain characters.");
            return;
        }
        s.hotspotPassword = server.arg("appw");
    }
    settings = s;
    settings.save();
    server.send(200, "text/plain", "saved");
    restart = true;
    restartAt = millis() + 1500;
}

// POST /api/brightness?preview=40            -> show 40% now (not saved)
// POST /api/brightness?bright=..&ndim=..&nstart=..&nend=..&nbright=..&save=1 -> store and apply now,
// without a restart. Any subset of the fields may be sent.
void brightness() {
    if (!allowed()) return;
    if (server.hasArg("preview")) {
        const int level = constrain(server.arg("preview").toInt(), 0, 100);
        if (brightnessHook) brightnessHook(level);
        server.send(200, "text/plain", "preview");
        return;
    }
    if (server.hasArg("bright")) settings.brightness = constrain(server.arg("bright").toInt(), 5, 100);
    if (server.hasArg("ndim")) settings.nightDim = server.arg("ndim") == "1";
    if (server.hasArg("nstart")) settings.nightStart = parseClockMinutes(server.arg("nstart").c_str(), settings.nightStart);
    if (server.hasArg("nend")) settings.nightEnd = parseClockMinutes(server.arg("nend").c_str(), settings.nightEnd);
    if (server.hasArg("nbright")) settings.nightBrightness = constrain(server.arg("nbright").toInt(), 0, 100);
    if (server.arg("save") == "1") settings.save();
    if (brightnessHook) brightnessHook(-1);
    server.send(200, "text/plain", "saved");
}

void scan() {
    if (!allowed()) return;
    const int n = WiFi.scanNetworks();
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    for (int i = 0; i < n && i < 20; i++) {
        const String ssid = WiFi.SSID(i);
        if (ssid.length() == 0) continue;
        bool seen = false;
        for (JsonVariant v : arr) seen |= ssid == v.as<const char*>();
        if (!seen) arr.add(ssid);
    }
    WiFi.scanDelete();
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

// GET /api/panel                       -> the panel wiring in use
// POST /api/panel?mode=3&hz=20000000... -> try it now and draw a numbered test pattern (label=)
//                 &save=1               -> also keep it across restarts
// Parameters: sclk mosi cs dc rst (GPIO, -1 = none), mode (0/3), hz, inv (0/1), rot (0-3), hold (ms).
void panel() {
    if (!allowed()) return;
    if (server.method() == HTTP_GET && server.args() > 0) {
        server.send(405, "text/plain", "Use POST to change the panel.");
        return;
    }
    PanelConfig c = settings.panel;
    bool changed = false;
    auto pin = [&](const char* name, int8_t& v) {
        if (server.hasArg(name)) { v = (int8_t)server.arg(name).toInt(); changed = true; }
    };
    pin("sclk", c.sclk);
    pin("mosi", c.mosi);
    pin("cs", c.cs);
    pin("dc", c.dc);
    pin("rst", c.rst);
    if (server.hasArg("mode")) { c.mode = (uint8_t)server.arg("mode").toInt(); changed = true; }
    if (server.hasArg("hz")) { c.hz = (uint32_t)server.arg("hz").toInt(); changed = true; }
    if (server.hasArg("inv")) { c.invert = server.arg("inv") == "1"; changed = true; }
    if (server.hasArg("rot")) { c.rotation = (uint8_t)server.arg("rot").toInt(); changed = true; }
    const bool test = changed || server.hasArg("label");
    if (test && !panelConfigValid(c)) {
        server.send(400, "text/plain", "Not allowed: pins must be safe GPIOs, distinct, mode 0 or 3.");
        return;
    }
    if (test) {
        display::reconfigure(c);
        const uint32_t hold = server.hasArg("hold") ? (uint32_t)server.arg("hold").toInt() : 20000;
        display::testPattern(server.hasArg("label") ? server.arg("label") : String("TEST"), hold > 300000 ? 300000 : hold);
        settings.panel = c;  // in use until restart
        if (server.arg("save") == "1") {
            settings.save();
            panelUnsaved = false;
        } else {
            panelUnsaved = true;
        }
    }
    JsonDocument doc;
    doc["sclk"] = c.sclk;
    doc["mosi"] = c.mosi;
    doc["cs"] = c.cs;
    doc["dc"] = c.dc;
    doc["rst"] = c.rst;
    doc["mode"] = c.mode;
    doc["hz"] = c.hz;
    doc["inv"] = c.invert ? 1 : 0;
    doc["rot"] = c.rotation;
    doc["unsaved"] = panelUnsaved;  // true: in use now, but a restart goes back to the stored wiring
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

// POST /api/inputs?ms=10000 -> samples the GPIOs the panel and backlight do not use, plus A0 on the
// ESP8266, and reports how often each changed. For finding a touch pad or button on a clone: call
// it, then tap or hold the case while it runs. Read-only; blocks the device for up to 15 s.
void inputs() {
    if (!allowed()) return;
    const uint8_t pins[] = {4, 12, 16};
    uint32_t ms = server.hasArg("ms") ? (uint32_t)server.arg("ms").toInt() : 10000;
    if (ms > 15000) ms = 15000;
    const size_t n = sizeof pins;
    int first[n], last[n], changes[n], lowMs[n];
    for (size_t i = 0; i < n; i++) {
        const PanelConfig& p = settings.panel;
        const int8_t pin = pins[i];
        if (pin == p.sclk || pin == p.mosi || pin == p.cs || pin == p.dc || pin == p.rst) continue;  // in use
        pinMode(pins[i], pins[i] == 16 ? INPUT : INPUT_PULLUP);
    }
    delay(5);
    for (size_t i = 0; i < n; i++) {
        first[i] = last[i] = digitalRead(pins[i]);
        changes[i] = lowMs[i] = 0;
    }
    int aMin = 1024, aMax = -1;
    const uint32_t start = millis();
    uint32_t prev = start;
    while (millis() - start < ms) {
        const uint32_t now = millis();
        for (size_t i = 0; i < n; i++) {
            const int v = digitalRead(pins[i]);
            if (v != last[i]) { changes[i]++; last[i] = v; }
            if (v == LOW) lowMs[i] += now - prev;
        }
        const int a = analogRead(A0);
        if (a < aMin) aMin = a;
        if (a > aMax) aMax = a;
        prev = now;
        delay(5);  // also feeds the watchdog
    }
    JsonDocument doc;
    doc["ms"] = ms;
    for (size_t i = 0; i < n; i++) {
        JsonObject o = doc["gpio" + String(pins[i])].to<JsonObject>();
        o["start"] = first[i];
        o["end"] = last[i];
        o["changes"] = changes[i];
        o["lowMs"] = lowMs[i];
    }
    doc["a0min"] = aMin;
    doc["a0max"] = aMax;
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

// POST /api/reset?confirm=erase -> forget every setting and restart in setup mode.
void factoryReset() {
    if (!allowed()) return;
    if (server.arg("confirm") != "erase") {
        server.send(400, "text/plain", "Add confirm=erase.");
        return;
    }
    settings.clear();
    server.send(200, "text/plain", "erased");
    erase = true;
    restart = true;
    restartAt = millis() + 1500;
}

void updateUpload() {
    HTTPUpload& up = server.upload();
    // Decided once, so a refusal can never drop only part of an image.
    if (up.status == UPLOAD_FILE_START) {
        updateOk = false;
        uploadAccepted = addressedToUs() && fromOwnPage() &&
                         (hotspot ||
                          (settings.adminPassword.length() != 0 && !waitingAfterWrongPassword() &&
                           passwordAccepted()));
    }
    if (!uploadAccepted) return;  // the final handler answers
    if (up.status == UPLOAD_FILE_START) {
        updateError = "";
        // As in the core's own update server: stop UDP users (mDNS, NTP) so the upload has the
        // memory, and offer the whole free space; gzip-compressed images (.bin.gz) are accepted.
        WiFiUDP::stopAll();
        const bool started = Update.begin((ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000);
        if (!started) updateError = "not enough space";
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (Update.isRunning()) Update.write(up.buf, up.currentSize);
    } else if (up.status == UPLOAD_FILE_END) {
        updateOk = Update.end(true);
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        Update.end(false);
    }
}

void updateDone() {
    if (!allowed()) return;
    if (updateOk) {
        updateOk = false;
        server.send(200, "text/plain", "ok");
        restart = true;
        restartAt = millis() + 1500;
    } else {
        String why = updateError.length() ? updateError : Update.getErrorString();
        if (why.length() == 0) why = "upload failed";
        server.send(500, "text/plain", why);
    }
}

}  // namespace

void startHotspot() {
    if (hotspot) return;
    hotspot = true;
    WiFi.mode(WIFI_AP_STA);
    // Made here, with the radio on: that is when the chip's random numbers are at their best.
    if (settings.hotspotPassword == DEFAULT_HOTSPOT_PASSWORD) {
        char own[HOTSPOT_PASSWORD_LENGTH + 1];
        makeHotspotPassword(own, [] { return (uint8_t)ESP.random(); });
        settings.hotspotPassword = own;
        // Add it to what is stored: settings in use may hold a panel test or a brightness change
        // that was never saved.
        Settings stored;
        stored.load();
        stored.hotspotPassword = own;
        stored.save();
    }
    WiFi.softAP(SETUP_SSID, settings.hotspotPassword.c_str());
    dns.start(53, "*", WiFi.softAPIP());
}

void stopHotspot() {
    if (!hotspot) return;
    hotspot = false;
    dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
}

// Safe to call again: later calls only switch the setup hotspot on.
void begin(bool setupHotspot, std::function<String()> statusJson) {
    static bool started = false;
    status = statusJson;
    if (setupHotspot) startHotspot();
    if (started) return;
    started = true;
    server.on("/", HTTP_GET, [] { sendPage(PAGE_SETTINGS); });
    server.on("/update", HTTP_GET, [] { sendPage(PAGE_UPDATE); });
    server.on("/update", HTTP_POST, updateDone, updateUpload);
    server.on("/api/settings", HTTP_GET, sendSettings);
    server.on("/api/save", HTTP_POST, save);
    server.on("/api/reset", HTTP_POST, factoryReset);
    server.on("/api/scan", HTTP_GET, scan);
    server.on("/api/brightness", HTTP_POST, brightness);
    server.on("/api/panel", HTTP_GET, panel);
    server.on("/api/panel", HTTP_POST, panel);
    server.on("/api/inputs", HTTP_POST, inputs);
    server.on("/api/status", HTTP_GET, [] {
        if (allowed()) server.send(200, "application/json", status ? status() : "{}");
    });
    // Captive portal: phones probe random URLs on a new network; send them all to the settings page.
    server.onNotFound([] {
        if (hotspot) {
            server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
            server.send(302, "text/plain", "");
        } else {
            server.send(404, "text/plain", "Not found");
        }
    });
    server.collectHeaders("Origin", "Host");
    server.begin();
}

void loop() {
    if (hotspot) dns.processNextRequest();
    server.handleClient();
}

void setBrightnessHook(std::function<void(int)> hook) { brightnessHook = hook; }

bool eraseRequested() { return erase; }

bool restartRequested() { return restart && (int32_t)(millis() - restartAt) >= 0; }

}  // namespace portal
