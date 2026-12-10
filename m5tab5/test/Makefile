# Host tests. Run from anywhere:  make -C test
#
# maptiletest: components/mapcore and main/maptile.c against
# fixture.pmtiles, which make_fixture.py writes (committed, so only a C
# compiler is needed here).
#
# nmeatest: main/nmea.h, the GNSS module's sentences.
#
# mapviewtest: main/mapset.c and main/mapview.c -- the grid placed, filled,
# moved and composed into the 1280 x 720 window -- on the fixture.
#
# tilesrctest: main/tilecache.c and main/tilesrc.c -- the cache's files,
# and the order tiles are looked for in -- with the fixture as the network.
#
# builddatetest: main/builddate.h, the dates daily builds are named for.
#
# portalwebtest: main/portalweb.c and main/dnsreply.c, the setup portal's
# form and DNS -- the code that reads bytes from anyone in radio range.
#
# launcherkeytest: main/launcherkey.c, M5Launcher's saved passwords
# decrypted and its key found in a firmware image.
#
# suntest: main/sun.c, sunrise and sunset against astral's, and the
# day/night question asked of them.
#
# uirowtest: main/uirow.c, where the buttons, the pan squares, the wake
# zone and the panels are, and what a touch hits.
#
# waypointstest: main/waypoints.c, saved points and the original's file.
#
# worldtiletest: tools/fetch_worldtile.py's walk of an archive against
# mapcore's, on the fixture, and main/worldtile.c's drawing and placing.
# Needs python3 as well as the compiler.
#
# lastfixtest: main/lastfix.c, the original's /lastfix.bin.
#
# areatest: main/area.c, the area cache's walk, against the fixture.
#
# aoptest: main/ubx.c and main/aop.c, AssistNow Autonomous -- UBX frames
# picked out of an NMEA stream, captured and walked, and the original's
# /aopdb.bin.
#
# maplabeltest: main/maplabel.c, names collected from the fixture and laid
# out over the window -- rank order, collisions, the map band, UTF-8 cuts.
#
# placestest: main/places.c, the status line's place names, and
# tilesrc_fetch() and maprender_points(), which feed it, on the fixture.
#
# motiontest: main/motion.c, the receiver's rate by speed and the parked
# dim, and main/handling.c, the accelerometer's part in it (0032).
#
# bmi270tooltest: tools/fetch_bmi270_config.py on made-up sources -- the
# accelerometer's configuration image, taken out and checked (0032).
# Needs python3.
#
# mapgridtest: main/mapgrid.c's pieces by zoom-8 tile, found by name in
# their column folders, newest kept, a few open at once (0075).
#
# mapsettest: main/mapset.c's order, newest first by the date in a file's
# name, undated last (0053).
#
# planextractstest: tools/plan_extracts.py on made-up countries and a
# stand-in pmtiles -- outlines clipped to bands, names and codes looked
# up, the plan's bands (0050). Needs python3.
#
# webextracttest: web/index.html's extract, its core run under Node (18 or newer)
# on the fixture and a made-up archive split into files (0051). Needs
# node; fetch_worldtile.py reads its result back.
#
# tab5sendtest: tools/tab5_send.py's YMODEM sender, plan_extracts.py
# --send's, against feckless_console's receiver as below.
#
# webymodemtest: web/index.html's sending to the Tab5 (0059): its SHA-256
# against Node's, and its YMODEM sender against feckless_console's
# receiver (FECKLESS_CONSOLE=<component dir>, or managed_components/
# after a build) and lrzsz's rz, each where it is. Needs node.
#
# batttexttest: main/batttext.c, the battery's words on the status line,
# Defeatist's (0060).
#
# trusttest: main/trust.c, the consistency checks on the GNSS solution
# (0033).
#
# wifiloctest: main/wifiloc.c, Wi-Fi positioning's survey, estimate, file
# rows and timing (0035).
#
# i18ntest: main/i18n.c over the committed main/i18n_tab.c -- the text
# inflated with mapcore's inflate_raw(), every key found, the language
# clamped, Accept-Language read (0061). And tools/i18n.py check: the
# YAML and the table agree with the source. Needs python3.
#
# uifont: tools/gen_uifont.py check -- main/uifont_tab.c holds every
# character of the screen's words in every language, from the fonts of
# the feckless_graphics_handler the build uses (FECKLESS_GFX=<component
# dir>, or managed_components/ after a build); skipped, and said so,
# where there is none (0063). Needs python3.
#
# -fno-sanitize=shift: raster.c converts to fixed point with
# `v << RS_FRAC_BITS` on signed values that can be negative (geometry
# outside the tile). That is undefined in C11 and does the arithmetic
# thing on every compiler this builds with, GCC on RISC-V included; it is
# mapcore's, unchanged from original/, so the test tolerates it rather
# than the port editing it.
#
# SPDX-License-Identifier: MIT

