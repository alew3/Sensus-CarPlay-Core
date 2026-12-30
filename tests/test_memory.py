#!/usr/bin/env python3
"""Looks for memory leaks, and for memory that is used wrongly, with Valgrind: in what of the core needs no Windows (memory.c).

  python tests/test_memory.py [-v]                            needs: pip install ziglang

Valgrind runs on Linux. There it is used as it is; elsewhere it runs in a container, with Podman or Docker on this PC, whose image is made at the first run
(needs the internet, about a minute). What calls Windows cannot run there: for that, stories in test_unit.py count memory and handles (mapagain, maphandles)."""
import io
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "memory")
MOST_SECONDS = 900
IMAGE, MADE_BY = "carplay-core-valgrind", "FROM docker.io/library/debian:trixie-slim\nRUN apt-get update && apt-get install -y --no-install-recommends valgrind libc6-dbg && rm -rf /var/lib/apt/lists/*\n"
JOBS = {"play": "play map.h264", "small": "small map.h264", "fingers": "fingers map.h264", "turns": "turns map.h264", "lifts": "lifts map.h264"}
JOBS.update({"broken%d" % i: "broken map.h264 %d 25" % (i * 25) for i in range(4)})
JOBS.update({"nomem%d" % i: "nomem map.h264 %d 30" % (i * 30 + 1) for i in range(4)})
FOUND = {"leak": "definitely lost", "late": "Invalid read"}                    # Valgrind has to complain here
JOBS.update({name: name + " map.h264" for name in FOUND})
# each job into a file of its own, five at a time, and then all that they said. One that goes on for ever ends with 124
RUN = """while read name args; do echo "$name $args"; done < jobs | xargs -P 5 -L 1 sh -c 'n=$0; timeout 300 valgrind -q --leak-check=full --show-leak-kinds=all --errors-for-leak-kinds=all \\
  --error-exitcode=9 --num-callers=20 ./memory "$@" > $n.txt 2>&1; echo $? > $n.exit'
while read name args; do echo "==== $name $(cat $name.exit)"; cat $name.txt; done < jobs
"""
failed = []


def check(what, ok, seen=""):
    print(("ok     " if ok else "FAILED ") + what + ("" if ok else "\n" + seen))
    if not ok: failed.append(what)


def quiet(*command, **more): return subprocess.run(command, capture_output=True, text=True, **more)


def container():
    """Podman or Docker, if it runs on this very PC"""
    for name, where in (("podman", ["info"]), ("docker", ["context", "inspect", "--format", "{{.Endpoints.docker.Host}}"])):
        if not shutil.which(name): continue
        seen = quiet(name, *where)
        if seen.returncode or name == "docker" and not (os.environ.get("DOCKER_HOST") or seen.stdout.strip()).startswith(("unix:", "npipe:")): continue
        if not quiet(name, "version").returncode: return name


