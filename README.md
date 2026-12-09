# Errant Moving Map *for M5Tab5 and CardputerZero*

An offline moving map for the M5Stack Tab5 with the M135 GNSS module:
vector tiles from Protomaps PMTiles archives on the card, drawn on the
device, with your position on them. You know where you are; where you
are going is your own business.

![Synthetic test tiles, drawn by the map pipeline](docs/view.png)

*Not a photo and not a real place: the test fixture's made-up streets,
river and parks, drawn on a PC by the same code the firmware runs, in
the 1280 x 720 window the screen shows. The status bar and the position
marker are drawn on top of this on the device.*

A port of
[m5tab5_m135_gnss_protomaps_live_area_map](https://github.com/Sudrien/m5tab5_m135_gnss_protomaps_live_area_map),
kept unchanged in `original/` for reference, to plain ESP-IDF with no
Arduino core and no M5Unified, on
[feckless-libs-for-m5tab5](https://github.com/Sudrien/feckless-libs-for-m5tab5),
the libraries pulled out of
[Defeatist Music Player for M5Tab5](https://github.com/Sudrien/defeatist-music-player-for-m5tab5).
The map is an app in a box: an ELF built against the feckless ABI, run in
RISC-V user mode by a launcher --
[Avoidant](https://github.com/Sudrien/avoidant-launcher-for-m5tab5), or
the small one in this firmware's own `.bin`. The board's four libraries:

| Library | For |
|---|---|
| [feckless_drivers](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_drivers) | the I2C bus and IO expanders, the USB host |
| [feckless_graphics_handler](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_graphics_handler) | the panel, the framebuffer, text |
| [feckless_storage_handler](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_storage_handler) | the microSD card and USB drives |
| [feckless_network_handler](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_network_handler) | Wi-Fi, saved networks, USB Ethernet |

**Also on the M5Stack CardputerZero** with the Cap LoRa-1262: the same
map code in an app built on
[CardputerZero/template](https://github.com/CardputerZero/template),
drawn to `/dev/fb0`, which downloads its maps itself. See
[`cardputerzero/README.md`](cardputerzero/README.md).

## Status: milestone 2, and the start of 3

What works:

- Every `.pmtiles` file in the root of the card or a USB drive is opened,
  and each tile is drawn from whichever archive covers it.
- Where the card has nothing, tiles come over Wi-Fi or a USB Ethernet
  cable from a Protomaps build, and are kept on the card for next time.
- The position from the M135, followed as it moves, at zoom 14.
- A marker, blue with a good 3D fix and grey with a rough one, and a
  status line with position, satellites, HDOP, speed and UTC.
- Before the first fix, the map shows where the device last had a good
  fix (kept on the card in `.aimless.lastfix.dat`), with no
  marker; with no such file, the world stays up until the fix.
- Wi-Fi setup from a phone, and M5Launcher's saved networks imported.
- An overview a few zooms out fills in, softly, wherever a tile has not
  been drawn yet or has no data, so the screen is not blank while tiles
  arrive. It needs zoom 12 in an archive or from the network.
- Day and night: the palette follows the sun where you are, and the
  backlight dims at night, with a step between for half an hour either
  side of sunrise and sunset. It needs a fix, or the network's clock and
  an earlier fix.

- The original's button row and settings panel, and panning by touch.

- Saved points, and a bearing and distance back to one.

- Cards and USB drives in FAT32 or exFAT, and archives of any size.
- The whole world, tile z0/0/0, behind the boot screen, drawn by the
  map's own renderer. The build fetches it from the same tile server the
  map uses (it needs network once, at the first configure); without it
  the boot screen is black.

- The area cache: about 27 km square around you fetched onto the card
  ahead of time, before you leave coverage.

- Faster fixes after power-off: the receiver's own orbit predictions
  (AssistNow Autonomous -- no server, no network) are saved to the card
  every half hour with a good fix and pushed back at boot, for up to
  three days. The very first start, with nothing saved, is not helped.

- Labels: the names of towns, neighbourhoods and points of interest
  from the tiles, drawn over the map with a halo, the bigger places
  first and anything that would overlap left out.

- Where you are, in words, leading the status line: "Neighbourhood,
  Town, Region, Country", from the nearest named point of each, read
  from zoom 12 tiles for the first two and zoom 6 for the others. A
  name is kept between towns rather than flickering; the neighbourhood
  is dropped once you are a kilometre or so from it.

- Speed: above walking pace a short needle on the marker points along
  the course. The receiver solves once a second at vehicle speeds,
  every two seconds walking and every five standing still, which saves
  power without losing the fix. Parked and untouched for two minutes,
  the backlight steps down to 40 % of its level; a touch, picking the
  device up, or setting off brings it back. The Tab5's own accelerometer
  tells it was picked up, and vetoes a "move" nothing felt -- an indoor
  fix that wandered.

- Consistency checks on the fix: a jump faster than any vehicle, Doppler
  speed that disagrees with the movement, GNSS time minutes from the
  Tab5's clock (set from NTP, never from GNSS), satellite signals all
  the same strength, a pulse-per-second that is not, an impossible or
  frozen altitude. One is ordinary -- a tunnel exit is a jump -- and the
  status bar turns amber and names it; several at once turn it red.
  Nothing is refused: the map draws either way.

- Wi-Fi positioning, switched on in settings: with a good fix the
  device notes which access points it hears where, and with no sky -- a
  garage, a tunnel approach -- it places itself from the ones it hears,
  amber and labelled "WIFI ESTIMATE" with a rough spread in metres. Not a
  fix, and nothing that needs one takes it. It learns only the routes
  you take, at walking pace or slower, and needs the Wi-Fi radio up -- a
  saved network. It also lets the consistency checks compare a fix with
  where the access points say you are.

- The battery at the right end of the status line, in Defeatist's
  words: `BATT 57%` on the pack (red at 20% and under), `CHRG 57%`
  while charging and `CHARGED` when full (green), `NO BATT` running
  from USB-C with no pack, `BATT` before the gauge has a reading.

- A flat battery: on the pack, under 6.3 V for 30 seconds without a
  break, the map says "Battery flat", keeps the last position on the
  card, and asks the launcher to power the Tab5 off.

- The way back to the launcher, from the settings panel, where there is
  one to go back to.

- The screen in seven languages, Defeatist's: English, 简体中文, 日本語,
  Español, Português, Français and Italiano, chosen at the top of the
  settings panel and kept across restarts. The map's own words are
  built into the `.bin` in every one of them; a place name in a script
  the firmware does not carry -- Cyrillic, Greek, Hangul, Arabic, most
  of CJK -- needs the fonts on the card, and the map offers to download
  them (about 1 MB, from the feckless-libs release the build was made
  against, into `.feckless/fonts/`, which Defeatist shares) the first
  time it meets one. The download goes over the launcher's network: from
  the `.bin` that is a USB Ethernet cable for now, since the map's own
  Wi-Fi is not yet the box's.

Not yet: zoom levels other than 14. The compass is not coming: the
M135's magnetometer never gave a trustworthy heading where it is
mounted. See `ARCHITECTURE.md`.

What this keeps on the card is hidden, as Defeatist's is: dotted names
with the FAT hidden attribute set, so they are not the first thing you
see in the card's root on a computer -- `.aimless.waypoints.dat`,
`.aimless.lastfix.dat`, `.aimless.aopdb.dat`, `.aimless.wifiloc.csv`,
and the tile cache in `.aimless.tiles/`. None
ends in `.bin`, which M5Launcher would list as firmware to install. The
original's `waypoints.bin`, `lastfix.bin`, `aopdb.bin`, `wifiloc.csv` and `t/` are renamed to these
the first time they are read, so their contents carry over.
`.aimless.wifiloc.csv` lists the routers heard and where: like
the rest, a record of where the device has been. Each is keyed by
bytes 2-5 of its BSSID, so a router's guest and second-band networks
are one entry; the original's file is read and its rows merged, but
once written back the original firmware will not read it.

## On the screen

Along the bottom, five buttons, as the original had them:

- **centred / recentre** -- lit while you have panned the map away from
  where you are; press it to follow your position again.
- **points (N) / to NAME** -- saved points. "save here" drops one at
  your position; tap a point to be guided to it, and again (or "stop
  guiding") to stop; "del" removes one. Up to 32, kept on the card in
  `.aimless.waypoints.dat`, the original's format, so points saved under it are
  here too.
  While guiding, the point's name, distance and direction lead the
  status line, and an arrow from your position points at it -- a
  straight line, not a route: the map data has no road network to
  route on.
- **cache N km / confirm? / cache N% / offline / wifi set** -- the area
  cache. Tap, then tap again within five seconds, to fetch the tiles of
  a square N km across around the map into the card's tile cache, so it
  draws there with no network. It shows its progress while it runs, and
  "offline" when the cards' own archives already cover the square. With
  no network it reads "wifi set", and a tap opens Wi-Fi setup.
- **settings** -- the language, the palette (auto, day, night), the brightness (auto,
  low, medium, high), labels (on, off), Wi-Fi positioning (off, on), the
  Wi-Fi network, and licences: every library and data set in the
  firmware, its version and its licence, with the date of the world
  map's extract. Tap a row to change it, and
  anywhere outside the panel to close it. The overrides last until the
  next restart; the language is kept. The language row is never
  translated: its chip names the language in itself, and the line under
  it the next one a tap moves to. Under a launcher, **to launcher** at the right of the
  panel's footer ends the map and goes back to its menu.
- **screen off** -- the backlight goes off; GNSS and tile downloads carry
  on. Touch the middle of the screen to wake it.

Tap the map's edges and corners to pan a third of a screen that way. The
middle is left alone: that is where your position is drawn.



## Networks

Saved Wi-Fi networks are kept in one store shared by every feckless
firmware on the board --
[Defeatist Music Player](https://github.com/Sudrien/defeatist-music-player-for-m5tab5),
Avoidant and the rest: join a network in any of them and this program
joins it too, and the other way round. Defeatist's older list is moved
into the shared store the first time. The launcher brings the network up
before the map starts; the map decides whether the radio is wanted.

A USB Ethernet adapter works without anything saved: ASIX, or a Realtek
RTL8152/8153, which is switched to its CDC-ECM configuration. Through a
USB hub as well.

To add a network here, choose "wifi network" in settings, touch the
screen while it says so at startup, or start with nothing saved. The map comes up as usual, with a box along
the bottom naming a network, `Errant-` and four letters: join it on a
phone, and the setup page opens (or open `http://192.168.4.1/`). Choose
a network and type its password; it is tried before it is saved. The
box counts down five minutes, and a tap on it closes setup early.

Started from [M5Launcher](https://github.com/bmorcelli/Launcher) with
nothing saved, the map first copies Launcher's own saved networks, so a
password typed into Launcher is not asked for again. Open networks are
not supported.

Tiles come from Protomaps' daily builds by default. They ask that their
bucket not be hotlinked; for regular use, copy a build to storage of your
own and set "Where remote tiles come from" and "Pinned build" under
"Errant Moving Map" in `idf.py menuconfig`.

## Maps

Protomaps basemap extracts, MVT tiles, gzip-compressed: what
`pmtiles extract` produces from a Protomaps daily build. Zoom 14 must be
in them; zoom 12 as well gives the soft overview while tiles arrive and
the town in the status line, and zoom 6 the region and country. What
the card lacks comes over the network, when there is one, and is kept.

**Grid pieces** (0075, 0076). Every route makes maps the same way: one
file per zoom-8 tile the area touches (about 110 km across at 45°),
holding zoom 12 and zoom 14 -- the overview and the map, all that is
drawn -- for the whole tile, in a folder per column, and one small file
of zoom 6 for region and country names:

    8/41/8-41-89_12-14_20261203.pmtiles    z-x-y, the zooms inside, the data's date
    us-mi_6_20261203.pmtiles               at the top

A piece is the same file whichever area brought it, so Michigan's and
Ohio's downloads share their border pieces rather than cutting each
other down; of two dates of one piece the map uses the newer. The
folders are for FAT32, which takes some 16,000 names this long in one
folder; the world is 65,536 pieces. The Tab5 lists `8/` on the card and
USB drive by name -- no limit of 16, no header read -- opens the few on
screen and asks them first. A piece lying in the card's top folder, as
a browser's downloads come, is found too. Michigan is some 56 pieces.

There are three ways to get maps: the **whole world** in one file, a
**named country or state** (its pieces), or **around a place** -- the 2 x 2 pieces whose middle is
nearest it, so the map just downloaded never has its edge or corner on
screen.

**The easy way:** the maps page,
[sudrien.github.io/errant-moving-map](https://sudrien.github.io/errant-moving-map/)
(`web/index.html`). Pick a country or state, or a place ("Where I am"
asks the browser), and it cuts the pieces out
of a Protomaps build in the browser -- in Chrome or Edge, desktop or
Android, straight into the card's folders, pieces already there kept; in
Firefox and Safari as downloads, one file at a time, for the card's top
folder. The source must allow requests from the page (CORS); the default
is the Source Cooperative mirror of the newest build.

Files from before -- `us-or_z6-14_20261203_00.pmtiles` and the like,
any `.pmtiles` with a date or without -- still work beside the pieces,
up to 16, newest first by the date in the name, asked where no piece
has the tile.

**Over the USB-C cable**, with the map running: its own `.bin` (not
the ELF in Avoidant) answers on the USB-C port with feckless-libs'
console, so the maps page itself ("Send to the Tab5", in browsers with
Web Serial: Chrome, Edge, Firefox 151+), Avoidant's web flasher (step 3,
"Files from this computer", folder `/`), `sz --ymodem` after typing
`rb -g /sd`, Tera Term or ExtraPuTTY can put a `.pmtiles` straight on
the card. The map keeps
drawing; the new file is opened at the next start (type `reboot`, or
power it off and on). Check a file with `sha256 /sd/<name>`. It is a
USB full-speed serial link, so a few hundred MB is minutes and a 3 GB
band an hour or more: for big files a card reader is quicker. Run from
Avoidant instead, the map's ELF has no console of its own; Avoidant's
takes the files.

**The whole world**: download a Protomaps planet build yourself --
[maps.protomaps.com/builds](https://maps.protomaps.com/builds/), or the
[Source Cooperative mirror](https://data.source.coop/protomaps/openstreetmap/v4.pmtiles)
-- and copy it to the top of an **exFAT** card as it is: about 126 GB, so
a card of 129 GB or more, since the filesystem needs room of its own.
It opens as any `.pmtiles` does; pieces and region files on the same
card are asked first where they have the tile, so newer ones win.

The card can be **FAT32 or exFAT**: no piece comes near FAT32's 4 GB;
only the world file needs exFAT.
`m5tab5/tools/plan_extracts.py` makes the same pieces on a PC, writing
them itself (no `pmtiles` needed), for a country, a state, a GeoJSON
outline or the whole world:

    m5tab5/tools/plan_extracts.py --region US-OR                 # what it would make
    m5tab5/tools/plan_extracts.py --region US-OR --run --out /media/card
    m5tab5/tools/plan_extracts.py --around 45.52,-122.68 --run    # the 4 nearest
    m5tab5/tools/plan_extracts.py --run --out /media/card            # the world
    m5tab5/tools/plan_extracts.py --list Canada

`--mainland` leaves out overseas parts. It reads the build's index once,
then only the leaves and tiles it needs; the world goes a column of
pieces at a time. A file already there whole is kept, so running it
again carries on. Its default source is the Source Cooperative mirror;
`--src` takes another URL or a local `.pmtiles`.

exFAT comes from feckless-libs' `fatfs` component, which patches the
installed ESP-IDF's FatFs at configure time. exFAT was a Microsoft patent family; Microsoft published the
specification in 2019 and committed it to the Open Invention Network's
patent non-aggression pool. If that matters to you and you would rather
not build it in, set `CONFIG_FECKLESS_FATFS_EXFAT=n` in
`m5tab5/sdkconfig.defaults` and `rm sdkconfig`.

## Building

ESP-IDF 6.1 or later, in `m5tab5/`:

```
cd m5tab5
idf.py set-target esp32p4
idf.py build flash monitor
```

One build makes two things:

    build/errant_map.app.elf                  the map, for a launcher's box
    build/errant_moving_map_for_m5tab5.bin    a launcher that runs it in one

Copy the `.elf` to the card and open it from Avoidant, or flash the
`.bin` to run the map on its own. Releases carry both.

feckless-libs is followed at its `main` branch, and `dependencies.lock`
holds the commit a build used. After a change to `sdkconfig.defaults`,
`rm sdkconfig` before building.

Rev 2 Tabs (ST7121 panel) only; see feckless-graphics-handler.

## Tests

```
make -C m5tab5/test
```

The map pipeline on a synthetic archive, the grid that follows the
position, the tile cache and the order tiles are looked for in, and the
NMEA parser, the extract tools, and the maps page's extract. A C
compiler, python3 and Node 18 or newer are needed;
`m5tab5/test/make_fixture.py` regenerates the archive.

To try the maps page locally, make its outlines and serve `web/` over
HTTP (the page cannot fetch them from a file:// URL):

    python3 m5tab5/tools/web_regions.py web/regions
    python3 -m http.server -d web

## Licence

MIT. See `LICENSE`. The firmware embeds Bosch Sensortec's BMI270
configuration image, fetched at build time, under BSD-3-Clause: see
`LICENSE-BMI270`. It also embeds the world map shown at boot, one tile
of a Protomaps build fetched at build time: © OpenStreetMap
contributors, under the ODbL. Settings → licences names the build it
was extracted from. The `.bin` embeds the glyphs of its own words, cut
from Fusion Pixel (Ark Pixel, Cubic 11 and Galmuri), under the SIL Open
Font License 1.1; feckless-libs' `fonts/psf/` has the licences, and the
download puts them beside the fonts on the card. Map data on your card is the map provider's, under
its own licence (for Protomaps builds, OpenStreetMap's ODbL).
