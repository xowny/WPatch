# WPatch reproduction pack: wave 15

> **Wave-22 status, 2026-09-27: three of the keys this document discusses no longer exist.**
> `SkipSplashScreen` and `EnableDebugDirectorGate` were removed outright in wave 22, and
> `BackgroundCakMount` was removed with them, so nothing about any of the three remains in the
> plugin, not the key, not the patch, not the hook. Every row below is the wave-15 reading and is
> left exactly as it read then. `docs/CHANGELOG.md` and `docs/STATUS-MAP.md` carry the current state.

For each shipped finding: minimal steps, expected vs actual, and the path to trigger it. Anything that could not
be reproduced is marked **unconfirmed** rather than quietly promoted.

---

## R1: W15-01, unclamped index into the error-name table (`ClampErrorNameIndex`)

**Status: confirmed at the byte level; the failure is reachable offline but has not been observed firing.**

### What the code does

`FUN_141f785b0` is 15 bytes: `movsxd rax,ecx` (sign-extend the caller's int), `lea rcx,[rip+0xa27476]`
(the 127-entry pointer table at `0x14299fa30`), `mov rax,[rcx+rax*8]`, `ret`. Nothing bounds the index. Callers
hand the result to a `%s`, e.g. `FUN_141f8c800`:

```
FUN_141f6fad0(param_1, 2, "recoverFromWebRequestError - ErrorStatus: %s FsmState: %s Mode: %s", uVar5, ...)
```

with the index taken from `(int)param_1[0x7c]`: a *saved web-request error status*, i.e. a number that arrives
from a server response. A negative index reads below the table, a large one reads past it, and either way a
pointer from arbitrary image bytes reaches `%s`.

### Minimal reproduction of the mechanism (no game needed)

```python
import pefile, struct
pe = pefile.PE(r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe", fast_load=True)
d = open(r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe","rb").read()
base, raw = 0x140000000, 0x297ba00          # .rdata
off = lambda va: raw + (va - base - 0x297d000)
tbl = 0x14299fa30
# in range:
for i in (0, 1, 126):
    p = struct.unpack_from("<Q", d, off(tbl + i*8))[0]
    print(i, hex(p), d[off(p):off(p)+32].split(b"\x00")[0])
# out of range: index 127 is not a pointer at all
print("127", d[off(tbl + 127*8):off(tbl + 127*8) + 8].hex(" "))
```

Expected: indices 0/1/126 yield `Ok`, `UnknownError`, `DnaProvider_InvalidContext`. Index 127 yields
`4f 6b 00 00 ...`: the string pool, i.e. treating it as a pointer reads `0x0000000000006b4f`.

### In-game trigger

Menu path: any flow that produces an out-of-range **web-request error status** while the game is offline;
the offline-service failures the game hits on every launch drive exactly these paths. Expect a log line naming
the clamped index. Until that line is seen, the clamp is untested against real input even though the site is proven.

### Why the fix is safe

Only an index that was already out of range changes; every in-range lookup returns exactly what it did before.
The installer re-derives the table length at runtime and refuses unless it reads 127.

---

## R2: W15-02, failed `GetRawInputData` replayed as mouse movement (`GuardRawInputFailure`)

**Status: the site is observed and byte-verified; whether the API ever fails in play is candidate (unconfirmed).**

### What the code does

The single call site `rva 0x1c741b5` calls through the USER32 IAT slot at `rva 0x297d878`
(`GetRawInputData`). The return value is never tested; the caller immediately tests only the buffer's first dword
and then consumes `[buf+0x1c]` (button flags) and `[buf+0x24]`/`[buf+0x28]` (`lLastX`/`lLastY`) as movement.
`GetRawInputData` returns `(UINT)-1` on failure, and the buffer is the same stack slot the previous call filled,
so a failed call replays the previous data.

### Verification of the site

```python
import pefile, struct
d = open(r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe","rb").read()
raw, base = 0x600, 0x140000000                    # .text
cs = 0x141c741b5
o = raw + (cs - base - 0x1000)
print(d[o:o+6].hex(" "))                          # ff 15 bd 96 d0 00
disp = struct.unpack_from("<i", d, o+2)[0]
print(hex(cs + 6 + disp))                         # 0x14297d878
```

### In-game trigger (to un-park)

Play a match and move the camera. The guard logs
`patch: GUARD_RAW_INPUT first GetRawInputData failure intercepted (call site rva 0x1c741b5, slot rva 0x297d878)
- zeroed N of the M bytes declared, API reported K ...` the first time a call fails. **The absence of that line is
also a result**: it means the failure path never fired, and the patch is then inert-but-harmless.

### The safety point the original brief got wrong

`*pcbSize` is an in/out parameter. The caller writes its **capacity** (0x50 = 80 bytes) there, and the API may
**replace** it with the size the call required: on a partial success that can be *larger* than the buffer.
Zeroing `*pcbSize` bytes would therefore run past the caller's 80-byte stack buffer, which sits `0x50` bytes from
the `/GS` cookie slot in the same frame. The shipped code reads the **declared capacity before the call** and uses
the post-call value only to *narrow*, with an absolute 4096-byte cap. The rule is the pure function
`wp_gri_zero_span`, driven directly by selftest `gri_zero_span_bounds`.

---

## R3: W15-07, a debug gate that can never be true (`EnableDebugDirectorGate`, ships 0)

**Status: confirmed at the byte level. Its effect on gameplay is unconfirmed and unknown.**

```
0x14194d290  41 c6 40 01 01            mov byte ptr [r8+1],1    ; result type = bool
0x14194d295  b0 01                     mov al,1                 ; success
0x14194d297  49 c7 40 08 00 00 00 00   mov qword ptr [r8+8],0   ; FALSE, always
0x14194d29f  c3                        ret
```

The immediate at VA `0x14194d29b` is `0x00`. Flipping it to `0x01` makes the condition return TRUE.

Verification:

```python
d = open(r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe","rb").read()
o = 0x600 + (0x14194d29b - 0x140000000 - 0x1000)
print(d[o])          # 0
```

### In-game trigger

Set `EnableDebugDirectorGate=1` **alone**, in a throwaway save, and record what changes. Revert to `0`. It ships
disabled precisely because the director branches behind it were never exercised by design: enabling them may be
interesting, unstable, or both. This is not a fix; it is an exposed oversight.

---

## R4 (W15-03, unbounded redirect chain) **backlog, not shipped**

`FUN_141f7dd00`, in the `else if (uVar7 < 400)` branch: `"Redirect code found, attempting redirect to: %s"` ->
`FUN_141f8d900` -> `FUN_141f7cc50(param_1)` resend, with no hop counter in the 232-line body. Server-dependent, and
the transport is dead offline, so a redirect chain cannot form in an offline session. Filed for completeness.

---

## R5 (W15-04 autosave / W15-05 replay ring) **parked, unconfirmed**

* `FUN_140dc22d0`: state at `+0x68`, countdown ints `+0x58`/`+0x5c`, tick `+0x60`, save posted via
  `FUN_14155d2f0(param_1+0xe,"common","2K18_autosave",...)`.
* `FUN_141984570` / `FUN_1419848e0`: replay ring writers, limit at `+0x3c`.

Neither is dismissed nor fixed. Un-park condition: a `Diagnostics=1` session that records autosave and replay
call counts and bytes written, so a change has a baseline to be judged against. Touching persisted data without
that baseline would trade a hypothetical write-amplification win for a real save-corruption risk.

---

## R6: build-blocking defects fixed this wave

| defect | reproduce | before | after |
|---|---|---|---|
| shipped INI vs contract drift | `bash build.sh` | `BUILD-FAILED (shipped INI drifted from the contract embedded in selftest.cpp)` | `BUILD-OK` |
| `__chkstk` link failure | `llvm-objdump -d build/selftest.obj` on `wp_selftest_run` | `mov eax,0x1018 / call __chkstk`; `undefined symbol: __chkstk` | frame stays small; helpers are `WP_NOINLINE` |
| Git Bash mangles linker flags | `bash build.sh` without `MSYS_NO_PATHCONV` | `could not open 'C:/Program Files/Git/nologo'` | `build.sh` exports `MSYS_NO_PATHCONV=1` |
