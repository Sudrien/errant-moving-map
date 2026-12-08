<p align="center">
  <img src="./screenshot/errant-map-light.png" alt="Errant Map in the desktop simulator, on the synthetic test archive" width="320" />
  <img src="./screenshot/errant-map-dark.png" alt="The same at night" width="320" />
</p>

# Errant Moving Map *for CardputerZero*

The offline moving map on the M5Stack CardputerZero with the Cap
LoRa-1262: vector tiles from Protomaps PMTiles archives in `~/maps`,
drawn on the device, with your position from the Cap's GNSS receiver.

*The screenshots are the desktop simulator on `m5tab5/test/fixture.pmtiles`
-- made-up streets, not a real place -- with a fix fed through a pty.*

It is built on [CardputerZero/template](https://github.com/CardputerZero/template):
LVGL 9.5, drawn by LVGL's fbdev driver straight into `/dev/fb0` on the
device, the same app in an SDL simulator on a PC, the template's MVVM
layout, title bar, nav bar, help popup and Debian/APPLaunch packaging.
The map itself is the Tab5 firmware's own code from `../m5tab5`, built
unchanged: mapcore, and main/'s maptile, maplabel, mapset, mapview,
lastfix, sun and the NMEA parser.

## What it does

- Every `.pmtiles` in `~/maps` (or wherever `maps=` says) opened, newest
  first by the date in its name, as on the Tab5. Cut them with the Tab5's
  maps page or `m5tab5/tools/plan_extracts.py` (see the top-level README).
- The position from the Cap LoRa-1262's ATGM336H (AT6668), NMEA at
  115200 on `/dev/serial0`. A marker, blue with a good 3D fix and grey
  with a rough one, a course needle above 3 km/h, and a status line:
  position, satellites, HDOP, speed, UTC.
- The soft overview while tiles are drawn, place and POI labels.
- Day and night together: the UI theme and the map's palette, switched
  with key 6 and, with `auto_night=yes`, at sunrise and sunset from the
  fix.
- The last good fix kept (the Tab5's `lastfix` format) and shown before
  the next one, with no marker.
- Panning, full screen, and a receiver page: fix, HDOP, altitude,
  satellites and signal per constellation.

Not yet: network tiles, waypoints, the area cache, Wi-Fi positioning,
zoom levels other than 14. AssistNow is u-blox's and does not apply to
this receiver. The LoRa radio on the Cap is not used.

## Keys

| Key | Map page |
| --- | --- |
| Hold ESC / 4 | Exit |
| 5, Enter, C | Follow the position again |
| 6 | Day / night |
| 7, F | Full screen (title and nav bars hidden; keys still work) |
| 8 | Receiver page (ESC back) |
| Arrows, `;` `,` `.` `/` | Pan a third of the map |
| L | Labels on and off |
| HELP | The keys, on screen |
| PrtSc | Screenshot to `~/Pictures/Screenshots` |

## Configuration

`/etc/errant-map.conf` on the device (`config/device/errant-map.conf`
here), `config/errant-map.conf` in the simulator; a per-user copy in
`~/.config/errant-map/` takes precedence, as the template's does.

```ini
[application]
dark_mode=no

[map]
maps=~/maps                 # repeat for more; files or directories
gnss_device=/dev/serial0    # empty: no receiver (the simulator's default)
gnss_baud=115200
auto_night=yes
```

The last fix is kept in `~/.local/state/errant-map/lastfix.dat`.

In the simulator, `ERRANT_MAPS=<path>` adds an archive,
`ERRANT_GNSS_DEVICE=<tty>` reads a receiver (a USB GPS on a PC, or a
pty), and `ERRANT_SCREENSHOT_AFTER_MS=<ms>` takes a screenshot that long
after start and quits -- how the screenshots above were made.

## Setting up the board

Power off before fitting the Cap: M5Stack say it is not hot-swappable
on the CardputerZero.

The receiver is on the CM0's primary UART. It needs the UART on and the
serial console off it:

- `/boot/firmware/config.txt`: `enable_uart=1`
- `/boot/firmware/cmdline.txt`: remove `console=serial0,115200`
- or `sudo raspi-config` → Interface Options → Serial Port: login shell
  *no*, hardware *yes*

The map will not take a port the kernel console is on; the receiver page
says so. Check the port with `cat /dev/serial0`: NMEA lines, `$GNRMC,...`.
If they are garbled, `/dev/serial0` is the mini UART: add
`dtoverlay=disable-bt` (or `miniuart-bt`) to `config.txt`. The user
running the map needs to be in `dialout`.

## Building

As the template: see its README for the host packages. From this
directory:

```shell
cmake --preset linux-x86-64                 # or darwin-arm64, ...
cmake --build --preset linux-x86-64-dbg
ctest --test-dir build/linux-x86-64 -C Debug  # the map on the fixture, no display
./build/linux-x86-64/Debug/errant_map

cmake --workflow --preset cp0-cross-package   # dist/ErrantMap_0.1.0_rev1_arm64.deb
REMOTE_USER=<user> REMOTE_HOST=<device-ip> ./deploy.sh
```

The cross build downloads the template's BSP sysroot on first configure.
The map's sources come from `../m5tab5` (`ERRANT_TAB5_DIR`), so build it
inside this repository.

Before publishing to the store, `app-builder.json`'s `categories`,
`author` and `share_code`, and `APP_MAINTAINER` in
`cmake/cm0-package.cmake`, are still the template's placeholders.

## Licence

MIT. The template is M5Stack's, MIT (`LICENSE`); its fonts are under
their own licences (`assets/fonts/LICENSE.txt`). Map data on your card
is the map provider's (for Protomaps builds, OpenStreetMap's ODbL).
