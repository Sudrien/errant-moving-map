#!/bin/sh
# screenshots.sh -- every page and state of the app, from the desktop
# simulator, into screenshot/: the README's pictures.
#
#   cardputerzero/tools/screenshots.sh [build dir] [out dir]
#
# Each picture is one run of the simulator in a scratch HOME, on
# m5tab5/test/fixture.pmtiles (made-up streets), with a fix from
# tools/sim_nmea.py on a pty where it needs one, its own config
# (ERRANT_CONFIG, so config/ is left alone), keys typed by ERRANT_KEYS
# from 1 s after start, one every 400 ms, and ERRANT_SCREENSHOT_AFTER_MS
# to take the picture and quit. SDL's dummy video driver: no window.
#
# The download pages need the maps page's region list: REGIONS=<dir> of
# m5tab5/tools/web_regions.py's output (made into /tmp/errant-regions if
# not given; it fetches Natural Earth once). It and the fixture, as the
# build to plan and download from, are served on 127.0.0.1 by
# tools/range_server.py.
#
# SPDX-License-Identifier: MIT
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
top=$(cd "$here/.." && pwd)
build=${1:-$here/build/linux-x86-64/Debug}
out=${2:-$here/screenshot}
app=$build/errant_map
fixture=$top/m5tab5/test/fixture.pmtiles
regions=${REGIONS:-/tmp/errant-regions}
[ -x "$app" ] || { echo "no $app: build the simulator first" >&2; exit 1; }
mkdir -p "$out"
scratch=$(mktemp -d)
server=
trap 'kill $server 2>/dev/null; rm -rf "$scratch"' EXIT

if [ ! -f "$regions/index.json" ]; then
    python3 -I "$top/m5tab5/tools/web_regions.py" "$regions"
fi
mkdir -p "$scratch/www"
ln -s "$fixture" "$scratch/www/fixture.pmtiles"
ln -s "$regions" "$scratch/www/regions"
python3 -I "$here/tools/range_server.py" "$scratch/www" > "$scratch/port" &
server=$!
while [ ! -s "$scratch/port" ]; do sleep 0.1; done
www=http://127.0.0.1:$(cat "$scratch/port")
export no_proxy=127.0.0.1 NO_PROXY=127.0.0.1
cc -O1 -I"$top/m5tab5/main" -o "$scratch/make_waypoints" "$here/tools/make_waypoints.c" "$top/m5tab5/main/waypoints.c" -lm

# shot NAME AFTER_MS KEYS [fix|nofix] [dark|light] [points] [lang]
shot() {
    name=$1 after=$2 keys=$3 fix=${4:-fix} theme=${5:-light} pts=${6:-} lang=${7:-C}
    home=$scratch/$name
    mkdir -p "$home/.cache/errant-map" "$home/.local/state/errant-map"
    dark=no; [ "$theme" = dark ] && dark=yes
    cat > "$home/errant-map.conf" <<CONF
[application]
dark_mode=$dark

[map]
maps=$fixture
gnss_device=
gnss_baud=115200
gnss_power=
gnss_linger=0
auto_night=no
labels=yes

[download]
dir=~/maps
source=$www/fixture.pmtiles
regions=$www/regions/
CONF
    if [ -n "$pts" ]; then
        "$scratch/make_waypoints" "$home/.local/state/errant-map/waypoints.dat" \
            car 40.7090 -74.0100  home 40.7000 -74.0300  ferry 40.7010 -74.0130
    fi
    dev=
    if [ "$fix" = fix ]; then
        python3 -I "$here/tools/sim_nmea.py" --seconds 30 > "$home/pty" &
        feeder=$!
        while [ ! -s "$home/pty" ]; do sleep 0.1; done
        dev=$(head -n1 "$home/pty")
    fi
    HOME=$home XDG_CONFIG_HOME=$home/.config XDG_STATE_HOME=$home/.local/state \
        SDL_VIDEODRIVER=dummy LANG=$lang \
        ERRANT_CONFIG=$home/errant-map.conf ERRANT_GNSS_DEVICE=$dev \
        ERRANT_KEYS="$keys" ERRANT_SCREENSHOT_AFTER_MS=$after \
        "$app" > "$home/log" 2>&1 || true
    [ "$fix" = fix ] && kill "$feeder" 2>/dev/null || true
    png=$(ls -t "$home/Pictures/Screenshots/"*.png 2>/dev/null | head -n1)
    if [ -z "$png" ]; then
        echo "$name: no picture; see $home/log" >&2
        tail -n 20 "$home/log" >&2
        return 1
    fi
    cp "$png" "$out/errant-map-$name.png"
    echo "$name"
}

w='\w\w\w\w\w'      # two seconds of nothing, for a page to settle

# The map
shot light        5000 ''
shot dark         5000 ''               fix dark
shot panned       5500 ";,$w"
shot fullscreen   5000 "F$w"
shot guiding      6500 "5\\d8$w"         fix light points
shot nogps        3500 ''               nofix
# The other pages, each one key from the map
shot points       5000 "5$w"             fix light points
shot points-none  4500 "5$w"
shot points-rename 7500 "56\\b\\b\\bVan 2;$w"      fix light points
shot points-renamed 7500 "56\\b\\b\\bVan 2\\n$w"   fix light points
shot gps          5000 "7$w"
shot settings     4500 "8$w"
shot settings-dark 5000 "8\\d\\d\\d$w"   fix dark
shot licences     5000 "8\\d\\d\\d\\d\\n$w"
shot download     5000 "6$w"
shot download-search 6600 "6${w}ore$w"
shot download-ready 6500 "6${w}\\n$w"
shot download-done 10200 "6${w}\\n$w\\n$w$w"
# Help, on each page
shot help-map     4500 "\\h$w"
shot help-points  5000 "5\\h$w"
shot help-gps     5000 "7\\h$w"
shot help-download 5000 "6\\h$w"
shot help-settings 5000 "8\\h$w"
# Two of the other languages
shot ja           5000 ''               fix light '' ja_JP.UTF-8
shot settings-fr  4500 "8$w"             fix light '' fr_FR.UTF-8
