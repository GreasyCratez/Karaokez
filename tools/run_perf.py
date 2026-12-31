#!/usr/bin/env python3
"""Compile and time the engine.   python tools/run_perf.py [an earlier kk_engine.h, its namespace renamed kkold]"""
import os
import subprocess
import sys

PROJ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SDK = os.path.abspath(os.environ.get("MPC_SDK") or os.path.join(PROJ, "..", ".."))
venv = os.path.join(SDK, ".sdk-tools", "zigenv", "Scripts" if os.name == "nt" else "bin", "python" + (".exe" if os.name == "nt" else "3"))


def one(name, extra=()):
    exe = os.path.join(PROJ, "build", name + ".exe")
    r = subprocess.run([venv, "-m", "ziglang", "c++", "-std=c++17", "-O2", "-DGC_MEMORY_CHECK", "-I" + os.path.join(SDK, "framework"),
                        "-I" + os.path.join(PROJ, "src"), *extra, os.path.join(PROJ, "tests", name + ".cpp"), "-o", exe], capture_output=True, text=True)
    if r.returncode:
        print(r.stdout + r.stderr)
        sys.exit("compile failed: " + name)
    return subprocess.run([exe] + [a for a in sys.argv[1:] if a != "--demo"], cwd=PROJ).returncode


os.makedirs(os.path.join(PROJ, "build", "demos"), exist_ok=True)


os.makedirs(os.path.join(PROJ, "build"), exist_ok=True)
old = os.path.abspath(sys.argv[1]).replace("\\", "/") if len(sys.argv) > 1 else None
del sys.argv[1:]
sys.exit(one("perf", ['-DKK_OLD="%s"' % old] if old else []))
