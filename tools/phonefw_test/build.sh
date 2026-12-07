#!/bin/bash
# builds the device side of the phone update for the PC: sim-s3 and sim-heltec (running FW_VERSION=$RUN)
# M = an mbedtls host build (include/, library/libmbedcrypto.a), J = ArduinoJson's src/ (a .pio/libdeps copy)
set -e
M=${M:?set M to an mbedtls host build}; J=${J:?set J to ArduinoJson/src}
T=$(cd "$(dirname "$0")" && pwd); S=$T/../../src; O=${O:-${TMPDIR:-/tmp}/sich_phonefw}; RUN=${RUN:-2.0.0-beta.13}
mkdir -p $O
python3 $T/extract.py $S/web_api.inc $O/gen_phonefw.inc
CX="g++ -std=gnu++17 -O1 -g -fsanitize=address,undefined -Wall -Wno-unused-function -I$O -I$T/host -I$S -I$S/../include -I$M/include -I$J"
for v in s3 heltec; do
  D=""; [ $v = heltec ] && D="-DSICH_HELTEC_V4"
  $CX $D -DSEC_HOST -c $S/seccore.cpp -o $O/seccore-$v.o
  $CX $D "-DFW_VERSION=\"$RUN\"" -c $S/fwupd.cpp -o $O/fwupd-$v.o
  $CX $D "-DFW_VERSION=\"$RUN\"" -c $T/sim.cpp -o $O/sim-$v.o
  $CX $O/sim-$v.o $O/fwupd-$v.o $O/seccore-$v.o $M/library/libmbedcrypto.a -o $O/sim-$v-$RUN
done
echo "built: $O/sim-s3-$RUN $O/sim-heltec-$RUN"
