# Installing GlucoCube on a "Smart Weather Clock"

This guide covers the unbranded ESP8266 desk clocks sold as **"Smart Weather Clock"** or **"Mini Clock"**. Each is a small cube with a 1.54" 240×240 colour screen, powered over USB-C. You can install GlucoCube on them from a browser, without opening the case.

These steps and screenshots are for units whose stock firmware has an **ElegantOTA** update page. For JUZIPi "SD PRO" stock firmware, upload `SDP_glucocube-<version>.bin` as described in [Installing in the README](../README.md#installing), then continue from [Step 3](#step-3-first-setup).

> **Not a medical device.** GlucoCube can show old, delayed or missing data. Keep using your CGM app and its alarms. Never use the clock for treatment decisions.

> **There is no way back to the stock firmware** unless you first save a copy of it over a serial cable (see [Recovery](#recovery)). Some makers do not publish it.

## What you need

- The clock, set up with its stock firmware and joined to your 2.4 GHz WiFi. Note the IP address it shows in the top-left corner of the screen.
- A computer on the same WiFi.
- The GlucoCube file **`glucocube-<version>.bin.gz`** from the [latest release](https://github.com/loudestnoise/glucocube/releases/latest). Take the compressed `.gz` one: the stock update page only has room for about 550 KB, and the plain `.bin` is bigger.
- A Nocturne or Nightscout site and an API token that can only read glucose. See [What you need](../README.md#what-you-need).

## Step 1: Check that you have the right clock

Open `http://<clock's IP>/` in a browser. The stock page is titled **Smart Weather Clock**, with a GIF picker and theme settings.

![The stock Smart Weather Clock settings page](img/install/01-stock-home.jpg)

Then open `http://<clock's IP>/update`. You should see the **ElegantOTA** page with a chip ID and an **ESP8266** badge.

![The stock ElegantOTA update page, with Firmware selected and an ESP8266 badge](img/install/02-stock-update-page.jpg)

If the badge reads ESP32, or the update page looks different, stop. You have a different model, and the steps here may not apply.

## Step 2: Upload GlucoCube

1. On the ElegantOTA page, leave **Firmware** selected.
2. Click **Choose File** and pick `glucocube-<version>.bin.gz`. The upload starts as soon as you pick the file.

   ![The upload in progress at 35 percent](img/install/03-uploading.jpg)

3. Wait for **OTA Success**. This takes about 15 seconds. Keep the clock plugged in until it restarts.

   ![ElegantOTA reporting OTA Success](img/install/04-ota-success.jpg)

The clock restarts into GlucoCube. It leaves your WiFi for now, because GlucoCube has no settings yet.

## Step 3: First setup

The screen shows **Welcome to GlucoCube**:

![The GlucoCube setup screen: a QR code to join GlucoCube-Setup, with its password and http://192.168.4.1 underneath](screens/09-setup.png)

1. Point your phone's camera at the QR code and join **GlucoCube-Setup**. Or join it by hand with the password shown under the code (yours differs from the picture). The settings page usually opens by itself. If it doesn't, open `http://192.168.4.1`.
2. Choose your WiFi network and enter its password.
3. Enter your site address (`https://example.com`, with no path) and the API token.
4. Choose a **settings password** (required, at least 10 characters).
5. Check the display settings and glucose limits, then tap **Save and restart**.

![GlucoCube settings: units, time zone, daytime brightness and night dimming](img/install/06-settings-display.jpg)

After about 30 seconds the clock joins your WiFi, sets its clock, and shows the latest reading. It shows its address on screen while it starts. It also answers at `http://glucocube-<chip id>.local` on most networks, for example `http://glucocube-57d9dd.local`.

Opening the settings or uploading firmware over your WiFi needs the user name `admin` and your settings password.

## Step 4: Adjust the screen

### Brightness and night dimming

- **Daytime brightness** changes the screen as you drag the slider, and saves when you let go.
- **Night dimming** uses a second brightness level between a start and an end time, for example 10% from 10:00 PM to 6:00 AM. 0% turns the screen off at night. These settings also apply and save straight away, with no restart.

### Screen upside down

GlucoCube turns the screen the right way up for these clocks by default. If yours is still upside down, run this once (it asks for your settings password):

```sh
curl -u admin -X POST "http://<clock's IP>/api/panel?rot=0&save=1"
```

`rot` can be 0, 1, 2 or 3 (quarter turns). The screen shows a test pattern for a few seconds, and `save=1` keeps the setting.

### No buttons

These clocks have no touch pad or button. Everything is set from the settings page.

## Updating GlucoCube later

Open **Update firmware** at the bottom of the settings page, or `http://<clock's IP>/update`. Choose `glucocube-<version>.bin` from the [latest release](https://github.com/loudestnoise/glucocube/releases/latest) and click **Upload**. Your settings are kept.

![The GlucoCube firmware update page](img/install/08-glucocube-update-page.jpg)

## Checking on the clock

`http://<clock's IP>/api/status` shows what the clock is doing, with no passwords in it:

| Field | Meaning |
|---|---|
| `source` | `connected`, `token refused`, `cannot reach the site`, `unexpected site response`, `starting` or `not set up` |
| `sgv`, `readingAgeSeconds` | The latest value and how old it is |
| `brightnessNow` | The brightness in use (day or night level) |
| `resetReason` | Why the clock last restarted. Anything other than a power-on or software restart means a crash |
| `lastRequest` | Details of the last request to your site, useful when reporting a problem |
| `wifiRetries` | Fresh attempts to rejoin WiFi since the clock started |

The clock's web pages pause while it fetches from your site every 5 minutes, usually for a few seconds. If a page doesn't load, try again a moment later.

## Troubleshooting

| What you see | What to do |
|---|---|
| The number is gray and crossed out | There has been no new reading for 15 minutes. Check the sensor, the app that uploads to your site, and the site. The clock catches up by itself. |
| **Token refused** | The site did not accept the token, or the token cannot read glucose. Enter a new one in the settings. The clock stops trying until you save or restart it. |
| **Can't join WiFi** or **WiFi lost** | After 3 minutes without WiFi, the clock opens the **GlucoCube-Setup** hotspot again while it keeps retrying every minute (it pauses while a device is on the hotspot). Join it to fix the WiFi settings. It closes by itself when WiFi comes back. |
| Backlight on, screen blank | The panel needs different SPI settings. Try `curl -u admin -X POST "http://<clock's IP>/api/panel?mode=3&label=1"`, or `mode=0`, and watch for a numbered test pattern. Add `&save=1` to the one that works. |
| Colours look wrong in a photo | Phone cameras often blow out this screen: red can photograph as orange and dark green as bright green. Judge the colours by eye. |

## Recovery

The USB-C port only supplies power. If an update leaves the clock unable to start, it can only be reflashed over its serial pads with a 3.3 V USB-to-serial adapter. The wiring, the backup command and the recovery steps are in [DEV-TEST-RECOVERY.md](DEV-TEST-RECOVERY.md).

If you might ever want the stock firmware back, back it up over serial **before** Step 2:

```sh
esptool.py --chip esp8266 read_flash 0 0x400000 stock-backup.bin
```
