#!/usr/bin/env python3
# Copies the phone firmware code out of src/web_api.inc, unchanged, for the PC simulation (sim.cpp):
# namespace phonefw {...}, bad(), phoneFw(), the two lines of api() that route fw.* and phoneApi().
import re, sys, pathlib
src = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
def between(a, b):
    i = src.index(a); j = src.index(b, i) + len(b)
    return src[i:j]
out = ["// made by extract.py from src/web_api.inc: do not edit\n"]
out.append(between("namespace phonefw {", "}  // namespace phonefw"))
out.append("\nnamespace webapi {\n")
out.append(between("int bad(String& out, const char* field, const char* why) {", "\n}\n"))
i = src.index("int phoneFw(const char* op, const char* body, String& out) {")
j = src.index("\nint api(const char* op, const char* body, String& out) {", i)
out.append("\n" + src[i:j] + "\n")
# api(): exactly the lines that reach the firmware transfer (the rest of api() is the web panel's)
route = 'if (!strncmp(op, "fw.", 3) && strcmp(op, "fw.rollback")) return phoneFw(op, body, out);'
assert route in src, "api() no longer routes fw.* like this: update extract.py"
out.append('int api(const char* op, const char* body, String& out) {\n  ' + route + '\n  out = "{\\"error\\":\\"unknown\\"}"; return 404;\n}\n')
out.append(between("int phoneApi(const char* op, const char* body, String& out) {", "\n}\n"))
out.append("\n}  // namespace webapi\n")
pathlib.Path(sys.argv[2]).write_text("".join(out), encoding="utf-8")
