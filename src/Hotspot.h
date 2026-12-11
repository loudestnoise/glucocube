// The setup hotspot's WiFi password. No Arduino dependencies, so the host tests use it as is.
#pragma once

#include <cstddef>
#include <cstdint>

// The password every device once shared. It is public, so a device that still holds it makes its
// own the next time the hotspot opens.
constexpr const char* DEFAULT_HOTSPOT_PASSWORD = "glucocube";

constexpr size_t HOTSPOT_PASSWORD_LENGTH = 12;

// Writes a random password of HOTSPOT_PASSWORD_LENGTH characters (plus the terminator) to `out`:
// lower-case letters and digits, without the ones that look alike on the screen (0 o, 1 l i).
// `randomByte` must return unpredictable bytes.
template <typename RandomByte>
void makeHotspotPassword(char* out, RandomByte randomByte) {
    static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";  // 31 characters
    for (size_t i = 0; i < HOTSPOT_PASSWORD_LENGTH; i++) {
        uint8_t v;
        do {
            v = (uint8_t)randomByte() & 31;
        } while (v >= sizeof alphabet - 1);  // skip, so every character stays equally likely
        out[i] = alphabet[v];
    }
    out[HOTSPOT_PASSWORD_LENGTH] = '\0';
}

// The text a phone's camera reads to join a WPA2 network: WIFI:T:WPA;S:name;P:password;; with a
// backslash before the characters that format treats specially. False if it does not fit in `out`.
inline bool wifiQrText(const char* ssid, const char* password, char* out, size_t outLen) {
    size_t n = 0;
    auto put = [&](const char* s, bool escape) {
        for (; *s != '\0'; s++) {
            const char c = *s;
            if (escape && (c == '\\' || c == ';' || c == ',' || c == ':' || c == '"')) {
                if (n + 1 >= outLen) return false;
                out[n++] = '\\';
            }
            if (n + 1 >= outLen) return false;
            out[n++] = c;
        }
        return true;
    };
    const bool ok = outLen > 0 && put("WIFI:T:WPA;S:", false) && put(ssid, true) && put(";P:", false) &&
                    put(password, true) && put(";;", false);
    if (outLen > 0) out[ok ? n : 0] = '\0';
    return ok;
}

// 8 characters is the WPA2 minimum; 16 still fits on the screen. Printable ASCII only.
inline bool hotspotPasswordValid(const char* s) {
    if (s == nullptr) return false;
    size_t n = 0;
    for (; s[n] != '\0'; n++) {
        if (n >= 16 || s[n] < 32 || s[n] > 126) return false;
    }
    return n >= 8;
}
