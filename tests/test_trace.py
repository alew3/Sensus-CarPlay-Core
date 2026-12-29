#!/usr/bin/env python3
"""core/trace.c, the [path] lines in the log of an IHU 3.0, built for the PC (trace_test.c); and whether path.py understands them.

  python tests/test_trace.py                          needs: pip install ziglang"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T, OUT = os.path.join(HERE, "tests"), os.path.join(HERE, "build", "host")
os.makedirs(OUT, exist_ok=True)
exe = os.path.join(OUT, "trace_test" + (".exe" if os.name == "nt" else ""))
more = [] if os.name == "nt" else ["-I" + os.path.join(T, "host30", "posix")]
subprocess.check_call([sys.executable, "-m", "ziglang", "cc", "-O1", "-w", "-I" + os.path.join(T, "host30"), *more, os.path.join(T, "trace_test.c"), "-o", exe])
ran = subprocess.run([exe], capture_output=True, text=True, timeout=60)
print("\n".join(x for x in ran.stdout.splitlines() if not x.startswith("[path]")))
log = os.path.join(OUT, "trace_test.log")
with open(log, "w") as f: f.write(ran.stdout.partition("== late")[2].partition("ok ")[0])
read = subprocess.run([sys.executable, os.path.join(T, "path.py"), log], capture_output=True, text=True)
print(read.stdout + read.stderr)
took = {k: float(v) for k, v in re.findall(r"^  (even|late) .*? in the decoder +([\d.]+) ms", read.stdout.partition("smoothest")[0], re.M)}
good = len(took) == 2 and took["late"] > took["even"] + 1
print("ok    path.py finds the late steps, and that the decoder took long for them" if good else "FAILED path.py does not find what was put in")
sys.exit(ran.returncode or not good)
