# Architecture

What the code is and why it is that way -- Errant Moving Map, Aimless
Moving Map until 0042, whose name the entries before it keep. `CLAUDE.md` has the rules for
changing it; `original/` is the program being ported, and its own long
comments are still the best account of why the map code does what it
does.

## The program

```
  gnss task (core 0, prio 5)       app_main loop
  UART1 -> nmea.h -> fix  ------>  follow the fix (mapview_centre)
  PPS on GPIO51                    compose the window, marker, status
                                   blit (gfx, landscape)
                                        |  s_lock around the view
  render task (core 1, prio 4)          |
  netremote_update: online? build?      |
  take the nearest job  <---------------+
  tilesrc: cache -> card -> network
    maptile -> mapcore
  commit
```

- **mapcore** (`components/mapcore/`): the original's portable C, byte
  for byte -- PMTiles, gzip, MVT, the rasteriser, the style, the grid.
- **maptile** (`main/maptile.c`): one archive opened, one tile drawn.
  The middle of the original's netsource.cpp and render_tile().
- **mapset** (`main/mapset.c`): all the archives, and which one covers a
  tile. The original's "local archives".
- **mapview** (`main/mapview.c`): the 2 x 2 grid of 1280 px subtiles
  around the position, its queue, and the window of it on screen.
- **maplabel** (`main/maplabel.c`): names collected while a tile is
  drawn, and laid out over the window. The original's label collector
  and the layout half of its draw_labels().
- **places** (`main/places.c`): the status line's "Locality, Region",
  from z12 and z6 blocks of place points. The original's place lookup.
- **motion** (`main/motion.c`): the receiver's rate by speed, and the
  parked dim. The original's gnssRatePolicy() and idleDimmed().
- **handling** (`main/handling.c`), **imu** (`main/imu.c`): the Tab5's
  own BMI270, accelerometer only, saying when the device is handled.
- **trust** (`main/trust.c`): consistency checks on the GNSS solution.
  The original's gpstrust.cpp.
- **wifiloc** (`main/wifiloc.c`): a position without sky from the
  access points heard, matched against where they were heard before.
  The original's wifiloc.cpp.
- **tilesrc** (`main/tilesrc.c`): which source a tile comes from -- the
  cache, the card, the network. The original's netsource_get().
- **tilecache** (`main/tilecache.c`): tiles fetched over the network,
  kept on the card. The original's tilecache.cpp.
- **netremote** (`main/netremote.c`): the remote archive over HTTP range
  requests, which build, and its cache. The network half of the
  original's netsource.cpp.
- **gnss** (`main/gnss.c`, `main/nmea.h`): the M135.
- **ffread** (`main/ffread.c`): a file read through FatFs directly.
- **aimless** (`main/aimless.c`): boot, the loop, the drawing.

Everything but gnss.c, ffread.c, netremote.c, imu.c and aimless.c is free of ESP-IDF and
tested by `make -C test`.

## Milestones

1. **Offline map and position.** 0005.
2. **Tiles over the network**, through feckless-network-handler: the
   original's netsource and tile cache, so the map works where the card
   has nothing, and the render on its own task on core 1. Saved
   networks are defeatist's (0007, 0009). 0008 and 0009.
3. **The rest**: labels and place names, zoom levels, the compass,
   waypoints, the setup portal, Wi-Fi location, AssistNow Autonomous,
   the world map floor, the night palette, exFAT for planet-sized files.

## Numbering

The patches are a series from 0001. Each one's number and subject is a
heading below, and the next patch takes the next number.

### 0001 -- original/, verbatim

m5tab5_m135_gnss_protomaps_live_area_map at 0cbd7b0, every tracked file
but the sunset submodule.

### 0002 -- mapcore, unchanged

The six portable C modules and their headers as a component, byte for
byte. They compile on a host with -Wall -Wextra and no warnings.

### 0003 -- maptile, and the first host test

An archive opened and a tile drawn, with the original's capacities, and
`test/fixture.pmtiles` -- synthetic, 3 x 3 tiles at z14 -- to run the
whole offline path on under the sanitizers.

One thing mapcore does that C11 does not allow: raster.c shifts
negative fixed-point values left. Every compiler this targets does the
arithmetic thing, and mapcore stays unchanged, so the test turns that
one sanitizer check off and says so.

### 0004 -- gnss

The NMEA parser as a header, host-tested on sentences with real
checksums; the UART task on IDF's driver; PPS in a GPIO interrupt;
UBX-CFG-RATE. AssistNow and the navigation database are milestone 3.

### 0005 -- milestone 1

mapset, mapview, ffread and the app; the build files; this file.

**Archives.** Every `.pmtiles` in the root of the card, then of a USB
drive, up to 16. A tile is asked of the archives whose header covers it
-- zoom range and bounding box -- in that order, until one has it.

**Reading.** Through FatFs, not stdio. `fseek()` takes a `long`, 32 bits
on this target, so stdio stops at 2 GB; plan-extracts.py sizes bands to
fit FAT32's 4 GB, so an extract is often between the two. `f_lseek()`
reaches the whole 4 GB. Fast seek is on (sdkconfig.defaults), because
without it the original measured ~500 ms a seek on a large archive. Each
read holds feckless-storage's arbiter at the PLAYBACK class, a chunk at a
time. Files over 4 GB need exFAT, which needs the player's patched FatFs;
milestone 3.

**The grid.** The original's: GRID_N 2, SUBTILE_PX 1280, z14 with no
split, so 13 MB of PSRAM for the four tile buffers. When the position is
more than half a tile from the grid's centre, tile_grid.c shifts it,
keeping what it still covers; a jump of more than two tiles starts a new
grid. The queue is rebuilt after every move from whatever is PENDING,
nearest first: a job queued before a shift carries the old generation
and would be refused, leaving a surviving slot pending for ever.

**One task.** The loop renders one tile, then draws. A tile takes
several hundred milliseconds in the original's measurements, so the
screen updates in steps while a grid fills. The GNSS reader is its own
task and never waits for this. The original's separate render worker
comes back in milestone 2.

**The screen.** gfx at GFX_ROT_270, the way up lothesome found for the
original's setRotation(3). Each frame is a full-screen compose and a
rotated blit: fine at once a second plus once a tile, and the first
thing to measure if the screen ever needs to follow faster.

**Before a fix** the map shows the first archive's header centre, with
no marker: a position nobody measured is not drawn as one.

Not built against ESP-IDF here. aimless.c, gnss.c and ffread.c were
type-checked on the host against stub headers only. On the board, look
for the banner, a line per archive found, "first fix after N ms", and
"tile in N ms" for each tile.

### 0006 -- scan_volume's root path buffer

The first IDF build: `-Wformat-truncation` is an error there, and GCC
sizes `"%d:/"` for any int. The buffer is 16 bytes.

### 0007 -- the shared partition table

0005 gave this program a table of its own, with nvs at 0x9000 x 0x6000.
The original and defeatist both use the Arduino core's app3M_fat9M_16MB,
nvs at 0x9000 x 0x5000, and that is where their saved networks live.
Milestone 2 reads them from there, so the table is theirs again, byte for
byte. Flashing it over 0005 needs a full `idf.py flash`, which writes the
table; the app is 3 MB now, not 4.

### 0008 -- tilesrc and tilecache

The first half of milestone 2, all host-tested: where a tile comes from,
and the cache the network's tiles go into. Nothing reaches the network
yet; the app's source chain has the card in it and nothing else, and
draws as 0005 did.

**The order** is the original's netsource_get(): the cache, then the
card, then the network. A negative marker in the cache -- the network
said it has no such tile -- stops the search before the network, so
ocean is asked about once. What the network returns is cached only once
it has drawn, so a bad payload is asked for again rather than kept.

**The cache's files** are the original's, byte for byte: `<build>.dat`,
records each with a 16-byte header, and `<build>.idx`, the sorted index.
A card that cached tiles under the original keeps them. The index is
written every write while the cache is small and every 256 later; a
power cut costs a rescan of the records, not the tiles. stdio's offsets
are 32-bit here, so the blob stops at 2 GB -- 80000 entries, the
original's index size, is well under that.

**maprender_tile()** is now maprender_fetch() and maprender_payload(),
so a payload from the cache or the network draws the same way.
`builddate.h` is the original's date arithmetic for naming a daily
build, here so the test reaches it before the code that uses it. And
mapview takes a draw callback instead of the archive set, plus a
take/commit pair for the render worker to come.

### 0009 -- the network

Milestone 2's second half: tiles over Wi-Fi or a USB Ethernet cable,
and the render on its own task.

**Saved networks are defeatist's.** feckless-network-handler's wifistore,
read from the "defeatist" NVS namespace, which 0007 put where defeatist
keeps it: a network joined in the player is joined here. There is no
way to add one in this program yet -- that is the setup portal,
milestone 3. With none saved the radio stays off; a cable works anyway.

**The remote archive** is an ordinary maparchive_t whose read callback
is an HTTP range request (netremote.c), so the PMTiles reader is the
card's. The original's rules for the connection, kept: one socket held
between requests; it survives only a request that came back exactly as
asked (206, the right length, every byte read), since unread bytes in a
reused socket are the next reply; a failure on a reused socket is tried
once more on a fresh one; 150 ms between requests; ranges in 32 KB
pieces. Not kept: the original's memo of the last blob, which was for
the world-floor walk (milestone 3).

**Which build**: `AIMLESS_PINNED_BUILD` if set, else the newest daily
found by probing back up to 8 days from today's date -- from the fix's
RMC date or from SNTP, whichever comes first. Recorded in `/t/build.txt`
on the card and probed for again after 30 days; a new build removes the
old cache. `AIMLESS_TILE_BASE` is where; both are in menuconfig under
"Aimless Moving Map".

**The render task** is pinned to core 1 (the original's worker was), so
a network fetch never holds up the screen. It takes a job under a lock,
draws without it, and commits under it again; tile_grid.c's generation
check refuses a commit the grid has moved past. When the network
appears, every tile that had no data is queued again; tiles that failed
are queued again every 30 s.

**Without maps on the card** the program no longer stops: it says so
and waits for a network and a fix.

sdkconfig.defaults gains the player's esp_hosted and memory lines (rm
sdkconfig). The manifest gains feckless_network_handler v0.1.0, which
brings esp_hosted and the rest: read the lock diff.

On the board: "N saved networks", the network library's join lines,
"probing build YYYYMMDD: ok", "remote build ... open", "network up: N
tiles to try again", "tile z/x/y in N ms from network", and every ten
seconds a "net ..." line with the route, the build and the counts. The
render task logs its unused stack every 16 tiles.

`builddate.h`'s bd_name() needed the same room for GCC's
format-truncation check as 0006: the IDF build is the first to compile
it.

### 0010 -- portalweb and dnsreply

Milestone 3 starts with the setup portal, so that a network can be added
here and not only in defeatist. This is its untrusted-input half,
host-tested before anything uses it.

**From defeatist, not from original/.** The original's portal.cpp is
Arduino WebServer and DNSServer, so it does not port. Defeatist's is
the same design rewritten on plain ESP-IDF for this board and this C6,
with everything that parses a byte from a phone pulled out to run under
the sanitizers: portalweb.c (the form's fields, HTML escaping, which
secret to try first) and dnsreply.c (the lie every captive portal tells
about every name). Both are copied from defeatist-music-player at
74535ca with their test, test/portalwebtest.c. The one change is the
access point's name, "Aimless-XXXX", so the two programs are told apart
in a phone's list; the test checks for it.

### 0011 -- launcherkey

The other way a network gets here: from M5Launcher, when this program
is installed under it. Launcher keeps its own list in an encrypted
`config.conf` on the card; defeatist has a one-tap import of it, and
this is that import's crypto core, split out so it runs on a host.

**The key is found, not stored.** Launcher's passwords are AES-128-CBC
under a key fixed at Launcher's build, which is in its firmware and not
its source. Every printable run in Launcher's app partition is tried,
and the one that decrypts config.conf's entries to valid padding over
printable text is it. launcherkey.h has the details.

**Three departures from defeatist's launcher_import.c**, each with a
check in test/launcherkeytest.c: the scan keeps its run across reads,
where defeatist's cut it at every 4 KB and so missed a key that
straddled one; the base64 decoder no longer overflows an int; and a PSK
saved in Launcher as 64 hex digits, 80 bytes encrypted, now fits.

The test's ciphertexts come from OpenSSL under a made-up key, with the
command in the test, so the decryption is checked against something
other than itself.

### 0012 -- the setup portal and the Launcher import

Milestone 3's first feature, on 0010 and 0011: a network can be added
here, from a phone, or copied from M5Launcher.

**When.** The original's rule: the portal opens when nothing is saved,
or when the screen is touched in the two seconds after it comes up
(original/tab5_map.cpp wantsSetup()). One step comes before it: with
nothing saved and this program started from M5Launcher, Launcher's
networks are imported first (launcher_import.c), and the portal opens
only if none came of it. The original also opened setup from its
settings panel and its download button; this has neither yet.

**It does not block.** The original's portal_run() owned the screen
for five minutes. Here the map keeps drawing and following the fix, the
render task keeps fetching, and a box along the bottom says what to do,
counts down, and closes setup on a tap. The box is drawn over each
composed frame from portal_state(), a copy.

**The radio.** wifi_enabled is true while setup wants the radio as well
as when something is saved, so with nothing saved the radio comes up
for the portal and goes back off when it closes. The network's
portal_running hook is true from the moment setup asks for the radio,
not only once the AP is up, so the background join stays out of the
portal's scan; the two-second window runs before boot's first
wifi_request_apply() for the same reason. GNSS now starts before the
window rather than after the radio request, so the receiver does not
lose the two seconds.

**From defeatist.** portal.c is its portal.c in setup mode only:
station mode and the stations form, translation and the playback pause
are left out, and the handlers' buffers are statics rather than
6144-byte-stack locals (one HTTP task, one handler at a time).
wifijoin.c is unchanged. launcher_import.c is its job around
launcherkey.c, with every buffer on the heap and config.conf read
through the arbiter. cJSON is IDF's `json` on 5.x and espressif/cjson
on 6.x, as defeatist's 6031: **the manifest changed**, so the next
build's dependencies.lock diff is read before it is committed (on 5.x
the rule is false and nothing should be added).

Touch is feckless-drivers' touch.c, already in the build; initialised
after the panel and turned with the picture (GFX_ROT_270). Without
touch the map runs and only the boot-time request is lost.

Not built against ESP-IDF here: the component registry cannot be
reached. Every new and changed file was compiled -fsyntax-only with
GCC 14.2 for the P4 (riscv32-esp-elf, -Os -Wall -Wextra -Werror
-Wformat-truncation) against IDF 5.5's own headers, the libraries at
their pinned tags, and an sdkconfig.h generated by kconfgen from
sdkconfig.defaults. The one error, xTaskCreatePinnedToCore() implicit
in aimless.c, is that setup's and is the same on the file before this
patch.

On the board: "setup: nothing saved; starting the portal" or "setup:
asked for by touch", the network's scan, "portal up: join Aimless-XXXX
and open http://192.168.4.1/ (N networks listed)", "submitted NAME:
password N bytes, ...", "trying NAME (...)", "saved NAME as PSK" or
"passphrase", "portal down (4)", "setup: Wi-Fi: saved NAME". Under
Launcher with nothing saved: "setup: nothing saved; asking M5Launcher",
"key recovered from partition '...'", a line per network, and "setup:
Imported N from M5Launcher, skipped M". What has not been seen on
hardware: everything above.

### 0013 -- out/, removed

0011 as first sent carried a copy of the 0010 patch file under `out/`,
left in the work tree when 0011 was committed. That copy went in with
it. This removes it; nothing else changes.

### 0014 -- the overview

Milestone 3's zoom work starts below the grid rather than above it.
The original reads the map at z14 only (its Z_LEVEL_CLOSE and
Z_LEVEL_WIDE are both Z_FLOOR), and the other zoom it draws is its
coarse overview: one z12 tile, 512 px, covering the 4 x 4 grid tiles
around the grid's middle, scaled up into any slot that has nothing of
its own. Before this, a tile not yet drawn, or with no data, was the
background colour; now it is the overview, soft, until the real tile
lands, and for good where none will.

**At compose time, not in the slot.** The original copied the overview
into a slot's buffer. Here the render task draws straight into a
PENDING slot's buffer (0009), so a copy there would be overwritten
half-way; mapview_compose() samples the overview instead, for the parts
of the window over a slot that is not drawable. Nearest-neighbour, a
source row resampled once and repeated, as the original's coarse_fill()
measured. Two 512 KB buffers, so the one composed is never the one being
drawn; with no PSRAM for them the map runs as it did.

**First in the queue.** The original queued the first overview behind
the grid because its boot screen already had a picture. This one has
none, so the overview goes first: one tile, then a whole soft screen.

**Retries** are the grid's: an overview that failed is asked for again
on the 30 s redo, and one with no data when the network appears
(mapview_redo()). It is drawn with the grid's render scratch at
COARSE_PX (maprender_resize(); only the coverage row depends on the
size, which maptiletest checks is exact) and through the same source
chain, so it comes from the cache, the card or the network.

COARSE_STEP 2 and COARSE_PX 512 are the original's. An archive with
z14 only has no z12, so on such a card the overview comes from the
network or not at all.

Checked on the host: mapviewtest works out every window pixel from the
geometry and compares, and the take/commit rules; maptiletest that a
resized scratch draws byte for byte what a native one does. aimless.c
compiled -fsyntax-only as 0012's, not built. On the board: "overview
12/x/y in N ms from card|cache|network: drawn" before the first tile.

### 0015 -- day and night

The original's automatic palette and backlight (original/README.md "Day
and night"): the night palette while the sun is down where the receiver
is, and the backlight in three steps, 24 % at night, 80 % by day, 55 % for
half an hour either side of sunrise and sunset. The levels are the
original's 60 and 140 of 255 as percent, judgements there; day is what
this program already used. The palette itself is mapcore's style.c,
which has had both since 0002.

**The sun** is sun.c, the sunrise equation in C, where the original used
buelowp/sunset (an Arduino library). Host-tested against astral's
times for nine places and dates: within 2.3 minutes, the test holding it
to three. Its wrap at UTC midnight and its circular distance to a
crossing are the original's. One difference: the library gave the same
time for rise and set with no crossing and the original had to call it
polar day; the equation tells polar night apart, and that is night.

**When.** Once a second, from the fix's position and RMC time, or the
last position and the SNTP clock. A fix dropping to 'V' changes nothing:
the original's palette flickered at walking pace until it stopped
treating a lost fix as news about the sun. With no position or no time
yet, nothing changes from the day palette.

**The render task changes the palette**, because the style is global
and it is what draws with it: between tiles, it re-initialises the
style and calls mapview_restyle(), which queues every drawn tile again
nearest first, drops the overview, and changes the background. An
overview being drawn across a restyle is thrown away when it commits.
Tiles with no data have no pixels and are left. So a switch costs a
redraw of the grid -- the original's cost too, once a day each way.

Not kept: the theme and brightness buttons (there are no buttons yet),
and the idle dim, which needs the accelerometer the original read.

Host: suntest (52 checks), and mapviewtest's restyle checks (9).
Device: aimless.c compiled -fsyntax-only as before, not built. On the
board: "sun: rise HH:MMZ set HH:MMZ at lat,lon; now day|night" when it
changes, then "palette: night|day".

### 0016 -- the button row, settings, pan and screen off

The original's footer row and settings panel, its 3 x 3 pan, and its
screen off, minus what belongs to features not here yet: the compass's
two settings rows (and the compass itself, which is not coming), place
names, Wi-Fi location, saved points and the area cache.

