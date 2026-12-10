# Errant Moving Map *for M5Tab5 and CardputerZero*

An offline moving map for the 

- M5Stack [Tab5](https://docs.m5stack.com/en/core/Tab5) with the [M135 GNSS module](https://docs.m5stack.com/en/module/Module_GNSS), or the
- M5Stack [CardputerZero](https://docs.m5stack.com/en/CardputerZero) with [LoRa-1262 Cap](https://docs.m5stack.com/en/cap/Cap_LoRa-1262)

(Other GPS module combinations are possible but untested)

Map tiles are [OpenStreetMap](https://www.openstreetmap.org/) sourced [Protomaps](https://protomaps.com) .pmtiles format.

If you have a exFAT formatted 256GB MicroSD card, the full ~130GB world file van be downloaded from https://maps.protomaps.com/builds/ - if you have a smaller capacity, you can download from the device, or with [sudrien.github.io/errant-moving-map](https://sudrien.github.io/errant-moving-map/)

![Synthetic test tiles, drawn by the map pipeline](docs/view.png)


## On the M5tab5

This project supports [Avoidant](https://github.com/Sudrien/avoidant-launcher-for-m5tab5), and Feckless usermode libraries. This means it can be launched from your MicroSD card without being copied to flash first.

| Library | For |
|---|---|
| [feckless_drivers](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_drivers) | the I2C bus and IO expanders, the USB host |
| [feckless_graphics_handler](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_graphics_handler) | the panel, the framebuffer, text |
| [feckless_storage_handler](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_storage_handler) | the microSD card and USB drives |
| [feckless_network_handler](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_network_handler) | Wi-Fi, saved networks, USB Ethernet |

This project also supports most USB type A to Ethernet dongle. For a slightly faster download experience.

USB type A Flash drives are supported but not recommended, due to higher power draw and one more thing to catch and break on things. 

## On the Cardputer

No Notes yet, but I'm used to Linux

## Downloaded Maps Format

If you download you local area, or specify a region, the map is stored in files OpenStreetMap's Zoom 8 (z8).
The actual contents of these files is z12 (good for towns) and z14 (shows most houses). These files are also dated -
if you see outdated map information, you can contribute updated information on [OpenStreetMap](https://ppenstreetmap.org/).

If downloaded by region, some number of the 65,536 z8-sized tile pieces (256x256) will go in ~/maps/ (or /sd/maps/).

[sudrien.github.io/errant-moving-map](https://sudrien.github.io/errant-moving-map/) an a python script exist
for this download. these can transfer maps to your tab5 over usb cable via YMODEM - the same one you ued to flash the program. 

On device, downloading the "area around me" is recommended. It grab the 4 z8 tiles closest to your current GPS reported
location; these are at least 80x80 km based on latitude, usually more.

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
