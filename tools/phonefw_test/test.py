#!/usr/bin/env python3
"""The device side of the firmware update through the phone, against the real release files (tools/phonefw_test).

Runs the PC build of the device (sim.cpp: the real fwupd.cpp, phoneFw from web_api.inc, phonelink_core.h chunks)
with the real signed .sfw files of a release, sent the way the app sends them (docs/phone-link.md section 5.1).

  python3 test.py <sim-s3> <sim-heltec> <s3.sfw> <heltec.sfw> [<sim-s3 running the release's own version>]

The sims come from build.sh: RUN=<a version older than the release> for the first two, RUN=<the release's version>
for the last one.
"""
import base64, hashlib, json, subprocess, sys, os, tempfile

OK = 0; FAIL = 0
def check(name, cond, info=""):
    global OK, FAIL
    if cond: OK += 1
    else: FAIL += 1; print(f"FAIL {name} {info}")

class Dev:
    """One simulated device over the phone link: chunks in, chunks out (MTU 256, as the S3 / Heltec negotiate)."""
    def __init__(self, exe):
        self.p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, bufsize=1)
        self.id = 0; self.mtu = 256
    def cmd(self, line):
        self.p.stdin.write(line + "\n"); self.p.stdin.flush()
        out = []
        while True:
            l = self.p.stdout.readline()
            if not l: raise RuntimeError("the simulated device stopped")
            l = l.rstrip("\n")
            if l == ".": return out
            out.append(l)
    def call(self, op, body=None, answer=True):
        """One API call from the phone, split into chunks like the app (Chunks.kt) and put back together."""
        self.id = (self.id + 1) & 0xFF
        data = (op + "\n" + ("" if body is None else json.dumps(body, separators=(",", ":")))).encode()
        room = min(self.mtu - 3 - 4, 512)
        n = max(1, (len(data) + room - 1) // room)
        got = []
        for k in range(n):
            x = k | (0x8000 if k + 1 == n else 0)
            c = bytes([0x10, self.id, x >> 8, x & 0xFF]) + data[k * room:(k + 1) * room]
            got += self.cmd("C " + c.hex())
        if not answer: return 0, {}
        msg = b""
        for l in got:
            c = bytes.fromhex(l[2:])
            assert c[0] == 0x11 and c[1] == self.id, "answer of another call"
            msg += c[4:]
        code = msg[0] << 8 | msg[1]
        return code, json.loads(msg[2:].decode())
    def web(self, op, body):
        l = self.cmd("WEB " + op + " " + json.dumps(body).encode().hex())[0].split(" ", 2)
        return int(l[1]), json.loads(l[2])
    def state(self):
        return json.loads(self.cmd("STATE")[0][2:])
    def close(self):
        self.cmd("QUIT") if False else None
        self.p.stdin.close(); self.p.wait(timeout=10)
        err = self.p.stderr.read()
        return err

def send(dev, sfw, drop_answer_at=(), resend_at=(), wrong_off_at=()):
    """The app's FwUpdate.send(): fw.begin, fw.data from 'next' on, fw.end. Returns the fw.end answer."""
    code, a = dev.call("fw.begin", {"hdr": base64.b64encode(sfw[:192]).decode(), "size": len(sfw)})
    if code != 200: return code, a
    t = a["t"]; block = max(256, min(4096, a.get("block", 4096))); off = a.get("next", 192); i = 0
    while off < len(sfw):
        end = min(off + block, len(sfw))
        body = {"t": t, "off": off, "d": base64.b64encode(sfw[off:end]).decode()}
        if i in wrong_off_at:                             # a block the phone thinks is the next, but is not
            c2, a2 = dev.call("fw.data", dict(body, off=off + block, d=base64.b64encode(sfw[off + block:off + 2 * block]).decode()))
            check("wrong offset -> 409 with next", c2 == 409 and a2.get("next") == off, (c2, a2))
        code, a = dev.call("fw.data", body)
        if i in drop_answer_at or i in resend_at:      # the answer was lost: the phone sends the same block again
            code, a = dev.call("fw.data", body)
            check("the same block again is taken once", code == 200 and a.get("next") == end, (code, a))
        if code != 200: return code, a
        off = a["next"]; i += 1
    return dev.call("fw.end", {"t": t})

def main():
    sim_s3, sim_h, s3_sfw, h_sfw = sys.argv[1:5]
    sim_same = sys.argv[5] if len(sys.argv) > 5 else None
    s3 = open(s3_sfw, "rb").read(); hv = open(h_sfw, "rb").read()
    ver = s3[24:48].rstrip(b"\0").decode()                # the release's version, from its signed header
    tmp = tempfile.mkdtemp()

    # 1. S3, the whole file, as the app sends it, with lost answers and a wrong offset on the way
    d = Dev(sim_s3)
    st = d.state(); check("S3 starts with app0 running", st["running"] == "app0" and st["boot"] == "app0" and st["variant"] == "s3", st)
    code, a = send(d, s3, drop_answer_at=(3, 400), wrong_off_at=(10,))
    check("S3 fw.end ok + restart", code == 200 and a.get("restart") is True and a.get("version") == ver, (code, a))
    st = d.state()
    img = s3[192:]
    check("S3 the other slot = the image, byte for byte", st["otherLen"] == len(img) and st["otherSha"] == hashlib.sha256(img).hexdigest(), st)
    check("S3 the bootloader check passed", st["verify"] == "ok", st)
    check("S3 boots app1 next", st["boot"] == "app1" and st["fwReady"], st)
    check("S3 restart set (1.5 s after the answer)", st["restartSet"] and not st["restartDue"], st)
    d.cmd("ADV 1600"); st = d.state(); check("S3 restart due after 1.5 s", st["restartDue"], st)
    d.cmd(f"DUMP {tmp}/s3slot.bin")
    check("S3 dumped slot = image", open(f"{tmp}/s3slot.bin", "rb").read() == img)
    # nothing more until the restart
    code, a = d.call("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": len(s3)})
    check("S3 a second update before the restart: 409", code == 409, (code, a))
    d.close()

    # 2. Heltec V4, its own file
    d = Dev(sim_h)
    code, a = send(d, hv, resend_at=(0,))
    st = d.state()
    check("Heltec fw.end ok", code == 200 and a.get("restart") is True, (code, a))
    check("Heltec slot = image", st["otherSha"] == hashlib.sha256(hv[192:]).hexdigest() and st["verify"] == "ok" and st["boot"] == "app1", st)
    d.close()

    # 3. the wrong board: the Heltec file to an S3 and the S3 file to a Heltec
    d = Dev(sim_s3); code, a = send(d, hv)
    check("Heltec file on S3: refused at fw.begin (variant)", code == 422 and a.get("code") == 3, (code, a))
    check("  nothing written, still app0", d.state()["boot"] == "app0" and d.state()["otherLen"] == 0)
    d.close()
    d = Dev(sim_h); code, a = send(d, s3)
    check("S3 file on Heltec: refused (variant)", code == 422 and a.get("code") == 3, (code, a))
    d.close()

    # 4. a changed header (the version made newer by hand): the signature fails, nothing is opened
    bad = bytearray(s3); bad[24:48] = b"9.9.9".ljust(24, b"\0")
    d = Dev(sim_s3); code, a = send(d, bytes(bad))
    check("changed header: refused (signature)", code == 422 and a.get("code") == 2, (code, a))
    check("  no transfer open", not d.state()["phoneOn"])
    d.close()

    # 5. a changed byte in the image: written, but refused at the end (hash); the running one stays the boot one
    bad = bytearray(s3); bad[192 + 500000] ^= 0x01
    d = Dev(sim_s3); code, a = send(d, bytes(bad))
    st = d.state()
    check("changed image byte: refused at fw.end (hash)", code == 422 and a.get("code") == 8, (code, a))
    check("  still boots app0, no restart", st["boot"] == "app0" and not st["restartSet"] and not st["fwReady"], st)
    d.close()

    # 6. a cut file (size from the header, fewer bytes): fw.end says what is missing
    d = Dev(sim_s3)
    code, a = d.call("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": len(s3)})
    t = a["t"]
    d.call("fw.data", {"t": t, "off": 192, "d": base64.b64encode(s3[192:192 + 4096]).decode()})
    code, a = d.call("fw.end", {"t": t})
    check("cut file: fw.end 409 + next", code == 409 and a.get("next") == 192 + 4096, (code, a))
    # wrong token, then abort with the right one
    code, a = d.call("fw.data", {"t": "0000000000000000", "off": 192 + 4096, "d": "AAAA"})
    check("another token: 409", code == 409, (code, a))
    code, a = d.call("fw.abort", {"t": t})
    check("fw.abort ok", code == 200 and not d.state()["phoneOn"] and not d.state()["fwActive"], (code, a))
    code, a = d.call("fw.data", {"t": t, "off": 192 + 4096, "d": "AAAA"})
    check("after abort: 409 no transfer", code == 409, (code, a))
    d.close()

    # 7. the phone goes quiet for 30 s: the device drops the transfer by itself
    d = Dev(sim_s3)
    code, a = d.call("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": len(s3)})
    d.cmd("ADV 29000"); d.cmd("TICK"); check("29 s quiet: still open", d.state()["phoneOn"])
    d.cmd("ADV 2000"); d.cmd("TICK"); st = d.state()
    check("31 s quiet: dropped, slot closed", not st["phoneOn"] and not st["fwActive"], st)
    # a new fw.begin replaces the phone's own earlier transfer
    code, a1 = d.call("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": len(s3)})
    code2, a2 = d.call("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": len(s3)})
    check("a new fw.begin replaces the open one", code == 200 and code2 == 200 and a1["t"] != a2["t"], (a1, a2))
    code, a = d.call("fw.data", {"t": a1["t"], "off": 192, "d": "AAAA"})
    check("  the old token is gone", code == 409, (code, a))
    d.close()

    # 8. only from the app: the web panel gets 403, and the rules that block a start
    d = Dev(sim_s3)
    code, a = d.web("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": len(s3)})
    check("web panel fw.begin: 403", code == 403, (code, a))
    for setup, name in (("SOS 1", "SOS on"), ("NET 1", "online update busy"), ("UP 1", "browser upload busy")):
        d.cmd(setup)
        code, a = d.call("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": len(s3)})
        check(f"{name}: fw.begin 409", code == 409 and "error" in a, (code, a))
        d.cmd(setup[:-1] + "0")
    d.cmd("PROB")
    code, a = d.call("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": len(s3)})
    check("new firmware on probation: 409", code == 409 and "checked" in a.get("error", ""), (code, a))
    d.close()

    # 9. an SOS heard while the restart waits: the restart waits for it
    d = Dev(sim_s3); code, a = send(d, s3)
    d.cmd("HEARD 1"); d.cmd("ADV 1600"); d.cmd("TICK")
    check("SOS heard: no restart yet", not d.state()["restartDue"])
    d.cmd("HEARD 0"); d.cmd("TICK"); d.cmd("ADV 1600")
    check("SOS over: restart 1.5 s later", d.state()["restartDue"])
    d.close()

    # 10. size and header shape
    d = Dev(sim_s3)
    code, a = d.call("fw.begin", {"hdr": base64.b64encode(s3[:100]).decode(), "size": len(s3)})
    check("short header: 400", code == 400 and a.get("field") == "hdr", (code, a))
    code, a = d.call("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": len(s3) + 1})
    check("size not the header's: 422 (size)", code == 422 and a.get("code") == 4, (code, a))
    code, a = d.call("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": 100})
    check("tiny size: 400", code == 400 and a.get("field") == "size", (code, a))
    # the biggest block the device names (4096) fits the link: answer and request sizes
    code, a = d.call("fw.begin", {"hdr": base64.b64encode(s3[:192]).decode(), "size": len(s3)})
    req = len(("fw.data\n" + json.dumps({"t": a["t"], "off": 192, "d": base64.b64encode(s3[192:192 + 4096]).decode()})).encode())
    check("a 4096-byte block is under the link's 24 KB", req < 24 * 1024, req)
    d.close()

    # 11. the same version as the running one is not taken (a device already on the release)
    if sim_same:
        d = Dev(sim_same); code, a = send(d, s3)
        check("same version: 409 not newer", code == 409 and a.get("running") == ver, (code, a))
        d.close()

    print(f"phone update sim: {OK} passed, {FAIL} failed")
    sys.exit(1 if FAIL else 0)

if __name__ == "__main__":
    main()