**uirow.c is the geometry**, with no drawing in it, so the hit tests run
on the host (uirowtest): the row's five slots (54 px, 12 px apart, the
touch zone 26 px up into the map and to the screen's edge), the pan
squares over the map between the status bar and that zone, the wake
zone (the middle ninth, where no button is), and the settings panel
(three quarters of the width, rows of 62 px, close at its bottom left).
Every number is the original's.

**Five slots, three buttons.** Home, settings and screen off are where
the original put them; the saved points and area cache slots stay empty
rather than the row closing up, so nothing moves when they arrive.

**Pan** is the original's anchor: the view follows an anchor that is the
marker until a tap on the map's edge moves it a third of the map
(MARKER_BAND) that way. While panned, fixes move the marker and not the
view, and a marker off the screen is not drawn. "recentre" is lit, as
there, because a panned view nobody remembers panning is the failure it
exists for; pressing it centres at once rather than at the next fix.
mapview_centre_tiles() takes the anchor, since it is not a position
anyone measured. The original also held the marker in a band before the
view moved; this still centres on it exactly, and that stays so.

**Settings**: the palette (auto, day, night), the backlight (auto, low,
medium, high -- the three automatic levels, as the original's
brightnessWanted()), and the Wi-Fi network, which opens 0012's portal.
Overrides cycle back to auto and are not kept across a restart, as
there. A fixed backlight overrides the palette's dimming as well.

**Screen off** draws the wake target for 700 ms and turns the backlight
to 0, as the original's screenOff(), and drops a pan. Unlike it, the
render task keeps drawing tiles, so the grid is ready on waking at the
cost of the power the original saved by stopping.

The panel and buttons are drawn over every composed frame, square
rather than rounded (gfx has no rounded rectangle). The setup box moves
up above the row's touch zone.

Host: uirowtest (73 checks) and one more in mapviewtest. Device:
aimless.c compiled -fsyntax-only as before, not built. On the board:
"pan: ...", "palette: auto|day|night", "brightness: N", "screen:
off|on", "setup: asked for from settings".

### 0017 -- saved points

The original's waypoints: up to 32 points, one target, and the
straight-line distance and bearing to it -- not routing, for its
reason: the archive is drawing geometry cut at tile edges, with no road
network to route on.

**waypoints.c** is original/waypoints.cpp as C with no file or clock in
it, host-tested (waypointstest): the list, the target kept on its point
through a removal, haversine distance and initial bearing, "name: 1.4 km
NE" with "here" under 30 m, and the file. **The file is the original's
/waypoints.bin byte for byte** -- "WPT1", version 1, a count, 48-byte
records -- checked against the original's own structs compiled on the
host, so points saved under the original are read here and the other
way round. A short file keeps its whole records; a bad header is an
empty list.

**On the card** it is written whole to waypoints.tmp and renamed over
waypoints.bin, where the original wrote in place: a cut mid-write then
leaves the old list. A name not given is the UTC time ("14:13") from the
fix or SNTP, or "pin N", as there (the original's was local time with
no zone set, which is UTC).

**On screen**, as the original's: the row's second slot ("points (N)",
or "to NAME" lit while guiding); a panel with save here, the list with
distance and bearing, delete, stop guiding, and up/down past a page; a
teardrop per point haloed in the palette's opposite, the target orange
and ringed; and a GUIDE_R arrow from the marker toward the target,
nothing when within 12 px. The target's line leads the status bar,
which is longer than the screen. Not kept: the original's edge arrows
for points off the screen.

Host: waypointstest (33 checks), uirowtest's panel checks (20).
Device: aimless.c compiled -fsyntax-only as before; not built. On the
board: "saved points: N" at boot, "added", "removed", "guiding to",
"wrote N".

### 0018 -- exFAT

The last of milestone 3's storage item: exFAT cards and drives, and so
archives over 4 GB, up to a planet build of about 126 GB in one file.

**Defeatist's machinery, unchanged.** IDF ships FatFs with exFAT
compiled out and no Kconfig switch for it. cmake/exfat.cmake runs
tools/enable_exfat.sh at the first configure, before project.cmake, to
copy IDF's fatfs into components/fatfs with FF_FS_EXFAT, FF_LBA64 and
FF_USE_TRIM 0 set, the Kconfig-guard fix that exFAT's code paths need,
and the 6035 hook that names a damaged exFAT entry (feckless-storage's
storage.c logs it). cmake/idfcopy.cmake records which IDF the copy came
from and refuses a configure under another. All three files are
defeatist's at 74535ca; components/fatfs is generated and ignored.
TAB5_NO_EXFAT in the environment opts out; README says why someone
might.

**Nothing in the map code changed.** ffread.c has read through FatFs's
f_lseek() since 0005 precisely so that this would be enough: FSIZE_t
becomes 64 bits with exFAT, and the offsets were uint64_t throughout,
mapcore's PMTiles reader included. The tile cache stays on stdio and
under 2 GB, which it always was (0008).

Checked here: enable_exfat.sh run against IDF v5.5's fatfs; the patched
ff.c and ffread.c compiled -fsyntax-only for the P4 with -Wall -Werror,
and FSIZE_t asserted to be 8 bytes with FF_FS_EXFAT 1. Not built with
idf.py. On the board, the first configure prints "exfat: patching a
local fatfs component", later ones "components/fatfs present"; an
exFAT card mounts and its archives are listed as before, with sizes
past 4096 MB.

The first build after this patch needs a clean configure (rm -rf build)
so that components/fatfs exists before IDF scans for components.

### 0019 -- a recorded build that is gone

Seen on the board: a card whose build.txt named 20260820, read on
2026-10-08. Protomaps keeps only a recent run of daily builds, so that
one was gone, and every 30 s the program asked for it and got HTTP 404:

    netremote: last build 20260820
    W netremote: range 0+127: HTTP 404
    W netremote: remote 20260820: read failed

for as long as it ran. Two things kept it there. The 30-day refresh
counted from the adoption day, and that was 0 -- build.txt was the
original's, whose day count is from year 0, which 0009 reads as
unknown -- and an unknown adoption never aged. And nothing treated a 404
as different from an unreachable server.

**Now:** the choice is bd_choose() in builddate.h, host-tested. An
unknown adoption is aged by the build's own date, from its name. And an
open that fails with a 404 marks the recorded build gone, so the next
pass probes back from today for the newest instead (a pinned build is
not replaced: it says to change the pin). The old build's tile cache is
kept until a replacement opens, so its tiles still draw meanwhile, and
removed when one does, as before.

The original had the same rule and the same gap.

Host: builddatetest's choice checks (11), the board's case among them.
Device: netremote.c compiled -fsyntax-only for the P4 as before. On the
board, with that card: "build 20260820 is 49 days old; looking again",
"probing build 20261008: ok", "build 20260820 -> 20261008, old cache
removed", "remote build 20261008 open".

### 0020 -- the world at boot

The original's boot screen had the world behind it from the first
second, so it was a picture before the card, the archive and the
network were up (original/worldmap.h). Its world was Natural Earth
coastlines compiled in as coordinates, drawn by code of its own. This
one is tile z0/0/0 of the Protomaps build itself, drawn by mapcore --
the boot screen and the map are the same renderer in the same style.

**Fetched at build time, not committed.** tools/fetch_worldtile.py
(standard library only, so IDF's Python runs it) does what netremote.c
does on the device: probes back from today for the newest daily under
AIMLESS_TILE_BASE (or the pinned build), reads the PMTiles header,
walks the directories to tile 0, and fetches its bytes with range
requests. main/CMakeLists.txt runs it once per build directory and
embeds the result (EMBED_FILES). The tile is OpenStreetMap-derived
under the ODbL, and CLAUDE.md keeps that out of the repository; this
puts it in the image and the build directory only. No network at that
configure means an empty file, a firmware with no world, and a black
boot screen as before -- never a failed build. `idf.py fullclean`
fetches it again.

**At boot** the render scratch and the grid's buffers are allocated
before the card and the network rather than after (they depend on
neither), the world is drawn into the first grid buffer, and the boot
messages are drawn over it, centre-cropped to cover the screen as the
original's was, with a band behind the words. The grid takes that buffer
back when it starts.

worldtile.c is free of ESP-IDF. The host test (worldtiletest) runs the
script's archive walk on the fixture and checks it gets mapcore's bytes
exactly, that worldtile_draw() is the renderer's output, and the cover
placement pixel for pixel. The fixture has no z0, so its centre tile
stands in.

Not checked here: the real z0 tile. The sandbox this was written in
cannot reach build.protomaps.com. The render scratch takes a tile up to
192 KB compressed; the build warns if the fetched one is larger, and
the firmware then logs that it would not draw. On the board:
"world: N bytes, M inflated, drawn in T ms" before the card is mounted,
and the configure prints "worldtile: 0/0/0, N bytes, from URL".

### 0021 -- the world until there is a map, and the last known position

From the board, after 0020: the world came up, then the map of
somewhere else -- Boston, the centre of the card's local.pmtiles --
then, at the fix, Michigan. That middle picture was milestone 1's
choice (0005: "before a fix the map shows the first archive's header
centre"), made when there was nothing better to show. There is now.

**The world stays until the map has a picture of its own.** It is drawn
into a buffer of its own rather than a grid buffer, and composed in
place of the map until mapview_has_picture() -- the view placed, and a
drawn tile or the overview over it -- then freed (3.2 MB of PSRAM back).

**The view is placed by the last known position, or the fix.** The
original saved a good fix to /lastfix.bin at most every ten minutes and
drew the map from it at the next boot, with no marker
(map_seed_position()). lastfix.c is that file byte for byte, checked
against the original's struct on the host, so a card written by either
program is read by the other. It also seeds the sun, so a boot after
dark starts in the night palette, which was the original's other use of
it. Without the file, nothing is placed and the world stays up until
the fix. The archive's centre is no longer used.

Host: lastfixtest (11 checks), mapviewtest 4 more. Device: aimless.c
compiled -fsyntax-only for the P4, not built. On the board: "seeded at
LAT,LON from the last known position" after the archives, then "world:
the map has a picture; backdrop freed" when the first overview or tile
for that place lands; a first boot, with no lastfix.bin, frees it only
after the fix.

### 0022 -- no .bin files on the card

This runs under M5Launcher, and M5Launcher lists every .bin on the card
as firmware to install. Two files this writes had the original's names,
waypoints.bin (0017) and lastfix.bin (0021): a saved-points list
offered for flashing.

They are waypoints.dat and lastfix.dat now, with the same bytes. A card
that has the original's .bin and not the .dat has it renamed on first
read, so points and the last position carry over -- after which the
original program no longer finds them under its names, which is the
trade for a Launcher menu without them. Nothing else written to the
card ends in .bin: the tile cache is <build>.dat and .idx, and
build.txt.

### 0023 -- hidden, as defeatist's are

0022 kept .bin off the card; this hides what is there, the way
defeatist does its .defeatist.dat and .defeatist.cat: a leading dot,
and the FAT hidden attribute set through feckless-storage's
storage_mark_hidden(), since a dot means nothing to Windows. Undotted
files in the root are the first thing anyone sees on plugging the card
into a computer.

    waypoints.bin, then waypoints.dat   ->  .aimless.waypoints.dat
    lastfix.bin, then lastfix.dat       ->  .aimless.lastfix.dat
    t/ (the tile cache, with build.txt) ->  .aimless.tiles/

Each older name is renamed to the new one on first read, if the new one
is not there yet (file_adopt(), which hides what it renames), so saved
points, the last position and cached tiles all carry over. The
attribute is set after every write, not once: the saved points file is
renamed over from .aimless.waypoints.tmp, and FatFs resets a file's
attributes when it is opened for writing over, which is how lastfix is
written. Hiding is advisory, as storage.h says: if it fails the file
still works and is only visible.

The original program will not find any of these under its own names.

### 0024 -- sentences a minute

The status line before a fix, and the 10 s log line, gave the number of
NMEA sentences since boot. A count that only grows says nothing at a
glance. Both now give a rate: sentences a minute over the last ten
seconds, about 840 from this receiver at its 1 Hz rate (140 in each 10 s
of the board logs). 0 means the receiver has stopped talking, which is
the thing the number was there to show; "listening" or "?" before the
first ten seconds are up.

And from the same log: a tile with no data was logged with byte sizes
left in the render scratch by whatever it drew last -- at boot, the
world tile's 66795 -> 93230. Sizes are now logged only for a tile that
drew.

### 0025 -- 0024's format-truncation errors

0024 did not build: `char rate[24]` held "%d sentences/min", which
GCC's -Wformat-truncation sizes at 25 bytes for any int, and IDF makes
that an error. Both buffers are 32 now.

It got through because the checks before it compiled with
-fsyntax-only, and GCC runs its format-truncation analysis only when it
generates code. Every file in main/ is now compiled for the P4 with
-c at -Og, -Os and -O2, -Wall -Wextra -Werror; that found two more,
which the IDF build at its own level had not tripped but another
optimisation level would, and both are bounded now:
netremote.c's build name read from build.txt (already length-checked)
and portal.c's non-ASCII hint in the page message.

### 0026 -- the area cache

The original's prefetch and the button that ran it, the last of the
row's five: a square of 15 x 15 z14 tiles around the grid's middle --
PREFETCH_RADIUS 7, about 27 km across at 42 N -- fetched into the tile
cache ahead of time, without drawing them, so the map works there with
no network.

**area.c is the walk**, free of ESP-IDF and host-tested: nearest first,
ring by ring (the original went row by row, so a walk cut short had the
top of the square rather than its middle), x wrapping, rows past the
poles skipped; then the overview's z12 tiles over the same square, 5 x
5, which the original never fetched because its overview predated its
prefetch. area_pending() is the original's map_prefetch_pending(): how
many of those tiles no archive's header covers, header fields only.

**tilesrc_store()** is a tile held without being drawn: covered by a
card archive's header and not read at all (the original found that
reading and caching those was the whole of a walk over a planet file);
already in the cache, payload or marker, and not asked for again;
otherwise fetched, checked for gzip, and cached -- a no-data answer as
a marker. Not drawn to validate it, as the original's were not: one
that will not draw is fetched again by tilesrc_draw()'s rule for a
cached payload that fails.

**On the render task**, not a task of its own as the original's was:
the tile source is not thread-safe, and stepping the walk only when the
screen wants nothing -- no grid tile, no overview -- is the original's
yield_to_renderer() for free. It waits while offline rather than
marking the square failed.

**The button** is the original's in all its states: "cache N km",
"confirm?" for 5 s after the first tap, "cache N%" while it runs,
"offline" in green when the cards cover the square (that check memoised
for 2 s, as there), and "wifi set" with no network, whose tap opens
0012's setup. N is worked out at the square's own latitude; the
original used cos 42 degrees for every latitude.

Not ported: the original's world-floor walk (z0-6 to the cache,
checkpointed over hours). 0020's embedded world covers the boot screen,
and the overview covers the gaps it was for.