CC ?= cc
CORE := ../components/mapcore
INC  := -I../main -I$(CORE)/include
CFLAGS  := -std=c11 -g -O1 -Wall -Wextra -Werror \
           -fsanitize=address,undefined -fno-sanitize-recover=all \
           -fno-omit-frame-pointer -fno-sanitize=shift $(INC)
LDFLAGS := -fsanitize=address,undefined -fno-sanitize=shift -lm

CORE_SRCS := $(CORE)/src/inflate.c $(CORE)/src/mvt.c $(CORE)/src/pmtiles.c \
             $(CORE)/src/raster.c $(CORE)/src/style.c $(CORE)/src/tile_grid.c

# maptile.c collects labels into maplabel.c's sets (0029).
TILE_SRCS := ../main/maptile.c ../main/maplabel.c
TILE_DEPS := $(TILE_SRCS) ../main/maptile.h ../main/maplabel.h

all: run-maptile run-nmea run-mapview run-tilesrc run-builddate run-portalweb run-launcherkey run-sun run-uirow run-waypoints run-worldtile run-dlpiece run-lastfix run-area run-aop run-maplabel run-places run-motion run-bmi270tool run-batttext run-mapset run-mapgrid run-planextracts run-webextract run-webymodem run-tab5send run-trust run-wifiloc run-i18n run-uifont

maptiletest: maptiletest.c $(TILE_DEPS) $(CORE_SRCS) fixture.pmtiles
	$(CC) $(CFLAGS) -o $@ maptiletest.c $(TILE_SRCS) $(CORE_SRCS) $(LDFLAGS)

run-maptile: maptiletest
	cd $(CURDIR) && ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./maptiletest

nmeatest: nmeatest.c ../main/nmea.h
	$(CC) $(CFLAGS) -o $@ nmeatest.c $(LDFLAGS)

run-nmea: nmeatest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./nmeatest

mapviewtest: mapviewtest.c ../main/mapview.c ../main/mapview.h ../main/mapset.c ../main/mapset.h $(TILE_SRCS) $(CORE_SRCS) fixture.pmtiles
	$(CC) $(CFLAGS) -o $@ mapviewtest.c ../main/mapview.c ../main/mapset.c ../main/mapgrid.c $(TILE_SRCS) $(CORE_SRCS) $(LDFLAGS)

run-mapview: mapviewtest
	cd $(CURDIR) && ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./mapviewtest

tilesrctest: tilesrctest.c ../main/tilesrc.c ../main/tilesrc.h ../main/tilecache.c ../main/tilecache.h ../main/mapset.c $(TILE_SRCS) $(CORE_SRCS) fixture.pmtiles
	$(CC) $(CFLAGS) -o $@ tilesrctest.c ../main/tilesrc.c ../main/tilecache.c ../main/mapset.c ../main/mapgrid.c $(TILE_SRCS) $(CORE_SRCS) $(LDFLAGS)

run-tilesrc: tilesrctest
	cd $(CURDIR) && ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./tilesrctest

builddatetest: builddatetest.c ../main/builddate.h
	$(CC) $(CFLAGS) -o $@ builddatetest.c $(LDFLAGS)

run-builddate: builddatetest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./builddatetest

portalwebtest: portalwebtest.c ../main/portalweb.c ../main/portalweb.h ../main/dnsreply.c ../main/dnsreply.h
	$(CC) $(CFLAGS) -o $@ portalwebtest.c ../main/portalweb.c ../main/dnsreply.c $(LDFLAGS)

run-portalweb: portalwebtest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./portalwebtest

launcherkeytest: launcherkeytest.c ../main/launcherkey.c ../main/launcherkey.h
	$(CC) $(CFLAGS) -o $@ launcherkeytest.c ../main/launcherkey.c $(LDFLAGS)

