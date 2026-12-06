WPATCH
Performance and QOL tweaks for WWE 2K23.

    WWE 2K23/
      dinput8.dll        Ultimate ASI Loader (you supply this)
      WPatch.asi         this plugin
      WPatch.ini         configuration
      WPatch.log         written at runtime

WHAT EACH TWEAK DOES

Enabled                   Master switch. 0 disables everything.
ConfigVersion             INI format version. Leave alone.
SkipIntroMovies           Fast-forward the long startup films.
IntroWindowSeconds        Window for startup films, 0-600 s.
SkipMovieNames            Fast-forward films by name fragment.
FastFailDeadServers       Stop retrying dead servers while loading.
FixMessagePump            Remove the stall that slows the loading screen.
DisableCrashUpload        No crash reports to a service that is gone.
LazyBootRegistry          Skip a boot table the game never reads.
FixEventLeak              Release event objects that leak over time.
CacheMarkerNames          Cache name text instead of rebuilding it.
ParallelAssetDecompress   Decompress on all cores, not one at a time.
FixMovesInit              Skip the per-launch move data rebuild.
SkipBenchmarkProbe        Skip the per-launch benchmark disk scan.
SkipBinkSkipDecode        Faster Bink fast-forward.
ChainsawSfxFix            Stop a looping chainsaw sound event.
GuardRawInputFailure      Failed input read counts as no movement.
ClampErrorNameIndex       Keep the error-name lookup in bounds.
ClampBodyPartIndex        Keep body-part lookup inside its 20 names.
DisableRedirectFollow     No re-send after a redirect status.
WrapReplayCounter         Keep replay saves inside the 100-name limit.
MuteGatesFirst            Check mute before the sound lookup.
SkipDeadMovieCs           Drop a useless lock that runs during movies.
DumpDecodedOodle          Diagnostic. Dumps decoded data to disk.
D3D12PsoSubstitute        Unfinished. Leave at 0.
Diagnostics               Log a snapshot every 10 s for 3 minutes.

WPatch.ini documents each key where it is used, including what the game
does when the key is off.

REQUIREMENTS

* WWE 2K23 on Steam, PC.
* Ultimate ASI Loader (dinput8.dll) in the game folder. WPatch does not
  ship a loader and does not install itself.
* One specific game build. WPatch checks the size and SHA-256 of
  WWE2K23_x64.exe at load time and refuses anything else:

      size    60,611,944 bytes
      sha256  5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4

  A different build is refused by name in the log. It is not patched.

INSTALL

1. Put dinput8.dll (Ultimate ASI Loader, 64-bit) in the game folder.
2. Put WPatch.asi and WPatch.ini beside it.
3. Start the game.

There is no installer and no launcher. The loader picks the plugin up at
process start.

VERIFY IT LOADED

Open WPatch.log beside the executable. The first lines name the version,
the build id and the game build:

    WPatch 0.15.0
    self: build id=0x49ee3777 ...
    host: game version=1.0.0.0
    ini: ... bytes, 26 keys applied, 0 keys ignored, 0 duplicates

No log file means the loader did not load the plugin. Check that
dinput8.dll is the 64-bit loader and sits in the game folder.

UNINSTALL

Delete WPatch.asi. The game runs as it shipped. WPatch.ini and
WPatch.log are inert without it.

BUILD

    bash build.sh

Needs clang++ and lld-link from LLVM, the Windows SDK import libraries and
Git Bash. Success prints BUILD-OK. These run before it does:

selftest                  behaviour regressions in the patch layer
SEH-OK                    a __try body that compiled to no handler
FRAMES-OK                 a frame needing __chkstk, absent here
INI-CONTRACT-OK           the shipped INI drifting from the sources
REPRODUCIBLE-OK           a relink that is not byte-identical
LOADABLE-OK               missing relocations or exception table
import allowlist          anything outside KERNEL32 and USER32

The wider audit is tools/run_gates.sh, 47 gates over the sources, the docs
and the ledger. Toolchain versions are in docs/BUILD-RUN.md.

REPOSITORY LAYOUT

src/                      entry, INI reader, logger, PE handling, patches
src/patches/              one module per area of the game
src/d3d12/                engine-level render work: pipeline hooks
src/dxil/                 DXIL container parsing
src/generated/            checked-in DXIL blobs, vtable index
tools/                    gate checks, validators, analysis scripts
docs/                     build notes, status map, changelog, ledger

LICENSE

MIT. See LICENSE.
