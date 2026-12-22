<p align="center">
  <img src="./screenshot/errant-map-light.png" alt="Errant Map in the desktop simulator, on the synthetic test archive" width="320" />
  <img src="./screenshot/errant-map-dark.png" alt="The same at night" width="320" />
</p>

# Errant Moving Map *for CardputerZero*

The offline moving map on the M5Stack CardputerZero with the Cap
LoRa-1262: vector tiles from Protomaps PMTiles archives in `~/maps`,
drawn on the device, with your position from the Cap's GNSS receiver.

*The screenshots are the desktop simulator on `m5tab5/test/fixture.pmtiles`
-- made-up streets, not a real place -- with a fix fed through a pty.
Every page and state is under [Screenshots](#screenshots).*

It is built on [CardputerZero/template](https://github.com/CardputerZero/template):
LVGL 9.5, drawn by LVGL's fbdev driver straight into `/dev/fb0` on the
device, the same app in an SDL simulator on a PC, the template's MVVM
layout, title bar, nav bar, help popup and Debian/APPLaunch packaging.
The map itself is the Tab5 firmware's own code from `../m5tab5`, built
unchanged: mapcore, and main/'s maptile, maplabel, mapset, mapview,
lastfix, sun and the NMEA parser.

## What it does

- Every `.pmtiles` in `~/maps` (or wherever `maps=` says) opened, newest
  first by the date in its name, as on the Tab5; grid pieces in
  `~/maps/8/<x>/` found by name (below).
- Maps downloaded on the device itself (6 on the map): a country or state, or the
  four map pieces round you, cut from a Protomaps build the way the maps page
  cuts them, and on the map as soon as they land. No browser needed.
- The position from the Cap LoRa-1262's ATGM336H (AT6668), NMEA at
  115200 on `/dev/ttyS0`, the Cap powered through the board's external
  5 V as M5Stack's GPS app does it. A marker, blue with a good 3D fix and grey
  with a rough one, a course needle above 3 km/h, and a status line:
  position, satellites, HDOP, speed, UTC.
- The soft overview while tiles are drawn, place and POI labels.
- Day and night together: the UI theme and the map's palette, set on
  the settings page -- auto (at sunrise and sunset, from the fix), day
  or night.
- A settings page (8 on the map): theme, full screen, labels and how
  long the Cap stays on after the map (`gnss_linger`). All but full
  screen are written to `~/.config/errant-map/errant-map.conf` as they
  change, so they hold across restarts.
- Licences, the settings page's last row: the map data's credit
  (© OpenStreetMap contributors, ODbL), and every library, font and
  data set the app is built from or draws with, each with its version
  and licence. The full texts are installed in the package's doc
  directory, which the page names. The GPS page carries the
  OpenStreetMap credit too, one key from the map.
- The last good fix kept (the Tab5's `lastfix` format) and shown before
  the next one, with no marker.
- Panning, full screen, and a GPS page: fix, HDOP, altitude,
  satellites and signal per constellation (up and down scroll it).
- Saved points, as on the Tab5: a point dropped where the fix is, a
  list of them with how far and which way each is, and one to be
  guided to -- a pin on the map, an arrow from the marker towards it
  wherever it is, and "car: 1.4 km NE" in the status line. A point
  is named from the time it was saved; 6 renames it, up to 23
  characters. Not
  turn-by-turn, for the Tab5's reason: the maps hold drawing, not a
  road network. The file is the Tab5's own (below).
- The Tab5's seven languages -- English, 简体中文, 日本語, Español,
  Português, Français, Italiano -- chosen by `LANG` as the app was
  started (`ja_JP.UTF-8`, `pt_BR`, ...; `C` or anything else is English),
  with the Tab5's own words where the two say the same thing.

Not yet: tiles fetched while you move (the Tab5's network tiles),
Wi-Fi positioning, zoom levels other than 14. AssistNow is u-blox's and does not apply to
this receiver. The LoRa radio on the Cap is not used.

## Keys

Along the bottom, each key's word sits over it, in the screen's
language. On the map, 4 to 8: *centre* while panned, *full* while the
map follows you -- full screen and a pan are one or the other: going
full screen recentres, and panning leaves it -- then *points, maps,
GPS, settings*. Every other page is one key from the map, and ESC goes
back from each; it has no number or word of its own. The number keys
are never up and down: where red carets show after the title, F X Z C are
up, down, left and right without Fn (Fn's arrows work too) -- all four
on the map, up and down on the GPS, points, settings and licences
pages. Where letters are typed -- the download page's search, a point's
new name -- they are letters, and no carets show (Fn + arrows choose
there).

| Key | Map page |
| --- | --- |
| Hold ESC 3 s | Exit, from any page, typing or help included. Half a second in, a card says so; let go before the 3 s, nothing happens. A tap on the map shows the card |
| 4, Enter | Panned: follow the position again. Following: full screen on and off (title and nav bars hidden; keys still work) |
| 5 | Saved points |
| 6 | Get maps |
| 7 | GPS page |
| 8 | Settings |
| F X Z C, Fn + arrows | Pan a third of the map (and leave full screen) |
| L | Labels on and off |

| Key | GPS page | Download page | Points page | Settings page |
| --- | --- | --- | --- | --- |
| ESC | Back to the map | Clear, cancel, back | Back to the map | Back to the map; from licences, to settings |
| Up / down | Scroll (F X) | Choose (Fn + arrows only) | Choose (F X) | Choose (F X) |
| 6 | | | Rename the chosen point: type, Enter keeps it, ESC cancels (every key a letter meanwhile) | |
| 7 | | | Save a point where the fix is | |
| 8 | | Plan, then download | Guide to the chosen point; on the target, stop | Change the chosen setting; on licences, open them |
| Backspace | | Delete a letter | Twice: remove the chosen point | |
| HELP | The keys, on screen |
| PrtSc | Screenshot to `~/Pictures/Screenshots` |
| Fn + U, Fn + I | Screen dimmer, brighter, on every page: 10 to 100 % in tens, as the launcher's; held, it goes on. The launcher's own setting is not changed, and comes back at the next start of the device |

## Getting maps

Press **6** on the map. The page offers
**around here** -- the four pieces nearest where you are (the fix, or
the middle of the map), the 2 x 2 block whose middle is closest, so you
are never at an edge or corner of it -- and, as you type, the countries and states that match: the maps page's
own list, from Natural Earth. `georgia, us` narrows to a country; codes
work too (`US-OR`). 5 and 6 choose, 8 reads the build's
directories and says how big the download will be, 8 again downloads
it into `~/maps`. ESC or 4 cancels at any point; pieces already finished
are kept, the one in progress is not, and a piece already there whole is
not fetched again -- so the same download again carries on where it
stopped.

Maps come as **grid pieces**, one per zoom-8 tile (about 110 km across
in Michigan, 156 km at the equator), holding zoom 12 and zoom 14 -- all
the map reads -- for the whole tile, whatever area asked for it:

    ~/maps/8/41/8-41-89_12-14_20261203.pmtiles

the zoom-8 tile's z-x-y, the zooms inside, the date of the map data.
Each piece is in its column's folder, `8/<x>/`, because FAT32 holds
some 16,000 names this long in one folder and the world is 65,536
pieces. A newer date of the same piece wins. Region and country names
(zoom 6) come in one small file named for the area,
`us-mi_6_20261203.pmtiles`. Around here is four pieces, some 220 km
square; Michigan is about 56.

What it does is web/index.html's extract, ported line for line
(`src/map/pmtiles_extract.cpp`, checked against the page's own tests and
against the page's JavaScript itself), from the
[Source Cooperative mirror](https://data.source.coop/protomaps/openstreetmap/v4.pmtiles)
of the newest Protomaps build. The region list is the maps page's
`regions/`, fetched once and kept in `~/.cache/errant-map/regions` so it
can be searched offline afterwards.

It needs a network: Wi-Fi or Ethernet, as Raspberry Pi OS has it set up
(`nmtui`). A state at z6-14 is hundreds of MB to a few GB and an hour or
more on Wi-Fi; around here is tens to a few hundred MB, more in a city. The page holds up to four
million tiles -- a large state -- and says so past that; a whole
country is still `m5tab5/tools/plan_extracts.py` on a PC.

The same from a shell, on the device over ssh or on a PC:

```shell
errant_map_fetch --list oregon
errant_map_fetch --region us-or            # the first match
errant_map_fetch --around 45.52,-122.68    # the four pieces nearest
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
gnss_device=/dev/ttyS0      # empty: no receiver (the simulator's default)
gnss_power=/sys/class/leds/ext_5v_out/brightness   # the Cap's 5 V; empty: leave it
gnss_baud=115200
gnss_linger=300             # seconds the Cap stays on after the map; 0: off at once
auto_night=yes
labels=yes

[download]
dir=~/maps                  # where downloads go; keep it among maps=
source=                     # empty: the Source Cooperative mirror
regions=                    # empty: the published maps page's regions/
```

The last fix is kept in `~/.local/state/errant-map/lastfix.dat`, and
the saved points in `waypoints.dat` beside it. That is the Tab5's
`.aimless.waypoints.dat` byte for byte (m5tab5/main/waypoints.h), so
the same 32 points can be copied from a Tab5's card to here and back.
Which point is being guided to is not kept, as on the Tab5.

In the simulator, `ERRANT_MAPS=<path>` adds an archive,
`ERRANT_GNSS_DEVICE=<tty>` reads a receiver (a USB GPS on a PC, or a
pty) and `ERRANT_GNSS_POWER=<file>` stands in for the Cap's power
switch (`ERRANT_GNSS_LINGER=<s>` sets the linger), `ERRANT_BACKLIGHT=<dir>`, with `brightness` and `max_brightness` in it, for the backlight's, `ERRANT_START_PAGE=info|download|points|settings|licences` starts on that page, `ERRANT_CONFIG=<file>` reads and writes that config instead of the repository's,
`ERRANT_KEYS` types keys (`\n` Enter, `\e` ESC, `\d` down, `\h` help,
`\+` and `\-` the brightness keys,
`\w` a pause, ...), and `ERRANT_SCREENSHOT_AFTER_MS=<ms>` takes a
screenshot that long after start and quits -- how the screenshots above
were made. `LANG=ja_JP.UTF-8 ./errant_map` shows a language. The
simulator draws text in the device's font, Noto Sans CJK, where the
desktop has it (`sudo apt install fonts-noto-cjk`); without it, LVGL's
built-in ASCII font, and Chinese and Japanese show as boxes. The package
depends on it, and on `applaunch`, the launcher, whose AlibabaPuHuiTi is
used where Noto is not found.

### Translations

The words are marked in the source as the Tab5's are (`_("...")`,
`_p("...", n)`, `N_("...")`; see `src/i18n/tr.h`), kept in
`i18n/<language>.yml`, and compiled into `src/i18n/i18n_tab.c` by the
Tab5's own tool. From the top of the repository:

```shell
T="--src cardputerzero/src --yml cardputerzero/i18n --out cardputerzero/src/i18n/i18n_tab.c"
python3 m5tab5/tools/i18n.py $T extract   # new strings into the YAML, as ~
python3 m5tab5/tools/i18n.py $T compile   # the YAML into the table
```

A `~` shows as English. `compile` refuses a translation whose `%d`,
`%s` ... differ from the English, and `ctest` fails while the YAML or
the table is behind the source. The bottom row has about 58 px a word;
check a new word there in every language.

## Setting up the board

Power off before fitting the Cap: M5Stack say it is not hot-swappable
on the CardputerZero.

The map finds the receiver as M5Stack's own GPS app does
([CardputerZero/Cap-LoRa-1262-GPS](https://github.com/CardputerZero/Cap-LoRa-1262-GPS)):

1. **Power.** The Cap runs from the board's external 5 V output, which is
   off until something switches it on: the LED-class device
   `/sys/class/leds/ext_5v_out`. The map sets it to 1 while it runs and
   puts it back after; one already on is left on. M5Stack's app runs as
   root through sudo for this; the package instead installs
   `/usr/lib/tmpfiles.d/errant-map.conf`, which lets the `gpio` group
   write that one file (systemd-tmpfiles applies it at boot, and on
   install), so the map runs as you.
2. **The port**, `/dev/ttyS0` at 115200 8N1, read-only and locked, so
   two programs never split its bytes. Not if the kernel console is on
   it: turn serial login off with `sudo raspi-config` → Interface
   Options → Serial Port: login shell *no*, hardware *yes*.
3. **What arrives** says what is wrong, on the status line and the
   GPS page (8), which also counts bytes and sentences:
   *NO GNSS: CAP NOT POWERED* (the switch would not take it; the receiver
   page says why), *NO GNSS DATA: IS THE CAP ON?* (nothing in 3 s),
   *GNSS: NO VALID NMEA YET* (bytes, but no sentence: a wrong speed or
   port), *GNSS DATA STALE*, then *WAITING FOR FIX* and the position. A
   cold fix takes about 30 s under open sky. A receiver that could not
   be opened is tried again every 10 s.

You need to be in `gpio` and `dialout`; Raspberry Pi OS's first user is.
After installing, the rule is applied at once; if the map still says
*CAP NOT POWERED*, log out and in (or reboot) once. To check by hand:

```shell
echo 1 | sudo tee /sys/class/leds/ext_5v_out/brightness
cat /dev/ttyS0        # NMEA lines: $GNRMC,...
```

`gnss_device=` and `gnss_power=` in the configuration change either;
an empty `gnss_power=` leaves the 5 V alone.

**Quick restarts.** The receiver keeps what it knows of the satellites
only while it is powered, so by default the Cap stays on for five
minutes after the map ends (`gnss_linger=300`): a map started again
within them fixes in a second or two instead of searching for half a
minute. A small process forked as the map ends waits, then switches the
5 V off; the next map cancels it (its pid is in
`~/.local/state/errant-map/gnss-linger.pid`) and the GPS page says
the power is *still on*. Stopping that process any other way -- a
systemd stop, a logout -- switches the Cap off at once. `gnss_linger=0`
switches it off as the map ends, as before. A 5 V output that was
already on when the map started is left on, linger or not.

## Screenshots

Every page and state, from `tools/screenshots.sh`, which runs the
simulator once per picture: a scratch home, the fixture as the map and
as the download source (served on 127.0.0.1 by `tools/range_server.py`),
a fix from `tools/sim_nmea.py`, and keys typed by `ERRANT_KEYS`. Run it
after a desktop build to make them again.

| | |
| --- | --- |
| <img src="./screenshot/errant-map-light.png" alt="The map, following the fix" width="320" /><br>The map, following the fix | <img src="./screenshot/errant-map-dark.png" alt="At night" width="320" /><br>At night |
| <img src="./screenshot/errant-map-panned.png" alt="Panned: 4 is centre" width="320" /><br>Panned: 4 is centre | <img src="./screenshot/errant-map-fullscreen.png" alt="Full screen (4)" width="320" /><br>Full screen (4) |
| <img src="./screenshot/errant-map-guiding.png" alt="Guiding to a saved point" width="320" /><br>Guiding to a saved point | <img src="./screenshot/errant-map-nogps.png" alt="No receiver" width="320" /><br>No receiver |
| <img src="./screenshot/errant-map-points.png" alt="Saved points" width="320" /><br>Saved points | <img src="./screenshot/errant-map-points-none.png" alt="No saved points yet" width="320" /><br>No saved points yet |
| <img src="./screenshot/errant-map-points-rename.png" alt="Renaming a point (6)" width="320" /><br>Renaming a point (6) | <img src="./screenshot/errant-map-points-renamed.png" alt="Renamed" width="320" /><br>Renamed |
| <img src="./screenshot/errant-map-gps.png" alt="The GPS page" width="320" /><br>The GPS page | <img src="./screenshot/errant-map-download.png" alt="Getting maps" width="320" /><br>Getting maps |
| <img src="./screenshot/errant-map-download-search.png" alt="Searching for a region" width="320" /><br>Searching for a region | <img src="./screenshot/errant-map-download-ready.png" alt="Planned: what it will fetch" width="320" /><br>Planned: what it will fetch |
| <img src="./screenshot/errant-map-download-done.png" alt="Downloaded" width="320" /><br>Downloaded | <img src="./screenshot/errant-map-settings.png" alt="Settings" width="320" /><br>Settings |
| <img src="./screenshot/errant-map-settings-dark.png" alt="Settings at night" width="320" /><br>Settings at night | <img src="./screenshot/errant-map-licences.png" alt="Licences" width="320" /><br>Licences |
| <img src="./screenshot/errant-map-help-map.png" alt="Help on the map" width="320" /><br>Help on the map | <img src="./screenshot/errant-map-help-points.png" alt="Help on the points page" width="320" /><br>Help on the points page |
| <img src="./screenshot/errant-map-help-gps.png" alt="Help on the GPS page" width="320" /><br>Help on the GPS page | <img src="./screenshot/errant-map-help-download.png" alt="Help on the download page" width="320" /><br>Help on the download page |
| <img src="./screenshot/errant-map-help-settings.png" alt="Help on the settings page" width="320" /><br>Help on the settings page | <img src="./screenshot/errant-map-ja.png" alt="Japanese" width="320" /><br>Japanese |
| <img src="./screenshot/errant-map-settings-fr.png" alt="Settings in French" width="320" /><br>Settings in French |  |

## Building

As the template: see its README for the host packages. From this
directory:

```shell
cmake --preset linux-x86-64                 # or darwin-arm64, ...
cmake --build --preset linux-x86-64-dbg
ctest --test-dir build/linux-x86-64 -C Debug  # the map and the extract on the fixture
./build/linux-x86-64/Debug/errant_map

cmake --workflow --preset cp0-cross-package   # dist/errant-map_0.2.1_arm64.deb
REMOTE_USER=<user> REMOTE_HOST=<device-ip> ./deploy.sh
```

The cross build downloads the template's BSP sysroot on first configure.

Or let GitHub build it: `.github/workflows/cardputerzero.yml` runs on a
`v*` tag only -- not on commits to main or pull requests -- testing and
packaging the app and adding the `.deb` to that tag's release beside
the Tab5 firmware (and as the run's artifact, under Actions). Actions → *Build the
CardputerZero package* → *Run workflow* builds any ref, and adds to a
tag's release if asked. Each package is attested:
`gh attestation verify <file> --repo Sudrien/errant-moving-map`.
The package's version is the tag's: `v0.2.1` builds
`errant-map_0.2.1_arm64.deb`, and a suffix is a prerelease, on
GitHub and to apt (`v0.3.0-pre1` builds `errant-map_0.3.0_pre1_arm64.deb`,
version `0.3.0~pre1`, which `0.3.0` replaces). The workflow stamps it into its own checkout's
`project()` and `app-builder.json`, and once the package is released it
commits a plain `vX.Y.Z` to main's two files too (as
github-actions[bot]), so `czdev publish` and local builds see the
released version. Pull after tagging. A `-suffix` tag, or a tag not on
main, leaves main alone.
The map's sources come from `../m5tab5` (`ERRANT_TAB5_DIR`), so build it
inside this repository.

Before publishing to the store, `app-builder.json`'s `categories`,
`author` and `share_code`, and `APP_MAINTAINER` in
`cmake/cm0-package.cmake`, are still the template's placeholders.

## Licence

MIT. The template is M5Stack's, MIT (`LICENSE`); its fonts are under
their own licences (`assets/fonts/LICENSE.txt`). The title line's art --
the clock's and battery's tabs, the Ethernet mark -- is the CardputerZero
Store's, M5Stack's, MIT (`src/view/widgets/store_assets/`). Map data on your card
is the map provider's (for Protomaps builds, OpenStreetMap's ODbL).
