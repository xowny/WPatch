#!/usr/bin/env python3
"""verify_sites.py - prove every IAT slot WPatch hooks is the slot it claims.

A wrong IAT slot does not fail loudly. It hooks an unrelated function, the plugin
loads, the log looks healthy, and the game misbehaves somewhere else entirely.
So every slot is checked against the real shipped executable rather than trusted:

  * the executable is identified by size and sha256 against the constants the
    plugin itself carries, so these assertions are about the same binary;
  * each (module, function) pair in src/hooks.cpp is resolved through the host
    import table, and the slot RVA must equal the constant next to it;
  * each hooked function must have exactly the number of call sites the design
    assumes - a changed count means the analysis is stale and needs re-review;
  * every call site of every bink2w64.dll import must fall inside the single
    contiguous band 0x1c90300..0x1c91500. That band is the whole reason IAT
    hooking is safe here: the game has no other path to Bink.

The RVAs and the spec rows are parsed out of src/hooks.cpp, so the check cannot
drift away from the code it is checking.

Prints SITES-OK and exits 0, or names the mismatch and exits 1.
"""
import hashlib
import os
import pickle
import re
import subprocess
import sys

ROOT = r"D:/DESKTOP/wwe23-mf/wpatch"
HOOKS_CPP = os.path.join(ROOT, "src", "hooks.cpp")
MAIN_CPP = os.path.join(ROOT, "src", "main.cpp")
EXE = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/WWE2K23_x64.exe"
CACHE = r"D:/DESKTOP/wwe23-mf/analysis/scratch/textscan_cache.pkl"
TEXTSCAN = r"D:/DESKTOP/wwe23-mf/tools/textscan.py"

# The one band that holds every Bink call in the executable. See src/hooks.cpp.
BAND_LO, BAND_HI = 0x1C90300, 0x1C91500

# Bink is an audio codec as well as a video one, and the audio side is not in the
# band. These three are the audio/output setup path, reached from the sound
# initialiser around 0x233e50 - a different subsystem from movie playback, and
# not on the frame pump the fast-forward hooks drive. They are listed rather than
# merely tolerated: any bink2w64 import referenced outside the band that is not
# named here fails the check, so this list cannot grow without someone deciding
# to let it. Every entry is also required to still be seen outside the band, so a
# stale entry fails too.
BAND_EXCEPTIONS = {
    "BinkSetMemory": "audio/output setup from the sound initialiser at 0x233e50",
    "BinkSetSoundSystem": "audio/output setup from the sound initialiser at 0x233e50",
    "BinkOpenDirectSound": "audio/output setup from the sound initialiser at 0x233e50",
}

# The call-site counts the design is built on. Not observations to be refreshed
# silently: if one changes, the hook's reasoning needs re-reading first.
EXPECTED_SITES = {
    "BinkOpen": 1,
    "BinkWait": 1,
    "BinkNextFrame": 2,
    "BinkShouldSkip": 2,
    "BinkClose": 1,
    "LoadImageA": 1,
}

RVA_RE = re.compile(r"^#define\s+(RVA_[A-Z0-9_]+)\s+(0x[0-9a-fA-F]+)u?\s*$", re.M)
SPEC_RE = re.compile(r'\{\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*(RVA_[A-Z0-9_]+)\s*,')
SHA_RE = re.compile(r'WP_HOST_SHA256\s*=\s*\n?\s*"([0-9a-f]{64})"')
SIZE_RE = re.compile(r"WP_HOST_SIZE\s*=\s*(\d+)u?")

problems = []


def fail(msg):
    problems.append(msg)
    print(f"  MISMATCH: {msg}")


def read(path):
    try:
        return open(path, "r", encoding="utf-8", errors="replace").read()
    except OSError as exc:
        print(f"SITES-FAILED: cannot read {path}: {exc}")
        sys.exit(1)


def refs_for_slot(slot):
    """Call sites of an import slot, from the textscan cache."""
    if not os.path.exists(CACHE):
        print("verify: no textscan cache - building it (this takes a minute)")
        subprocess.run([sys.executable, TEXTSCAN, "build"], check=True)
    cache = pickle.load(open(CACHE, "rb"))
    return cache["refs"].get(slot, [])


