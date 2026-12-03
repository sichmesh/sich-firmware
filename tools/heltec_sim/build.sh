#!/bin/bash
# the Heltec V4 screen + button code (main_heltec.cpp: btn, oledui) on the host, drawn by the real U8g2 library.
# U = U8g2's src/clib (default: the PlatformIO copy). Pictures of every page: $O/out/*.pbm
set -e
T=$(cd "$(dirname "$0")" && pwd); S=$T/../../src
U=${U:-$T/../../.pio/libdeps/heltec-v4/U8g2/src/clib}
O=${O:-${TMPDIR:-/tmp}/sich_heltec_sim}; mkdir -p $O/obj $O/out
[ -f $U/u8g2.h ] || { echo "U8g2 not found: set U to U8g2's src/clib"; exit 1; }
awk '/============ the button/{on=1} /^void drawFrame\(\)/{on=0} on' $S/main_heltec.cpp > $O/ui_extract.inc
if [ ! -f $O/obj/libu8g2.a ]; then
  for f in $U/*.c; do gcc -O1 -c -I$U $f -o $O/obj/$(basename $f .c).o; done
  ar rcs $O/obj/libu8g2.a $O/obj/*.o
fi
g++ -std=gnu++17 -O0 -g -fsanitize=address,undefined -I$T -I$O -I$S -I$U $T/sim_main.cpp $O/obj/libu8g2.a -o $O/sim
cd $O && ASAN_OPTIONS=detect_leaks=0 ./sim | grep -v "^PASS\|^BUTTON\|^KEYS"
