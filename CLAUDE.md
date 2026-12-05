# CLAUDE.md

How to work on this repository. `README.md` says what it is,
`ARCHITECTURE.md` what the code is and why, and this file the things
that are easy to get wrong while changing it. The rules are
defeatist-music-player-for-m5tab5's, cut down to what applies here; when
in doubt, that repository's CLAUDE.md is the longer version.

**Read this file before writing a patch, not after.**

**The firmware is in `m5tab5/`** (0039): CMakeLists.txt, main/,
components/, cmake/, tools/, test/, dependencies.lock, partitions.csv
and sdkconfig.defaults. Paths below that name those -- `main/...`,
`components/mapcore/`, `make -C test` -- are relative to it. `original/`
and `docs/` stay at the top.

Claude creates `git am`-able patches authored as
`Claude <noreply@anthropic.com>`, and presents each as soon as it
exists, since a session can end before the next one does.

Claude must not commit to, push to, branch on or open a pull request
against the repository it was given. Local commits made only to run
`git format-patch` stay local; a hook that asks for them to be pushed
is answered by handing over the patches.

**A patch has one number, and it is written down once.** The number
comes from `--start-number`, counted from this repository's last patch
(`git log`, and the last heading in `ARCHITECTURE.md`); the subject line
does not repeat it.

    git format-patch --start-number 6 -1 -o out/

**The `umode` branch has a numbering of its own: `u-errant-NNNN`.**
Its patches are named `u-errant-0001-<subject>.patch`, `u-errant-0002-...`,
and apply to the `umode` branch, not to main. They are numbered from
`--start-number 1` and renamed with the prefix; the subject has neither.
Their `ARCHITECTURE.md` entries are under "The `umode` branch" at the end
of the file, headed `u-errant-NNNN`, so they cannot clash with a patch
that lands on main meanwhile. Look at the last `u-errant` entry for the
next number. feckless-libs, Avoidant, Spurious and Defeatist have the same
arrangement (`u-feckless-NNNN`, `u-avoidant-NNNN`, ...). When the branch
merges, its entries move into the series of the release it goes into.

**On that branch there is one build, and it is the boxed one**
(u-errant-0005). `idf.py build` in `m5tab5/` makes the map as an ELF for
a box, `build/errant_map.app.elf`, and the .bin beside it, whose
`standalone.c` is the whole of a launcher: it brings the board up and
runs that ELF in a box. `main/idf_component.yml` pins feckless-libs' own
`umode` branch (`u-feckless-NNNN`), not a tag, and the lock records its
commit; Avoidant's `umode` branch (`u-avoidant-NNNN`) is the launcher
that runs the same ELF. No second project, and no trusted build of the
map on this branch.

**Patches are cumulative.** Each applies on top of what is here. Never a
rewritten copy of a file, never a corrected reissue of a patch already
applied -- a follow-up instead.

Within a patch, change the lines that must change and no others.

**Any change to `main/idf_component.yml` re-resolves
`dependencies.lock` on the next build**, and Claude cannot do that here.
A patch that touches the manifest says so, and the lock that comes out
of the next build has its diff read before it is committed.

**Any change to `sdkconfig.defaults` needs `rm sdkconfig` before the next
build.** The defaults only fill keys an existing sdkconfig lacks.

**The board, the panel and the storage are not in this repository.**
They are feckless_drivers, feckless_graphics_handler,
feckless_storage_handler and feckless_network_handler, components of
feckless-libs-for-m5tab5. A change to them is a patch
against that repository, under its rules, and this one picks it up by
moving the tag in `main/idf_component.yml` -- one tag, the same for all
four.

**The map is an ELF built against the feckless ABI** (0043), which is
feckless_abi's `exports.txt` and its storage and network sections in
feckless-libs-for-m5tab5. A call from the map to anything outside them
fails the build: link it into the ELF (`ELF_COMPONENTS` in
`elf/CMakeLists.txt`, as mapcore and cJSON are), or it is a patch against
that repository first. main/ is built in `elf/`; `main/standalone.c` is
the .bin's app_main, which brings NVS, the USB host and storage up as a
launcher does, and only loads it.

**`components/mapcore/` is the original's code, unchanged.** It was
copied byte for byte from `original/`. A fix to it is a patch here like
any other, but it says it is departing from the original and why, so
the two can still be compared.

**Every number says where it came from**, as `original/PROVENANCE.md`
asks: a `src:` comment naming the original's file and constant, a
datasheet, or a measurement. A number with no origin cannot be reviewed.

**Nothing over a few hundred bytes goes on a task stack.** The render
scratch and the tile buffers are heap allocations for that reason; keep
any new one the same way.

**Text on the screen is marked for translation** (0061): `_("...")`
where it is drawn, `N_("...")` in a static table and `_()` where the
entry is drawn, `_p("...", n)` for a count, `same("...")` for English
kept on purpose -- main/i18n.h. Then `./tools/i18n.py extract`, the
seven YAML files' new entries translated (or left `~`, which draws the
English), `./tools/i18n.py compile`, and `./tools/gen_uifont.py` (0063:
the glyphs the .bin builds in, from the fonts of the feckless-libs commit
the lock holds -- run it again when the lock moves). The YAML,
main/i18n_tab.c and main/uifont_tab.c are committed with the change, and
`make -C test` fails if they are stale. A format string keeps its key's conversions, in order. Log
lines, file names and anything read back are never marked.

**What can be host-tested is.** The map pipeline, the grid and the NMEA
parser have no ESP-IDF in them and are checked by `make -C test`; a
change to them comes with a check there. Code that needs ESP-IDF says
in its commit message that it was not compiled.

**`original/` is the reference, not source.** It is never built and
never edited.

**`test/fixture.pmtiles` is synthetic** and regenerated by
`test/make_fixture.py`. No OpenStreetMap data goes into this repository.

Do not suggest updates to the Tab5's ESP32-C6 or esp_hosted. They can
not be updated.