def build(machine):
    """for Linux, from copies of h264/ without what is only for the unit's processor"""
    shutil.rmtree(OUT, ignore_errors=True)
    here = lambda *p: os.path.join(OUT, *p)
    shutil.copytree(os.path.join(ROOT, "h264"), here("h264"), ignore=shutil.ignore_patterns("*.S", "libc"))
    def change(name, what, to, times):
        with open(here("h264", name), encoding="utf-8") as f: text, n = re.subn(what, to, f.read())
        assert n == times if times else n, "%s is not as this test knows it: %s" % (name, what)
        with open(here("h264", name), "w", encoding="utf-8") as f: f.write(text)
    change("config.h", r"(#define (?:ARCH_ARM|CONFIG_THUMB|HAVE_(?:ARMV\w+|NEON\w*|VFP\w*|ASM_MOD_Q|INLINE_ASM))) 1", r"\1 0", 0)
    change("decoder.c", r"static unsigned mark\[32\];", "static unsigned mark[128] __attribute__((aligned(16)));", 1)      # as large as Linux wants it
    with open(here("internal.h"), "w") as f:
        f.write('#pragma once\n#include "util.h"\nvoid row_colours(u32 *to, const u8 *y, const u8 *uv, int n);\nvoid row_mixed(u8 *to, const u8 *u, const u8 *v, int n);\n')
    core = ["util.c", "h264.c", "two.c"] + ["convert.c"] * (machine == "aarch64")                # which is written for ARM
    for name in core + ["util.h", "h264.h", "two.h"]: shutil.copy(os.path.join(ROOT, "core", name), OUT)
    ff = os.path.join(ROOT, "third_party", "ffmpeg")
    sources = [os.path.join(ff, d, n) for d in sorted(os.listdir(ff)) if d.startswith("lib") for n in sorted(os.listdir(os.path.join(ff, d))) if n.endswith(".c") and not n.endswith("_template.c")]
    made = quiet(sys.executable, "-m", "ziglang", "cc", "-target", machine + "-linux-gnu.2.28", *"-g -O1 -std=gnu11 -w -fno-sanitize=undefined -fno-math-errno -fno-strict-aliasing".split(),
                 "-DHAVE_AV_CONFIG_H", "-Dsoft_mark=_setjmp", "-I" + OUT, "-I" + here("h264"), "-I" + ff, *sources, here("h264", "decoder.c"), *[here(n) for n in core],
                 os.path.join(ROOT, "tests", "memory.c"), "-lm", "-o", here("memory"))
    if made.returncode: sys.exit("FAILED: it cannot be built\n" + made.stderr)
    shutil.copy(os.path.join(ROOT, "tests", "data", "map.h264"), OUT)
    with open(here("jobs"), "w", newline="\n") as f: f.write("".join("%s %s\n" % j for j in JOBS.items()))
    with open(here("run.sh"), "w", newline="\n") as f: f.write(RUN)


def run(engine):
    if not engine: return quiet("sh", "run.sh", cwd=OUT, timeout=MOST_SECONDS).stdout
    tar, name = io.BytesIO(), "%s-%d" % (IMAGE, os.getpid())
    with tarfile.open(fileobj=tar, mode="w") as t:
        for n in ("memory", "map.h264", "jobs", "run.sh"): t.add(os.path.join(OUT, n), n)
    try:
        ran = subprocess.run([engine, "run", "--rm", "-i", "--name", name, "--network", "none", IMAGE, "sh", "-c", "mkdir /w && cd /w && tar xf - && chmod +x memory && sh run.sh"],
                             input=tar.getvalue(), capture_output=True, timeout=MOST_SECONDS)
    except subprocess.TimeoutExpired:
        quiet(engine, "kill", name); sys.exit("FAILED: not done after %d s" % MOST_SECONDS)
    return (ran.stdout + ran.stderr).decode("utf-8", "replace")


engine = None if sys.platform == "linux" and shutil.which("valgrind") else container()
if not engine and not (sys.platform == "linux" and shutil.which("valgrind")):
    sys.exit("FAILED: Valgrind is needed: on Linux as a package, elsewhere Podman (podman machine start) or Docker on this PC")
if engine and quiet(engine, "image", "inspect", IMAGE).returncode:
    print("making the image %s with %s" % (IMAGE, engine)); made = quiet(engine, "build", "-t", IMAGE, "-", input=MADE_BY)
    if made.returncode: sys.exit("FAILED: no image\n" + made.stderr[-2000:])
build(quiet(engine, "run", "--rm", "--network", "none", IMAGE, "uname", "-m").stdout.strip() if engine else platform.machine())
text = run(engine)
said = {m[0]: (int(m[1]), m[2]) for m in re.findall(r"^==== (\w+) (\d+)\n(.*?)(?=^==== |\Z)", text, re.S | re.M)}
if "-v" in sys.argv: print(text)
check("every part has run", set(said) == set(JOBS), text[-3000:])
for name, (code, what) in said.items():
    if name in FOUND: check("Valgrind sees a mistake that is made on purpose: " + name, code == 9 and FOUND[name] in what, what)
    else: check("%s: no leak, and nothing used wrongly" % JOBS[name], code == 0 and "==" not in what, what[:6000])
sys.exit(1 if failed else 0)