Host: areatest (450 checks), tilesrctest 14 more, uirowtest. Device:
every main/*.c compiled with -c at -Og, -Os and -O2 for the P4; not
built. On the board: "area: tap again within 5 s ...", "area: 250 tiles
around 14/x/y", "area: 25 of 250" every 25, and a summary at the end.

### 0027 -- the area cache, counted

Two things the board's first run of 0026 showed. The summary at the
end never printed: the walk only finds out it is over when asked for
one tile more, and the summary was looked for on the last tile's step,
which still saw it running. It is printed now on the step that finds
none. And the status line's "tiles N cache, N card, N network" stayed
where the screen had left it through 250 tiles, while the request count
climbed: tilesrc_store() did not count what it held. It counts as
tilesrc_draw() does now -- a payload from the network or the cache, a
tile the card covers, a no-data answer or marker as a miss, a failed
fetch as an error.

Host: tilesrctest one more. Device: aimless.c and tilesrc.c compiled
with -c at -Og, -Os and -O2 for the P4; not built.

### 0028 -- AssistNow Autonomous

The original's faster start. The receiver predicts satellite orbits
from ephemeris it has received itself, good for about three days; no
server, no token, no network. The predictions live in its battery-backed
RAM, which the supercap holds for hours, so they are polled out
(UBX-MGA-DBD), kept on the card, and pushed back at the next boot.

**ubx.c** is original/gnss.cpp's UBX machinery as C with no UART in it,
host-tested: framing, a byte-at-a-time parser that takes frames out of
the NMEA stream (it replaces 0004's ubx_skip()), a capture that collects
the frames an exchange waits for until its terminating frame, and a walk
of saved frames. One departure: checksums are checked. The original
never did, so a frame corrupted on the wire would have been saved, and
pushed into the receiver at every boot for three days.

**aop.c** is the rest without a file in it: the CFG-NAVX5 edit that turns
on AOP and ack-aiding (mask1 0x4400 -- both bits, as the original found
the hard way), the original's /aopdb.bin header ("AOP1", byte count,
time written), whether a saved database is fresh (72 h), and when to
save (a good fix; five minutes after boot, then every thirty).

**gnss.c** owns the wire: gnss_enable_aop(), gnss_dbd_read() and
gnss_dbd_write(), with ubx_exchange() as the original's -- send, let the
reader task collect, stop on the terminating frame, a timeout, or quiet
after the first frame. Records go back 7 ms apart, u-blox's spacing.

**aimless.c**: at boot, a task turns AOP on and pushes the saved
database, so the receiver's 1.5 s to answer does not hold up the
screen. The clock is rarely set that early, so the age is usually
unknown and it is pushed anyway, as the original did: the receiver
checks what it is given. Saving runs on a task of its own, as in the
original, stamped with the fix's own UTC. The file is
.aimless.aopdb.dat, hidden, the original's aopdb.bin renamed to it on
first read (0022, 0023).

And the original's time-to-first-fix line, which 0004 only half ported:
measured from when the receiver was started, not from boot, and saying
what assistance went in -- a TTFF means nothing without knowing which
case produced it -- with a second line for the first good 3D fix.

Host: aoptest (46 checks). Device: every main/*.c compiled with -c at
-Og, -Os and -O2 for the P4; not built, and not run against a receiver.
On the board: "AssistNow Autonomous on (NAVX5 vN, N bytes)", then "aop:
no saved database" on the first boot; after five minutes of good fix,
"navigation database: N records, N bytes" and "aop: saved database";
on the next boot, "navigation database pushed" and a first-fix line
saying "assisted".

### 0029 -- labels

The original's names on the map: towns, neighbourhoods and POIs from
the tiles' `places` and `pois` layers, drawn over the composed window,
not into the tiles -- so a name can cross a tile seam, collisions are
culled over the whole screen, and turning them off is a repaint.

**maplabel.c** is original/mapengine.cpp's MapLabel, LabelSet and
label_add(), and the layout half of draw_labels(), host-tested. Its
capacities are the original's: 40 bytes of name, 48 a tile, 40 on the
screen. The layout is the original's -- rank by rank, country first and
POIs last, a POI's name above its dot, a label dropped if its box hits
one placed -- with two departures. A name too long is cut at a UTF-8
character, where label_add() cut at a byte and could leave half a
letter. And a box must be wholly inside the map band: the original
clipped to the band, and gfx cannot clip, so half a name would sit under
the status bar and show between the buttons.

**maptile.c** collects, as the original's rl_part(): with
`maprender_t.labels` set, every named point in `pois` and `places`
inside the subtile goes into that set, and `name_key` is set for those
two passes only. NULL, the default, collects nothing; the overview, the
area cache and the world tile leave it so.

**mapview.c** keeps a set per pixel buffer, not per slot. The
original's worker drew into a spare and swapped it in, carrying a set
with it; here the worker draws straight into a PENDING slot's buffer,
and a shift hands buffers between slots, so the set is the buffer's.
Only a READY slot's names are laid out, as the original's: any other
slot's buffer is not on the screen and may be being drawn into.

**aimless.c** lays out under the view's lock, right after the compose,
into a static array, and draws after the lock goes: under the saved
points and the marker, as the original. The text is feckless-graphics'
ark12, which scales only by whole numbers: 2 for POIs and
neighbourhoods, 3 for towns and up, standing in for the original's
FreeSans at 9 and 12 pt and its bold. The ink is the style table's
colour for the point, the halo near-white by day and near-black by
night, eight ways round at 2 px; a POI gets the original's ringed dot.
A settings row, "labels", turns them on and off. It is not the
original's "place names": that name is kept for the status line's
"Locality, Region", which is not here yet, and with it the z12 place
index the original built for it.

Host: maplabeltest (77 checks), and every test that links maptile.c
links maplabel.c. Device: maplabel.c, maptile.c, mapview.c and
aimless.c compiled with -c at -Og, -Os and -O2 for the P4 against IDF
5.5.1 and the feckless libraries at their pinned tags; not built, and
not run on the board. On the board: names over the map once tiles are
drawn; "labels: off" in the log and none on the screen after the
settings row.

### 0030 -- place names

Where you are, in words, leading the status line, as the original's
map_place_text(): "Neighbourhood, Locality, Region, Country".

Not from the grid: a place's point is one centroid, and four z14 tiles
usually do not hold a township's. So, as the original, from blocks of
3 x 3 tiles at zooms where a tile is big enough to: z12 (about 7 km a
tile) for localities and neighbourhoods, z6 (about 460 km) for regions
and countries -- z6 because it is the original's floor zoom, the one
its notes found z5 had no archive for.

**places.c** is the original's lookup with no file in it, host-tested:
the block around a position, the index each keeps (the ranks it is for
and no others, or a z6 block's thousands of towns would fill it before
its regions arrived), the nearest point of each rank -- neighbourhoods
within 0.4 z14 tiles, localities 4, regions and countries any distance
-- and the text, a rank that repeats an earlier one left out. A rank
with nothing near keeps its name; the neighbourhood does not. Two small
departures: a block is read centre first, so a full index loses the
furthest tiles rather than the north-west ones, and names are cut at a
UTF-8 character (maplabel_copy(), shared with 0029).

**tilesrc_fetch()** gets a payload without drawing it, in tilesrc_draw()'s
order: cache, card, network, caching what the network sends. The
original read place tiles from the card only, because nine failing
range requests in a row stalled its worker. Here a tile the network has
not got is cached as a marker and never asked for again, and a block
that fails waits 20 s (the original's retry), so the network is asked
too: without it, a card of z14 alone, or no card, has no place names.

**maprender_points()** inflates a payload and decodes one layer, with
its names, drawing nothing: the original's load_place_tile(). The
inflate is shared with maprender_payload(), split out unchanged.

**aimless.c**: the main loop publishes the position under the view's
lock; the render task, when it has no tile to draw and before the area
cache, reads whichever block is wanted and not held into a spare index
and swaps it in, as the original's double buffer. draw() picks the
names under the lock from the marker -- where you are, not where a pan
has put the view -- and the status line leads with them. 32 KB of PSRAM
for the four indexes.

Host: placestest (49 checks). Device: places.c, maplabel.c, maptile.c,
tilesrc.c and aimless.c compiled with -c at -Og, -Os and -O2 for the P4
against IDF 5.5.1 and the feckless libraries at their pinned tags; not
built, and not run on the board. On the board: "places: z12/... block,
N of 9 tiles read, N places" and the same for z6 soon after the first
fix, and the place leading the status line.

### 0031 -- speed: the receiver's rate, the parked dim, the needle

Three things the original decided from speed, none of which the port
did: gnss_set_rate_ms() was there from 0004 and nothing called it.

**motion.c**, host-tested, is original/tab5_map.cpp's gnssRatePolicy():
FAST (1 s) at 12 km/h and up, with no fix, with a 2D one and while the
area cache walks; WALK (2 s) from 4 km/h; IDLE (5 s) below. A band must
hold 10 s, and changes are 10 s apart. And its idleDimmed(): two
minutes untouched with the rate settled at IDLE dims the backlight to
40 % of the level in force (not below 12 %, the original's 30 of 255,
and never above the level itself); a tap, or 25 m from an anchor that
rolls every 30 s, ends it at once. All the original's judgements,
recorded as such in original/PROVENANCE.md.

Two departures. The original also checked a distance against the
M135's accelerometer and let handling the device undim it; there is no
IMU code here yet, and without one the original trusted the distance,
as this does -- so standing still, only a touch brings the screen back.
And the anchor is kept up while the screen is touched, where the
original's test returned first and left it to go stale.

**aimless.c**: motion_step() on the main loop sends the rate and sets
the dim; apply_light() takes the dim on whatever level the sun or the
overrides chose, as applyIdleDim() took brightnessWanted(). The marker
gets the original's needle above 3 km/h, along the course, reaching
17 px past the ring.

Host: motiontest (30 checks), wrapping millisecond counters included.
Device: motion.c and aimless.c compiled with -c at -Og, -Os and -O2 for
the P4; not built, and not run on the board. On the board: "gnss: rate
5000 ms" ten seconds after stopping with a 3D fix, "rate 1000 ms" ten
seconds after moving off; "bright: idle dim on" two minutes after the
last touch while parked, and "off" on a touch.

### 0032 -- the accelerometer, for the parked dim

0031's gap closed: standing still, picking the device up brings the
screen back, and a 25 m "move" nothing felt does not.

The Tab5's own BMI270 at 0x68, not the M135's at 0x69 the original
used. Its reason for the module's part was the magnetometer, which had
to share the accelerometer's frame for tilt compensation; that never
gave a trustworthy heading where the module is mounted, and none of it
is ported -- no heading, no calibration, no log. The board's own part
is there with or without a module, with no EXT5V to switch.

**handling.c** is the accelerometer half of original/compass.cpp's
compass_update(), host-tested: a low-passed gravity vector at 10 Hz,
handled when a reading departs from it by 1500 counts for two samples,
stirred when by 500 for one. The original's thresholds, measured on the
M135's BMI270 in a Tab5; the same part and range in the same body, but
not the same spot, so the largest departure every 10 s goes in the log
to check them against.

**motion.c** takes it, as the original's idleDimmed(): handled within
15 s holds the screen up, and a 25 m move counts only with a stir in the
last 60 s -- indoors the position wanders tens of metres on a good HDOP,
and real travel is never silent. Without an accelerometer, as before.

**imu.c** is Bosch's bring-up by hand, accelerometer only, each value
from BMI270_SensorAPI at a pinned commit: reset; power save off; the
8 KB configuration image uploaded 64 bytes a burst at its word address;
INTERNAL_STATUS checked, since a driver's OK is not the image having
taken; 50 Hz, +-2 g. The original used Bosch's whole driver because its
magnetometer sat behind the BMI270's auxiliary I2C master, the part that
was hard to drive; the accelerometer needs none of it.

The image is Bosch's, BSD-3-Clause, so it is not in the repository:
**tools/fetch_bmi270_config.py** takes the array out of bmi270.c at the
pinned commit, checks its SHA-256, and the build embeds it as it does
the world tile (0020). No network at the first configure, no image, and
the firmware runs without an accelerometer. LICENSE-BMI270 carries
Bosch's notice, which a firmware with the image has to.

Host: motiontest (49 checks, 19 more), bmi270tooltest (6). Device:
imu.c, handling.c, motion.c and aimless.c compiled with -c at -Og, -Os
and -O2 for the P4; not built, and not run on the board. On the board:
"imu: BMI270 at 0x68: configured", then every 10 s "imu: peak N counts"
-- a few hundred on a desk, thousands when picked up -- and "bright:
idle dim off (handled)" on picking it up while dimmed.

### 0033 -- consistency checks

original/gpstrust.cpp: a receiver believes whatever reaches its antenna,
so the checks look for what a transmitter or a replay would have to get
wrong, and say so on the status bar. Nothing is refused; one flag is a
bridge, several at once the interesting case.

**trust.c** is the original's checks with no clock or receiver in them,
host-tested, with its thresholds, all judgements there: a jump over
400 km/h; Doppler speed 50 % from the movement above 15 km/h; GNSS time
180 s from the RTC; with 8 satellites in two or more constellations,
under 4 dB from strongest to weakest; PPS outside 900-1100 ms with a 3D
fix; altitude under -450 m or over 12 km, or unchanged for 30 solutions
while moving 20 m each. A flag holds 8 s. The Wi-Fi cross-check's bit is
kept and never set: there is no Wi-Fi positioning yet.

One fix to the original. It ran on every pass of its main loop, about
200 Hz, with the same fix each time; the jump and speed checks skip
anything under 250 ms apart, so they ran only after a stall -- and then
compared one solution's movement with the stall's length -- and the
frozen-altitude check, which wants 20 m between calls, never ran. Here
the checks between solutions run once per solution, when its UTC field
changes, timed by when each arrived. trusttest runs both cases.

GNSS time is turned into an epoch in UTC, where the original used
mktime() on both sides.

**aimless.c**: the Tab5's RX8130 RTC (feckless-drivers' rtc8130) is read
at boot and carried forward on uptime, and written when NTP first syncs
-- the original's ntpPolicy() -- and never from GNSS, so the clock check
is not GNSS compared with itself. The status bar goes amber with one
flag and red with several, and names them after the place, "CHECK: jump,
speed", ahead of the numbers that are cut at the right. The original's
green for a normal fix is not taken: the bar has been black since 0005.

Host: trusttest (39 checks). Device: trust.c and aimless.c compiled with
-c at -Og, -Os and -O2 for the P4; not built, and not run on the board.
On the board: "rtc: ..." at boot, "trust: every check passes" at the
first fix, and a "trust:" warning naming any check that fires.

### 0034 -- feckless-network-handler v0.2.0

The pin in main/idf_component.yml, v0.1.0 to v0.2.0, alone in its patch
as a manifest change is. v0.2.0 (the library's 0004) gives wifi_seen_t
each access point's BSSID and adds wifi_scan_list_quiet(), for Wi-Fi
location (0035); between the tags the library changed otherwise only the
-for-m5tab5 rename in its text, and its own dependencies not at all.
dependencies.lock is re-resolved by the next build, not here: its diff
should touch feckless_network_handler's entry and nothing else.

### 0035 -- Wi-Fi location

original/wifiloc.cpp, the last of the original's features: with a good
fix, every access point heard is folded into a running centroid of
where the device was; with no sky, a scan is matched against those and
the heard centroids averaged, weighted by received power. Not a fix:
centroids of where this device stood, biased onto its roads, with the
centroids' spread as the accuracy.

**wifiloc.c** is the original's with no radio, file or clock, host-
tested: the 48-byte record and its table of 16384 (768 KB of PSRAM);
learning, with a record heard over 400 m after three observations
judged mobile for good; locating from three or more fixed, thrice-seen
access points at -88 dBm or better; the CSV rows, verbatim the
original's, so a card from it carries over; and the timing -- learn
every 20 s, 40 m on, under 12 km/h, with a fine fix, the scan thrown
away if the fix moved more than the time allows; locate after 15 s
without any fix, every 20 s, the estimate good for a minute; write
every 3 minutes or after 400 changes. All the original's numbers. A row
with a latitude off the earth, or NaN, is now refused, where the
original's sscanf took it.

**aimless.c** scans on a task of its own, once a second deciding
whether to: wifi_scan_list_quiet() blocks about four seconds and waits
out a join, and the main loop cannot. It reads the table at start and
writes it there, the original's /wifiloc.csv adopted as
.aimless.wifiloc.csv (0022, 0023). Off at boot, as the original, with a
settings row to turn it on; off writes the table and drops the
estimate. With no fix, a fresh estimate stands in for one as the
original's `view` did -- coarse, so the map follows it; 2D, so it is
never fine and nothing that wants a real fix takes it -- and the status
bar reads "WIFI ESTIMATE ~N m from K access points" on amber.

**trust.c** gets its seventh check, reserved since 0033: an estimate
under two minutes old from five or more access points, over 3 km plus
its spread from the fix. As in the original, estimates are made only
without a fix, so this runs in the minutes after the sky comes back.

Not ported: the original's radio duty cycling, which took its Arduino
Wi-Fi station down between scans. The radio here is the network side's
(feckless-network-handler); with no saved network it is not up, and
nothing is scanned -- the log says so once.

Host: wifiloctest (74 checks), trusttest (44, five more). Device:
wifiloc.c, trust.c and aimless.c compiled with -c at -Og, -Os and -O2
for the P4, against feckless-network-handler v0.2.0's wifi.h; not
built, and not run on the board. On the board, with it on and a saved
network: "wifiloc: learned N new" every 20 s or so while walking;
indoors, after 15 s without a fix, "wifiloc: estimate ..." and the
amber bar.

### 0036 -- CI: build, attest and release

There was no workflow, so no release, and nothing for the web flasher
(another-webflasher-for-m5tab5) to offer. `.github/workflows/main.yml`
is lothesome-audio-analyzer-for-m5tab5's, with three changes:

- **ESP-IDF 5.5.5 by default**, not 6.1: the committed dependencies.lock
  was resolved under 5.5.5, and there is no IDF 6 lock here. 6.1 is a
  choice on a manual run; its lock is uploaded to be read.
- **Build provenance** from the start (defeatist's 8005): both binaries
  attested by SHA-256, checked with `gh attestation verify <file> --repo
  Sudrien/aimless-moving-map-for-m5tab5`. The files are unchanged.
- **The two build-time fetches are checked.** The world tile (0020) and
  the BMI270 image (0032) come over the network at the first configure,
  and either failing leaves an empty file and a build that succeeds. The
  step warns on an empty one, so a release that boots to black or has no
  accelerometer says so in its run.

Like the others: a tag builds, attests and releases; a manual run builds
any ref and releases only when asked, and only from a tag that exists
(unprofitable-mahjong's check). Host tests run first, before the IDF
install -- `make -C test` needs only a C compiler and python3, and passes
on a bare checkout. The files are
`aimless_<tag>_moving_map_for_m5tab5_standalone.bin` (merged, at 0x0) and
`aimless_<tag>_moving_map_for_m5tab5.bin` (the app, for M5Launcher).

**The world tile is in the released image.** It is OpenStreetMap-derived,
under the ODbL, and the newest Protomaps daily build unless
`CONFIG_AIMLESS_PINNED_BUILD` names one, so two runs of one tag can embed
different tiles. A published binary distributes it; the README's
licence section speaks of map data on the card, not in the firmware.

Not yet run on CI.

### 0037 -- the licences page, with the world map's extract date

Asked for: a page of what the firmware is made from, as defeatist's
BUILD tab has (5283, 5284), and the date of the world map's extract.

**The list is generated, not written.** `cmake/libversions.cmake` is
unprofitable-mahjong's copy of defeatist's, run after `project()` and
writing `libversions.h` into the build directory: this repository at
its commit; every component in the lock the build used, at its resolved
version (git ones by commit), with the licence read from the copy in
managed_components/; ESP-IDF; cJSON on 5.x, where it is IDF's json and
not in the lock; the Ark Pixel font through feckless-graphics-handler.
Then this firmware's two fetched files:

- **The BMI270 image** (0032) by the commit `fetch_bmi270_config.py`
  pins, BSD-3-Clause -- or "not fetched" when the build got an empty
  file, which means nothing of Bosch's is in it.
- **The world tile** (0020) by the build it came from, ODbL-1.0, named
  "World map, (c) OpenStreetMap contributors (Protomaps)", the
  attribution the ODbL asks for. `fetch_worldtile.py` now writes
  `world_z0.mvt.gz.source` beside the tile: the archive's name less
  `.pmtiles`, which for a daily build is its date and is shown as one
  (20261020 as 2026-10-20). A pinned build shows its name as written.
  Empty with no tile, and the line reads "not fetched"; a tile fetched
  before this, with no `.source`, reads "unknown build" until a
  fullclean fetches again.

A last line says that the map tiles on the card or fetched at run time
are not in the firmware and are under their provider's terms, so the
world map's line is not read as covering them.

**The page.** A sixth settings row, "licences", last: not a setting.
Its note is the version from esp_app_desc_t. A tap closes the settings
and opens the page in their place: the settings panel's width (the
attribution is the longest line), the screen's height less 40, the
repository's address in the heading, three measured columns, 16 lines a
page at SETUP_LINE (34 px), paged by up and down at the saved points
panel's offsets, "N-M of K" between them. Close, or a tap outside,
returns to the map; screen off closes it. The geometry is uirow.c's
(`ui_about_rect`, `ui_about_rows`, `ui_about_at`), host-tested in
uirowtest.

The generator was run with `cmake -P` on the committed lock, and again
with test/fixture.pmtiles copied as `20261020.pmtiles` and fetched, and
an 8 KB BMI270 file: 25 entries, the world map's at 2026-10-20 and the
BMI270's at 41129fc. Without managed_components/ the components read
"licence not found", as in defeatist's test; a real build reads their
copies. draw_about() and about_tap() were compiled on the host with
-Wall -Wextra -Werror against uirow.c, the generated header and stubs
for gfx -- which caught a `-Wformat-truncation` that would have failed
the IDF build. aimless.c as a whole was not compiled, and none of it
has been on the board.

### 0038 -- Wi-Fi location, by router

From a scan on the board: of 41 networks, 20 hidden, most of the
hidden ones were a visible router's guest or mesh networks --
b4:20:46:40:06:e4 and e8, 72:13:01:8d:64:e2, e6 and e7, and
96:76:3f:4d:af:df with 9a:76:3f:4d:af:df. Each was a record of its own,
and a router with three networks counted three times in an estimate's
weighted mean. In a crowd they filled the table, which once full learns
nothing new (wifiloc_learn()'s "full: keep what is known").

**Keyed by bytes 2-5 of the BSSID.** Vendors mark a router's extra
networks in the last byte or in the first (the locally administered bit
and its neighbours: 0x96 and 0x9a differ in bits 2 and 3, so clearing
only the low two would not have joined them), so both are dropped. 32
bits for 16384 records. Two routers sharing a key are either near each
other -- one place, harmless -- or far apart, and then heard over
WIFILOC_MOBILE_M and judged mobile: a landmark lost, never a position
between them. Vendors that mark a middle byte stay separate, as before.

**A router once a scan**, at its strongest network, in learning and in
locating: rep() picks it with no scratch, comparing the scan with
itself, which at WIFILOC_SEEN 64 is nothing beside the scan's seconds.

**Learning takes the ten strongest routers** (WIFILOC_LEARN_APS,
chosen): the weak tail says least about where the device stood and is
most of what fills the table. Locating still uses everything heard over
WIFILOC_MIN_RSSI, up to WIFILOC_HITS.

**The file.** Rows are key,obs,... with a four-byte key, under a header
beginning "key,"; the original's "bssid," file is still read, and its
rows for one router merged -- sums added, extents joined, the best
signal kept, mobile if either row was or the two together are. A merge
into a full table still succeeds; a new router does not. Once written
back, the original firmware will not read the file, and the whole
BSSIDs are gone. aimless.c is unchanged: it writes WIFILOC_HEADER and
calls wifiloc_parse() a row at a time as before. Loading merges by
find(), a linear search as learning's always was, so a full 16384-row
file costs about 134 million comparisons once at boot.

Departs from original/wifiloc.cpp in the key, the per-scan dedupe, the
ten, and the file; the record layout and every other number are the
original's.

Host: wifiloctest (116 checks, 42 more), the new ones built on that
scan's BSSIDs. wifiloc.c compiled on the host with -Wall -Wextra
-Werror at -Og, -Os and -O2; not built for the P4 and not run on the
board. On the board, a learning scan near those routers logs fewer
"learned N new" than networks heard, and a card with the original's
file loads with fewer access points than it has rows.

### 0039 -- the firmware in m5tab5/

As in Duplicitous, Lothesome and Mahjong: CMakeLists.txt, main/,
components/, cmake/, tools/, test/, dependencies.lock, partitions.csv
and sdkconfig.defaults move, unchanged, into m5tab5/. Their paths to
each other are relative (exfat.cmake's ../components/fatfs and
../tools/enable_exfat.sh, main/CMakeLists.txt's ../tools/fetch_*.py,
test/Makefile's ../main), so none changed. original/, docs/ and the
licences stay at the top. The workflow's run steps start in m5tab5/
(defaults: working-directory) and the paths it gives actions start with
m5tab5/; the release files keep their names. .gitignore follows the
test binaries and the generated components/fatfs. The README and
CLAUDE.md say where things are.

After applying: delete the top-level build/, sdkconfig,
managed_components/ and components/fatfs/, and build in m5tab5/.

Run here: `make -C m5tab5/test`, every test 0 failures. Built in
0040, with the libraries it moves to.

### 0040 -- the feckless libraries from feckless-libs-for-m5tab5 v0.2.0

The feckless repositories became components of one,
feckless-libs-for-m5tab5, released under one tag. The manifest names
feckless_drivers, feckless_graphics_handler, feckless_storage_handler
and feckless_network_handler there, each by `path:`, all at v0.2.0, in
place of their own repositories (v0.5.9, v0.2.7, v0.1.0 and v0.2.2),
now archived. The espressif/usb_host_uac pin goes: the drivers' own
manifest pins 1.5.0 since v0.2.0. usb_host_msc stays.

Code that changes underneath: the drivers v0.5.9 -> v0.5.10 and the
graphics handler v0.2.7 -> v0.2.9, which let their inits run a second
time and a USB class register late. The storage and network handlers'
code is as before.

Built in m5tab5/ with ESP-IDF release/v6.1 (9a97f6c) and the component
manager off, against feckless-libs v0.2.0 (2edea9f) and the registry
components' sources from GitHub: aimless_moving_map_for_m5tab5.bin
0x1bef10 bytes. Not with 5.5.5, CI's default. `dependencies.lock` not
updated. Not on a Tab5.

### 0041 -- feckless-libs v0.3.0: exFAT and the class drivers from it

feckless-libs v0.3.0 carries what was copied into each project. The
manifest moves the four feckless components to v0.3.0 and names three
more from it: fatfs, IDF's FatFs with exFAT patched at configure time,
in place of cmake/exfat.cmake, cmake/idfcopy.cmake and
tools/enable_exfat.sh (0018), deleted, with the .gitignore line for the
components/fatfs they made; usb_host_msc, Espressif's 1.3.0 with the
Tab5's DMA-sized transfers, in place of the registry's ^1.1.0; and
usb_host_uac, which the drivers link and pinned from the registry until
v0.2.0. TAB5_NO_EXFAT is CONFIG_FECKLESS_FATFS_EXFAT=n now; the README
says so. ffread.h's 64-bit offsets are unchanged: the FatFs is the same
exFAT FatFs, patched in the same three ways.

Built in m5tab5/ with ESP-IDF release/v6.1 and the component manager
off, against feckless-libs v0.3.0: `fatfs (feckless): exFAT`, no
warnings, 0x1bef60 bytes. `make -C m5tab5/test` passes. Not with
5.5.5, CI's default (fatfs itself was built with 5.5.5 in feckless-libs'
3002). `dependencies.lock` not updated. After applying: delete
m5tab5/components/fatfs and build/, and `rm sdkconfig`. Not on a Tab5.

### 0042 -- Aimless Moving Map is Errant Moving Map

Avoidant, Duplicitous as was, took the A; this took the E, and the
repository is errant-moving-map-for-m5tab5. The project is
errant_moving_map_for_m5tab5, so the image and the releases' files are
named errant_...; main/aimless.c is main/errant.c; the log tag, the
setup network (`Errant-` and four letters, one shorter than
`Aimless-`; portalweb.c spells it a letter at a time), the menuconfig menu and the
licences page's address say Errant. The two options are
CONFIG_ERRANT_TILE_BASE and CONFIG_ERRANT_PINNED_BUILD, and
main/sdkconfig.rename maps the old names to them, so an sdkconfig from
before keeps its values. Kept: the files on the card, .aimless.* --
waypoints, the last fix, the AssistNow database, the Wi-Fi locations,
the tile cache -- so a card written before is read as it was; and the
saved networks' NVS namespace, "defeatist", which is shared with the
player on purpose. The entries before this one keep the old name.

Built in m5tab5/ with ESP-IDF release/v6.1 and the component manager
off, against feckless-libs v0.3.0: no warnings, 0x1bef50 bytes. An
sdkconfig with CONFIG_AIMLESS_TILE_BASE set to a test address came out
of the build with CONFIG_ERRANT_TILE_BASE at that address, and the
image holds it, beside /sd/.aimless.waypoints.dat.
`make -C m5tab5/test` passes. Not on a Tab5.

### 0043 -- the map as an ELF on the feckless ABI, and a standalone .bin

Lothesome's, Unprofitable Mahjong's and Spurious's shape. `elf/` builds
main/'s sources -- the world tile and the BMI270 image embedded as before
-- into `errant_map.app.elf`, with mapcore and cJSON linked in and
everything else taken from a launcher: the feckless ABI's core list
(GPIO, UART and I2C devices since feckless-libs' 6002, for the GNSS and
the IMU), its storage section, version 2 with fast seek for ffread.c's
cluster maps, and its network section (6004). `app_main()` is the ELF's
and requires the ABI and both sections first.

The launcher's share moves to `main/standalone.c`, the .bin's app_main:
NVS (still not erased on a failure, as net_start() had it), the USB host
and storage, in Avoidant's order, then the embedded ELF. The map starts
the network itself: `wifi_init()` and `ethernet_init()` are the app's.
USB Ethernet now registers its class after the port is up, which the
drivers allow by cycling the port's power. wifijoin.c's PSK is the
network handler's `wifi_psk()` (6003), so the ELF takes nothing of Mbed
TLS. libversions.h moves to `elf/CMakeLists.txt`.

Every feckless component at v0.6.0, with feckless_abi,
feckless_abi_storage and feckless_abi_network. sdkconfig.defaults has
what feckless_abi requires and recommends, and CONFIG_HTTPD_WS_SUPPORT=y,
the one value the network section holds both sides to that was not
already the default here, and 16 lwIP sockets, which it recommends. CI
publishes the .elf beside the two .bins.

Built in m5tab5/ with ESP-IDF v6.1 and the component manager off,
against feckless-libs with 6001-6004: `feckless_abi: 212 symbols, all
in feckless_abi_v1 + feckless_abi_network_v1 + feckless_abi_storage_v2`,
an ELF of 154220 bytes (the world tile not fetched in that build), and
the .bin 0x1edec0, no warnings. `dependencies.lock` not updated; `rm
sdkconfig`. Not on a Tab5.

### 0044 -- cJSON into the ELF by the component manager's name for it

0043 named `cjson` in `ELF_COMPONENTS`. The component manager calls the
registry's component `espressif__cjson`; a requirement may use the short
name, but the ELF's link takes each one's target, and stopped at `No
rule to make target '__idf_cjson/fast'`. `elf/CMakeLists.txt` now takes
the build's component whose name ends in `cjson` (or IDF 5's `json`),
as Lothesome finds esp-dsp. 0043's build here had the component as
`cjson` in a scratch directory, with the manager off, which is why it
passed. Built so again with it as `espressif__cjson`: `feckless_abi:
212 symbols`, as before. Not on a Tab5.

### 0045 -- an RTL8152 in its CDC-ECM configuration, and 0043 on a Tab5

*0043 and 0044 on a Tab5*, the .elf run from the card through Avoidant
(its 0040, 0041): the board, the RX8130 (`tab5_rtc: RX8130 at 0x32`) and
the BMI270 (`imu: BMI270 at 0x68: configured`) through the core list's
I2C devices, the GNSS on its UART (`957 sentences/min`), the world
drawn, the radio up through the network section (`tab5_wifi: radio up,
station MAC ...`), a scan, the portal's access point and DHCP server
(`portal up: join Errant-3E78 and open http://192.168.4.1/`), closed by
touch and the radio down. USB Ethernet's class registered after the
port was up, as the drivers allow: `class registered late: cycling
VBUS`, and an attached adapter enumerated again (`USBH_CDC: New device
connected, address: 2`).

But in its first configuration: `iot_usbh_ecm: No ECM interface found
for device VID: 0BDA, PID: 8152, ignore it`. A Realtek RTL8152/8153
speaks CDC-ECM in its second, and the drivers ask the application which
to take, through `usbhost_set_config_select()`; Defeatist answers with
the network handler's `ethcfg_select()`, Errant never did -- so this was
so before 0043. `net_start()` now sets it before `wifi_init()`. The
drivers read it at each enumeration, and the class's cycle of the port
comes after, so an adapter already attached meets it.

On the radio going down, `E SD_HOST: sd_host_del_sdmmc_controller(417):
host controller with slot registered`: esp_hosted's teardown asking to
delete the SDMMC controller the card's slot shares, and refused. Not
new with 0043, as far as the code shows; the card stays mounted.

Built in m5tab5/ with ESP-IDF v6.1 and the component manager off:
`feckless_abi: 213 symbols`, one more (`usbhost_set_config_select`, in
the core list; `ethcfg_select()` is inline, so in the ELF). Not on a
Tab5.

### 0046 -- the network is the launcher's

feckless-libs' 6005: the board's owner brings the network up with
`feckless_net_start()`, as it does storage -- the saved networks
(Defeatist's list, as ever), Ethernet's class and the configuration
selector 0045 set, the radio's task -- before the USB port comes up, so
Ethernet no longer registers late and cycles the port. `net_start()`
here keeps the map's part, its policy: whether the radio is wanted, NTP,
the portal, set with `feckless_net_set_hooks()` and the launcher's USB
hook kept. `main/standalone.c` calls `feckless_net_start()` for the
.bin. Built in m5tab5/ with ESP-IDF v6.1 and the component manager off,
against 6005: `feckless_abi: 208 symbols, all in feckless_abi_v1 +
feckless_abi_network_v1 + feckless_abi_storage_v2` (wifi_init,
ethernet_init, wifistore_init and the USB calls gone,
feckless_net_started added), the .bin 0x1ee220. Needs a launcher with
6005, Avoidant's 0043; on one without, the map logs that the launcher
has not started the network, and has none. Not on a Tab5.


### 0047 -- the way back to the launcher

The settings panel's footer has **to launcher** at its right end, drawn and
taken only where `feckless_launcher_present()` says a launcher is above; a
tap calls `feckless_launcher_exit()`. In the boxed ELF both are the box's
(feckless-libs 9023): present is the launcher's answer from its own
partition table -- true under Avoidant, false for this firmware's .bin
flashed alone, true for it installed in a launcher's slot -- and exit ends
the map asking for the launcher. Avoidant's menu comes back of itself;
`standalone.c` reads the wish and calls its own `feckless_launcher_exit()`.
`launcher_present()` (M5Launcher's saved networks, launcher_import.c) is
another question and is untouched.

`uirow.c`'s `ui_panel_at()` returns `UI_PANEL_EXIT` for the footer's
right `UI_SP_EXIT_W`; `test/uirowtest.c` checks it and that it is clear of
close. `feckless_launcher`, already in the manifest for the shim's import,
joins the ELF's components and both builds; every feckless pin moves to
v0.13.0, the first with 9023.

*Checked:* `test/uirowtest.c` (114 checks); errant.c and standalone.c
compiled with ESP-IDF 6.1.1's compiler and component flags against
feckless-libs 9023's headers. *Not checked:* `idf.py build` (v0.13.0 is
not tagged yet); a board.


### 0048 -- a power off on a flat pack

The map reads the fuel gauge now -- `battery_init(tab5io_bus())` and
`battery_start()` after the accelerometer, both answered by the box
(feckless-libs' core exports) -- and `lowbatt_step()` in the main loop
copies Defeatist's guard: once a second, on the pack (a level read, not
on external power, not charging) and under 6300 mV, held for 30 s without
a break, it logs, says **Battery flat** on the panel, writes the last
position if the fix is fine (`lastfix_keep()`'s write, split out as
`lastfix_write()`, so the next boot starts where the map stopped and not
up to ten minutes back), waits 4 s for the words to be read, and ends
asking for a power off: `feckless_box_end_wish(1)` and `esp_restart()`,
the box's end. The hold rides out the dips a radio's transmit pulls; a
reading back over the line starts it again. Without a gauge the map runs
as it did.

The power off is the launcher's. Avoidant's 0059 already takes the wish.
`standalone.c` now does too: after the map ends asking for one, the
0x44 expander's P4 pulse -- ten writes 50 ms apart, Jinxed's
`power_off()` -- then deep sleep, for when external power holds the rail.

*Checked:* errant.c and standalone.c compiled with ESP-IDF 6.1.1's
compiler and component flags against feckless-libs v0.13.0's headers.
*Not checked:* `idf.py build`; a board, on a flat pack or otherwise.

### 0049 -- the README brought up to date

README.md last moved before 0043. It now says the map is an ELF in a
box, run by Avoidant or by the .bin's own launcher, what one build makes
and that it needs ESP-IDF 6.1; adds the flat-battery power off (0048),
the way back to the launcher (0047), the shared network store
(u-errant-0014), the RTL8152's configuration and USB hubs (u-errant-0015,
0016), and feckless-libs followed at main (u-errant-0017). No code.

### 0050 -- extracts for a country or state

`tools/plan_extracts.py`: original/plan-extracts.py, which original/
keeps unedited, with a region. `--region` takes an ISO code (PT, US-OR),
a country or state name ("Georgia" is the country, "Georgia, USA" the
state), or a GeoJSON file; `--list COUNTRY` prints a country's states.
Names and outlines are Natural Earth's 1:10m admin-0 and admin-1, public
domain, fetched once into ~/.cache/errant-map/ and never committed.

**The outline, not its box.** It goes to `pmtiles extract --region`,
so Chile is not mostly Argentina. The banding is the original's binary
search on `--dry-run`; each band gets the outline clipped to its
longitudes (Sutherland-Hodgman, two half-planes), written beside the
output as `<file>.geojson` so the printed commands run later as they
stand. Each archive's header box is then its own piece's, which is what
0005's dispatch reads. No buffer round the outline: pmtiles takes every
tile the outline touches, so a border road is in.

**--mainland** keeps the largest part and those within 2 degrees of it:
France without Reunion, Norway without Svalbard and Bouvet Island.
**--minzoom** makes one archive of a zoom range, so z6 and z12 (the
region and town names, the overview) come with z14. **--exfat** plans
one file of any size. Files are named for the code: `us-or_z14_00`.

Two fixes on the original's: `--pmtiles ~/pmtiles` was never expanded,
and the size was matched as "KB" while go-pmtiles prints "kB", so any
band under a megabyte stopped the plan.

Not on the device: a country is a hundred thousand tiles or more,
which tile by tile over Wi-Fi is hours and a load on the tile server;
the area cache (0026) is the device's answer for the next 27 km.

Host: planextractstest (38 checks), on made-up countries and a stand-in
pmtiles. Also run by hand: Natural Earth's real outlines looked up and
clipped, and pmtiles 1.28.0's `extract --region` on test/fixture.pmtiles
with a clipped outline. *Not checked:* a plan against a Protomaps build.

### 0051 -- the maps page

`web/index.html`, published to GitHub Pages by `.github/workflows/
pages.yml` (unprofitable-mahjong's, plus the outlines): 0050's job with
nothing to install. One self-contained page, no libraries.

**It is `pmtiles extract`, in the page.** The build's header and root
in one 16 KiB range request; the tile ids the region touches,
minZoom..14, sorted; the directories walked, a leaf fetched only when a
wanted id falls in its range, nearby leaves in one request; the tiles
found, by id. Then new archives: each content once, in the source's
order so its data is one forward pass of range requests (gaps under 64
KiB read through, 8 MiB at most, 4 at a time, written in order); runs
folded; directories as go-pmtiles optimizeDirectories builds them;
metadata the source's plus `errant:extract` (region, source, date).
`clustered` is set only when the layout is (a shared sea tile first met
out of order clears it). Gzip both ways through CompressionStream.

**The cover** is the outline's tiles at each zoom plus one ring round
them: edges by row, the inside by even-odd at each row's middle. The
ring is what pmtiles' cover of a border gets from touching, and it
covers the outlines' simplification (below), which strays up to 550 m.

**Splitting for FAT32** is by longitude, as 0050's: the bytes of each
z14 column (a shared tile once), cut greedily at 3.2 GB. A tile below
z14 goes in every file whose columns it overlaps. Each header's box is
the extent of the file's tiles with longitude held to its columns, so
neighbours meet at a tile edge and mapset_covers() asks the right file:
the test checks that for every tile.

**Saving.** Chromium (desktop from 86, Android from 132) has
showDirectoryPicker: the card's folder is chosen once and every file is
streamed into it. Firefox (111) and Safari (26) have createWritable only
on the origin private file system: each file is built there and handed
to a download from disk, one at a time, the last one cleared first.
Neither: in memory, with a warning. Writes are buffered to 8 MiB.

**The outlines** are Natural Earth 1:10m, as 0050's, made at deploy by
`tools/web_regions.py`: Douglas-Peucker at 0.005 degrees, 4 decimals,
one file each (Canada 0.7 MB) and an index (0.5 MB). Not committed; for
a local try they go to web/regions/, which git ignores. A GeoJSON file
or a box works without them.

**The source** defaults to Source Cooperative's mirror of the newest
Protomaps build, as Protomaps ask their bucket not be hotlinked; a
button probes the last 8 days of their daily builds as netremote.c
does. Either works only if it answers this page's origin (CORS), which
could not be checked from here.

Over 25 million tiles the page refuses (Canada at z6-14 is 11.9
million, about 3 s to cover): plan_extracts.py is for bigger.

Host: webextracttest (47 checks): the page's core under Node, the
fixture cut and read back by fetch_worldtile.py, and a made-up archive
with leaf directories split into files. Also run by hand: its output
through pmtiles 1.28.0 `verify` and `show`, split and with leaves; the
page in headless Chrome against a local range-serving copy of the
fixture, with the folder picker removed to take the download path, and
the result verified. *Not checked:* a real Protomaps build or mirror;
CORS on either; Firefox and Safari; a file written to a real card.

### 0052 -- the maps page dates its files

A download was named `us-or_z6-14.pmtiles`, so a newer cut could not be
told from an older one. Names now carry the date of the map data:
`us-or_z6-14_20261203.pmtiles`, `..._20261203_00.pmtiles` when split.
The date is the OpenStreetMap replication time Protomaps builds write
into their metadata (`planetiler:osm:osmosisreplicationtime`), else a
daily build's own name, else the day the cut was made. The map opens
every .pmtiles on the card, so an old cut left beside a new one is still
read: the README says to delete it.

Host: webextracttest, 5 checks more (dataDate()).

### 0053 -- newest archive first

Archives were asked in the order the card's directory listed them, so an
old world file copied on first answered for every tile, and newer state
cuts behind it were never read. That order is where FAT put each entry,
which after a deletion is not even the order they were copied.

Now mapset keeps its archives sorted by the date in each file's name,
newest first: the last run of exactly eight digits, digits on neither
side, that reads as YYYYMMDD with month 01-12 and day 01-31 --
`20261203.pmtiles` (a Protomaps daily build), `us-or_z6-14_20261203_00.pmtiles`
(0052's). A name with none is 0, older than any date, so an undated
world sits behind dated states. One date keeps the order added, so a
split cut's parts, and the card before the USB drive, stay as they were.
`mapset_add_dated()` inserts in place; `mapset_add()` is it with 0.
mapset_centre(), where the map looks before a fix, is the newest
archive's.

Only the order changes: every archive whose box covers a tile is still
asked until one has it, so a tile the newer file lacks still comes from
the older one. plan_extracts.py's names carry no date and sort as old
(0054 dates them).

Host: mapsettest (51 checks): names, the order, a full set, and the
fixture opened twice -- undated first, dated second -- with the tile
read from the dated one and the other not read at all. The whole suite
passes. Device: errant.c's two-line change not compiled here.

### 0054 -- plan_extracts.py dates its files too

0052 dated the maps page's files and 0053 orders the card by that date,
but plan_extracts.py still wrote `us-or_z14_00.pmtiles`, which 0053
counts as older than anything dated. Its default names now carry the
date as the page's do -- `us-or_z6-14_20261203_00.pmtiles`,
`z14_20261203_00.pmtiles` for the world -- found the same way
(web/index.html dataDate()): the OpenStreetMap replication time from
`pmtiles show --metadata`, else a daily build's name, else today.
`--prefix` still replaces the whole prefix, date and all.

Host: planextractstest, 43 checks (data_date() with stand-in pmtiles
that have the date, lack it, fail, or are missing). Also run by hand
with pmtiles 1.28.0 on the fixture, which has no date: today's.

### 0055 -- plan_extracts.py reads the index once

Each band's edge was found by binary search on `pmtiles extract
--dry-run`: up to nine runs a band, each reading the build's directories
afresh. For a state that was a few MB a run; for the world at z14 it
was every leaf directory dozens of times over -- gigabytes from the
tile server before a tile moved. It came from original/plan-extracts.py
and 0050 kept it.

Now one walk, as web/index.html's (0051): the header and root in one
16 KiB request, then only the leaf directories a wanted tile id can be
in, neighbours under 64 KiB apart in one request of at most 8 MiB, read
with fetch_worldtile.py's Source and directory(). The tiles' own lengths
are added up by z14 column -- a run counted once, on its first wanted
tile, and a shared content (the sea) once, by the clustered archive's
rule that a content is new when its offset passes every one before it
-- and the columns cut greedily under the target, as the page's
planFiles(). Bands meet at column edges and run to the edges of the
region, or of the world. The region's tiles are counted with the page's
cover(), one ring round the outline, so a band's estimate errs over what
`pmtiles extract --region` writes. pmtiles is now run only for the
extracts; the file names' date comes from the same read's metadata
instead of a `pmtiles show`.

The default source is Source Cooperative's mirror, as the page's: it was
a pinned Protomaps daily build, from their own bucket, which they ask
not to be hotlinked and which deletes daily builds within weeks.

Host: planextractstest, 59 checks: a made-up clustered archive with leaf
directories, shared tiles and runs, its world total exact, a region read
in a few requests from part of the index and within one shared tile of
the truth, the bands; a plan with a stand-in pmtiles that logs being run
only for the extracts and never --dry-run. Also by hand: real pmtiles
on the fixture, split and whole, and the cover of Oregon, Germany and
Texas from Natural Earth (under a second each).

### 0056 -- the maps page asks less of the server

Four things that fetched more than they needed to.

**Retry-After.** A 429 or 503 was retried after 1, 2 and 4 seconds,
whatever the server said. retryAfterMs() now waits as long as its
Retry-After asks, in seconds or as a date, never less than that backoff
and never more than five minutes; then the third retry gives up. The
status line says it is waiting. Other 4xx answers are still not retried.

**Saving again keeps what is there.** In Chromium a file already in the
chosen folder at exactly the size this one will be is a finished
earlier save -- a cancelled one is discarded by the writable's abort,
never left part-written -- so writeArchive()'s new skip(total) keeps it
and fetches no tile; the writable is only opened when the first byte is
written. A save cut short by a dropped connection, run again, fetches
only the files it had not finished.

**"Again" hands over the same file.** In Firefox and Safari the built
file is still in the private storage, so the second click offers it
again instead of building it again.

**Nothing is read on a visit.** The page read 16 KiB of the source on
every load, to show the build's date. It now reads it when the files
are worked out, or when the source box is changed.

Not changed: the firmware's own default tile server, Kconfig's
ERRANT_TILE_BASE, is still Protomaps' bucket. The mirror keeps one file,
v4.pmtiles, replaced in place each day, and netremote.c keys its tile
cache and its directory reads to the build's name; a name that never
changes would mix one day's directories with another's tile offsets.
That needs its own change, keyed to something that does change (the
archive's ETag or its metadata's date), before the mirror can be the
default there.

Host: webextracttest, 61 checks: Retry-After in seconds, as a date,
nonsense and too long; a stand-in fetch answering 429 then 206 (waited
7 s, asked twice) and 404 (asked once); a skipped file reading and
writing nothing. By hand in headless Chrome against a range-serving copy
of the fixture, counting requests: none on load; one for the plan, one
for the file, none for "Again" (the same bytes); one for a save to a
folder and none for the same save repeated.

### 0057 -- files over USB-C, beside the map

The standalone `.bin` starts feckless-libs' `feckless_console` (its 9030
and 9031, Avoidant's console moved there) once storage is up, on core 0
with the board while the map runs in its box on core 1. So the same
cable that flashes the Tab5 puts maps on its card without leaving the
map: Avoidant's web flasher (whose u-avoidant-0015 sends to any firmware
answering "CONSOLE feckless"), `sz --ymodem`, Tera Term. The commands
are the component's -- vols, ls, df, rb, sha256, rm, mkdir, echo,
version ("Errant Moving Map <version>") -- and one of this firmware's,
`reboot`, because the map opens the card's `.pmtiles` once, at its
start (errant.c scan_volume()); a file sent is used from the next.

The logs are left at their level (FCON_LOG_KEEP): the map's are what
this file's other entries read on the port. The console turns them off
while it answers a command and through a transfer, so neither tears the
other. The map's file I/O is through the box's calls on the same FatFs;
a transfer writes at background class through storage_writer, so the
map's tile reads are slowed while it runs, not stopped.

Not here: anything on the map's own screen while a file arrives. The
panel is the map's, in its box; the component's fcon_xfer_get() has the
state if a status-line note is wanted later. Run as an ELF from
Avoidant, the map has no console; Avoidant's takes the files.

**A manifest change: the next build re-resolves `dependencies.lock`**,
adding feckless_console; read its diff before committing it.

*Checked:* standalone.c compiled for the P4 at -Og, -Os and -O2, -Wall
-Wextra -Werror, against ESP-IDF 6.1.1's headers and feckless-libs with
9030 and 9031 -- which caught the title's buffer, too short for
"Errant Moving Map " and a 32-character version. The component's
receiver passes its lrzsz tests and Avoidant's send.mjs. *Not checked:*
`idf.py build`; a Tab5.

### 0058 -- standalone.c requires esp_app_format

0057's console title takes the version from esp_app_get_description(),
whose header, esp_app_desc.h, is esp_app_format's; standalone.c's
component did not name it, and the first real build stopped:
"esp_app_desc.h: No such file or directory". It is named now. 0057's
compile check passed because the scratch project it borrowed flags from
required esp_app_format itself -- a check that a component's own
requirements are enough has to compile with that component's flags.

*Not checked:* the build, here; the reported error is the one fixed.

### 0059 -- the maps page sends to the Tab5

Beside each file the page plans, "Send to the Tab5", and a picker for a
.pmtiles already on the computer: over Web Serial (Chrome and Edge 89,
Firefox 151, Chrome on Android 138), to the console 0057 runs beside the
map, or Avoidant's. The page asks `version` and reads the title as
Avoidant's flasher does (consoleTitle(): the CONSOLE feckless line, the
line before it that is not a log line), `vols` for the card and its
room, and `sha256 /sd/<name>`: the same digest as the file's and nothing
is sent. Otherwise `rb -gf /sd`, YMODEM-G, the Tab5's OK, and `sha256`
again to check what landed; then a button sends `reboot`, since the map
opens maps at its start.

The file is the one saved to a folder (its handle kept), the one built
in private storage, or built there now; it is read a piece at a time,
never held whole. So the sender is Avoidant's web/ymodem.js rewritten to
read from a Blob in 64 KiB pieces and, streaming, to write 64 blocks at
a time; and the digest is a SHA-256 of the page's own, FIPS 180-4,
because crypto.subtle hashes only what is in memory. Its own progress
bar and Cancel, which sends CAN; feckless_console's receiver leaves
nothing of a cut file.

Host: webymodemtest (45 checks with every receiver, 37 without
feckless_console's): the SHA-256 against Node's on lengths
across the padding edges, in uneven pieces, and over a 16 MB Blob; the
titles; and the sender against feckless_console's rx_host in YMODEM-G
and YMODEM and against lrzsz 0.12.21's rz, three files each, byte for
byte -- each receiver skipped, and said so, where it is not (CI's host
tests run before the build fetches the component). By hand in headless
Chrome with a stand-in Web Serial port answering as the console does:
built, sent, checked; sent again and skipped as the same; reboot.
*Not checked:* a real port, a Tab5, Firefox's Web Serial.

### 0060 -- the battery on the status line

The battery as words at the right end of the status line, as
Defeatist's status line has had since its 5285: `NO BATT` (no pack,
running from USB-C), `BATT` (no reading yet, so no made-up number),
`CHARGED` at 100% (Defeatist's 6012: never "CHRG 100%"), `CHRG N%`
while current flows in, `BATT N%` on the pack. Defeatist's colours --
green charging or full, red at 20% and under, dark grey with no pack --
on the black bar; on the amber or red bar of a doubtful fix they would
not read, so it is white there. Drawn first, and the rest of the line,
which was always cut at the right, now stops short of it.

The words are main/batttext.c, free of ESP-IDF and host-tested; the
readings are feckless_drivers' battery_pct(), battery_charging() and
battery_external(), the gauge 0048 already starts (s_batt, which moved
up beside the status line). No gauge: nothing drawn.

Host: batttexttest (13 checks): every case, the edges at 20% and 100%,
charging over low, no pack over everything, a short buffer. Device:
batttext.c and errant.c compiled for the P4 at -Og and -O2, -Wall
-Wextra -Werror, against ESP-IDF 6.1.1 (libversions.h, which the build
generates, stubbed). *Not checked:* a build, a Tab5.

### 0061 -- the language, chosen in settings

A language row at the top of the settings panel, as Defeatist has on its
BUILD tab (its 6015 and 6068), with Defeatist's seven: English, 简体中文,
日本語, Español, Português, Français, Italiano, and round again. Nothing
on the row is translated: its name stays the English "language", the
chip names the language in itself, and the note the one a tap moves to,
in itself too -- someone who lands in a language they cannot read finds
the top row and reads their own. It is first for that reason, ahead of
the original's rows (uirow.h).

The machinery is Defeatist's, cut to the screen: main/i18n.h's
`_()`, `N_()`, `_p()` and `same()`, the English as the key, and
tools/i18n.py extracting the marked literals into i18n/<locale>.yml and
compiling those into main/i18n_tab.c -- the translations one deflated
block of text, inflated once into PSRAM. Defeatist inflates it with the
ROM's tinfl, which a box cannot reach; here it is mapcore's
inflate_raw(), the tiles' own, already in the ELF. The web half
(`_in()`, Accept-Language) is kept for the setup portal to take up;
the browser remote's page generator is not, there being no such page.
This patch marks nothing yet: every lookup returns its key, and the
tables are empty. 0062 marks the screen.

The language is the one setting kept across a restart -- the others
are not, as the original's (uirow.h) -- a byte in NVS, "lang" in the
namespace "errant", as Defeatist keeps its own. The map reaches NVS
through the box (feckless-libs' u-feckless-0053), so it now requires
the ABI's NVS section (feckless_abi_require_nvs()), and standalone.c
names the namespace to the box and brings feckless_nvs_handler up over
the NVS it already opened -- only when that came up as it is, since
nvsh_init() erases a full partition, the wipe standalone.c declines. A
launcher that gives the box no NVS gives English at each start.

**A manifest change: the next build re-resolves `dependencies.lock`**,
adding feckless_abi_nvs; read its diff before committing it.

Host: i18ntest -- the table inflates, keys in strcmp order, every key in
every language comes back as its value or the English, a non-key as
itself, the language clamped, Accept-Language as Defeatist's -- and
`tools/i18n.py check` in `make -C test`. uirowtest passes with the row
added. Device: errant.c, i18n.c, i18n_tab.c and standalone.c compiled
for the P4 at -O2, -Wall -Werror, against ESP-IDF 6.1.1 and feckless-libs
at main (v0.13.5), the registry components the lock names stubbed where
a main/ source does not include them. *Not checked:* a build with the
component manager, the ELF's ABI check, a Tab5.

### 0062 -- the screen in seven languages

Every word the map draws for itself is marked and translated into the
six languages 0061 offers: the status line, the button row, the
settings rows, the saved points and licences pages, the setup box, the
boot messages and the screen-off hint -- 99 strings and 9 plurals. What
is not the map's stays as it is: place names and labels off the tiles,
SSIDs, a saved point's name (it is in the file, "pin 3" included), the
libraries on the licences page, the coordinates. So does what is the
same everywhere or is a name: z, HDOP, km/h, the Z of UTC, PPS, the
compass points, "Errant Moving Map", and the language row itself (0061).
The battery's words are Defeatist's translations of them.

A sentence is translated whole. Where the English put a word into a
sentence ("held %s until you change it", "following the sun - %s right
now", "backlight at %d%%%s") there are now two sentences, since the
word's form depends on the sentence in most of these languages; a line
built of parts (the status line, the portal's line with its countdown)
is built of parts that are each a sentence, with the old "   " between
them. A count is a plural (`_p()`): English gets "1 sat" for the first
time. The buffers the rows, the box and the status line are written into
are larger, for CJK's three bytes a character; a panel's heading pushes
the line beside it right when a translation is longer than the English.

trust.c, waypoints.c and batttext.c are host-tested and link no table,
so their words are marked `N_()` and go through a translator they are
handed (i18n.h's i18n_tr_t): trust_text_tr(), wp_target_text_tr() and
batttext_tr(), with errant.c handing them i18n_get. The old names keep
English -- the log's trust line among them, logs never being
translated.

Every character of every translation is in Ark12's table, the font the
firmware has built in: a first draft's 即 and 変 were not, and were
reworded (立刻, 切り替える). 0063 changes what is built in, and checks
again.

Host: i18ntest over the full table (1709 checks), and the translators in
batttexttest, trusttest and waypointstest. Device: every main/ source
compiled for the P4 at -O2, -Og and -Os, -Wall -Werror, against ESP-IDF
6.1.1 and feckless-libs at main (v0.13.5), the registry components the
lock names stubbed where a main/ source does not include them.
*Not checked:* a build with the component manager; a Tab5 -- the
translations want reading by people whose languages they are.

### 0063 -- the map's words built in, and the fonts from the card

The `.bin` stops carrying Ark12's whole table -- 32,334 glyphs, most of
them CJK -- and carries what Defeatist carries since its 8149 and 9007:
ark12_min (Latin through Extended-A) and a table of every character the
map's own words use in all seven languages, 362 glyphs, 11.6 KB
(main/uifont_tab.c, cut by tools/gen_uifont.py from the release's PSF2
files). `CONFIG_FECKLESS_GFX_FONT_FILES=y` (feckless-libs' 9026); the
ELF builds with the same sdkconfig, so ark12.h agrees on both sides.
standalone.c's link wraps fontfiles_glyph() (-Wl,--wrap), so gfx.c asks
uifont before the card's files: the settings, the status line and the
rest read in any language with no card at all.

Everything else -- a place name in Cyrillic, Greek, Hangul, Arabic, or
CJK beyond the translations' characters -- is drawn from the five PSF2
files in `/sd/.feckless/fonts`, Defeatist's directory, so a download in
either serves both. main/fonts.c is Defeatist's: on the card going in
it checks each file's size and SHA-256 against gfx_fontfiles.h, removes
a stale one, and loads the rest; when a character in no table is drawn
while a file is missing (gfx_font_wanted()), the map offers to fetch
them -- a box over the map, "Download fonts?", with what the missing
files weigh. Download fetches each from GFX_FONT_URL_BASE GFX_FONT_TAG,
the feckless release the build was made against, checks it, then the
licences beside them, and loads; the result is a line in the setup box.
Not now asks no more this boot. The box and the line are English on
purpose, as Defeatist's: the .bin builds the translations' glyphs in,
another launcher may not (0064 translates them). The prompt waits for an answer, and never
comes up over a panel or the setup box.

The fetch is feckless_fetch through the box -- the launcher's, over the
launcher's network -- so the map now requires the ABI's network section.
It does not wait for net_online(): in the box the map's network is
still absent.c's, down whatever the launcher's is, and the launcher
brings Wi-Fi up only when the app asks, which absent.c's
wifi_request_apply() never does. **From the `.bin` the download works
over USB Ethernet, which comes up by itself, and not over Wi-Fi**, and
says "could not connect" without it. Taking the network out of absent.c
-- feckless-libs answers it in a box now (u-feckless-0071, 0083) -- is
the change that makes it work over Wi-Fi too, and is not made here.

**The release must have the files.** GFX_FONT_TAG is the version of the
feckless_graphics_handler built, and feckless-libs' releases carry the
fonts from v0.13.5 (its 9027 and 9028); the lock still holds v0.13.2,
whose release has none. The next lock update -- this follows main --
moves it. After it, `./tools/gen_uifont.py` (its `check` names the
version), and commit main/uifont_tab.c with the lock.

The licences page lists Fusion Pixel, Cubic 11 and Galmuri when the
fonts are on the card (cmake/libversions.cmake): their glyphs are in the
.bin. **`sdkconfig.defaults` changed: `rm sdkconfig` before the next
build.**

Host: gen_uifont's `check` in `make -C test` (run-uifont), against
FECKLESS_GFX or managed_components/ after a build, and skipped, saying
so, where there is neither; every character of the YAML is in uifont or
ark12_min (gen_uifont lists any that is in no font: none). Device:
errant.c, fonts.c and i18n.c (ELF), standalone.c, uifont.c and
uifont_tab.c (.bin) compiled for the P4 at -O2, -Og and -Os, -Wall
-Werror, against ESP-IDF 6.1.1 and feckless-libs v0.13.5, the registry
components stubbed where a main/ source does not include them -- which
caught fonts.c's reason buffer, shorter than feckless_fetch_why()'s.
*Not checked:* the link and its wrap, the ELF's ABI check, a download,
a Tab5.

### 0064 -- the fonts prompt in the screen's language

The download prompt (0063) and the line its result leaves in the setup
box are translated, as the rest of the screen: "Download fonts?", the
line saying why, what the files weigh, the two buttons, and the four
results -- ten strings more, 109 in all. 0063 kept them English, as
Defeatist keeps its own, in case the language's glyphs were among what
was missing; but the .bin builds in every character of every
translation, and tools/gen_uifont.py reads these from the YAML like the
rest (386 glyphs now, 12.1 KB), so what can be missing is only a place
name's. The prompt's middle line is a sentence of its own and the size
one with its number in it, where 0063 had glued "about", the number and
"to the SD card." together. feckless_fetch_why()'s reason inside the
failure line stays English: it is feckless's text, and the log's. Under
another launcher, that launcher's fonts draw the prompt, as they draw
the rest of the screen.

Every character of every YAML value checked against ark12_min and
main/uifont_tab.c together: none missing. Each translation of the
prompt's lines measured against its 692 pixels; the French line was
shortened to fit. The result buffer is 192 bytes for CJK.

Host: `make -C test` (i18ntest over 109 strings, run-uifont against
v0.13.5). Device: errant.c, fonts.c, i18n_tab.c and uifont_tab.c
compiled for the P4 at -O2, -Og and -Os, -Wall -Werror, as 0063. *Not
checked:* a Tab5; the translations want native readers.

### 0065 -- a CardputerZero app, on CardputerZero/template

`cardputerzero/`: the map on M5Stack's CardputerZero (Raspberry Pi CM0,
aarch64 Linux, 320 x 170) with the Cap LoRa-1262's GNSS receiver, as an
app derived from CardputerZero/template at 477fa6d: its CMake presets and
BSP cross toolchain, LVGL 9.5 drawn by LVGL's fbdev driver into
`/dev/fb0` (an SDL simulator on a PC), its MVVM layers, title bar, nav
bar, help popup, evdev input and Debian/APPLaunch packaging. Nothing in
`m5tab5/` changes.

The map is m5tab5's, compiled again: `errant_map_engine` builds mapcore
and main/'s maptile, maplabel, mapset, mapview, lastfix and sun -- the
files `make -C m5tab5/test` builds on a PC -- with `SUBTILE_PX=512
COARSE_PX=512`: at the Tab5's 1280 a 320 px window is 570 m of ground at
z14 (mapconfig.h's own m/px table). `src/map/map_engine.cpp` is
errant.c's render_task() for the card on a std::thread (overview first,
then the nearest tile, take/draw/commit around one mutex) and its
compose, labels and marker into an RGB565 buffer; `draw.c` and a 5 x 7
font draw the overlay, since the place names go into the map buffer, not
LVGL. Labels go through maplabel_layout() unchanged with glyph_h 4: its
scales are 2 and 3, sized for Ark12. The marker is the Tab5's
proportions of a 170 px screen (5 px).

The template's parts, turned to the map: the model holds the page (map,
receiver), labels, full screen and the pan in thirds of the map; the
view model adds the status line, its fix state and the receiver page's
text. `MapScreen` shows the buffer in an lv_image under a one-line
status strip; `InfoScreen` the receiver. `app/map_controller.cpp` reads
the receiver on a 200 ms lv_timer, follows the fix, keeps the last fix
(the Tab5's lastfix format, in `~/.local/state/errant-map`) and turns
the template's dark mode at sunrise and sunset (main/sun.c), so the UI
theme and the map palette are one switch. The nav bar's 4-8 are exit,
recentre, day/night, full screen, receiver; the evdev map gains the
arrows, the Cardputer's `; , . /`, Enter, L and F.

`platform/gnss_receiver.cpp` follows the template's UART pattern (a
session that refuses a port the kernel console is on, reads off the LVGL
thread) with termios rather than libserialport: one port, one speed, no
library the BSP may lack. 115200 8N1 from the Cap's page; `/dev/serial0`
since the Cap's GPS is on GPIO14/15. Sentences go through main/nmea.h.

Identity per the template's customization skill: `errant_map`,
ErrantMap, `errant-map.conf` (`config/device/` is what the package puts
in /etc, with the receiver; `config/` the simulator's, without), the
icon `errant*.png`, store screenshots from the simulator on the fixture.
No systemd service: the map is opened from APPLaunch. `app-builder.json`
keeps the template's TODO placeholders for categories, author and share
code, and `APP_MAINTAINER` its placeholder: those are the publisher's.

`ctest` runs `errant_map_check`, the engine on the fixture with no LVGL:
a frame drawn, the marker at the centre, the night palette different.
Built and run in the simulator (the receiver fed through a pty), cross
built with the cp0-cross preset, and `cp0-cross-package` makes an arm64
.deb that passes the template's validator. Not run on a CardputerZero.

### 0066 -- maps downloaded on the CardputerZero

The maps page needs a browser with File System Access or Web Serial to
put files on a card; the CardputerZero has neither to count on, so the
app cuts its maps itself. Key M opens a download page: a square around
here (the fix, or the middle of the map; 10, 25, 50 or 100 km), or a
country or state found by typing, from the page's own published
`regions/` (tools/web_regions.py's index.json and outlines, cached in
`~/.cache/errant-map/regions`). Enter plans -- the build's header and
the directories the area needs, and the file's size, with a warning if
the card has less free -- and Enter again downloads into `~/maps`. The
file is opened on the running map (MapEngine::add_path now holds the
render off the archives while one is added, then redoes every tile with
no data), and with no fix the map goes to it.

`src/map/pmtiles_extract.cpp` is web/index.html's extract core in C++,
function for function: zxyToId, cover (edges, even-odd inside, one ring
round), wantedIds, parseDir/serializeDir, buildDirs (go-pmtiles' leaf
sizing), the header, collectTiles, writeArchive (contents once each in
source order, runs folded, clustered kept honest), gather's GAP and
CHUNK, dataDate, retryAfterMs, slug with an NFD-like fold from
Python's unicodedata for U+00C0-U+024F. Not ported: planFiles' split
under 4 GB, since the card is ext4 -- one file, as the page's exFAT
choice; and PARALLEL 4, since it runs on a worker thread one request at
a time. kMaxTiles is 4e6 rather than 25e6, for 512 MB. Writes go to
`.part`, renamed when whole; a file already there at exactly the size is
kept and nothing fetched (the page's 0056); a cancel or a failure leaves
nothing.

`src/map/map_fetch.cpp` is the page's region search (code, name, start,
part; "state, country"; countries first, bigger first), polygonsOf,
and a plan/download pair; `src/map/mini_json.cpp` reads the JSON (cJSON
is the Tab5's managed component, not here). `src/net/http_client.cpp`
is libcurl -- in the BSP sysroot, libcurl4t64 on the device -- with the
page's retry rules: a 429 or 503 waits its Retry-After, others 1, 2, 4
s; a 200 to a range request is refused, since it cannot be read in
pieces. `app/map_downloader.cpp` is the page's state machine (browse,
planning, ready, fetching, done, error) on a worker, fed to the view
model on a timer; `view/screens/download_screen.cpp` shows it. evdev
now maps every letter, the digits, space, backspace, '-' and the
apostrophe, for the search. `tools/errant_map_fetch.cpp` is the same
from a shell (`--list`, `--region`, `--around`), installed beside the
app. app-builder.json: network true, version 0.2.0.

errant_map_check runs webextracttest.js's own cases (ids, the cover of
a box, a sliver, a hole, mainland, dates, retry waits), the region
search, and the fixture cut through Fetch, every tile compared with the
source through mapcore's reader, the second download kept, a cancel
leaving nothing. By hand: the page's own JavaScript wantedIds and the
port's gave the same 1675 ids for an irregular polygon with a hole and
an island at z6-13; errant_map_fetch and the page in the simulator ran
against a local range server serving the fixture and a made-up
regions/, through a 429 with Retry-After, a server ignoring ranges, and
the region list cached and offline. The real Source Cooperative mirror
and the published regions/ were not reachable from where this was
built; not run on a CardputerZero.

### 0067 -- the CardputerZero package built by GitHub

`.github/workflows/cardputerzero.yml`: two jobs on ubuntu-24.04. `test`
installs the simulator's libraries and runs errant_map_check (the map
and the extract on the fixture) through ctest; `package` runs the
template's own `cmake --workflow --preset cp0-cross-package` with the
runner's g++-aarch64-linux-gnu (13.3) and cmake 4.5.1 from PyPI --
what 0065 and 0066 were built with; the template wants 3.31 at least
and the runner's own may be on either side -- then the template's
validate_app_builder.cmake on the .deb, build provenance as main.yml
has it (not on pull requests, which a fork cannot be given the
permissions for), and the .deb as the run's artifact.

Runs on pushes and pull requests touching cardputerzero/, the map code
it builds from m5tab5/ (main/, components/mapcore/, the fixture), or
the workflow; on every v* tag (path filters are not evaluated for tag
pushes), where it adds the .deb to the tag's release with
action-gh-release, beside main.yml's firmware -- whichever finishes
first makes the release, the other adds to it; and by hand for any
ref, releasing only to an existing tag, main.yml's check. The BSP
(about 400 MB) and LVGL are fetched by each configure, not cached.

The package's version stays `project()`'s, not the tag's. Both jobs'
commands were run in a fresh clone with nothing cached, the BSP
downloaded from CardputerZero's release, and actionlint passes; the
workflow itself has not run on GitHub.

### 0068 -- the receiver found as M5Stack's GPS app finds it

0065 guessed the receiver's port from the Raspberry Pi's defaults
(`/dev/serial0`) and never powered it. M5Stack's own GPS app for the
Cap (CardputerZero/Cap-LoRa-1262-GPS, 0.1.x: linux_serial_backend.cpp,
ext5v_power.cpp, gps_model.cpp) does it differently, and now so does
this, step for step:

- The Cap is powered from the board's external 5 V output, the
  LED-class `/sys/class/leds/ext_5v_out`: read, set to 1 if 0, 150 ms to
  settle, put back on close; one already on is the system's and left.
  Without it the port is silent. `gnss_power=` names it; empty leaves it.
- The port is `/dev/ttyS0` (the device configuration's default),
  opened read-only, `flock` and `TIOCEXCL`, raw 115200 8N1.
- A console on the port is looked for in `/proc/consoles` as well as
  `/proc/cmdline`.
- Presence is told by what arrives, as the app's model does, with its
  3 s for stale (was 5): no receiver opened (console, power, port --
  each its own status line); no bytes; bytes but no sentence nmea_parse()
  takes; sentences stopped; then the fix. The receiver counts bytes,
  sentences and rejected lines for the receiver page. A receiver that
  failed to power or open is tried again every 10 s (the app retries on
  Enter).

One deliberate difference: the app runs as root through a sudo rule for
the gpio group, only to write ext_5v_out. The map downloads from the
network and keeps its files in `~`, so it stays the user's: the package
installs `/usr/lib/udev/rules.d/60-errant-map-ext5v.rules`, giving the
gpio group write on that one attribute, and a postinst that reloads and
triggers it at once (CPack's CONTROL_EXTRA, beside conffiles).

Checked in the simulator with a pty and a file for the switch: off
turned on and put back, on left on, a missing switch, silence, garbage,
NMEA, and a port another process holds (refused, retried 10 s later);
`udevadm verify` passes the rule; the arm64 .deb has the rule, an
executable postinst and the new defaults, and passes the template's
validator. Not run on a CardputerZero: whether the rule's chgrp lands
before the map starts on a cold boot is the thing to watch. Version
0.2.1.

With it, the repository's new name, errant-moving-map: the download
page's default region list is the Pages site under it
(sudrien.github.io/errant-moving-map/regions/), since project Pages do
not follow a rename, and the links, the attestation commands and the
Tab5's about text name it too.

### 0069 -- the CardputerZero app in the Tab5's seven languages; words, not icons

The app's screen text, through the Tab5's own i18n: main/i18n.h and
i18n.c built unchanged into `errant_i18n` (its non-ESP path already
mallocs), with this app's table, `cardputerzero/src/i18n/i18n_tab.c`,
compiled from `cardputerzero/i18n/<locale>.yml`. The language is LANG
as the app was started -- nothing in the template sets it -- read
first thing in main() and matched by i18n_from_accept_language() once
`ll_CC.codeset@mod` is made `ll-CC`, so the same rules as the Tab5's web
pages: pt-BR and pt-PT both Portuguese, zh-TW and zh-HK English rather
than Simplified, C and POSIX English. src/i18n/tr.h wraps the C header
for C++ and adds tr::format().

tools/i18n.py gains `--src` (repeatable), `--yml` and `--out`, and
scans .cpp and .hpp under a source tree; without them it is what it was
-- main/ alone, the same YAML header, and `extract` and `compile` leave
every Tab5 file byte for byte. Another tree's YAML header names its own
command. `ctest` runs `check` for the app as m5tab5/test's make does
for the Tab5.

83 strings and 5 plurals, all six languages. Where the Tab5 already
says the same thing its word is used (recentre, day, night, no fix,
altitude). Strings built with + became whole formats, since word order
is the language's; the toasts' "Hold %s to exit" and "Saved to %s"
split at the %s around the highlighted part. Left English: the app's
name, key caps, units, HDOP, file names, and the detail of a network or
receiver error (from libcurl, the extract or the port), shown after a
translated lead.

The nav bar's five icons are short words in the screen's language --
exit, recentre, night/day (what 6 switches to, as the sun and moon did),
full screen, receiver -- in 58 px buttons whose centres stay over keys
4 to 8 (the template's offsets put its 32 px icons' centres at 54, 109,
162, 213, 266 px; the new offsets do the same for the wider buttons).
IconButton::fit_label() makes the label the button's width, centred,
ending in ... past it. The five Phosphor constants 0065 added for the
icons are gone; the template's own stay.

Laid out for the device's font: Noto Sans CJK's line is about 1.45 its
size. The download page's search line is 25 px and it shows three rows;
the receiver page is 11 px text and scrolls with up and down
(info_scroll_subject); the status line has its own short count ("9
sat", not the Tab5's "9 satellites") and the pan mark at its start, so
a long line loses the clock's seconds instead.

The simulator draws in that font where a Linux desktop has it
(fonts-noto-cjk), so a translation can be checked off the device: the
desktop's load_standard_font() takes the device's path, or Debian's
Bold for Medium. That needed the device's 64 KB render-thread stack
(lv_conf_cm0.h) in lv_conf_desktop.h, which had 32: FreeType's CFF
glyph loading overflowed it, a crash in FT_Load_Glyph. The SDL window's
title, still the template's, is Errant Map. `\h` in ERRANT_KEYS is HELP.

Every language rendered in the simulator -- the map panned, the
receiver page, the download page, the help popup on both pages (the
popup from a throwaway build that screenshots the top layer) -- and
four too-long words shortened. Version 0.3.0. Not run on a CardputerZero.

### 0070 -- the CardputerZero package versioned by the tag

v0.2.1 was tagged on 0069 and its release got ErrantMap_0.3.0: 0067's
workflow took the version from `project()`, which 0069 had raised, and
said to raise it by hand. The repository's tags version everything,
the Tab5's firmware included, so the package now follows them: on a tag
(pushed, or named in a manual run), the package job stamps vX.Y.Z's
X.Y.Z into its own checkout's `project()` and app-builder.json -- the
template's validator holds those two and the .deb's name to agree --
and a suffix, vX.Y.Z-pre1, becomes the Debian revision in place of rev1
(APP_DEBIAN_REVISION, set by a first configure and kept by the workflow
preset's): ErrantMap_X.Y.Z_pre1_arm64.deb, version X.Y.Z-pre1. A tag of
any other shape fails the job. Branches and pull requests build with
the files' version, now 0.2.1, the newest tag's.

The step's script, taken out of the YAML, run for v0.2.1, v0.3.0-pre1,
v0.2 and a branch; the whole package job for both good tags and for a
branch, each .deb named and versioned as above and passing the
validator, which still refuses a name with the wrong version;
actionlint.
The workflow itself has still not run on GitHub.

### 0072 -- the CardputerZero's keys: ESC by name, the rest by number

The receiver and download pages had a hint row of key names -- "ESC
Map", "M Get maps", "UP/DN Choose", "ENTER Go" -- where the map page has
words over keys 4 to 8. Now every page has the five words, and the only
key named is ESC, in the key colour (an LVGL recolour) beside the word
on 4, which does what ESC does. Key 4's button is 80 px rather than 58,
the flex row's offsets moved so each centre stays over its key.

- Receiver: *map, up, down,* -, *get maps*.
- Download: *back, up, down, size, go*. The nav callbacks reach the
  downloader through a view-model intent, `dl_key_subject`
  (`DownloadKey`), set and cleared per press; 7 goes round the sizes.
  Digits are no longer typed into the search -- no region's name or
  code has one -- so 4 to 8 always go to the nav bar.
- Gone: M, C and F as letters, and the shortcut-hint mode. Enter still
  recentres and L still toggles labels; the arrows still pan.
- "NO MAPS: M" is "NO MAPS: 8, then 8"; the download page says "8
  downloads to ..." and "(7)" beside the square; the help popup's rows
  are numbers. New strings in all six languages; French *exit* is *fin*,
  to fit beside ESC.
- The simulator's ERRANT_KEYS now pass what the shortcut controller
  leaves to the nav bar, as real keys go, so 4 to 8 can be scripted.

### 0073 -- the CardputerZero's configuration: /etc, then the user's over it

Day/night is saved to ~/.config/errant-map/errant-map.conf, a file
holding only `dark_mode`. Once it existed it was read instead of
/etc/errant-map.conf, so gnss_device= and gnss_power= were empty and the
map said NO GNSS RECEIVER with the Cap on. Now /etc is read and the
user's file laid over it, and the log says what came of both.

### 0074 -- the CardputerZero's nav words: no ESC, each over its key

- No "ESC" in the bar. Exit is ESC held 3 s on the map (it was 0.7 s,
  or 4), the usual convention, so the map's 4 has no word and no action.
- The words were spread by a flex row with nudges, and drifted up to
  8 px off their keys, more as words changed. Each button is now placed
  absolutely, 54 px wide, centred on its key: 54, 109, 162, 213, 266 px.
- Words short enough for one line at that width in every language:
  *centre, full, GPS, maps*.

### 0075 -- maps as a grid of pieces, one per zoom-8 tile

A download was one file of zooms 6 to 14 for its area: held whole in a
plan (the CM0's cap was four million tiles), part-written lost on a
dropout, and on the Tab5 one of 16 archive slots, each found by opening
it and reading its header box. Only 14 (the map), 12 (overview, towns)
and 6 (region names) are read.

Now a download is pieces: one file per zoom-8 tile the area touches,
holding every zoom-12 and zoom-14 tile under it -- 4,352 at most -- and
one small zoom-6 file for the area's names.

- **Names** (`m5tab5/main/mapgrid.h`): `8-41-89_12-14_20261203.pmtiles`,
  the zoom-8 tile, the zooms held ('-' between), the data's date. In
  `8/<x>/`: FAT32 allows 65,534 entries a folder and such a name takes
  four, so 16,000 or so in one folder against the world's 65,536; by
  column, 256 folders of at most 256 pieces (512 with two dates).
- **Lookup**: a tile at z >= 8 is in piece (x >> (z-8), y >> (z-8)); the
  table of pieces is listed once from the folders, sorted, binary
  searched; newer date wins. Six are open at once, least recently used
  closed, each with a 32 KB directory buffer that grows if needed
  (`maparchive_open_cap`; the archives' 256 KB start would be 2 MB each).
  `mapset.c` asks the grid first, the archives after; `mapset_count`
  counts both. The io (open by path, close) is the caller's: FatFs on
  the Tab5, ifstream on the CM0.
- **Whole pieces**: a piece holds all its tile, not the area's part, so
  it is the same file whichever download brought it, and a neighbouring
  state's download does not cut it down. A 10 km square is therefore a
  whole piece or a few.
- **Resume**: pieces are written one at a time through `.part`, kept as
  they finish and handed to the map as they land; a piece already there
  at its size is skipped, so repeating a download carries on.
- Pieces anywhere but `8/<x>/` open as ordinary archives (0076 finds
  them flat as well). The maps page and `plan_extracts.py` still write
  banded files here; 0076 moves them over.

### 0076 -- every route makes grid pieces

0075 had the CardputerZero alone making pieces. Now the maps page and
`plan_extracts.py` make the same ones: the same cells (the area's
zoom-14 cover, by zoom-8 tile), the same names, the same folders, the
names file `<stem>_6_<date>.pmtiles` at the top.

- **The page** (`gridCells`, `gridIds`, `planPieces`): planFiles' bands,
  the zoom choice and the FAT32/exFAT choice are gone. Saving to a
  folder makes `8/<x>/` and skips pieces already there whole. "Send to
  the Tab5" sends a piece to `8/<x>/<name>`: feckless_console's YMODEM
  makes the folders a path names. "Send all" sends every file in turn.
  Browsers without folder access download flat.
- **Flat pieces**: so those downloads work as they are, both devices take
  a piece's name in the maps folder or card root too (mapgrid_cell_t
  `flat`); opened by its name rather than `8/<x>/<name>`.
- **plan_extracts.py** writes the pieces itself: `pmtiles extract` takes
  a run of zooms and cannot leave 13 out. It keeps the one walk of the
  index (0055) -- only the leaves a wanted id can be in -- then reads the
  tiles in source order, neighbours in one request (GAP, CHUNK), and
  writes header, gzipped root (leaves if the root would pass 16 KiB),
  metadata and clustered contents through `.part`. A file already there
  at its size is skipped before anything is fetched. The world goes a
  column at a time: 256 pieces, about 1.1 million ids. No `pmtiles`
  needed; `--zoom`, `--minzoom`, `--target`, `--exfat`, `--prefix` and
  `--pmtiles` are gone, `--out` is new.
- Tests: webextracttest.js cuts the fixture to a piece and a made-up
  z6/z12-14 archive to two pieces and a names file, each tile in its
  file and only there, zoom 13 in none; planextractstest.py collects one
  piece reading part of the index, writes Oregon's pieces from a made-up
  build, checks every tile's place and a sample byte for byte through
  fetch_worldtile.py, and a second run keeps every file.

### 0077 -- around here is the four nearest pieces

Three ways to get maps now: the world (a planet build, downloaded by
hand and copied whole to an exFAT card -- opened as any archive), a
named region (its pieces), and around a place. That last was
a square 10 to 100 km across, which became whatever pieces it touched:
often one, with the place near its edge or corner, so the screen showed
the end of the map right after the download.

Now it is the 2 x 2 zoom-8 tiles whose middle is nearest: the corner
nearest the place, floor(x - 0.5) and floor(y - 0.5) at zoom 8, and the
tiles round it -- so the place is at least a quarter tile (some 27 km)
from every edge. x wraps at the antimeridian; y is held off the poles.
The same in all three: map_fetch.cpp around_cells(), the page's
aroundCells() ("Where I am" asks the browser's geolocation, or type a
place), plan_extracts.py --around. A Job carries the cells; its outline
is their box, for the names file.

The CardputerZero's key 7 (the square's size) and its word are gone;
the download page's row says "the 4 nearest pieces". errant_map_fetch
--around takes LAT,LON.

### 0080 -- a piece is the same bytes whichever run made it

A file already there at exactly its size is kept (0075, 0076). But
every file's metadata had the time it was made and the region asked
for, gzipped with the rest: a second run a second later made a file a
byte or two different, and fetched it all again -- CI's runs are seconds
apart and caught it; the tests here had run within one second. And
Michigan's border pieces would have been fetched again for Ohio.

Now no file says when it was made (the name has the data's date), and a
piece's metadata says only its source; the names file keeps its region.
The same in plan_extracts.py, map_fetch.cpp and the page's
extractMeta(). planextractstest.py and errant_map_check run the second
download 1.1 s after the first.

### 0083 -- the store's rules: no udev RUN; errant-map_<version>_arm64.deb

The AppStore's install-path policy (CardputerZero/packages,
install_path_policy.py) rejects udev rules with RUN, PROGRAM or
IMPORT{program}: they run commands as root. 0068's
60-errant-map-ext5v.rules was two RUNs, chgrp and chmod on
ext_5v_out/brightness, and udev cannot give a sysfs attribute a group
any other way. The policy allows usr/lib/tmpfiles.d/<package>.conf, and
systemd-tmpfiles' `z` sets a path's mode and group: now
`z /sys/class/leds/ext_5v_out/brightness 0664 root gpio -`, applied at
boot and by postinst (`systemd-tmpfiles --create`). Should the LED
device appear after systemd-tmpfiles-setup, the group is not set and the
map says it cannot switch the Cap's power, as before 0068.

The package is `errant-map`, its file errant-map_<version>_arm64.deb
(APP_DEBIAN_PACKAGE_NAME), not ErrantMap from the display name; the
CMake project and app-builder.json's package_name stay errant_map, as
the template's validator requires. project() is 0.3.0 with
app-builder.json. app-builder.json's store gains locales: title and
summary in the six other languages. The store's script passes the new
.deb and rejects the old.

### 0116 -- the CardputerZero's title line is the Store's; its arrows red

As Lothesome Audio Analyzer's (its 0058 and 0059), whose titlebar.cpp and
`store_assets/` these are: the CardputerZero Store's top bar
(CardputerZero/launcher, cp0_lvgl's `UIAppTopBar`, ca86b12). 20 px, black
by day and by night; the title in the Store's gold; Ethernet's mark and
Wi-Fi's four bars, each only when connected; the clock and the battery on
the Store's tabs, at 55 %, "--" with no battery, pale yellow while
charging, blinking under 3 %.

Not Lothesome's: the arrows are red (#FF3333), not the title's gold, and
which show on which page is the map's own, as before. Day stays: only the
title line is black in it.

The 10 px given back go to the content, 120 px rather than 110: more map,
and most of a line more on the GPS and licences pages. The lists keep
their rows.

*Checked:* ctest; the simulator on every page (`tools/screenshots.sh`).
*Not checked:* a CardputerZero -- the clock, battery and Wi-Fi there,
which the desktop fakes.

### 0118 -- the CardputerZero's brightness keys

Fn + U and Fn + I, dimmer and brighter, on every page. The launcher
does this on its own pages, but pauses its keys while an app runs, and
the kernel only reports them (KEY_BRIGHTNESSDOWN, KEY_BRIGHTNESSUP).

`src/platform/backlight.cpp` writes `/sys/class/backlight/backlight`,
the launcher's path, in the launcher's steps: 10 to 100 % in tens, from
whatever is in force. A toast says the level. Held, they go on: the two
keys whose evdev repeats are let through.

**No permission of ours.** The file is root's, but Raspberry Pi OS's own
raspberrypi-sys-mods (60-backlight.rules) gives it to the video group.
Debian's brightnessctl and brightness-udev would add nothing here. A
write refused is a toast, and the reason in the log.

**Not kept across a restart.** The launcher sets its own saved level as
it starts; its configuration is not written here.

*Checked:* ctest, with `backlight_check` new (the workflow builds it);
the simulator on plain files (`ERRANT_BACKLIGHT`); linux_input.cpp's
device half compiled on the host. *Not checked:* a CardputerZero -- the
keys' codes, the repeat, the group on its image.

### 0119 -- the CardputerZero's Sym and Shift

With Sym the CardputerZero's keyboard sends codes borrowed from other
keys, and no Shift: 39, a US keyboard's `;`, for `#`. Defeatist Music
Player learnt it on a board (its c7a005d); here a `-`, `'`, `.` or `,`
in the region search or a point's name did nothing, or typed something
else. They are read by M5Stack's own map now
(m5stack/m5stack-linux-dtoverlays, `tca8418_keypad_m5stack_keymap.map`),
on the board's keyboard alone, which is the one on I2C.

Shift was not read at all, so a point could not be named with a capital
but in the simulator. A key lets go as what it pressed as, though Shift
may have been let go of first.

*Checked:* linux_input.cpp's device half on the host against LVGL 9.5,
a pipe for the keyboard: all 32 marks, Shift, and a USB keyboard's `;`
and `.` as they were. *Not checked:* a CardputerZero; the whole build.

### 0120 -- a -suffix tag is a prerelease

A `v0.3.0-pre1` tag made a full release, which GitHub showed as the
latest: neither main.yml nor cardputerzero.yml said otherwise.
Both do now. One would not be enough: whichever finishes first makes the
release, and if the other then failed it would stay as made.

The CardputerZero's package was 0.3.0-pre1, which is after 0.3.0 to apt,
so who had it was never offered 0.3.0. It is 0.3.0~pre1 now, before it, as
Defeatist Music Player's; its file keeps its name, as GitHub changes a ~.
The template's validator takes a ~ too.

*Checked:* the workflow's own version step for v0.9.0-pre1, the arm64
package built with it (0.9.0~pre1), and the validator; `dpkg
--compare-versions` puts it before 0.9.0. *Not checked:* the workflows on
GitHub.

### 0121 -- ESC held 3 s exits, on every page of the CardputerZero's

On every page: held 3 s it exits, from help, a page's list or while typing
too. It was from the map alone, with a toast. Half a second
in, "Hold ESC for 3s to exit." is drawn over whatever is shown: the
CardputerZero Store's card, to Defeatist Music Player's numbers (its 9050).

`src/view/widgets/exit_card.cpp` is the card and what ESC is doing, the same
file in Errant, Lothesome, Spurious, Updoit and Ipdoit. ESC's own work --
back, clear, cancel -- is done when it is let go, so holding it does not do
that first; let go after the card is up, it does nothing. A tap where there
is nowhere to go back to shows the card, until a key.
Leaving while a map downloads cancels it, as closing always did: whole
pieces are kept, the one in progress is not.

The string is new, in Defeatist's words for it; "Hold %s to exit" is gone.

*Checked:* in the simulator, by real key presses: held 1.2 s and let go,
tapped, held 2.6 s (still running) and 3.4 s (gone), on the map, the
points and download pages with letters typed, and in help; ctest. *Not checked:* a
CardputerZero.

### 0122 -- Noto Sans CJK and AlibabaPuHuiTi, depended on

The CardputerZero's package named no font, and without Noto Sans CJK its
Chinese and Japanese were boxes. It depends on `fonts-noto-cjk` now, and on
`applaunch`, the launcher, as no Debian package has AlibabaPuHuiTi.

`asset_manager.cpp` asked the device for Noto's Medium, which is in Debian's
`fonts-noto-cjk-extra`; it takes Bold, which `fonts-noto-cjk` has, where
there is no Medium, and AlibabaPuHuiTi where there is no Noto.

*Checked:* the simulator in
Japanese with Noto and its -extra, with Noto as the package brings it (Bold
is what loads), with AlibabaPuHuiTi alone, and with neither; the arm64 package builds, with both in Depends, and passes the
validator. *Not checked:* a CardputerZero.

### 0123 -- held keys go on, and keyboards come and go, on the CardputerZero

A key held did nothing more on the board, the brightness keys included. The
app waited for the keyboard's own repeats, and M5Stack's overlays do not set
`keypad,autorepeat` (m5stack-linux-dtoverlays, `scripts/kbd-serial/README.md`),
so there are none. `linux_input.cpp` makes them on a timer, after 500 ms and
then every 50, the launcher's numbers, and leaves out a USB keyboard's own.

Up and down go on, and Backspace where a name or a search is typed. Not on
the points page, where a second Backspace removes the point, nor the map's
arrows, a third of the map each. Which keys go on is `ShortcutController::repeats()`'s
to say, asked before a key is acted on and at each repeat, so that one which
leaves a page does nothing on the next.

A USB keyboard plugged in while it runs is taken, and one pulled out let go,
its key with it: Defeatist Music Player's watch on `/dev/input`.

*Checked:* `input_check`, new in ctest: the board's side of `linux_input.cpp`
on pipes for devices, also not as root; the simulator and the arm64 package
build. *Not checked:* a CardputerZero, or which keys go on page by page there.

### 0124 -- the nav bar's buttons out of the simulator's key group

In the simulator ENTER on the map went full screen and straight back: buttons
join the keypad's default group, and ENTER let go clicks the focused one, key
4's, which is the same `centre_or_fullscreen()`. Ipdoit's 78fcb27 and Updoit's
f2d388f found it. The device has no group, so it was the simulator's alone.

*Checked:* the simulator under Xvfb, ENTER pressed twice, before and after.

### 0125 -- names on the map without their accents, not with '?'

The CardputerZero draws place names in a 5 x 7 font of ASCII, and each letter
with a mark was a '?': Orl?ans, ??d?. They lose the mark now: Orleans, Lodz.
The table is the region search's, `kLatin`, moved to `src/map/latin.c` for both.
U+00C0 to U+024F, so not Vietnamese's own letters; other scripts are '?' still.

*Checked:* `errant_map_check`, longer, fails without this; ctest. *Not
checked:* a real map; a CardputerZero.

### 0126 -- the CardputerZero's package, installed and started before a release

CI installs the `.deb` with apt on Debian 13, arm64, as Defeatist Music
Player's does: `Depends` is written by hand, with `SHLIBDEPS` off, and a library
it left out was found by whoever installed it. Each program's libraries and
symbols are looked up (`ldd -r`), and the app is started: with no screen it
reads `/etc` and stops at the display. The release waits for it, a job of its
own now, and the version written back into main waits for the release.

*Checked:* the job's script, on this commit's arm64 package under qemu over
the BSP's libraries, apt's part left out: it passes, and with libcurl hidden it
fails; actionlint. *Not checked:* the workflow, on GitHub.

## The `umode` branch

The map as an app in a box: RISC-V user mode, one block of PSRAM that the
PMP grants it and nothing else, every call out of it an `ecall` the
launcher checks -- feckless-libs' `umode` branch (`feckless_umode`,
`feckless_box_libc`, `feckless_box_calls`), run by Avoidant's `umode`
branch. Numbered `u-errant-NNNN` (CLAUDE.md). Spurious's reader and
Defeatist's player are there already; this is the map's turn.

### u-errant-0001 -- opens the branch: what is known

Nothing built by this patch: the numbering (CLAUDE.md), and where the map
stands, counted from a real link -- main/'s sources as they are, linked
for a box against feckless-libs' umode branch at u-feckless-0061 (ESP-IDF
6.1.1, riscv32-esp-elf 15.2.0).

The map's ELF imports 148 names once the part of libc a boxed app carries
itself is linked in. A box answers 75 of them: the panel, gfx, touch, the
backlight, the RTC, storage (FatFs with fast seek, stdio, the storage
handler), threads, FreeRTOS's locks, time, the log. The other 73:

| what | names | so, until a box answers it |
|---|---|---|
| the network handler: `feckless_net_*`, `net_*`, `wifi_*`, `wifistore_*` | 19 | no radio, no saved networks |
| esp_http_client and the certificate bundle | 10 | no remote tiles |
| esp_http_server | 10 | no setup portal |
| lwIP sockets, `close` | 7 | no portal DNS |
| esp_netif, `esp_wifi_get_mac` | 6 | no access point for the portal |
| esp_partition, `esp_ota_get_running_partition` | 7 | nothing imported from M5Launcher |
| the UART driver | 6 | no GNSS |
| I2C devices | 5 | no accelerometer |
| GPIO: a pin's configuration and its interrupt | 3 | no PPS count |

Three of those are not calls a box can simply pass on. The portal's
handlers (`httpd_register_uri_handler()`), the network's hooks
(`feckless_net_set_hooks()`) and the PPS interrupt
(`gpio_isr_handler_add()`) are the app's functions called by the
launcher, and a launcher must never call into a box in machine mode: each
needs the launcher to run the app's function in a window, as it runs a
thread's.

The order intended: the map in a box with all 73 absent (u-errant-0002);
then the box's side in feckless-libs, the drivers first -- UART, I2C
devices, GPIO -- since without the UART the map has no position; then the
network.

**Memory.** The map's four 1280 px tiles are 13.1 MB, the world at boot
3.3 MB more, the render scratch, the coarse tiles and the Wi-Fi table
about 2 MB. Avoidant's box is the largest free PSRAM block less 2 MB, at
most 16 MB (its u-avoidant-0001): the tiles fit, the world does not, and
what is left after them is thin. Its limit is its own and wants raising
for the map.

### u-errant-0002 -- boxed: the map in a box, offline first

`m5tab5/boxed/`, a project of its own, as Defeatist's is: the map, main/'s
sources, built into an ELF for a feckless box (`feckless_abi_box_elf()`).
Its README says how to build it and what to look for. The firmware does
not build it.

- **The sources are main/'s, by path.** The project needs its own
  manifest (feckless-libs' umode branch), which main/'s pinned one cannot
  be, so it has its own `main` component listing ../../main's sources;
  its CMakeLists.txt reads main/CMakeLists.txt and stops the configure if
  the two lists differ, so a source added there cannot quietly become an
  import here. The world tile and the BMI270 image are fetched into its
  own build directory by the same two tools, and `Kconfig.projbuild` is
  main/'s by `rsource`.
- **One change to main/:** `app_main()` in errant.c requires the box
  (`feckless_abi_require_box()`) in place of the network section when
  built with `ERRANT_BOXED`, which only boxed/ defines. A launcher that
  would run this ELF trusted has no `feckless_abi_box_v1` and refuses it.
- **`boxed/main/absent.c`** is u-errant-0001's 73 names, every one a
  library's, defined in the app to fail the way the map already copes
  with: the network not started and never up, no UART driver, nothing at
  the BMI270's address, no GPIO, no partitions. So the boxed map is the
  offline map without a receiver: archives on the card or a USB drive,
  touch, the RTC, the last saved position. Each name comes out of
  absent.c when a box answers it.
- **No privileged instruction.** The disassembly has nine CSR accesses,
  all `csrs`/`csrsi fflags` (the FPU's flags, a user CSR), and no `ecall`
  of its own.

*Checked:* an ESP-IDF 6.1.1 build of `boxed/` with riscv32-esp-elf
15.2.0, the `elf` target, against feckless-libs' umode branch at
u-feckless-0061: both checks pass --

    -- feckless_abi: 75 symbols, all in feckless_abi_v1 + feckless_abi_box_v1 + feckless_abi_storage_v2
    -- feckless_box_libc: boxed, 75 imports, none of them in-app names, all answered by the box

with no warnings. The image is 183 KB of code and rodata and 27 KB of
data and bss (the world tile not fetched in that build: the session
cannot reach its host; the BMI270 image was, 8192 bytes). The registry is
not reachable from the session either, so its components came from GitHub
with the component manager off -- esp-hosted-mcu at v3.0.10, the others
at their repositories' heads (idf-extra-components, esp-iot-solution,
esp-bsp, esp-usb, esp-protocols, esp-wifi-remote, Sudrien/esp_usbh_asix)
-- each linked to what its manifest names, since without the manager
nothing else does.

*Not checked:* a board; ../elf/ and the firmware with the `#ifdef` in
errant.c (it is inert without `ERRANT_BOXED`); this project's
`dependencies.lock`, which the first configure with the component manager
writes, and whose diff is to be read before it is committed; whether
Avoidant's box holds the map (u-errant-0001's arithmetic says barely).

### u-errant-0003 -- boxed: the receiver and the accelerometer are the box's

feckless-libs' u-feckless-0062 answers a UART, I2C devices and a pin's
configuration in a box, so `boxed/main/absent.c` loses the six UART
calls, the five I2C calls and `gpio_config()`: the boxed map reads the
real receiver on UART1 (GPIO6/7) and the real BMI270 at 0x68, both of
which that patch's deny lists leave to an app. No source of the map's
changes.

Still absent: the network (52 names), flash partitions (7), and the two
GPIO interrupt calls -- so no PPS count. `gnss_start()` already logs
that and goes on (`PPS on GPIO51: ...; counting none`); `trust.c` then
judges the clock from the fix and the RTC without the pulse.

In a box the GNSS thread's `uart_read_bytes(…, 20 ms)` is a host call
each time, about fifty a second; the IMU's reads likewise. Neither is
drawn-per-pixel work, and nothing was changed for it.

*Checked:* the same build as u-errant-0002, against feckless-libs' umode
branch with u-feckless-0062 applied:

    -- feckless_abi: 87 symbols, all in feckless_abi_v1 + feckless_abi_box_v1 + feckless_abi_storage_v2
    -- feckless_box_libc: boxed, 87 imports, none of them in-app names, all answered by the box

*Not checked:* a board. **Needs u-feckless-0062 pushed first**: against
the branch without it, boxcheck fails this build on the twelve names.

### u-errant-0004 -- boxed: a quiet configure

The first configure of `boxed/` with the component manager said

    CMake Warning at managed_components/feckless_abi_network/CMakeLists.txt:92 (message):
      feckless_abi_network: CONFIG_ESP_HTTPS_SERVER_ENABLE=y is needed by a
      launcher: the section's feckless_https_start() calls httpd_ssl_start()

It is feckless-libs' 8004 check, and by its own comment not an error for
an app: a launcher without the option fails to link, an app links no
server. The map's `sdkconfig.defaults` predates the check (main/ is on
v0.6.1), and the session's builds had it too, filtered out of what was
read. `boxed/CMakeLists.txt` now adds `CONFIG_ESP_HTTPS_SERVER_ENABLE=y`
to the defaults it already writes for this project, as Avoidant and
Defeatist have it; the map's own defaults are not touched. An existing
`boxed/sdkconfig` keeps the old value: remove it once.

*Checked:* a clean configure of `boxed/` has no CMake warning and the
option set; the `elf` target builds, 87 imports, all answered. Not on a
board.

### u-errant-0005 -- one build: the boxed ELF, and a .bin whose launcher boxes it

`boxed/` goes. It was a second project, as Defeatist's is, so that the
map's manifest could stay on a tag; what is wanted on this branch is
Spurious's and Lothesome's shape instead -- **one build**. `idf.py build`
in `m5tab5/` now makes

    build/errant_map.app.elf                  the map, for a box
    build/errant_moving_map_for_m5tab5.bin    a launcher that runs it in one

and nothing else builds the map: there is no trusted ELF on this branch.

- **`main/idf_component.yml`**: every feckless pin is feckless-libs'
  `umode` branch (was v0.6.1); `feckless_box_libc`, `feckless_umode` and
  `feckless_box_calls` added; ESP-IDF 6.1 or later. The committed
  `dependencies.lock` predates this and is re-resolved by the first
  build.
- **`elf/CMakeLists.txt`**: `feckless_abi_box_elf()`, so the ELF carries
  the box's part of libc and both checks run. `main/CMakeLists.txt`
  copies the ELF from `build/elf/` to beside the .bin.
- **`main/absent.c`**, moved from `boxed/main/`, and `errant.c`'s
  `app_main()` requires the box, no longer the network section: the
  `ERRANT_BOXED` switch is gone with the build that did not define it.
- **`main/standalone.c` is the launcher, whole.** NVS, the bus, USB,
  storage and the network as before; then the panel, gfx and touch, on
  core 0, so the panel's interrupts are there (Lothesome's
  u-lothesome-0004); then the box -- the largest free PSRAM block less
  2 MB, at most 24 MB, a 64 KB stack -- `feckless_umode_load()` with
  `feckless_box_calls_v1()`'s table, and `feckless_umode_app_run_on(app,
  1)`. It no longer calls `feckless_abi_run()`, which refuses a boxed ELF.
  The network is still started, though a box cannot ask for it yet.
- **`sdkconfig.defaults`**: `CONFIG_BOOTLOADER_REGION_PROTECTION_ENABLE=n`,
  which feckless_umode stops the configure without, and
  `CONFIG_ESP_HTTPS_SERVER_ENABLE=y`, which a launcher of the network
  section needs to link (u-errant-0004's warning, now this firmware's
  own). **`rm sdkconfig`** once.
- **The workflow** builds with ESP-IDF v6.1 by default; 5.5.5 no longer
  builds this branch.
- CLAUDE.md's paragraph on the branch says the above in place of what
  u-errant-0001 wrote.

*Checked:* a clean ESP-IDF 6.1.1 build of `m5tab5/` (`all`, as
`idf.py build` runs), riscv32-esp-elf 15.2.0, against feckless-libs'
umode branch at 7b9c5fe:

    -- feckless_abi: 87 symbols, all in feckless_abi_v1 + feckless_abi_box_v1 + feckless_abi_storage_v2
    -- feckless_box_libc: boxed, 87 imports, none of them in-app names, all answered by the box
    errant_moving_map_for_m5tab5.bin binary size 0x1aa0a0 bytes. Smallest app partition is 0x300000 bytes. 0x155f60 bytes (45%) free.

no warnings; `build/errant_map.app.elf` is byte for byte
`build/elf/errant_map.app.elf`, 194740 bytes, with no privileged
instruction (nine `fflags` accesses). The .bin holds the ELF, the box's
calls and `feckless_umode_app_run_on`. Host tests pass. Built with the
component manager off and the registry's components from GitHub
(u-errant-0002's list); the world tile's host is not reachable from the
session, so that build embeds an empty one.

*Not checked:* a board; a build with the component manager, which writes
the new lock; `idf.py merge-bin` and the workflow's run. What a board's
log should show: `standalone: the map in a box of N KB` (N near 24576
if the PSRAM is free), `=== Errant Moving Map ===`, `gnss: UART1 at
38400 baud`, and `the launcher has not started the network` from
absent.c; `standalone: the map ended: ...` only if it stops.

### u-errant-0006 -- the manifest names feckless_nvs_handler

u-errant-0005's first build with the component manager stopped at the
configure:

    Failed to resolve component 'feckless_nvs_handler' required by component
    'feckless_box_calls': unknown name.

feckless_box_calls requires its sibling by name (a boxed app's NVS,
u-feckless-0053), and a sibling required by name is only fetched if the
app's manifest names it; 0005 added the box's three components and not
this one. `main/idf_component.yml` now has it, on the `umode` branch
with the rest.

Not seen by 0005's check because the session's build, with the component
manager off, was given every feckless component in one directory, named
or not. This build was given only the fourteen the manifest names: the
error reproduces without the entry and is gone with it. Read across the
same fourteen, no other sibling is required and unnamed
(`feckless_camera` is optional to feckless_box_calls, and not wanted).

*Checked:* a clean ESP-IDF 6.1.1 build of `m5tab5/` with only the
manifest's feckless components available: both of the ELF's checks pass
(87 imports) and the .bin links, 0x1aa0b0 bytes. *Not checked:* a build
with the component manager; a board. The lock gains the component.

### u-errant-0007 -- feckless_box_libc out of the firmware's link

With 0006 the component manager's build configured, compiled, and
stopped at the .bin's link:

    multiple definition of `stderr'; esp-idf/esp_libc/libesp_libc.a(picolibc_init.c.obj): first defined here
    multiple definition of `strerror'; ... libfeckless_box_libc.a(box_string.c.obj): first defined here

and the same for `stdin`, `stdout`, `fgetc`, `getc`, `fputc`, `putc`.
feckless_box_libc is the part of libc a boxed app carries in its own ELF;
elf/ links it there. But one manifest serves both builds, so the
component manager makes it a requirement of `main` in the firmware too,
and ESP-IDF links every component of a build into the executable. Its
objects are then taken wherever they come first for a symbol the
firmware uses, and the toolchain's libc is pulled as well for the rest.
Spurious's and Lothesome's .bins have the same component in the same
place and link only because nothing in them asks for those names; this
one has the network.

`m5tab5/CMakeLists.txt` now takes feckless_box_libc off the firmware's
executable and off every component of that build that names it, after
`project()`. The ELF's build is elf/'s own project and is not touched:
its two checks still pass, and it is where the library goes.

The session's build has no component manager, so nothing put the library
in the firmware and 0005 linked. *Checked* by adding it to
standalone.c's requirements, as the manager does: the eight errors above
reproduce exactly, and with this patch that build links, with no object
of `libfeckless_box_libc.a` in the map. Then the tree as it is: a clean
ESP-IDF 6.1.1 build, the ELF 87 imports all answered, the .bin 0x1aa100
bytes, no warnings. *Not checked:* a build with the component manager;
a board.

This is a property of the library more than of the map -- "built into
the app, never into a launcher", its CMakeLists.txt says -- and
feckless-libs could keep itself out of a firmware's link for every app.
Until it does, this.

### u-errant-0008 -- 0007's workaround out

feckless-libs' u-feckless-0063 (cfa96c9) has feckless_box_libc keep
itself out of any build that is not an ELF's: its sources become one
empty file there, and it links nothing. u-errant-0007's block at the end
of `m5tab5/CMakeLists.txt`, which stripped the library from the
firmware's link, is therefore taken out. Nothing else changes.

*Checked:* ESP-IDF 6.1.1, component manager off, only the manifest's
feckless components, against feckless-libs at cfa96c9, with the library
in the firmware's requirements as the manager puts it: the configure says
`feckless_box_libc: not an ELF's build, so nothing of it is linked`, the
ELF passes both checks (87 imports) and the .bin links with no multiple
definition. *Not checked:* a build with the component manager; a board.
**Needs the lock to record cfa96c9 or later**: against an older
feckless-libs this brings 0007's link errors back.

### u-errant-0009 -- the ELF's ExternalProject names its install prefix

CMake 4.5 warns at every configure (policy CMP0225, new in 4.5):

    ExternalProject_Add(errant_elf) uses the default configure command
    without a CMAKE_INSTALL_PREFIX.

Unset, the policy keeps the old behaviour: the ELF's configure gets no
prefix, so CMake's default, `/usr/local`. Set NEW, it gets
`<INSTALL_DIR>`, the place in the build tree ExternalProject keeps for
it. `main/CMakeLists.txt` now passes `-DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>`
itself; ExternalProject warns only when the caller names no prefix, so
it is quiet, and every CMake from 3.16 up does the same thing. Nothing is
installed (`INSTALL_COMMAND ""`), so the only change is the prefix
itself, which also goes on the ELF build's `find_*()` search path: an
empty directory.

*Checked:* the condition read from CMake's current ExternalProject.cmake
(the warning is given only when no CMAKE_INSTALL_PREFIX is in the
arguments); a clean ESP-IDF 6.1.1 build with CMake 3.28, component
manager off, the ELF build's cache showing
`CMAKE_INSTALL_PREFIX=.../esp-idf/main/errant_elf-prefix`, its output as
before. *Not checked:* CMake 4.5 itself, which the session has no copy
of (4.4.5 is the newest it can install); a board.

### u-errant-0010 -- CMP0225 for ESP-IDF's own ExternalProject

After the ELF's ExternalProject named its prefix, CMake 4.5 still warned
once per configure, for ESP-IDF's:

    ExternalProject_Add(bootloader) uses the default configure command without
    a CMAKE_INSTALL_PREFIX.
      /opt/esp-idf/6.1/esp-idf/components/bootloader/project_include.cmake:127

That call is ESP-IDF's, and a `cmake_policy(SET CMP0225 NEW)` in the
project does not reach it: CMake runs a function with the policies in
force where it was defined, and ESP-IDF's `project()` and
`idf_build_process()` are defined in project.cmake after its own
`cmake_minimum_required(VERSION 3.22)`, which leaves CMP0225 unset. What
does reach it is `CMAKE_POLICY_DEFAULT_CMP0225`, the default that
`cmake_minimum_required()` gives a policy newer than its version. So
`m5tab5/CMakeLists.txt`, `m5tab5/elf/CMakeLists.txt` set it to NEW after their own `cmake_minimum_required()` and
before project.cmake. NEW passes `CMAKE_INSTALL_PREFIX=<INSTALL_DIR>` to
the bootloader's configure; its install step is empty, so nothing else
changes. Older CMake ignores the variable.

*Checked*, on ESP-IDF 6.1.1 with CMake 4.4 (the newest the session can
install; it has no CMP0225), by the same route with CMP0168: a
`cmake_policy(SET … NEW)` before `project()` leaves it unset at the
bootloader's ExternalProject call, and `CMAKE_POLICY_DEFAULT_CMP0168` set
before project.cmake makes it NEW there. Then the change itself: every
project configures with CMake 3.28 and 4.4 without warnings, and the
firmware builds as before. *Not checked:* CMake 4.5; a board.

### u-errant-0011 -- CONFIG_ESP_HTTP_CLIENT_SAVE_RESPONSE_HEADERS

The configure stopped:

    CMake Error at managed_components/feckless_abi_network/CMakeLists.txt:88 (message):
      feckless_abi_network: the network section needs
        CONFIG_ESP_HTTP_CLIENT_SAVE_RESPONSE_HEADERS=y (esp_http_client_get_response_header)

feckless-libs' u-feckless-0073 (02b8013) makes a boxed app's HTTP client
the launcher's. The box doesn't call the app's event handler, so the
app reads response headers through
`esp_http_client_get_response_header()`, which ESP-IDF has only with this option. The network section's check
was added with it. Defeatist set it in u-defeatist-0044; this firmware
didn't. `sdkconfig.defaults` now sets it, with ESP-IDF's default limit
of 10 kept headers. **`rm sdkconfig`.**

Also: this file carried a merge's conflict markers around u-errant-0007
to 0010 (an empty side against those entries, from 81e9347). The
markers are gone; the entries are as they were.

*Checked:* the option name against the section's check. *Not checked:*
the build, which is the user's; a board.

### u-errant-0012 -- a long tile draw pauses for its core's tick

*On a Tab5* (b655f09, boxed), a few tiles in:

    W feckless_umode: 3 windows of 30 ms or more without a host call; the longest 646 ms on core 1, ending at a call to xQueueSemaphoreTake ...
    errant: tile 14/4392/6060 in 782 ms from card: drawn (28758 -> 40758 bytes)
    errant: tile 14/4393/6060 in 666 ms from card: drawn ...
    Guru Meditation Error: Core  1 panic'ed (Interrupt wdt timeout on CPU1).
    MEPC: feckless_umode_trap_entry (umode.S:759)

A window (drawing with no host call) holds interrupts off on its core
(u-feckless-0017), so core 1's tick doesn't run. The interrupt watchdog
checks core 1's tick from core 0 at ESP-IDF's 300 ms timeout, so a
window of about 300 to 600 ms panics, depending on where the feed fell.
646 ms got through once, and the next tile's window didn't. A z14 tile
was all one window: inflate, then each layer's decode and raster pass.
Defeatist met the same panic with software JPEG (feckless-libs'
box_image.c).

`maptile.c` now calls `maprender_breathe()` after the inflate, after
each layer's decode and its flush, and every 128 parts drawn (in
`maprender_points()` too). It is weak and empty there, for the host
tests. `errant.c`'s is `vTaskDelay(0)`, which in a box is a host call:
the window ends, the tick and anything else pending on core 1 run, and
drawing goes on. A delay of 0 only yields, so a tile costs a few
dozen host calls more. The watchdog's timeout is not raised. It still
catches a real hang, and on this board a long window starves more than
the watchdog.

*Checked:* `make -C m5tab5/test`, every test passing (maptiletest 101
checks, with the empty hook). *Not checked:* an ESP-IDF build; a board.
What to look for: tiles still drawn at about the same times, no panic,
and `feckless_umode`'s window lines with the longest well under 300 ms
while tiles draw. If one stays long, its "ending at a call to ... from
0x..." pc names the stretch that still needs a pause.

### u-errant-0013 -- import saved Wi-Fi from an alternate launcher

The map reads Defeatist's saved-network list ("defeatist", 0046) but had no
way to fill it when an alternate launcher (M5Launcher) is what is installed
alongside. feckless-libs' `feckless_shim_import` (u-feckless-0089), the
import lifted out of Defeatist, now runs on the map's shim too:
`standalone.c` calls `feckless_shim_import_launcher_wifi("defeatist")` right
after `feckless_net_start()` and before the radio, guarded by NVS having
come up. It does nothing unless such a launcher booted the map from a table
slot and no network is saved yet, then reads that launcher's config.conf,
recovers its key from its own image and saves the owner's passphrases to
the shared list. Into "defeatist" on purpose, as everything the map saves
and reads is, so a network imported here is known to Defeatist too.

The manifest pins `feckless_shim_import` and, because it requires it by
name, `feckless_launcher` (as u-errant-0006 does for feckless_nvs_handler);
`espressif/cjson` was already pinned. `idf.py update-dependencies` moves the
lock.

*Checked:* the call's placement (NVS up, card mounted, before the radio)
and the manifest pins. *Not checked:* an ESP-IDF build (needs the pins
resolved); a board.

### u-errant-0014 -- the saved networks move to the app-neutral store

The map read the fleet's shared network list under the "defeatist"
namespace (0046). `standalone.c` now passes `nvs_ns = NULL` (feckless-libs'
shared `WIFISTORE_NS`, u-feckless-0090) and `migrate_from_ns = "defeatist"`,
so the list is the app-neutral store and the old "defeatist" one is moved in
once. A network joined in any firmware on the board is still known here; the
import added in u-errant-0013 saves into the same shared store.

*Checked:* the struct passes NULL + the old namespace. *Not checked:* an
ESP-IDF build; a board.

### u-errant-0015 -- enable USB configuration selection (RTL8152 Ethernet)

The map does USB Ethernet, but its sdkconfig never set
`CONFIG_USB_HOST_ENABLE_ENUM_FILTER_CALLBACK`, so `usbhost`'s enumeration
filter was compiled out and `usbhost_set_config_select()` did nothing. A
Realtek RTL8152/8153 dongle stayed in configuration 1 (its vendor protocol)
instead of being moved to its CDC-ECM configuration (feckless_net ->
ethcfg.h), and the ECM driver reported `No ECM interface found ... ignore
it` -- the dongle never got an IP. defeatist, avoidant and jinxed already
set this; the map now does too. (feckless-libs' u-feckless-0094 logs a
warning at boot when it is off, which is how this surfaced.) **rm sdkconfig.**

*Checked:* the option name against usbhost.c's `#ifdef`. *Not checked:* an
ESP-IDF build; an RTL8152 on a board.

### u-errant-0016 -- external USB hub support

The map's sdkconfig never enabled external USB hub support, so plugging a hub
(or a composite adapter that presents an internal hub) gave `HUB: External
Hubs support disabled, Hub device was not initialized` and the device behind
it never came up. defeatist, avoidant, jinxed, spurious and mahjong all set
this; the map now does too.

    CONFIG_USB_HOST_HUBS_SUPPORTED=y
    CONFIG_USB_HOST_HUB_MULTI_LEVEL=y

**rm sdkconfig.**

*Checked:* the option names against the fleet's sdkconfigs. *Not checked:* an
ESP-IDF build; a hub on a board.

### u-errant-0017 -- feckless-libs followed at main

feckless-libs has one branch now, main (its 9029); `v0.13.x` is deleted, so
a build pinned to it no longer resolves. The 16 feckless pins in
`m5tab5/main/idf_component.yml` go from `version: "v0.13.x"` to
`version: "main"`.

**A manifest change: the next build re-resolves `dependencies.lock`.** It
should move every feckless component from 7e35ac0 to main's head (v0.13.2,
aac2260 at the time of writing); read the rest of its diff before
committing it. *Not checked:* the re-resolve, a build.
