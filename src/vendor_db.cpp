// The maker-name table (IEEE OUI list + Bluetooth company ids, 620 KB) is not compiled in:
// it is the file sich/vendors.bin on the SD card, built by tools/gen_vendors_bin.py from
// tools/vendor_db_src.cpp, and devtools.cpp reads it into PSRAM when a scanner needs a name.
// This file is empty on purpose.
