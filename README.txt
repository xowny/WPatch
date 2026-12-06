WPATCH
Performance and QOL tweaks for WWE 2K23.

    WWE 2K23/
      dinput8.dll        Ultimate ASI Loader (you supply this)
      WPatch.asi         this plugin
      WPatch.ini         configuration
      WPatch.log         written at runtime

WHAT EACH TWEAK DOES

Enabled                   Master switch. 0 turns every tweak off without
                          touching the rest of the file.
ConfigVersion             Format version of the INI. Leave it alone.
SkipIntroMovies           Fast-forward the long startup films.
IntroWindowSeconds        How hard films inside the first N seconds are
                          fast-forwarded. Range 0-600.
SkipMovieNames            Fast-forward specific films by name fragment,
                          anywhere in the game.
FastFailDeadServers       Stop retrying dead online servers so the loading
                          screen keeps moving.
FixMessagePump            Remove the stall that makes the loading screen
                          update slowly.
DisableCrashUpload        Keep crash reports on your disk instead of sending
                          them to a service that no longer exists.
LazyBootRegistry          Skip building a boot table at startup that the game
                          never reads from.
FixEventLeak              Release internal event objects that leak over a long
                          session.
CacheMarkerNames          Reuse loaded name text instead of rebuilding it,
                          which cuts repeated stutter.
ParallelAssetDecompress   Decompress game data on all cores instead of one at
                          a time.
FixMovesInit              Skip the per-launch rebuild of saved move data.
SkipBenchmarkProbe        Stop the per-launch disk scan for a benchmarking
                          tool.
SkipBinkSkipDecode        Make Bink fast-forward much faster, including the
                          game's own catch-up when video falls behind.
ChainsawSfxFix            Stop a looping sound event that leaked out.
GuardRawInputFailure      A failed mouse or controller read counts as no
                          movement instead of repeating the last one.
ClampErrorNameIndex       Keep an error-name lookup inside the table, closing
                          a crash-or-garbage path.
ClampBodyPartIndex        Keep the creation suite's body-part lookup inside
                          its 20-name list.
DisableRedirectFollow     Stop re-sending a web request after a redirect
                          status.
WrapReplayCounter         Keep saved highlights inside the game's 100-name
                          file limit instead of filling the folder forever.
MuteGatesFirst            Check whether a sound is muted before looking up the
                          event, not after.
SkipDeadMovieCs           Remove a useless lock that runs during every movie.
DumpDecodedOodle          Diagnostic. Writes decompressed game data to disk.
                          Off by default.
D3D12PsoSubstitute        Arms engine-level shader substitution. Unfinished.
                          Leave at 0.
Diagnostics               Writes a progress snapshot to the log every ten
                          seconds for the first three minutes.

WPatch.ini documents each key at the point of use, including what the game does
when the key is off. Read that file rather than this one.

REQUIREMENTS

* WWE 2K23 on Steam, PC.

* Ultimate ASI Loader (dinput8.dll) in the game folder. WPatch does not ship
  a loader and does not install itself.

* One specific game build. The plugin checks the size and SHA-256 of
  WWE2K23_x64.exe at load time and refuses to patch anything else:

      size    60,611,944 bytes
      sha256  5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4

  A different build is refused by name in the log. It is not patched
  optimistically.

INSTALL

1. Put dinput8.dll (Ultimate ASI Loader, 64-bit) in the game folder.
2. Put WPatch.asi and WPatch.ini beside it.
3. Start the game.

There is no installer and no launcher. The loader picks the plugin up at
process start.

VERIFY IT LOADED

Open WPatch.log beside the executable. The first lines name the version, the
build id and the game build:

    WPatch 0.15.0
    self: build id=0x49ee3777 ...
    host: game version=1.0.0.0
    ini: ... bytes, 26 keys applied, 0 keys ignored, 0 duplicates

If that file does not appear, the loader did not load the plugin. Check that
dinput8.dll is the 64-bit loader and that it sits in the game folder, not in a
subfolder.

UNINSTALL

Delete WPatch.asi. The game runs as it shipped. WPatch.ini and WPatch.log are
inert without the plugin and can be deleted too.

BUILD

    bash build.sh

The build needs clang++ and lld-link from LLVM, the Windows SDK import
libraries, and Git Bash. It compiles the image, then runs the checks that
matter at link time:

selftest                  behaviour regressions in the patch layer
SEH-OK                    a __try body that compiled to no exception handler
FRAMES-OK                 a stack frame that needs __chkstk, which this image
                          lacks
INI-CONTRACT-OK           the shipped INI drifting from the keys the sources
                          declare
REPRODUCIBLE-OK           a relink that is not byte-identical
LOADABLE-OK               missing relocations or exception table
import allowlist          anything outside KERNEL32 and USER32

Success prints BUILD-OK. The wider audit lives in tools/run_gates.sh, which
runs 47 gates over the sources, the docs and the ledger. Details, including
the toolchain versions this was verified against, are in docs/BUILD-RUN.md.

REPOSITORY LAYOUT

src/                      the plugin: entry point, INI reader, logger, PE
                          handling, patch modules
src/patches/              one module per area: boot, bink, audio, input,
                          memory, net, render, replay
src/d3d12/                engine-level render work: pipeline hooks, root
                          signature parsing
src/dxil/                 DXIL container parsing
src/generated/            checked-in DXIL blobs and the generated vtable index
tools/                    gate checks, validators and the analysis scripts the
                          findings cite
docs/                     build notes, status map, changelog, findings ledger

LICENSE

MIT. See LICENSE.
