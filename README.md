# deskclock

A desk clock built on a plain ESP32 with a 2.8" screen and a 7-LED ring, styled after the Zune and Windows Phone. A phone app feeds it everything the ESP32 can't do well: music, lyrics, notifications, wallpapers.

![Every screen on the clock](docs/screens/clock-all.png)

## What it does

- **Clock** over your own wallpaper. Text colour and accent follow the picture.
- **Slides** for weather and air quality, now playing with synced lyrics, earthquakes, a focus timer, notifications, notes and market quotes. Each slide shows up only when it has something to show.
- **Earthquake alerts** take over the screen when a strong or nearby quake hits.
- **LED ring** with 19 effects. One follows the song that's playing, built from its lyrics and tempo. No microphone.
- **Touch pad** made of foil behind the case. Tap for the next slide, hold to keep one on screen, hold 3 s to pair a phone.
- **Updates over Wi-Fi** from the app, with automatic rollback if the new firmware fails to boot.
- **Setup without a computer.** With no Wi-Fi, the clock opens its own network and shows a QR code to join it.

<img src="docs/screens/clock/boot.gif" width="240" alt="Boot animation over the wallpaper">

## Hardware

| Part | Pin |
|---|---|
| ESP32-WROOM-32 dev board (4 MB flash, no PSRAM) | |
| 2.8" ILI9341 SPI display | SCK 18, MOSI 23, MISO 19, CS 5, DC 21, RST 22 |
| Display backlight (PWM through the module's transistor) | 27 |
| 7x WS2812B ring | 4 |
| Foil touch pad | 32 |
| 5 V supply | VIN |

The ring's brightness is capped in firmware to stay under 250 mA.

## Install

Flash a new clock from the browser at [onbot7.github.io/deskclock/flasher](https://onbot7.github.io/deskclock/flasher/) (Chrome or Edge), or with esptool:

```sh
esptool.py --chip esp32 write_flash 0x0 deskclock-full.bin
```

The image is on the [releases page](https://github.com/onbot7/deskclock/releases). On first boot the clock opens a `deskclock-xxxx` network. Join it, pick your Wi-Fi, then install the app and hold the pad for 3 seconds to pair.

Later updates come from the app: **Settings > Firmware > Check for update**.

## The app

Android, Kotlin and Jetpack Compose, in the same Metro style. It sends now playing, album art and lyrics, forwards the notifications you allow, uploads wallpapers, and controls the slides, the ring, cards and the focus timer. Wallpapers and text are prepared on the phone so the clock only has to copy pixels.

![The Android app](docs/screens/app-all.png)

## Build from source

Firmware needs ESP-IDF 5.5.6 with one small patch:

```sh
firmware/idf-patches/apply.sh
cd firmware && idf.py build
```

For a personal build with your Wi-Fi and location baked in, copy `firmware/sdkconfig.secrets.example` to `firmware/sdkconfig.secrets` (git-ignored). Release images come from `tools/release.sh`, which builds without that file and refuses to finish if any of its values end up in the output.

App:

```sh
cd android && ./gradlew assembleDebug
```

No board? `tools/qemu.sh --graphics` runs the firmware in QEMU with the API on port 8266.

## Privacy

On its own the clock only talks to Open-Meteo (weather), NTP (time) and Last.fm if you set a username. Earthquake data and everything personal come from your phone over your local network. To pair, you read the API token off the clock's own screen; the clock never sends it to a device that hasn't paired. Logs don't contain the token, keys, or your location.

The phone app contacts a few services for music: LRCLIB for synced lyrics, iTunes Search for covers, and the Desk Clock tempo service (`cloud/tempo`, hosted on Vercel) for each song's tempo. Each one receives only the artist and title of what's playing (and, like any web request, your IP address); no account, token or location. In Settings > Music you can point the tempo lookup at your own copy of `cloud/tempo`, or clear it to turn it off. Earthquakes come from USGS and EMSC, fetched by the phone.

## Layout

| Path | |
|---|---|
| `firmware/` | ESP-IDF and LVGL 9, C. The clock and its updater. |
| `android/` | The companion app |
| `cloud/tempo/` | Optional tempo lookup for the song effect |
| `tools/` | Release, OTA, QEMU and font scripts |

## License

MIT. Selawik font by Microsoft under the SIL Open Font License. Weather from Open-Meteo, earthquakes from USGS and EMSC.
