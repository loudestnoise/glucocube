# Third-party notices

GlucoCube's own code is MIT licensed (see [LICENSE](LICENSE)). The firmware file also contains the open-source components below, compiled in from their original sources. Each one's full license text is in the [LICENSES](LICENSES) folder and travels with every release.

## Libraries

| Component | Version | Copyright | License | Full text |
|---|---|---|---|---|
| [Adafruit GFX Library](https://github.com/adafruit/Adafruit-GFX-Library) | 1.13.0 | © 2012 Adafruit Industries | BSD | [Adafruit-GFX.txt](LICENSES/Adafruit-GFX.txt) |
| [Adafruit ST7735 and ST7789 Library](https://github.com/adafruit/Adafruit-ST7735-Library) | 1.12.0 | Limor Fried/Ladyada for Adafruit Industries | MIT | [Adafruit-ST7735-ST7789.txt](LICENSES/Adafruit-ST7735-ST7789.txt) |
| [U8g2 for Adafruit GFX](https://github.com/olikraus/U8g2_for_Adafruit_GFX) | 1.8.0 | © 2018 olikraus | BSD 2-Clause | [U8g2-for-Adafruit-GFX-and-X11-fonts.txt](LICENSES/U8g2-for-Adafruit-GFX-and-X11-fonts.txt) |
| [ArduinoJson](https://arduinojson.org/) | 7.4.3 | © 2014-2026 Benoit Blanchon | MIT | [ArduinoJson.txt](LICENSES/ArduinoJson.txt) |
| [QRCode](https://github.com/ricmoo/QRCode) (copy in `lib/QRCode`, one change) | 0.0.1 | © 2017 Richard Moore | MIT | [QRCode.txt](LICENSES/QRCode.txt) |

## Fonts (through U8g2)

| Font | Used for | Copyright | License | Full text |
|---|---|---|---|---|
| X11 Helvetica (helvR, helvB) | Labels, time and messages | © 1984-1989, 1994 Adobe Systems Inc.; © 1988, 1994 Digital Equipment Corp. | X11 font permission notice | [U8g2-for-Adafruit-GFX-and-X11-fonts.txt](LICENSES/U8g2-for-Adafruit-GFX-and-X11-fonts.txt) |
| [Logisoso](http://openfontlibrary.org/font/logisoso) | The large glucose digits | Mathieu Gabiot, 2009 | SIL Open Font License 1.1 | [Logisoso-OFL-1.1.txt](LICENSES/Logisoso-OFL-1.1.txt) |

## ESP8266 platform

| Component | Copyright | License | Full text |
|---|---|---|---|
| [ESP8266 Arduino core](https://github.com/esp8266/Arduino) 3.1.2 (PlatformIO package 3.30102.0) | ESP8266 Arduino community | GNU LGPL 2.1 | [ESP8266-Arduino-core-LGPL-2.1.txt](LICENSES/ESP8266-Arduino-core-LGPL-2.1.txt) |
| eboot bootloader (part of the core) | © 2015 Ivan Grokhotkov | BSD-style | [eboot.txt](LICENSES/eboot.txt) |
| [BearSSL](https://bearssl.org/) (TLS, part of the core) | © 2016 Thomas Pornin | MIT | [BearSSL.txt](LICENSES/BearSSL.txt) |
| [lwIP](https://savannah.nongnu.org/projects/lwip/) (TCP/IP, part of the core) | © 2001-2004 Swedish Institute of Computer Science | BSD 3-Clause | [lwIP.txt](LICENSES/lwIP.txt) |
| Espressif NONOS SDK (WiFi and system libraries, part of the core) | © 2015 Espressif Systems (Shanghai) | Espressif MIT License (ESP8266 only) | [Espressif-NONOS-SDK.txt](LICENSES/Espressif-NONOS-SDK.txt) |

The ESP8266 Arduino core is under the LGPL. GlucoCube's complete source and build configuration are in this repository, and `pio run` rebuilds the firmware against the core from its published source. So the firmware can be relinked with a modified core, as the LGPL requires. The core also bundles smaller components under their own permissive licenses; see its repository for the full list.

The firmware also contains Google Trust Services' public root CA certificates (`include/RootCAs.h`), which are published for anyone to install and redistribute.