run-launcherkey: launcherkeytest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./launcherkeytest

suntest: suntest.c ../main/sun.c ../main/sun.h
	$(CC) $(CFLAGS) -o $@ suntest.c ../main/sun.c $(LDFLAGS)

run-sun: suntest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./suntest

uirowtest: uirowtest.c ../main/uirow.c ../main/uirow.h
	$(CC) $(CFLAGS) -o $@ uirowtest.c ../main/uirow.c $(LDFLAGS)

run-uirow: uirowtest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./uirowtest

waypointstest: waypointstest.c ../main/waypoints.c ../main/waypoints.h
	$(CC) $(CFLAGS) -o $@ waypointstest.c ../main/waypoints.c $(LDFLAGS)

run-waypoints: waypointstest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./waypointstest

worldtiletest: worldtiletest.c ../main/worldtile.c ../main/worldtile.h $(TILE_SRCS) $(CORE_SRCS) fixture.pmtiles
	$(CC) $(CFLAGS) -o $@ worldtiletest.c ../main/worldtile.c $(TILE_SRCS) $(CORE_SRCS) $(LDFLAGS)

# dlpiecetest: main/dlpiece.c, a grid piece cut on the device
# (u-errant-0019), from mkdlsrc.py's archive and the fixture.
dlpiecetest: dlpiecetest.c ../main/dlpiece.c ../main/dlpiece.h $(TILE_SRCS) $(CORE_SRCS) fixture.pmtiles
	$(CC) $(CFLAGS) -o $@ dlpiecetest.c ../main/dlpiece.c $(TILE_SRCS) $(CORE_SRCS) $(LDFLAGS)

run-dlpiece: dlpiecetest mkdlsrc.py
	cd $(CURDIR) && python3 -I mkdlsrc.py dlsrc.pmtiles 69 94
	cd $(CURDIR) && ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./dlpiecetest dlsrc.pmtiles 69 94

run-worldtile: worldtiletest ../tools/fetch_worldtile.py
	cd $(CURDIR) && python3 -I ../tools/fetch_worldtile.py worldtile.bin --file fixture.pmtiles --zxy 14/4823/6160
	cd $(CURDIR) && ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./worldtiletest worldtile.bin

lastfixtest: lastfixtest.c ../main/lastfix.c ../main/lastfix.h
	$(CC) $(CFLAGS) -o $@ lastfixtest.c ../main/lastfix.c $(LDFLAGS)

run-lastfix: lastfixtest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./lastfixtest

areatest: areatest.c ../main/area.c ../main/area.h ../main/mapset.c $(TILE_SRCS) $(CORE_SRCS) fixture.pmtiles
	$(CC) $(CFLAGS) -o $@ areatest.c ../main/area.c ../main/mapset.c ../main/mapgrid.c $(TILE_SRCS) $(CORE_SRCS) $(LDFLAGS)

run-area: areatest
	cd $(CURDIR) && ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./areatest

aoptest: aoptest.c ../main/ubx.c ../main/ubx.h ../main/aop.c ../main/aop.h
	$(CC) $(CFLAGS) -o $@ aoptest.c ../main/ubx.c ../main/aop.c $(LDFLAGS)

run-aop: aoptest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./aoptest

maplabeltest: maplabeltest.c ../main/mapview.c ../main/mapview.h ../main/mapset.c $(TILE_DEPS) $(CORE_SRCS) fixture.pmtiles
	$(CC) $(CFLAGS) -o $@ maplabeltest.c ../main/mapview.c ../main/mapset.c ../main/mapgrid.c $(TILE_SRCS) $(CORE_SRCS) $(LDFLAGS)

run-maplabel: maplabeltest
	cd $(CURDIR) && ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./maplabeltest

placestest: placestest.c ../main/places.c ../main/places.h ../main/tilesrc.c ../main/tilesrc.h ../main/tilecache.c ../main/mapset.c $(TILE_DEPS) $(CORE_SRCS) fixture.pmtiles
	$(CC) $(CFLAGS) -o $@ placestest.c ../main/places.c ../main/tilesrc.c ../main/tilecache.c ../main/mapset.c ../main/mapgrid.c $(TILE_SRCS) $(CORE_SRCS) $(LDFLAGS)

run-places: placestest
	cd $(CURDIR) && ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./placestest

