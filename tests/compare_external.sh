#!/bin/sh
# Black-box comparison against JEDEC files published by third-party
# projects (generated with GALasm 2.1 or Galette). Nothing is copied into
# this repository; the projects are cloned into a temporary directory.
#
# usage: tests/compare_external.sh [path/to/galasm]
#
# Known, intended differences (galasm keeps unused macrocells safely
# disabled / combinatorial, the other tools leave AC1 or S1 at 0):
#   micro_8088_prod   fuse 2120 (AC1, unused pin 19)
#   yac64pla bot 20V8 fuse 2639 (AC1, unused pin 15)
#   yac64pla bot 22V10 fuse 5825 (S1, unused pin 15)
#   picoface 16V8 A/B  signature (the published .jed is from an older .pld)
#   picoface 22V10     row of "FLTLO.T = GND" (both encodings are "false")

set -u
GALASM=$(realpath "${1:-./galasm}")
HERE=$(dirname "$(realpath "$0")")
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
cd "$TMP" || exit 1

clone() { git clone -q --depth 1 "https://github.com/$1.git" "$2" 2>/dev/null; }
clone f4goh/W65C02_Board w65
clone skiselev/micro_8088 m8088
clone lkundrak/yac64pla yac
clone brianapps/picoface_poc pico
clone solderdemon/solderdemon_m68k-audio sd
git clone -q --depth 1 --filter=blob:none --sparse \
    https://github.com/skiselev/omega.git omega 2>/dev/null &&
    (cd omega && git sparse-checkout set Mainboard/SPLDs)

# name  pld  jed  [device override]
check() {
    mkdir -p work
    cp "$2" "work/$1.pld"
    [ -n "${4:-}" ] && sed -i "1s/.*/$4/" "work/$1.pld"
    printf '%-24s ' "$1"
    if "$GALASM" -c -f -p "work/$1.pld"; then
        python3 -I "$HERE/jedcmp.py" "work/$1.jed" "$3" | tail -1
    fi
}

check w65c02 w65/GAL22V10/GAL22V10.pld w65/GAL22V10/GAL22V10.jed
for n in prod test; do
    check m8088_$n m8088/SPLD/micro_8088_$n.pld m8088/SPLD/micro_8088_$n.jed
done
for n in chip_select slot_dir slot_select; do
    check omega_$n omega/Mainboard/SPLDs/omega-$n.pld \
        omega/Mainboard/SPLDs/omega-$n.jed
done
for p in top bot; do
    check yac_${p}_20V8 yac/yac64pla-$p.pld yac/yac64pla-$p-20V8.jed GAL20V8
    check yac_${p}_22V10 yac/yac64pla-$p.pld yac/yac64pla-$p-22V10.jed GAL22V10
done
for n in GAL22V10 GAL16v8_A GAL16v8_B; do
    check pico_$n pico/gal/$n.pld pico/gal/$n.jed
done
check m68k_audio sd/manufacturing/pld/audio_sequencer.pld \
    sd/manufacturing/pld/audio_sequencer.jed
