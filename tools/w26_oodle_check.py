#!/usr/bin/env python3
"""Confirm the codec: does the shipped DLL export Oodle decompression?

Both games' executables import oo2core_9_win64.dll. If that library exports
OodleLZ_Decompress, then the archive's opacity is not a custom cipher - it is Oodle
compression, and the TOC is one of the compressed blobs. That matters twice over:
it explains every failed black-box test this continuation ran, and it gives a
concrete route (call the shipped DLL) instead of reversing an unknown transform.
"""
import pefile

PATHS = [
    r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/oo2core_9_win64.dll",
    r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K26/oo2core_9_win64.dll",
]

for p in PATHS:
    print("=" * 80)
    print(p)
    try:
        pe = pefile.PE(p, fast_load=True)
        pe.parse_data_directories(
            directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
        ex = getattr(pe, "DIRECTORY_ENTRY_EXPORT", None)
        names = [e.name.decode() for e in ex.symbols if e.name] if ex else []
        print("  exports: %d" % len(names))
        interesting = [n for n in names if "Decompress" in n or "LZ" in n or "Kraken" in n or "Mermaid" in n]
        for n in sorted(interesting):
            print("     %s" % n)
        if not interesting:
            print("     (none matched Decompress/LZ/Kraken/Mermaid - first 20 exports: %s)" % names[:20])
        print("  machine 0x%x  image size 0x%x" % (pe.FILE_HEADER.Machine, pe.OPTIONAL_HEADER.SizeOfImage))
        pe.close()
    except Exception as exc:
        print("  ERROR: %s" % exc)
