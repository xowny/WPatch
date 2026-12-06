#!/usr/bin/env python3
"""negtest_rootsig_layout.py - proves G44 can go red.

A gate that cannot fail scores exactly like a working one, and this repo has been
burned by that repeatedly: G18b, G21, G23b, G28, G31, G32b, G33b, G34b, G36b and
G37b exist only because something once passed while checking nothing.

G44 makes two SEPARATE claims about the RTS0 layout reader, and this file proves
each one independently. They are separate because a single gate reporting only one
of them proves neither:

  freshness  the committed fixture is still what Microsoft's serializer emits
  layout     our reader reproduces the expected layout from that fixture

CASES:

  C1  clean fixture, layout        -> PASS   a gate that rejects everything is useless
  C2  register byte 5 -> 6         -> FAIL   the comparison must see a wrong register
  C3  table register read off the PARAMETER -> FAIL   the defect this gate was built for
  C4  committed blob does not match today's serializer -> FAIL   freshness must bite
  C5  blob truncated mid-payload   -> a NAMED refusal, not a partial layout

C2 is the case the gate exists for: the engine binds a descriptor table onto
registers we did not predict and the pass reads garbage, silently.

C3 is not hypothetical. That was a real defect in the first
tools/rootsig_driver.cpp, and it is the most instructive failure available here. A
descriptor table in D3D12_ROOT_PARAMETER has no register of its own - it is
identified by its POSITION, and in RTS0 v1 it stores a pointer to its range array -
so WpRootSigLayoutParam::base_register is 0 for a table and the register lives in
ranges[p.range_first]. Printing the parameter's own base_register gave 0/0 for
every table, which is CORRECT for a table whose range sits at register 0 in space 0
and wrong for every other one. The fixture contains exactly one such table, so a
fixture built only from tables would have passed that driver forever. It fails only
because the desc also carries a second table at register 5 in space 1 - which is
why the fixture's registers are non-contiguous and out of order, and why C3 is here
to keep that reason honest.

EVERY CASE RESTORES ITSELF. A negtest that leaves the tree mutated is worse than
the bug it probes; docs/CHANGELOG.md records a probe that left SSS out of
the user's live preset entirely.

usage: negtest_rootsig_layout.py
  exit 0 when every case behaved as specified, 1 otherwise
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIXTURES = os.path.join(ROOT, "analysis", "fixtures")
BLOB = os.path.join(FIXTURES, "rootsig_oracle.bin")
TEXT = os.path.join(FIXTURES, "rootsig_oracle.txt")
CHECKER = os.path.join(ROOT, "tools", "check_rootsig_layout.py")
DRIVER = os.path.join(ROOT, "tools", "rootsig_driver.cpp")
DRIVER_EXE = os.path.join(ROOT, "build", "rootsig_driver.exe")
CLANG = "C:/Program Files/LLVM/bin/clang++.exe"
DXIL = os.path.join(ROOT, "src", "dxil", "dxil_container.cpp")
CRT = os.path.join(ROOT, "src", "crt.cpp")

# range 1 of the oracle's desc, verbatim little-endian:
#   RangeType = UAV(1), NumDescriptors = 2, BaseShaderRegister = 5, RegisterSpace = 1
RANGE1_NEEDLE = (1).to_bytes(4, "little") + (2).to_bytes(4, "little") + \
                 (5).to_bytes(4, "little") + (1).to_bytes(4, "little")


def check(*extra: str, fixtures: str = FIXTURES) -> tuple[int, str]:
    proc = subprocess.run(
        [sys.executable, CHECKER, "--fixtures", fixtures, *extra],
        capture_output=True, text=True, cwd=ROOT)
    return proc.returncode, (proc.stdout or "") + (proc.stderr or "")


def build_driver(src_path: str, out_exe: str) -> tuple[bool, str]:
    proc = subprocess.run(
        [CLANG, "-target", "x86_64-pc-windows-msvc", "-std=c++17", "-O1",
         "-o", out_exe, src_path, DXIL, CRT],
        capture_output=True, text=True)
    return proc.returncode == 0, (proc.stdout or "") + (proc.stderr or "")


def main() -> int:
    failures: list[str] = []

    if not os.path.isfile(BLOB) or not os.path.isfile(TEXT):
        print("negtest: the committed fixture is missing; run the oracle first")
        return 1

    good_blob = open(BLOB, "rb").read()

    with tempfile.TemporaryDirectory() as tmp:
        def case_dir() -> str:
            d = tempfile.mkdtemp(dir=tmp)
            shutil.copyfile(BLOB, os.path.join(d, "rootsig_oracle.bin"))
            shutil.copyfile(TEXT, os.path.join(d, "rootsig_oracle.txt"))
            return d

        # ---- C1: the committed fixture must PASS the layout comparison ------
        rc, out = check("--layout-only")
        if rc != 0:
            failures.append("C1 the CLEAN fixture failed the layout comparison, so "
                            "every case below would be meaningless:\n%s" % out.strip())
        else:
            print("C1  clean fixture -> layout PASS     (as required)")

        # ---- C2: one register byte flipped must turn the COMPARISON red ------
        d = case_dir()
        mutated = bytearray(good_blob)
        pos = bytes(mutated).find(RANGE1_NEEDLE)
        if pos < 0:
            failures.append("C2 could not locate range 1 in the blob, so the "
                            "fixture's shape has changed and this case tests nothing")
        else:
            mutated[pos + 8] = 6        # BaseShaderRegister 5 -> 6, nothing else
            with open(os.path.join(d, "rootsig_oracle.bin"), "wb") as fh:
                fh.write(bytes(mutated))
            rc, out = check("--layout-only", fixtures=d)
            if rc == 0:
                failures.append(
                    "C2 a blob with range 1's BaseShaderRegister changed 5 -> 6 "
                    "still PASSED. The comparison cannot see a wrong register, "
                    "which is the one failure this gate exists for.")
            elif "base_register=5" not in out and "range_register=5" not in out:
                failures.append("C2 the gate went red but never named the "
                                "register it disagreed on:\n%s" % out.strip())
            else:
                print("C2  register 5 -> 6 -> layout FAIL    (as required)")

        # ---- C3: a driver that reads the table register off the PARAMETER ----
        src = open(DRIVER, encoding="utf-8").read()
        target = ("reg   = r.base_register;\n"
                  "                space = r.register_space;")
        broken = src.replace(
            target,
            "reg   = p.base_register;   /* BROKEN ON PURPOSE */\n"
            "                space = p.register_space;")
        if broken == src:
            failures.append("C3 the driver no longer contains the lines this case "
                            "mutates, so it tests nothing")
        else:
            header = '#include "%s"' % os.path.join(
                ROOT, "src", "dxil", "dxil_container.h").replace("\\", "/")
            broken_src = os.path.join(tmp, "broken_driver.cpp")
            with open(broken_src, "w", encoding="utf-8") as fh:
                fh.write(broken.replace('#include "../src/dxil/dxil_container.h"',
                                        header))
            broken_exe = os.path.join(tmp, "broken_driver.exe")
            ok, build_out = build_driver(broken_src, broken_exe)
            if not ok:
                failures.append("C3 the mutated driver did not compile:\n%s"
                                % build_out.strip()[:600])
            else:
                saved = DRIVER_EXE + ".negtest-saved"
                shutil.copyfile(DRIVER_EXE, saved)
                try:
                    shutil.copyfile(broken_exe, DRIVER_EXE)
                    rc, out = check("--layout-only")
                finally:
                    shutil.move(saved, DRIVER_EXE)
                if rc == 0:
                    failures.append(
                        "C3 a driver reading a descriptor table's register off the "
                        "PARAMETER rather than its RANGES still PASSED. That is the "
                        "exact defect this gate was built to catch, so the fixture "
                        "is not exercising a non-zero table and cannot.")
                else:
                    print("C3  table register read off the PARAM -> FAIL (as required)")

        # ---- C4: freshness must bite when the committed blob drifts ----------
        d = case_dir()
        drifted = bytearray(good_blob)
        drifted[pos + 8] = 6 if pos >= 0 else drifted[40]
        with open(os.path.join(d, "rootsig_oracle.bin"), "wb") as fh:
            fh.write(bytes(drifted))
        rc, out = check("--freshness-only", fixtures=d)
        if rc == 0:
            failures.append(
                "C4 a committed blob that no longer matches what Microsoft's "
                "serializer produces PASSED the freshness check. A ground truth "
                "that moves silently certifies nothing.")
        else:
            print("C4  drifted committed blob -> freshness FAIL (as required)")

        # ---- C5: a truncated blob must be REFUSED BY NAME, not half-parsed --
        d = case_dir()
        with open(os.path.join(d, "rootsig_oracle.bin"), "wb") as fh:
            fh.write(good_blob[:len(good_blob) - 12])
        proc = subprocess.run(
            [DRIVER_EXE, os.path.join(d, "rootsig_oracle.bin")],
            capture_output=True, text=True)
        out = (proc.stdout or "") + (proc.stderr or "")
        if proc.returncode == 0:
            failures.append(
                "C5 a blob truncated mid-payload was ACCEPTED and a full layout "
                "printed:\n%s\nA reader that invents parameters past the end of the "
                "buffer is the failure a capture path must never have."
                % out.strip())
        elif "REFUSED" not in out:
            failures.append(
                "C5 a truncated blob was rejected but not by NAME:\n%s\n"
                "\"refused every blob\" and \"refused this blob for a stated "
                "reason\" are different, and only the second one is evidence."
                % out.strip())
        else:
            print("C5  truncated blob -> %s (as required)" % out.strip().splitlines()[0])

    if failures:
        for f in failures:
            print("NEGTEST-FAILED: %s" % f)
        return 1
    print("NEGTEST-OK: G44 passes clean and goes red on a mutated register, on a "
          "driver that misreads a table's register, on a drifted fixture, and on a "
          "truncated blob - the last by name rather than by accident")
    return 0


if __name__ == "__main__":
    sys.exit(main())