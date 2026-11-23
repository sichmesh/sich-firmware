#!/bin/sh
# builds sn_tool (src/orlyk on the PC) against mbedTLS 3.6.6, the version in the ESP32 framework.
# MBEDTLS = a built checkout: git clone --branch mbedtls-3.6.6 https://github.com/Mbed-TLS/mbedtls && make lib
set -e
M=${MBEDTLS:-../../../mbedtls-host}
g++ -std=gnu++17 -O1 -g -fsanitize=address,undefined -Wall -Wno-misleading-indentation \
  -I../../src/orlyk -I$M/include -o sn_tool sn_tool.cpp ../../src/orlyk/*.cpp $M/library/libmbedcrypto.a
echo built sn_tool. Run: pip install cryptography noiseprotocol; python3 test.py
