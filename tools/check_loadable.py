#!/usr/bin/env python3
"""check_loadable.py - prove the linked ASI can actually be loaded by Windows.

A plugin that is built but silently ignored is the worst failure this project can
produce: there is no log, no error, and nothing on screen. From the user's side it
is indistinguishable from "the mod did nothing". Every check here is a property
the loader requires and that a bad link silently omits:

  * IMAGE_FILE_DLL - without it the loader treats the file as an executable.
  * DYNAMIC_BASE - a DLL is almost never mapped at its preferred base, so without
    this the image is either relocated blind or refused.
  * a non-empty base relocation table - with ASLR on, an image whose absolute
    addresses are not covered by relocations faults at load. RIP-relative code
    needs few of these, so a plausible-looking build can still be short of them.
  * a non-empty exception directory - this is where the OS finds the .pdata
    function table. The __try barriers in the hooks are only real if the loader
    can see them, and check_seh.py only inspects the objects, not the image.
  * a non-zero entry point - /ENTRY:DllMain has to have resolved to something.

Prints LOADABLE-OK and exits 0, or names what is missing and exits 1.
"""
import argparse
import os
import sys

try:
    import pefile
except ImportError:
    print("LOADABLE-FAILED: pefile is not installed in this interpreter")
    sys.exit(1)

# Spelled out rather than taken from the library. pefile's own names for these
# have moved between versions (this one has no FILE_DLL at all), and a gate that
# breaks when a dependency is upgraded is a gate that gets deleted. These values
# are from winnt.h and do not change.
IMAGE_FILE_DLL = 0x2000
IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE = 0x0040
DIR_EXCEPTION = 3
DIR_BASERELOC = 5


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pe", required=True)
    args = ap.parse_args()

    if not os.path.exists(args.pe):
        print(f"LOADABLE-FAILED: {args.pe} does not exist - run build.sh first")
        return 1

    pe = pefile.PE(args.pe, fast_load=False)
    fh = pe.FILE_HEADER
    oh = pe.OPTIONAL_HEADER
    problems = []

    print(f"loadable: {args.pe} ({os.path.getsize(args.pe)} bytes)")
    print(f"loadable: machine=0x{fh.Machine:x} image_base=0x{oh.ImageBase:x} "
          f"entry=0x{oh.AddressOfEntryPoint:x}")

    if not (fh.Characteristics & IMAGE_FILE_DLL):
        problems.append("IMAGE_FILE_DLL is not set - the loader would treat this as an "
                        "executable and never call DllMain")

    if not (oh.DllCharacteristics & IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE):
        problems.append("DYNAMIC_BASE is not set - a DLL is almost never mapped at its "
                        "preferred base, so this has to be on")

    reloc = oh.DATA_DIRECTORY[DIR_BASERELOC]
    if reloc.VirtualAddress == 0 or reloc.Size == 0:
        problems.append("the base relocation table is empty - with ASLR on, any absolute "
                        "address not covered by a relocation faults at load")
    else:
        n = 0
        for block in getattr(pe, "DIRECTORY_ENTRY_BASERELOC", []) or []:
            n += len(getattr(block, "entries", []) or [])
        print(f"loadable: base relocation table {reloc.Size} bytes, {n} entr(ies)")
        if n == 0:
            problems.append("the base relocation directory exists but contains no entries")

    exc = oh.DATA_DIRECTORY[DIR_EXCEPTION]
    if exc.VirtualAddress == 0 or exc.Size == 0:
        problems.append("the exception directory is empty - the OS finds .pdata through it, "
                        "so every __try barrier in the hooks would be invisible")
    else:
        print(f"loadable: exception table {exc.Size} bytes "
              f"({exc.Size // 12} RUNTIME_FUNCTION entries)")

    if oh.AddressOfEntryPoint == 0:
        problems.append("AddressOfEntryPoint is 0 - /ENTRY:DllMain resolved to nothing")

    text = [s for s in pe.sections if s.Name.rstrip(b"\0") == b".text"]
    if not text or text[0].Misc_VirtualSize == 0:
        problems.append("the .text section is empty")
    else:
        print(f"loadable: .text {text[0].Misc_VirtualSize} bytes")

    if problems:
        for p in problems:
            print(f"  FAIL: {p}")
        print(f"LOADABLE-FAILED: {len(problems)} problem(s)")
        return 1

    print("LOADABLE-OK: the image has everything the loader needs, including the "
          "relocations for ASLR and the exception table the barriers depend on")
    return 0


if __name__ == "__main__":
    sys.exit(main())