motiontest: motiontest.c ../main/motion.c ../main/motion.h ../main/handling.c ../main/handling.h ../main/waypoints.c ../main/waypoints.h
	$(CC) $(CFLAGS) -o $@ motiontest.c ../main/motion.c ../main/handling.c ../main/waypoints.c $(LDFLAGS)

run-motion: motiontest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./motiontest

run-bmi270tool: bmi270tooltest.py ../tools/fetch_bmi270_config.py
	python3 -I bmi270tooltest.py

batttexttest: batttexttest.c ../main/batttext.c ../main/batttext.h
	$(CC) $(CFLAGS) -o $@ batttexttest.c ../main/batttext.c $(LDFLAGS)

run-batttext: batttexttest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./batttexttest

mapsettest: mapsettest.c ../main/mapset.c ../main/mapset.h $(TILE_SRCS) $(CORE_SRCS) fixture.pmtiles
	$(CC) $(CFLAGS) -o $@ mapsettest.c ../main/mapset.c ../main/mapgrid.c $(TILE_SRCS) $(CORE_SRCS) $(LDFLAGS)

mapgridtest: mapgridtest.c ../main/mapgrid.c ../main/mapgrid.h ../main/mapset.c ../main/mapset.h $(TILE_SRCS) $(CORE_SRCS) fixture.pmtiles
	$(CC) $(CFLAGS) -o $@ mapgridtest.c ../main/mapgrid.c ../main/mapset.c $(TILE_SRCS) $(CORE_SRCS) $(LDFLAGS)

run-mapgrid: mapgridtest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./mapgridtest

run-mapset: mapsettest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./mapsettest

run-planextracts: planextractstest.py ../tools/plan_extracts.py
	python3 -I planextractstest.py

run-webextract: webextracttest.js ../../web/index.html ../tools/fetch_worldtile.py
	node webextracttest.js ../../web/index.html

run-tab5send: tab5sendtest.py ../tools/tab5_send.py
	python3 tab5sendtest.py

run-webymodem: webymodemtest.js ../../web/index.html
	node webymodemtest.js ../../web/index.html

trusttest: trusttest.c ../main/trust.c ../main/trust.h ../main/nmea.h
	$(CC) $(CFLAGS) -o $@ trusttest.c ../main/trust.c $(LDFLAGS)

run-trust: trusttest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./trusttest

i18ntest: i18ntest.c ../main/i18n.c ../main/i18n.h ../main/i18n_tab.c $(CORE)/src/inflate.c
	$(CC) $(CFLAGS) -o $@ i18ntest.c ../main/i18n.c ../main/i18n_tab.c $(CORE)/src/inflate.c $(LDFLAGS)

run-i18n: i18ntest ../tools/i18n.py
	python3 -I ../tools/i18n.py check
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./i18ntest

FECKLESS_GFX ?= $(firstword $(wildcard ../managed_components/feckless_graphics_handler ../components/feckless_graphics_handler))
run-uifont: ../tools/gen_uifont.py
	@if [ -n "$(FECKLESS_GFX)" ]; then python3 -I ../tools/gen_uifont.py check --feckless $(FECKLESS_GFX); \
	else echo "uifont: no feckless_graphics_handler (FECKLESS_GFX, or build first); not checked"; fi

wifiloctest: wifiloctest.c ../main/wifiloc.c ../main/wifiloc.h
	$(CC) $(CFLAGS) -o $@ wifiloctest.c ../main/wifiloc.c $(LDFLAGS)

run-wifiloc: wifiloctest
	ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 ./wifiloctest

clean:
	rm -f i18ntest wifiloctest trusttest motiontest placestest maplabeltest areatest lastfixtest maptiletest nmeatest mapviewtest tilesrctest builddatetest portalwebtest launcherkeytest suntest uirowtest waypointstest worldtiletest worldtile.bin aoptest dlpiecetest dlsrc.pmtiles

.PHONY: all run-maptile run-nmea run-mapview run-tilesrc run-builddate run-portalweb run-launcherkey run-sun run-uirow run-waypoints run-worldtile run-dlpiece run-lastfix run-area run-aop run-maplabel run-places run-motion run-bmi270tool run-batttext run-mapset run-mapgrid run-planextracts run-webextract run-webymodem run-tab5send run-trust run-wifiloc run-i18n run-uifont clean
