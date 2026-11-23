# PlatformIO extra script: a custom target "vendors" (VS Code: PlatformIO > Project Tasks > Custom >
# "Upload maker names") that writes release/sd/sich/vendors.bin into its own flash area, the same
# place the web flasher writes it: the "spiffs" partition + 0x110000 (src/webpkg.h VENDOR_SLOT).
# Done once: firmware uploads do not touch that area.
Import("env")
import os, csv

VENDOR_SLOT = 0x110000

def spiffs_offset(env):
    path = os.path.join(env.subst("$PROJECT_DIR"), env.GetProjectOption("board_build.partitions"))
    with open(path) as f:
        for row in csv.reader(l for l in f if l.strip() and not l.lstrip().startswith("#")):
            r = [c.strip() for c in row]
            if len(r) >= 4 and r[1] == "data" and r[2] == "spiffs":
                return int(r[3], 0)
    raise SystemExit("no spiffs partition in " + path)

def upload_vendors(target, source, env):
    f = os.path.join(env.subst("$PROJECT_DIR"), "release", "sd", "sich", "vendors.bin")
    if not os.path.isfile(f):
        print("release/sd/sich/vendors.bin not found (python tools/gen_vendors_bin.py makes it)")
        return 1
    if not env.subst("$UPLOAD_PORT"):
        env.AutodetectUploadPort()
    addr = spiffs_offset(env) + VENDOR_SLOT
    cmd = ('$UPLOADER --chip esp32s3 --port "$UPLOAD_PORT" --baud $UPLOAD_SPEED '
           '--before default-reset --after hard-reset write-flash 0x%X "%s"' % (addr, f))
    return env.Execute(env.VerboseAction(cmd, "Writing the maker names (vendors.bin) to flash 0x%X" % addr))

env.AddCustomTarget(
    name="vendors",
    dependencies=None,
    actions=[upload_vendors],
    title="Upload maker names",
    description="Write release/sd/sich/vendors.bin to its flash area (done once)",
)
