#!/usr/bin/env python3
"""WindClone — verify the Python scripts shipped in the ISO.

Boots windclone.iso headless; the kernel's Python boot self-test runs
/bin/mpy on /tests/python/*.py through /bin/sh, then this script checks the
script output markers and the success line in the serial log.

Usage: python3 tools/tests/test-python.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys
import time

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
LOG = "/tmp/wc-python-test.log"
QEMU = os.environ.get("QEMU", "qemu-system-x86_64")

WANT = [
    "PYTEST hello: WindClone 14 9",
    "PYTEST loop 0 0",
    "PYTEST loop 2 4",
    "PYTEST fib: 0 1 1 2 3 5 8 13 21 34",
    "PYTEST fib sum: 88",
    "PYTEST sort: [1, 2, 3, 5, 7, 9]",
    "PYTEST dict: ['c', 'd', 'e', 'i', 'l', 'n', 'o', 'w'] 1 2 8",
    "PYTEST comp: [1, 9, 25]",
    "PYTEST str: PYTHON yth hon mpython 2",
    "PYTEST split: ['a', 'b', 'c'] a-b-c",
    "PYTEST float: 3.75 2.5 10.0 7.0 3.5",
    "PYTEST float2: -7 3 1024 1.5 8.0",
    "PYTEST float3: 3.14 2 4 4.25",
    "PYTEST float4: True 1000.0 0.25",
    "PYTEST slice str: wncoe enolcdniw idl eocnw",
    "PYTEST slice bytes: b'ace' b'fedcba'",
    "PYTEST slice tuple: (0, 2, 4) (5, 3, 1) (1, 3)",
    "PYTEST slice list: [0, 3, 6, 9] [9, 6, 3, 0] [8, 6, 4]",
    "PYTEST math: 1.414 1024.0 2.718 1.0",
    "PYTEST math2: 1.0 1.0 0.7850000000000001 180.0",
    "PYTEST math3: 2 3 -2 120 True",
    "PYTEST math4: (0.5, 4) 0.25 12.0",
    "PYTEST import: 8 42 modtest wclib 1 2.0",
    "PYTEST argv: True True True",
    "PYTEST io: 28 hello windclone 2 second line True True",
    "PYTEST inline: 42",
    "PYTEST sh: 42",
    "PYTEST fail: before error",
    "ValueError: intentional",
    "PYTEST repl: 3.5",
    "WindClone system report",
    "report saved: /tmp/sysinfo.txt",
    "PYTEST sysinfo: WINDCLONE-PC uptime ",
    "PYTEST mem: ",
    "PYTEST wc: 9 74 396 /etc/motd",
    "backup: archived ",
    "PYTEST backup: python ",
    "PYTEST backup tar: True True True",
    "WindClone system information",
    "PYTEST wcinfo: WINDCLONE-PC kernel ",
    "wcbackup: restored ",
    "PYTEST wcbackup restore: ",
    "PYTEST restored: True",
    "findpkg: ",
    "PYTEST findpkg: 2 wcinfo.py wclib.py",
    "PYTEST js: 42",
    "js stats: lines=",
    "js findword: 1",
    "js jsonfmt: ok",
    "\"langages\": [",
    "java primecount: 46",
    "java argsinfo: argc = 2",
    "arg: WindClone",
    "arg: Java",
    "java textstats upper: WINDCLONE",
    "java textstats: lines=3 words=3 chars=15 vowels=5 consonants=10 other=0",
    "java textstats: freq max=n x2",
    "java textstats: cmd=inconnu/reponse",
    "java textstats: joined=WindClone,Java,VM",
    "java textstats: eq=0 empty=1 starts=1 ends=1 idx=4 concat=WindClone",
    "java textstats: err ok last=vm",
    "java base: rev=enolCdniW len=9",
    "java base: sb=WindClone trim=[WindClone VM] repl=windClone VM",
    "java base: upper=WINDCLONE VM lower=windclone vm eqi=true",
    "java base: last=6 cmp=0",
    "java base: chars=12 first=W sbchar=W",
    "java base: char=true true true Q q",
    "java base: num=ff 123456789012 42 2147483647",
    "java base: math=9 5 3 3",
    "java base: copy=4,8,15",
    "step: java ok (JVM /bin/java, jars primecount, argsinfo, textstats et baseruntime)",
    "<h1>WindClone Langages</h1>",
    "<a href=\"https://github.com/cameleonnbss/windclone\">le depot</a>",
    "<li>C++</li>",
    "<pre><code>int main(void) { return 0; }",
    "step: md2html ok (Markdown -> HTML C++ /bin/md2html, /etc/wc-md.md)",
    "cxxstl: sorted=1,2,3,5,8",
    "cxxstl: words=alpha,beta,gamma",
    "cxxstl: opt=42 7",
    "cxxstl: caught=out_of_range string=ok",
    "step: cxx stl ok (C++ STL subset, templates and exceptions /bin/cxxstl)",
    "PYTEST findfile: True 1",
    "PYTEST findfile: False 1",
    "findfile: 1 match(es) for fib.py in /tests/python",
    "findfile: 1 match(es) for text 'PYTEST fib' in /tests/python",
    "rust: wc_json selftest",
    "step: rust json ok (wc_json no_std parser/encoder + ini/toml reader)",
    "cxx: taskmgr model selftest",
    "step: cxx taskmgr model ok (C++ sort/refresh for Task Manager)",
    "step: python ok (MicroPython interpreter /bin/mpy, scripts via /bin/sh)",
]

if not os.path.exists(ISO):
    raise SystemExit("test-python: missing ISO %s" % ISO)

try:
    os.unlink(LOG)
except OSError:
    pass

cmd = [QEMU, "-cdrom", ISO, "-m", "512", "-display", "none", "-no-reboot",
       "-monitor", "none", "-serial", "file:" + LOG]
proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL,
                        stderr=subprocess.DEVNULL)
ok = False
try:
    deadline = time.time() + 45
    while time.time() < deadline:
        if proc.poll() is not None:
            break
        if os.path.exists(LOG):
            with open(LOG, "rb") as fh:
                data = fh.read()
            # Some markers (js, java) are printed after "step: python ok";
            # wait for the whole self-test, not just that early line.
            if b"KERNEL PANIC" in data or all(w.encode() in data for w in WANT):
                ok = True
                break
        time.sleep(0.2)
finally:
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()

text = open(LOG, errors="replace").read() if os.path.exists(LOG) else ""
missing = [w for w in WANT if w not in text]
if missing:
    print("PYTHON TEST FAILED; missing markers:", missing)
    print("\n".join(text.splitlines()[-25:]))
    raise SystemExit(1)
if "KERNEL PANIC" in text:
    print("PYTHON TEST FAILED: kernel panic during Python self-test")
    raise SystemExit(1)
print("PYTHON TEST OK (%d script markers, MicroPython via /bin/sh)" % len(WANT))