def main():
    src = read(HOOKS_CPP)
    main_src = read(MAIN_CPP)

    rvas = {name: int(val, 16) for name, val in RVA_RE.findall(src)}
    specs = SPEC_RE.findall(src)
    if not specs:
        print("SITES-FAILED: no hook spec rows found in src/hooks.cpp")
        return 1

    want_sha = SHA_RE.search(main_src)
    want_size = SIZE_RE.search(main_src)
    if not want_sha or not want_size:
        print("SITES-FAILED: could not read the host identity constants from main.cpp")
        return 1
    want_sha = want_sha.group(1)
    want_size = int(want_size.group(1))

    if not os.path.exists(EXE):
        print(f"SITES-FAILED: executable not found at {EXE}")
        return 1

    print(f"verify: executable {EXE}")
    actual_size = os.path.getsize(EXE)
    if actual_size != want_size:
        fail(f"size is {actual_size}, main.cpp pins {want_size}")
    digest = hashlib.sha256(open(EXE, "rb").read()).hexdigest()
    if digest != want_sha:
        fail(f"sha256 is {digest}, main.cpp pins {want_sha}")
    else:
        print(f"verify: size {actual_size} and sha256 match the pinned build")

    import pefile
    pe = pefile.PE(EXE)
    ib = pe.OPTIONAL_HEADER.ImageBase

    # (module.casefold(), function) -> slot RVA, straight from the host's table.
    slots = {}
    for entry in pe.DIRECTORY_ENTRY_IMPORT:
        dll = entry.dll.decode().casefold()
        for imp in entry.imports:
            if imp.name:
                slots[(dll, imp.name.decode("latin1"))] = imp.address - ib
    print(f"verify: host imports {len(slots)} named symbols")

    print(f"verify: {len(specs)} hook spec(s) in src/hooks.cpp")
    for module, func, rva_name in specs:
        if rva_name not in rvas:
            fail(f"{module}!{func} names {rva_name}, which has no #define in hooks.cpp")
            continue
        claimed = rvas[rva_name]
        actual = slots.get((module.casefold(), func))
        if actual is None:
            fail(f"{module}!{func} is not imported by the host at all")
            continue
        if actual != claimed:
            fail(f"{module}!{func} slot is 0x{actual:x}, hooks.cpp asserts 0x{claimed:x}")
            continue

        sites = refs_for_slot(actual)
        want_n = EXPECTED_SITES.get(func)
        if want_n is not None and len(sites) != want_n:
            fail(f"{module}!{func} has {len(sites)} call site(s), the design assumes {want_n}")
            continue

        where = ", ".join(f"0x{r:x}" for r, _ in sites[:4])
        print(f"verify: {module}!{func} slot 0x{actual:x} ok, {len(sites)} call site(s): {where}")

    # The band premise, in two parts.
    #
    # The safety-critical half: every call site of a function WPatch actually
    # hooks must be inside the band, or the fast-forward is incomplete and a
    # movie path is silently missed. That one is absolute.
    #
    # The other half: anything else in bink2w64.dll reached from outside the band
    # has to be a named exception. That is what turned the original claim ("all
    # Bink usage is in the band") into a claim that survives contact with the
    # binary - Bink also does audio, and the audio path is not in the band.
    hooked = {func for _, func, _ in specs}
    print(f"verify: checking every bink2w64.dll reference against the band "
          f"0x{BAND_LO:x}..0x{BAND_HI:x}")
    bink_slots = {k: v for k, v in slots.items() if k[0] == "bink2w64.dll"}
    total = 0
    exc_seen = set()
    for (dll, func), slot in sorted(bink_slots.items(), key=lambda kv: kv[1]):
        for site, text in refs_for_slot(slot):
            total += 1
            in_band = BAND_LO <= site < BAND_HI
            if in_band:
                continue
            if func in hooked:
                fail(f"hooked bink2w64!{func} is referenced at 0x{site:x} ({text}), "
                     f"outside the band - the fast-forward would miss this path")
            elif func in BAND_EXCEPTIONS:
                exc_seen.add(func)
                print(f"verify:   exception bink2w64!{func} at 0x{site:x} "
                      f"({BAND_EXCEPTIONS[func]})")
            else:
                fail(f"bink2w64!{func} is referenced at 0x{site:x} ({text}), outside "
                     f"the band and not a listed exception - review it, then add it "
                     f"to BAND_EXCEPTIONS with a reason if it is safe to ignore")

    for name in sorted(BAND_EXCEPTIONS):
        if name not in exc_seen:
            fail(f"BAND_EXCEPTIONS lists bink2w64!{name}, which is no longer "
                 f"referenced outside the band - remove the stale entry")

    print(f"verify: {total} reference(s) across {len(bink_slots)} bink2w64 import(s), "
          f"{len(exc_seen)} outside the band by exception")
    if total == 0:
        fail("no bink2w64.dll references found at all - the scan or the cache is wrong")

    if problems:
        print(f"SITES-FAILED: {len(problems)} problem(s)")
        return 1
    print(f"SITES-OK: every hooked slot resolved to the function it claims; every "
          f"reference to a hooked function lies inside the band; "
          f"{len(exc_seen)} audio-side reference(s) outside it are accounted for")
    return 0


if __name__ == "__main__":
    sys.exit(main())
