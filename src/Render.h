// Draws every screen. It only talks to Adafruit_GFX, so the same code renders on the device and in the
// host preview. The screen is drawn in horizontal bands: each call draws the part of the screen that
// falls inside a band canvas whose top edge is at `bandTop`.
#pragma once

#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>

#include "Glucose.h"

enum class ScreenMode : uint8_t {
    Setup,       // no WiFi configured: show how to reach the setup page
    Connecting,  // joining WiFi
    Waiting,     // online, no reading yet
    Glucose,     // normal display
    Error,       // a problem the user has to fix (wrong password, ...)
};

enum class View : uint8_t { ValueAndGraph, LargeValue };

struct ScreenState {
    ScreenMode mode = ScreenMode::Connecting;
    View view = View::ValueAndGraph;
    const ReadingBuffer* readings = nullptr;
    Limits limits;
    Units units = Units::MgDl;
    int64_t now = 0;        // UTC seconds; 0 when the clock is not set yet
    bool clockValid = false;
    int hour = 0;           // local time
    int minute = 0;
    bool use24h = true;
    int staleMinutes = 15;  // after this the value turns gray
    const char* title = "";     // Setup / Error / Waiting headline
    const char* line1 = "";
    const char* line2 = "";
    const char* line3 = "";
    // Setup / Error: when set, a QR code of this text is drawn, with line1 to line3 under it.
    const char* qr = "";
};

void renderBand(Adafruit_GFX& gfx, U8G2_FOR_ADAFRUIT_GFX& u8, int16_t bandTop, const ScreenState& s);
