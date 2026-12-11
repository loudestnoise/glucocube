# Developing, testing and recovering GlucoCube on a Smart Weather Clock

This is the working guide for changing GlucoCube and testing it on the ESP8266 "Smart Weather Clock" without losing a unit along the way. For a normal install, see [INSTALL-SMART-WEATHER-CLOCK.md](INSTALL-SMART-WEATHER-CLOCK.md).

It assumes **two units**:

| Label | Role | Rule |
|---|---|---|
| **DEV** | Gets every new build first. Opened up and wired to a serial adapter if needed. | Anything goes, as long as you can recover it. |
| **KEEP** | The one in daily use. | Gets a build only after DEV has passed the [test checklist](#test-checklist) with the same file and install method. |

Put a piece of tape on each unit and write DEV or KEEP on it. The two look identical, and a stock backup is only valid for the unit it came from.

**Ground rules**

- **Back up before the first write if you might want the stock firmware back.** Some makers do not publish it (JUZIPi does [for the SD PRO](https://github.com/JUZIPi-tech/SD_PRO)), so a serial backup may be the only way back.
- **3.3 V only.** The ESP8266 is not 5 V tolerant. Set the adapter to 3.3 V before connecting anything.
- **One power source.** Power the board from its USB-C port, and connect only GND, TX, RX and GPIO0 from the adapter. Leave the adapter's 3V3 pin unconnected.
- **Never commit backups.** Backups contain your WiFi password and the maker's firmware. The `backups/` folder is in `.gitignore`.

---

## Updating over WiFi (the normal loop)

Once GlucoCube runs on a unit, no cable is needed:

```sh
make -C test/host test && make -C test/host preview     # check on the computer
pio run                                                  # build
curl -u admin -F "firmware=@.pio/build/weather_clock/firmware.bin" http://<ip>/update   # asks for the settings password
curl -u admin http://<ip>/api/status                     # check it came back
```

The web server pauses while the clock fetches from your glucose site, usually for a few seconds. If an upload or status call times out, try again a moment later.

`/api/status` shows the version, WiFi and site connection, the latest reading, free memory, uptime, the last reset reason, and details of the last request (`lastRequest`). A `resetReason` other than a power-on or software restart means the firmware crashed.

### Display and input tools

| Call | Use |
|---|---|
| `/api/panel` | Shows the panel wiring in use. `POST` with `mode=`, `hz=`, `cs=`, `dc=`, `rst=`, `rot=` or `inv=` to try other settings live; a numbered test pattern shows which worked. Add `save=1` to keep it. Only safe GPIOs are accepted. |
| `POST /api/brightness?preview=40` | Shows a brightness for 15 seconds without saving it. |
| `POST /api/inputs?ms=10000` | Samples GPIO 4, 12, 16 and A0 for up to 15 seconds and reports changes. This is for finding a button on a different clone; on the tested units nothing is connected. |

---

## Serial access (for backups and recovery)

### What you need

| Item | Notes |
|---|---|
| USB-to-serial adapter, **3.3 V** | CP2102 or CH340G with a 3.3 V/5 V jumper. About $5. |
| Jumper wires and a few pin headers | Or test hooks if you'd rather not solder. |
| Small soldering iron | To tack wires onto the module's pads. |
| Plastic pry tool, small Phillips screwdriver | To open the case. |
| esptool on the computer | `pip install esptool` |

### Wiring

Open the case and find the ESP-12 module. Its serial pins are on the edge:

![Wiring diagram: ESP-12F module pinout, top view with the antenna up. TXD0 (right side, first pin) to adapter RXD, RXD0 (right side, second pin) to adapter TXD, GPIO0 (right side, fifth pin) to GND through a button, GND (right side, last pin) to adapter GND.](img/wiring-esp8266.svg)

| Module | Adapter |
|---|---|
| GND | GND |
| TXD0 | RX |
| RXD0 | TX |
| GPIO0 | a loose wire you can touch to GND, or a push button to GND |
| 3V3 | **not connected** (the board is powered from USB-C) |

**Enter download mode:** hold GPIO0 to GND, plug in USB-C power, then release GPIO0 after about a second. Check that it answers (`ls /dev/cu.*` lists ports):

```sh
esptool --port /dev/cu.usbserial-XXXX --baud 115200 chip-id
```

There is no auto-reset circuit. **Every serial operation needs the download-mode sequence first**, and the clock needs a plain power cycle (GPIO0 not grounded) to run normally afterwards.

![Diagram: download mode is hold GPIO0, plug in power, release after about a second, then run the tool. Normal start is unplug, wait, plug in without pressing the button, and GlucoCube starts.](img/boot-modes.svg)

### Backing up the stock firmware

In download mode:

```sh
tools/flash-backup.sh /dev/cu.usbserial-XXXX backups/DEV-stock-<mac>.bin
```

The script reads the 4 MB flash in 256 KB chunks with retries, because cheap adapters drop bytes on long reads. It then checks the whole file against the chip and records its checksum in `backups/SHA256SUMS`. Expect about 6 minutes. Keep the clock in download mode for the whole backup, and keep a copy off the laptop.

---

## Test checklist

Run these on DEV for each candidate build, and note the results in the [logbook](#logbook). Expected screens are in `docs/screens/`, and `make -C test/host preview` renders all of them.

| # | Test | How | Pass when |
|---|---|---|---|
| T1 | Boots | Power on | "Welcome to GlucoCube" (first install) or the glucose screen within a few seconds |
| T2 | Colours and position | Compare with `docs/screens/` | Right colours, right way up, nothing cut off at an edge |
| T3 | Setup hotspot | Phone WiFi list | **GlucoCube-Setup** appears; scanning the QR code joins it, as does typing the password on the screen; joining opens the settings page. Forget the network on the phone before testing the code |
| T4 | Join WiFi | Save settings | The screen shows the IP address; `http://glucocube-<chip id>.local` opens the page |
| T5 | Clock | Compare with your phone | Correct time zone and 12/24-hour format |
| T6 | Glucose site | Enter the site address and token | The value and arrow match your CGM app within 5 minutes |
| T7 | New readings | Watch for 15 minutes | Each new reading appears within about a minute of the app |
| T8 | Old data | Block the clock's internet for 20 minutes | The value turns gray and crossed out after 15 minutes, and recovers |
| T9 | Wrong token | Save a wrong API token | "Token refused", no repeated attempts; fixing it recovers |
| T10 | Power cycle | Unplug for 10 s | Same settings; it reconnects and readings come back |
| T11 | WiFi lost | Block the clock in the router, or turn the router off, for 3+ minutes, then undo it | The GlucoCube-Setup hotspot appears; it closes and readings resume when WiFi is back |
| T12 | Settings password | Reload the page | The browser asks for user `admin` |
| T12a | Wrong passwords | Repeat `curl -u admin:wrong http://<ip>/api/status` for two minutes | 401 for a wrong password, then 429 while the clock waits. The waits start at 2 s and grow after the third wrong one, up to about a minute. The right password works once a wait is over |
| T12b | Hotspot password | Open the hotspot on a unit that used `glucocube` (T11) | The screen shows a new 12-character password; `glucocube` no longer joins; the new one survives a restart |
| T12c | Erase | **Erase all settings** | Restarts into setup within about 30 s with a new hotspot password; a flash backup no longer contains the old WiFi password |
| T13 | Update over WiFi | Upload the same file at `/update` | Restarts with settings kept |
| T14 | Brightness | Drag both sliders | The screen follows live; the values survive a restart |
| T15 | Night dimming | Set a window starting in 2 minutes | `brightnessNow` in `/api/status` switches to the night level and back |
| T16 | mmol/L | Switch units | Values like `6.2`, and the graph labels change |
| T17 | 24-hour soak | Check `/api/status` at start and end | `uptimeSeconds` never resets; `resetReason` stays a software restart or power-on |

---

## Recovery playbook

| Symptom | Most likely cause | Fix |
|---|---|---|
| Backlight on, screen blank | Panel SPI settings | `POST /api/panel?mode=3&label=1` (or `mode=0`) and look for the test pattern; add `&save=1` |
| Upside down or sideways | Rotation | `POST /api/panel?rot=0&save=1` (0–3) |
| Colours look like a negative | Panel inversion | `POST /api/panel?inv=0&save=1` |
| Restarts over and over | A crash at start-up, or weak USB power | Check `resetReason` in `/api/status` if it stays up long enough. Try a better USB supply. Otherwise **R1**. |
| Nothing at all after an update | Bad image | **R1** |
| Can't reach it after moving networks | Saved WiFi is gone | Wait 3 minutes for the **GlucoCube-Setup** hotspot |
| Forgot the settings password | | Turn the WiFi router off for 3 minutes. The clock opens **GlucoCube-Setup**, where a new password can be saved. Or **R3** |
| "Token refused" | Wrong or revoked token, or it cannot read glucose | Enter a new token in settings and save |
| esptool can't connect | Not in download mode, TX/RX swapped, no common ground | **R4** |
| Want to go back to stock | | **R2** |

### R1. Reinstall GlucoCube over serial

Download mode, then:

```sh
esptool --port /dev/cu.usbserial-XXXX --baud 115200 write-flash 0x0 .pio/build/weather_clock/firmware.bin
```

Or build and flash in one go with `pio run -t upload --upload-port /dev/cu.usbserial-XXXX`. If uploads fail part-way, add `upload_speed = 115200` under `[env]` in `platformio.local.ini` (git-ignored).

### R2. Restore the stock firmware

Only with this unit's own backup. Download mode, then:

```sh
esptool --port /dev/cu.usbserial-XXXX --baud 115200 write-flash 0 backups/DEV-stock-<mac>.bin
```

### R3. Erase GlucoCube's saved settings

This removes WiFi, the site and token, the passwords and any saved panel settings, but keeps the firmware. If the settings page opens, use **Erase all settings** at the bottom. Otherwise, in download mode:

```sh
esptool --port /dev/cu.usbserial-XXXX --baud 115200 erase-region 0x300000 0xFA000
```

The clock starts in setup mode afterwards.

### R4. The chip doesn't answer esptool

1. Check that `ls /dev/cu.*` shows the adapter. If not, try another cable or port, and install the CP210x or CH340 driver.
2. Swap TX and RX.
3. Make sure adapter GND is connected to board GND.
4. Redo the download-mode sequence: GPIO0 to GND **before** power goes on.
5. Add `--before no-reset`, and try `--baud 57600`.
6. Watch `pio device monitor -b 74880` while powering on normally. Boot messages, even garbled ones, prove the chip runs and the wiring works.

### Clones wired differently

Panel pins, SPI mode, inversion and rotation can all be changed at run time with `POST /api/panel`, with no rebuild. To change the built-in defaults instead, add a dev build to `platformio.local.ini` (git-ignored):

```ini
[env:dev]
extends = env:weather_clock
build_flags =
    ${env:weather_clock.build_flags}
    -DGTV_TFT_ROTATION=0
    -DGTV_BACKLIGHT_ACTIVE_LOW=0
```

Keep the `${env:weather_clock.build_flags}` line, or the build loses its own settings and the fonts no longer fit in memory. The defaults and their sources are in `include/Board.h`.

---

## Promoting to KEEP

Only when DEV has passed T1–T17 with the exact file you're about to install:

1. Update KEEP the same way it worked on DEV, usually over WiFi.
2. Run T1–T10 on KEEP.
3. Tag the version in git (`git tag <name> && git push origin <name>`) so you always know what KEEP runs.

## Logbook

Keep this in `backups/LOGBOOK.md` (not committed). One row per attempt.

| Date | Unit | Version / commit | Method (stock page, OTA, serial) | Result | Tests passed | Notes |
|---|---|---|---|---|---|---|
| | | | | | | |

---

GlucoCube is a hobby project, not a medical device. Keep using your CGM app and its alarms.
