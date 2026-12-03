#!/bin/bash
# all host tests of the protocol v2 / key store (ASan + UBSan). M = an mbedtls host build (include/, library/libmbedcrypto.a)
set -e
M=${M:?set M to an mbedtls host build (include/, library/libmbedcrypto.a)}
T=$(cd "$(dirname "$0")" && pwd); S=$T/../src; O=${TMPDIR:-/tmp}/sich_host_tests; mkdir -p $O
MONO="$S/monocypher/monocypher.c $S/monocypher/monocypher-ed25519.c"
CX="g++ -std=gnu++17 -O1 -g -fsanitize=address,undefined -I$S -I$M/include"
export ASAN_OPTIONS=detect_leaks=0
(cd $T/sichv2_ref && python3 sichv2.py --header | diff -q - ../sichv2_test/expected.h >/dev/null) || { echo "expected.h is not what sichv2.py makes"; exit 1; }
if python3 -c "import meshtastic, cryptography" 2>/dev/null; then
  (cd $T/foreign_ref && python3 foreign_ref.py | diff -q - ../foreign_test/expected.h >/dev/null) || { echo "foreign_test/expected.h is not what foreign_ref.py makes"; exit 1; }
fi
$CX $T/foreign_test/test.cpp $S/foreign.cpp $MONO $M/library/libmbedcrypto.a -o $O/foreign && echo -n "foreign:  " && $O/foreign | tail -1
$CX -DSCAN_HOST $T/foreign_test/scan_test.cpp $S/scan.cpp $S/foreign.cpp $MONO $M/library/libmbedcrypto.a -o $O/scan && echo -n "scan:     " && $O/scan | tail -1
$CX -O2 -DSCAN_HOST $T/foreign_test/scan_sim.cpp $S/scan.cpp $S/foreign.cpp $MONO $M/library/libmbedcrypto.a -o $O/scansim && echo -n "scan sim: " && $O/scansim | tail -1
$CX $T/sichv2_test/test.cpp $S/sichv2.cpp $MONO $M/library/libmbedcrypto.a -o $O/sichv2 && echo -n "core:     " && $O/sichv2 | tail -1
$CX -DSEC_HOST -DMID_HOST $T/meshid_test/test.cpp $S/meshid.cpp $S/sichv2.cpp $S/seccore.cpp $MONO $M/library/libmbedcrypto.a -o $O/meshid && echo -n "meshid:   " && $O/meshid | tail -1
$CX -DKS_HOST -DSEC_HOST $T/keystore_test/test.cpp $S/keystore.cpp $S/seccore.cpp $MONO $M/library/libmbedcrypto.a -o $O/keystore && echo -n "keystore: " && $O/keystore | tail -1
(cd $T/mesh_test && g++ -std=gnu++17 -O0 -g -fsanitize=address,undefined -DSIM_HOST=1 -DSICH_S3=1 -DSEC_HOST -DMID_HOST -DSCAN_HOST -Ihost -I$S -I$S/../include -I$M/include \
  test.cpp rng.cpp $S/meshid.cpp $S/join.cpp $S/sichv2.cpp $S/seccore.cpp $S/scan.cpp $S/foreign.cpp $MONO $M/library/libmbedcrypto.a -o $O/mesh) && echo -n "mesh sim: " && (cd $O && ./mesh 2>&1 | grep -v "^Mesh: announced\|^LoRa" | tail -1)
U=${U:-$T/../.pio/libdeps/heltec-v4/U8g2/src/clib}
if [ -f $U/u8g2.h ]; then echo -n "heltec ui: " && U=$U bash $T/heltec_sim/build.sh | tail -1; fi
