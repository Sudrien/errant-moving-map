# Errant Moving Map *for M5Tab5 and CardputerZero*

An offline moving map for the

- M5Stack [Tab5](https://docs.m5stack.com/en/core/Tab5) with the [M135 GNSS module](https://docs.m5stack.com/en/module/Module_GNSS), or the
-- at https://burner.m5stack.com/6F3SR9
- M5Stack [CardputerZero](https://docs.m5stack.com/en/CardputerZero) with [LoRa-1262 Cap](https://docs.m5stack.com/en/cap/Cap_LoRa-1262)
-- at https://cardputer.cc/#/apps/ERRA

(Other GPS module combinations are possible but untested)

Map tiles are [OpenStreetMap](https://www.openstreetmap.org/) sourced [Protomaps](https://protomaps.com) .pmtiles format.

If you have an exFAT formatted 256GB MicroSD card, the full ~130GB world file can be downloaded from https://maps.protomaps.com/builds/ - if you have a smaller capacity, you can download from the device, or with [sudrien.github.io/errant-moving-map](https://sudrien.github.io/errant-moving-map/)

![Synthetic test tiles, drawn by the map pipeline](docs/view.png)


## On the M5Tab5

This project supports [Avoidant](https://github.com/Sudrien/avoidant-launcher-for-m5tab5), and Feckless usermode libraries. This means it can be launched from your MicroSD card without being copied to flash first.

| Library | For |
|---|---|
| [feckless_drivers](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_drivers) | the I2C bus and IO expanders, the USB host |
| [feckless_graphics_handler](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_graphics_handler) | the panel, the framebuffer, text |
| [feckless_storage_handler](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_storage_handler) | the microSD card and USB drives |
| [feckless_network_handler](https://github.com/Sudrien/feckless-libs-for-m5tab5/tree/main/components/feckless_network_handler) | Wi-Fi, saved networks, USB Ethernet |

This project also supports most USB type A to Ethernet dongles, for a slightly faster download experience.

USB type A Flash drives are supported but not recommended, due to higher power draw and one more thing to catch and break on things. 

## On the Cardputer

Setup, keys, configuration and building are in [`cardputerzero/README.md`](cardputerzero/README.md).

## Downloaded Maps Format

If you download your local area, or specify a region, the map is stored in files covering one OpenStreetMap zoom 8 (z8) tile each.
The actual contents of these files is z12 (good for towns) and z14 (shows most houses). These files are also dated -
if you see outdated map information, you can contribute updated information on [OpenStreetMap](https://openstreetmap.org/).

If downloaded by region, some number of the 65,536 z8-sized tile pieces (256x256) will go in `maps/8/<x>/` - `~/maps/8/` on the CardputerZero, `/sd/maps/8/` on the Tab5.

[sudrien.github.io/errant-moving-map](https://sudrien.github.io/errant-moving-map/) and a Python script,
`m5tab5/tools/plan_extracts.py`, can do this download on a computer. Both can send the maps to your Tab5 over the
USB cable via YMODEM - the same one you used to flash the program. This needs the map flashed as a `.bin`,
not run from Avoidant (Avoidant's own console takes the files instead).

    m5tab5/tools/plan_extracts.py --region US-MI --send /dev/ttyACM0    # needs pyserial

On device, downloading the "area around me" is recommended. It grabs the 2x2 block of z8 tiles whose middle is
closest to your current GPS reported location. A z8 tile is about 156 km across at the equator and 110 km at 45°
latitude, so the block is about 313 km square at the equator and 220 km at 45°, and you are always at least
half a tile (about 78 km or 55 km) from its edge.

## Building

ESP-IDF 6.1 or later, in `m5tab5/`:

```
cd m5tab5
idf.py set-target esp32p4
idf.py build flash monitor
```

One build makes two things, and `idf.py merge-bin` a third:

    build/elf/errant_map.app.elf              the map, for a launcher's box
    build/errant_moving_map_for_m5tab5.bin    a launcher that runs it in one
    build/merged-binary.bin                   that .bin with its bootloader and partition table

Releases carry all three; the last is `errant_<version>_moving_map_for_m5tab5_standalone.bin`.

- **`.elf`**: copy it to the card and open it from Avoidant.
- **`.bin`**: install it from M5Launcher, or flash it at the app offset.
- **`_standalone.bin`**: the whole flash image, written at 0x0 with a web flasher, M5Burner or
  `esptool.py write_flash 0x0`. For a Tab5 with nothing else on it.

All three Tab5 panels -- ST7121, ST7123 and the first boards' ILI9881C -- once feckless-libs has
its 9033; only the ST7121 has been run so far. See feckless_graphics_handler.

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

## Accessories

[Simple M5stack bottom Tab5 + M135 GNSS](https://www.printables.com/model/1805013-simple-m5stack-bottom-tab5-m135-gnss)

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
