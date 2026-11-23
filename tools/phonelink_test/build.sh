#!/bin/sh
# builds pl_tool (src/phonelink_core.h on the PC). Run: python3 test.py
set -e
g++ -std=gnu++17 -O1 -g -fsanitize=address,undefined -Wall -I../../src -o pl_tool pl_tool.cpp
