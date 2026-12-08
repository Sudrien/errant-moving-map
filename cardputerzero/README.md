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
  first by the date in its name, as on the Tab5.
- Maps downloaded on the device itself (key M): a country or state, or a
  square around you, cut from a Protomaps build the way the maps page
  cuts them, and on the map as soon as they land. No browser needed.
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

Not yet: tiles fetched while you move (the Tab5's network tiles),
waypoints, Wi-Fi positioning, zoom levels other than 14. AssistNow is u-blox's and does not apply to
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
| M | Get maps (also from the receiver page) |
| HELP | The keys, on screen |
| PrtSc | Screenshot to `~/Pictures/Screenshots` |

## Getting maps

Press **M**. The page offers a square around where you are (the fix, or
the middle of the map) -- left and right choose 10, 25, 50 or 100 km --
and, as you type, the countries and states that match: the maps page's
own list, from Natural Earth. `georgia, us` narrows to a country; codes
work too (`US-OR`). Up and down choose, Enter reads the build's
directories and says how big the file will be, Enter again downloads it
into `~/maps`. ESC cancels at any point, and a cancelled or failed
download leaves nothing behind; a file already there whole is kept, not
fetched again.

What it does is web/index.html's extract, ported line for line
(`src/map/pmtiles_extract.cpp`, checked against the page's own tests and
against the page's JavaScript itself): zoom 6-14, the area's tiles and a
ring round them, from the
[Source Cooperative mirror](https://data.source.coop/protomaps/openstreetmap/v4.pmtiles)
of the newest Protomaps build. One file, named as the page names them
(`us-or_z6-14_20261203.pmtiles`). The region list is the maps page's
`regions/`, fetched once and kept in `~/.cache/errant-map/regions` so it
can be searched offline afterwards.

It needs a network: Wi-Fi or Ethernet, as Raspberry Pi OS has it set up
(`nmtui`). A state at z6-14 is hundreds of MB to a few GB and an hour or
more on Wi-Fi; a 25 km square is tens of MB. The page holds up to four
million tiles -- a large state -- and says so past that; a whole
country is still `m5tab5/tools/plan_extracts.py` on a PC.

The same from a shell, on the device over ssh or on a PC:

```shell
errant_map_fetch --list oregon
errant_map_fetch --region us-or            # the first match
errant_map_fetch --around 45.52,-122.68,25 # lat,lon,km
```

`--out`, `--source`, `--regions` and `--mainland` (a country's main part
and what is near it) as the page has them; `errant_map_fetch` with no
arguments lists them.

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

[download]
dir=~/maps                  # where M puts maps; keep it among maps=
source=                     # empty: the Source Cooperative mirror
regions=                    # empty: the published maps page's regions/
```

The last fix is kept in `~/.local/state/errant-map/lastfix.dat`.

In the simulator, `ERRANT_MAPS=<path>` adds an archive,
`ERRANT_GNSS_DEVICE=<tty>` reads a receiver (a USB GPS on a PC, or a
pty), `ERRANT_START_PAGE=info|download` starts on that page,
`ERRANT_KEYS` types keys (`\n` Enter, `\e` ESC, `\d` down, `\w` a
pause, ...), and `ERRANT_SCREENSHOT_AFTER_MS=<ms>` takes a screenshot that
long after start and quits -- how the screenshots above were made. The
simulator draws text with LVGL's built-in ASCII font; the device uses
the system's Noto Sans CJK, so place names in any script show there.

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
ctest --test-dir build/linux-x86-64 -C Debug  # the map and the extract on the fixture
./build/linux-x86-64/Debug/errant_map

cmake --workflow --preset cp0-cross-package   # dist/ErrantMap_0.2.0_rev1_arm64.deb
REMOTE_USER=<user> REMOTE_HOST=<device-ip> ./deploy.sh
```

The cross build downloads the template's BSP sysroot on first configure.

Or let GitHub build it: `.github/workflows/cardputerzero.yml` tests and
packages every push and pull request that touches this app (the `.deb`
is the run's artifact, under Actions), and a `v*` tag adds it to that
tag's release beside the Tab5 firmware. Actions → *Build the
CardputerZero package* → *Run workflow* builds any ref, and adds to a
tag's release if asked. Each package is attested:
`gh attestation verify <file> --repo Sudrien/errant-moving-map-for-m5tab5`.
The package's version is `project()`'s in `CMakeLists.txt`, not the tag:
raise it with each release.
The map's sources come from `../m5tab5` (`ERRANT_TAB5_DIR`), so build it
inside this repository.

Before publishing to the store, `app-builder.json`'s `categories`,
`author` and `share_code`, and `APP_MAINTAINER` in
`cmake/cm0-package.cmake`, are still the template's placeholders.

## Licence

MIT. The template is M5Stack's, MIT (`LICENSE`); its fonts are under
their own licences (`assets/fonts/LICENSE.txt`). Map data on your card
is the map provider's (for Protomaps builds, OpenStreetMap's ODbL).
