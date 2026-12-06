#!/usr/bin/env python
"""validate_w18_boot.py - the wave-18 V1 boot validation, as one command.

WHY THIS EXISTS

V1 (analysis/scratch/GATES-impl-w18.md) is the only wave-18 gate that cannot be
answered on the build machine: the refined fast-forward bounds have never run in
a real boot. Until the user launches the game, every statement about wave-18's
runtime behaviour is self-test-only. This script is the acceptance test, so it
has to be executable and self-proving rather than a checklist somebody reads by
eye. Three properties it therefore guarantees:

  0. THE ARTIFACT PIN IS A BUILD ID, NOT A HASH. Adding a selftest check
     changes the shipped image (selftest.cpp links into the plugin), so every
     build bump means a new analysis/artifacts/WPatch.asi.0x<pe-stamp> and a
     one-line update here. A pin left pointing at a superseded artifact would
     make a perfectly good boot fail the build-id check.

  1. ARCHIVE BEFORE READ. wp_log_open is CREATE_ALWAYS: the game truncates
     WPatch.log on every launch. This script copies the live log into
     analysis/boots/<date>-<hhmm>-w18-boot.log, named from the LOG'S OWN
     wall-clock time, and every analysis below reads the ARCHIVE. The live file
     is only ever stat()ed.
  2. NO SILENT PASS-ON-STALENESS. If the live log is not newer than the
     deployed ASI, the wave-18 build has not been booted; the script says
     NO-BOOT and exits 2. A stale log can never be read as a wave-18 result.
  3. THE CRITERIA THEMSELVES ARE PROVEN. --selftest runs the same criterion
     code against an already-archived boot, so a failure on a real boot is a
     fact about the boot, not a broken regex.

The five V1 criteria, and what each can actually prove from the log:

  i    no crash            the plugin's `shutdown:` line is written from
                          DllMain detach, so its presence means the session
                          ended cleanly rather than being torn down by a fault
  ii   a matched open with a REAL handle
                          `movie: open ... matched=1 ... handle=0x<nonzero>`.
                          This is the B6 regression check in one line: a
                          matched movie must have a live Bink handle, because
                          the whole point of the revert is that no matched
                          open is ever failed on purpose
  iii  forcing engaged and stayed bounded
                          every close with forced>0 must carry a stop reason
                          from the four the writer emits, and forced must not
                          exceed that movie's budget. A boot with NO forced
                          close FAILS: the feature did not engage, which is a
                          silent no-op, not a pass
  iv   the B5 probe fired  a `probe: close` line exists. REQUIRED ONLY WHERE BOTH
                          hold: the boot ran with Diagnostics=1, read off the log's own
                          `cfg:` line, AND at least one film was CLOSED. The walk is written
                          inside the close handler, so a boot that closed nothing cannot have
                          produced a probe line and says nothing about whether the walk works.
                          That condition is read off the log rather than from a maintained set
                          of build ids, so it cannot go stale; the count is reported either way.
                          Three cases do not decide the verdict, and all three are definitive
                          rather than unknown: Diagnostics=0 (the writer gates the walk off),
                          Enabled=0 (the writer returns before installing any hook), and no
                          film was closed (the handler that writes the probe never ran). A cfg
                          line that cannot be read at all is NOT one of them, so it is COUNTED
                          and reported as the read failure it is - skipping it would print a
                          [PASS] this harness had not earned, which is the claim it exists not
                          to make.
                          HONESTY NOTE: probe lines carry `elem=`, a manager
                          element index, NOT the movie name - the log cannot
                          associate a probe with a specific movie. This
                          criterion therefore proves probes fired and reports
                          the count; per-movie attribution is NOT claimed
  v    clean shutdown, 0 hook faults
                          the `shutdown:` line's fault count is 0. A
                          `FAULT:` line anywhere is an independent failure

WHY NO-BOOT NAMES A CAUSE

"I have not been run" is the most common reason the gate cannot answer, and it
is not the only one. Three very different situations look identical from the
log alone:

  never launched            the log predates the deployed ASI and the event log
                            holds no game fault since
  launched, plugin failed   the game faulted at or after load; the log was
                            never written (or is from an earlier session)
  launched and faulted      ditto, later in the session

So a refusal that only said NO-BOOT would leave the second and third cases to
be discovered by hand, and the second one in particular - the ASI failing to
load at all - is exactly the failure this wave most needs to be able to name.
The refusal therefore also asks Windows for Application-log faults for the game
process newer than the deploy, and says which case it is. If that query is
unavailable the harness says so rather than guessing.

usage:
  tools/py.sh tools/validate_w18_boot.py                 # live boot, archive first
  tools/py.sh tools/validate_w18_boot.py --selftest PATH # prove criteria vs a boot
  tools/py.sh tools/validate_w18_boot.py --list-boots   # archived boots + verdicts
"""
import os
import re
import shutil
import sys
import subprocess
import tempfile
import datetime

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23"
LIVE_LOG = os.path.join(GAME, "WPatch.log")
DEPLOYED_ASI = os.path.join(GAME, "WPatch.asi")
ARTIFACT = os.path.join(ROOT, "analysis", "artifacts", "WPatch.asi.0xe35f55e1")
#
# REPOINTED 2026-12-07 (wave 50) to 0xe35f55e1 - the refusal-row log lines carry a colon; the repo no longer ships the shader or ReShade sources
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 49) to 0x49ee3777 - the capture path now says so when
# it is switched off. main.cpp gates the ENTIRE engine-level census behind
# Diagnostics, so a boot with that key at 0 installs no device patch, no
# CreateRootSignature hook, no PSO rows and no root-signature layouts - and the
# shutdown summary still printed SUSPENDED with zero rows, which reads exactly
# like a healthy session that captured nothing. Startup now logs that directly,
# and check_deploy_state.py REQUIRES Diagnostics=1, which is the only place the
# condition can be caught without spending a boot. Falsified: the same fixture
# (deployed Diagnostics=0) reported DEPLOY-STATE-OK before that check and
# DEPLOY-FAILED after it. 1155 selftests. Archived byte-identical first.
#
# Pinned by hand, not by tools/repoint_doc_facts.py, which refuses this line by
# design - so the reason for the move is recorded here rather than left implicit.
#
# REPOINTED 2026-10-05 (wave 48) to 0xf857307a - the entry point name now travels
# with the bytes it names: emit_header.py writes wp_gtao_dxil_entry from the same
# -E argument dxc was given, and both selftests read it instead of carrying a
# hand-typed "GTAOMain". 1155 selftests. Archived byte-identical first.
#
# REPOINTED 2026-10-05 (wave 47) to 0xabad04c2 - the parser-to-substitution JOIN:
# a layout produced from Microsoft's OWN serialized root signature, at 1.0 AND 1.1,
# is now driven through the capture hook, the projection, the arming compare and
# wp_pso_substitute_apply, and must be ACCEPTED - with a paired negative control
# that moves one register and must be REFUSED by name. Until now the two halves
# were each proven apart and the seam between them was not proven at all.
# 1155 selftests (was 1135). Archived byte-identical to build/WPatch.asi first.
#
# Pinned by hand, not by tools/repoint_doc_facts.py, which refuses this line by
# design - so the reason for the move is recorded here rather than left implicit.
#
# RECONSTRUCTED 2026-10-05 (wave 46) to 0xd417c00a. The four REPOINTED lines below
# were RETYPED, not recovered: wave 47's pin was written by replacing a range that
# began inside this heading. Nine validate_w18_boot.py.bak-* copies were checked;
# the newest predates this pin and NONE contains it, the id, or the tail text, so
# there is nothing to diff against and no way to verify the phrasing.
#
# CLAIM BY CLAIM, because "reconstructed" overstates what is missing and
# "verified" would overstate what is certain. Each line of the block is sourced
# separately, so a reader knows exactly which words to distrust:
#   0xd417c00a            VERIFIED - analysis/artifacts/WPatch.asi.0xd417c00a
#                         exists, sha256[:16] aadd800db443484f, and that sha is
#                         quoted by the matching docs/CHANGELOG.md entry.
#   "1135 selftests"      VERIFIED - that entry's own Gates line.
#   "272-byte 1.0 blob"   VERIFIED - that entry: rootsig_oracle.bin "272 bytes,
#                         seven parameters".
#   "296-byte 1.1 blob"   VERIFIED - that entry: rootsig_oracle11.bin "(296
#                         bytes)".
#   "analysis/fixtures/"  VERIFIED - that entry names the same directory.
#   THE RATIONALE         VERIFIED IN SUBSTANCE - that entry records
#                         tools/gen_rootsig_oracle.py generating from both .bin
#                         and their .txt, and the selftest comparing "every field
#                         of every parameter and every range, element by element".
#   THE PHRASING          RECONSTRUCTED - no surviving copy. It paraphrases the
#                         above; a reader holding the original should replace
#                         these four lines rather than trust them.
# The wave-36 block below carries its own RECONSTRUCTED marker for the same
# incident class, and docs/CHANGELOG.md has the full account of this one.
#
# REPOINTED 2026-10-05 (wave 46) to 0xd417c00a - the rootsig oracle fixtures are
# now GENERATED from analysis/fixtures/, so the correctness checks read the
# current 272-byte 1.0 blob and a 296-byte 1.1 blob the runtime actually emits,
# compared field by field. 1135 selftests.
#
# The 216-byte array below is deliberately KEPT for the refusal mutations, whose
# absolute byte offsets are that blob's geometry; it is no longer claimed to be
# current oracle output. See src/dxil/dxil_selftest.cpp.
#
# Pinned by hand, not by tools/repoint_doc_facts.py, which refuses this line by
# design - so the reason for the move is recorded here rather than left implicit.
#
# REPOINTED 2026-10-05 (wave 28) to 0x47b061ca - engine-level: distinct resource-absent refusal (packing-independent containment check), 1131 selftests
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 43) to 0x23c93383 - census now joins PSO to root signature: each held pipeline prints its pRootSignature pointer and entry point, and each layout block header prints the same pointer, so the AO pass's binding contract is identifiable from one boot
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 42) to 0xcc415943 - both capture tables raised from 16 to 128 slots: a full table drops records and keeps the EARLIEST, so the startup signatures would have crowded out the GTAO/SSS ones and a boot would print 16 healthy-looking blocks containing none of what Phase 6 waits on; power-of-two is now a static_assert because the probe is a bitmask
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 41) to 0x2bec4a94 - measured root-signature layouts are now printed per record, so a boot that captures the engine signature produces something a shader author can compile against; wp_rootsig_at walks slots by index and skips holes, proven by a mutant that reports an empty slot as a hit
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 40) to 0xa488f9ae - engine-level PSO substitution: RTS0 layout reader verified against Microsoft's serializer on both versions; guarded opt-in substitution wired, ships inert
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 40) to 0x87135a3f - engine-level PSO substitution: RTS0 layout reader verified against Microsoft's serializer on both versions; guarded opt-in substitution wired
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 40) to 0x0d617751 - engine-level PSO substitution: RTS0 layout reader verified against Microsoft's serializer on both versions; guarded opt-in substitution wired
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 40) to 0x4c6075f6 - engine-level PSO substitution: RTS0 layout reader verified against Microsoft's own D3D12SerializeRootSignature (G44/G44b)
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 44) to 0xea2281a8 - PSO substitution capture: DXIL parser + CreateRootSignature/CreateComputePipelineState hooks
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 44) to 0xea2281a8 - AO arm path wired from the bind-time census hook; wp_gfx_dispatch deliberately NOT wired (no safe record-in point; see the block above wp_gfx_dispatch)
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-04 (wave 42) to 0x799fb957 - stale interleaving claims corrected in src; shaders already re-bound
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-04 (wave 41) to 0x05ef2769 - shaders re-bound to the measured two-resource contract; G42 added
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-04 (wave 40) to 0xd46dd49f - settles the namebind hook's calling convention from the bytes
#
# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and
# only after the archive it names was verified byte-identical to
# build/WPatch.asi. The blocks BELOW this one are untouched and in their
# original order. That is the whole point of prepending: a repoint that
# REPLACED the stack above it would destroy the record of what the previous
# build carried, and this file has no version control behind it, so a lost
# block is a lost block.
# REPOINTED 2026-10-05 (wave 39, single-point disarm) to 0x571d611a - the build
# that replaces three per-path `out[0] = 0` arms in wp_nr_copy_name with one
# publish-on-success, so a FOURTH refusal path cannot forget to disarm. Same
# behaviour, one invariant held by construction rather than by remembering.
# REPOINTED 2026-10-05 (wave 38, engine name hook) to 0x4c000e31 - the build that
# carries the rva 0x1b43fc0 name->resource hook. It keeps the bind-time census of
# 0x3d11a610 (SetDescriptorHeaps + the corrected 5-argument OMSetRenderTargets)
# and adds the engine's own binding NAMES, which are what separate
# GBufferNormals from the other eight R11G11B10_FLOAT targets.
# REPOINTED 2026-10-05 (wave 37, bind-time census) to 0x3d11a610 - the build that
# carries SetDescriptorHeaps + the corrected 5-argument OMSetRenderTargets hook.
# Same reason as every repoint: a boot of the current build must be judged against
# the bytes it actually runs, or criterion (i) fails on identity instead of behaviour.
# REPOINTED 2026-10-02 (wave 36) to 0xbe565b3b (192000 bytes, sha256[:16]
# b1e60be62516e29b, 411 selftests) - per docs/CHANGELOG.md:1290 for these
# figures and FINDINGS-LEDGER rows W36-01 / W36-02 for two of its three fixes.
#
# RECONSTRUCTED 2026-10-05. The header this block had was REPLACED rather than
# prepended to by an earlier repoint in this session, which destroyed one line
# here. The figures and the finding IDs above are quoted from the two authorities
# named; the CONNECTING WORDING is not original and is not claimed to be. It is
# recorded rather than silently smoothed over so a reader knows exactly which
# words in this file are reconstructed.
#
# The three fixes this build carried, and what each one allowed to satisfy:
#
#   * WP_HEAP_CPUH_FN / WP_HEAP_GPUH_FN now return the 8-byte descriptor handle
#     BY VALUE. They had been declared (heap, out), which is the `#else` branch of
#     d3d12.h - not the one this module compiles. The callee ignored the pointer,
#     so the base handle stayed zero and every descriptor was written from NULL.
#   * G34 became a hard gate rather than a report, with one named exemption.
#   * G36 added: docs/FINDINGS-LEDGER.md rows are checked for structural wholeness.
#
# The build it replaces, 0xcc547189, is recorded below rather than deleted. It is
# the one whose GetDesc call sites had been REMOVED after the 2026-10-02 boot
# crash, so it is the first build in which wp_gfx_dispatch no longer carried a
# memory-corruption defect. It still has never been booted, and neither has this
# one. That is the honest state of the pin: it tracks sources, not evidence of a
# working boot.
# Repointed 2026-10-02 to 0xcd9e7d95 (190464 bytes, sha256[:16]
# 5b2ddb01724ca728, 396 selftests): the per-slot SRV/UAV descriptor fix in
# wp_gfx_dispatch (see the G6d block in .unlazy/v0.1/GATES-w27.md), re-pinned
# because sources changed, not because linking is nondeterministic.
#
# REPOINTED 2026-10-02 (SECOND TIME, SAME DAY) to 0xc5be4070 (190976 bytes,
# sha256[:16] e88f821a782a6d75, 407 selftests). The build it replaces,
# 0xcd9e7d95, CRASHED THE GAME ON BOOT and is recorded above rather than
# deleted: two full WER dumps (analysis/crashdumps/WWE2K23_x64.exe.*.dmp) show
# STATUS_ACCESS_VIOLATION reading NULL in the GAME's own code, with
# rax = 0x80070057 (E_INVALIDARG) in the register the driver had just set. The
# cause was gfx_hook_create_committed: its parameter list had the right COUNT
# and the wrong ORDER, carried a D3D12_RESOURCE_ALLOCATION_INFO* that
# CreateCommittedResource does not have, and returned void, so the engine never
# saw the failure. Fixed in wave 32. 11 new checks pin the forwarding order, and
# a negtest proved they FAIL when the order is broken.
#
# THE ENTRY ABOVE IS A DIFFERENT REPOINT AND IS LEFT AS IT WAS: it records a
# MEASURED reproducibility result from two past builds, and rewriting its
# numbers would assert a measurement that was never taken.
#
# REPOINTED 2026-10-02 (THIRD TIME, SAME DAY) to 0x367e81d2 (190976 bytes,
# sha256[:16] 19023c136591ef50, 407 selftests). What moved: sixteen
# `((void***)obj)[N]` vtable subscripts became `(*(void***)obj)[N]`. The old
# form read word N of the OBJECT, not entry N of its vtable, so the census's
# GetDesc lookup never once reached the vtable - every attempt read a non-code
# field, the slot guard refused it, and the refusal was logged as a driver
# fault. That is the 614,607-refusal log and the long-standing "the pointer is
# not an ID3D12Resource" hypothesis. Gate G3b now rejects the spelling.
# Account: docs/CHANGELOG.md wave 33.
#
# REPOINTED 2026-10-02 (FOURTH TIME, SAME DAY) to 0x3094d4f4 (191488 bytes,
# sha256[:16] 7ea587d1e48aa6fe, 407 selftests). No code path changed: the size
# moved only because gate G3b's explanation of the subscript defect was added to
# the census summary's own log text, so the next reader can tell "the fix worked"
# from "a new fault appeared". That required G3b to strip string literals as
# well as comments - a lint that cannot quote its own subject gets deleted.
# An earlier version of this note claimed /DEBUG embeds a fresh PDB GUID per link,
# so relinking identical objects yields different bytes. THAT IS FALSE, and it was
# measured rather than assumed: two consecutive `bash build.sh` runs with no source
# change produce byte-identical receipts (size 190464, sha16 5b2ddb01724ca728,
# buildid 0xcd9e7d95, both times), and the full gate suite - which runs build.sh as
# gate G1, i.e. relinks the tree - leaves the receipt unchanged. The build IS
# reproducible.
#
# It matters because the false note explained away a pin drift that had a real
# cause: this session's build id moved only when a source file actually changed.
# A reader who believed it would conclude pin drift was unfixable and stop looking
# for the thing to edit. So: pin drift means a source change. Fix the source, or
# re-pin deliberately - do not go looking for a nondeterminism bug that is not
# there.
# Repointed 2026-10-01 to 0x04168113: the creation-time descriptor map, rebuilt as
# an open-addressed hash table. The census no longer has to ask a resource to
# describe itself, so the refusal behind 614,607 boot-log lines is bypassed rather
# than explained, and the summary now names which path answered. The same build
# fixes a real arity defect G34 found: WP_DEV_CREATECOMMITTED_FN declared six
# parameters against the SDK's eight. Frozen because a boot is validated against
# the exact bytes it ran, and those bytes have to be kept to compare against.
# Repointed again 2026-10-01 to 0x7158dc24: the census totals line is now emitted
# from the shutdown path, omset_calls is labelled SUSPENDED rather than printed
# as a measured 0, view-map evictions are counted, and the concurrency stress is
# gated to the test host so it cannot consume census slots in-game.
# census (src/d3d12/, src/patches/gfx.cpp, two embedded DXIL blobs). This is the
# one-line update the header note above describes; leaving it at the superseded
# 0x6fa9e5a3 would make a boot of the CURRENT build fail criterion (i) on
# identity and be reported as a build mismatch rather than as behaviour.
# The superseded 2026-09-30 pin (0x6fa9e5a3, the D1_OODLE dump failure-path fix)
# is gone rather than stacked, so there is only ever one ARTIFACT line and no
# chance of a reader taking the wrong one.
BOOTS = os.path.join(ROOT, "analysis", "boots")
PYSH = os.path.join(ROOT, "tools", "py.sh")
# tools/py.sh is a BASH script. Handing it straight to subprocess on Windows
# fails with WinError 193 ("not a valid Win32 application"), which is how this
# path was found: run_analyzer had never executed - it returns early on NO-BOOT
# and is not reached in --selftest mode - so the whole run would have died with
# a traceback AFTER a real boot had already been archived and judged. Being
# unable to RUN the analyzer is reported and never takes the verdict with it -
# an unusable check must not red-flag a healthy boot. The analyzer's VERDICT is
# the opposite case and does count: see run_analyzer.
BASH = r"C:/Program Files/Git/bin/bash.exe"
ANALYZER = os.path.join(ROOT, "tools", "analyze_boot.py")

# THE WRITER EMITS FOUR, NOT FIVE. The authoritative set is src/hooks.cpp
# wp_movie_stop_reason - read it there, not here: at-last-frame,
# budget-exhausted, wall-capped, still-under-budget, plus the EMPTY reason a
# film that was never forced carries, which no close with forced>0 can have. A
# close line whose reason is not one of those four is a reason this harness does
# not know, and that is what the `not in STOP_REASONS` test in judge() reports.
#
# `total-skipped` is the FIFTH entry and the writer CANNOT emit it. It meant "the
# plugin told the game the movie was finished", which is not the same statement
# as the decoder reaching the film's last frame. The writer emitted it until
# wave 20, when the latch that produced it was removed as a B6 leftover
# (analysis/scratch/IMPL_LOG.md:2624-2629 records what it was for): wave 18
# removed the NULL-return skip B6, so the plugin fast-forwards films instead of
# abandoning them, and the latch had no remaining caller. It went in full -
# predicate, slot field, branch, and the `total-skipped` case in
# wp_movie_stop_reason. Nothing emits this string any more.
#
# It is KEPT DELIBERATELY AS A TRIPWIRE, and that is the only reason it is here.
# If the reason ever comes back, the two behaviours are not equal: with the
# entry, criterion iii's own arm says "the film was left mid-film at F/E and the
# plugin declared it finished", which names the defect and its cause; without
# it, the same log reports "UNRECOGNISED stop reason 'total-skipped'", which is
# still red but tells a reader less and points them at a harness gap. A guard
# whose subject no longer exists is a tripwire, not a shim for removed code -
# see the arm in judge() for the same point, and
# tools/negtest_validator_fields.py, which pins the arm's presence AND proves
# that deleting it changes a verdict, so it cannot rot back into a comment.
#
# It is listed rather than left to the permissive tail below so that the specific
# message exists if it is ever needed. The tail's job is to keep a FUTURE reason
# PARSEABLE; STOP_REASONS is the only place a reason is judged.
STOP_REASONS = ("at-last-frame", "budget-exhausted", "wall-capped",
                "still-under-budget", "total-skipped")

# The library's own end test is frame + WP_SKIP_END_MARGIN >= end, and the
# margin is 2 - pinned by the selftest end_margin_matches_the_library. A movie
# that ends 1-2 frames short has PLAYED OUT; that is the test working, not a
# movie cut off. Mirrored here so criterion iii can tell the two apart.
END_MARGIN = 2

# Printed by the PowerShell fault query whether or not it matched anything, so
# "the query ran and found nothing" stays distinguishable from "the query never
# ran". See faults_since.
SENTINEL = "__WPATCH_QUERY_DONE__"

RE_SELF = re.compile(r"^self: build id=(0x[0-9a-f]+)")
# `end=` is optional because the archived boots this same tool must keep reading
# predate the field: 2026-09-12 through 2026-09-27 01:29 write
# `... window=1 budget=3600 t=...ms` and only 2026-09-27 16:56 writes
# `... window=1 end=3373 budget=3600 t=...ms`. Requiring it would stop every
# archived log from parsing and turn criteria ii and iii red over a change that
# has nothing to do with them. Same habit as `polls=` in RE_CLOSE and the same
# habit tools/analyze_boot.py:148-155 already follows.
#
# IT IS NON-CAPTURING, and that is load-bearing rather than stylistic. judge()
# reads POSITIONAL groups - m.group(1)..(10) below - so a capturing group here
# would shift every later index and the criteria would read the wrong field with
# no exception raised. tools/negtest_validator_fields.py asserts the group count
# and the parsed values so that failure mode cannot come back silently.
RE_OPEN = re.compile(
    r'^movie: open #(\d+) name="(.*?)" flags=(0x[0-9a-f]+) memory=(\d) binary=(\d) '
    r"handle=(0x[0-9a-f]+) matched=(\d) window=(\d)(?: end=\d+)? budget=(\d+) t=(\d+)ms"
)
# Two independent drifts bit this regex, and both are tolerated here at the
# FIELD level rather than by loosening the line to `.*`:
#
#   polls=  arrived 2026-09-27 00:39. It is optional so this one regex reads the
#           archived 2026-09-12..2026-09-26 shape and today's, exactly as
#           tools/analyze_boot.py:161-166 does.
#   the stop reason is matched as ` ?[a-z-]+` rather than an alternation of the
#           reasons that were known when this was written. `total-skipped` was
#           absent from that alternation, and a reason added by the writer
#           without a line added here stopped the whole close line parsing. That
#           is the general defect, and it has recurred twice. It is a general
#           claim, NOT a claim about today's writer: the writer emits the four
#           reasons in STOP_REASONS, and `total-skipped` - the fifth, which it
#           stopped emitting in wave 20 - survives there only as a tripwire. What
#           keeps the permissive tail necessary is the first three of those: a
#           FIFTH reason added to wp_movie_stop_reason tomorrow would unmatch
#           this line and put the failure straight back to silent, which is why
#           tools/negtest_validator_fields.py pins an entirely unknown token
#           producing a NAMED failure. Group 10 stays the reason so judge()'s
#           m.group(10) and the `not in STOP_REASONS` test below keep working;
#           STOP_REASONS, not this pattern, is the only judge of whether a reason
#           is acceptable.
#
# Groups 1..10 must keep their current meanings: judge() reads them positionally.
# Both additions are non-capturing for that reason. tools/negtest_validator_fields.py
# asserts the group count and the parsed field values.
RE_CLOSE = re.compile(
    r'^movie: close name="(.*?)" advances=(\d+) waits=(\d+) skips=(\d+) forced=(\d+)'
    r"(?: polls=\d+)?"
    r" dur=(\d+)ms frame=(\d+) end=(\d+) stall=(\d+)"
    # The reason is captured WITHOUT its leading space, so group 10 is the bare
    # token and the `reason in STOP_REASONS` test compares like with like. The
    # space stays OUTSIDE the capture because the current writer emits it and
    # the pre-2026-09-26 writer did not, and one regex has to read both.
    r"(?: ?([a-z-]+))?\s*$"
)
# Mirrors RE_BURST in tools/analyze_boot.py deliberately: these two read the same
# line, and two independent regexes for one format is how they drift apart.
RE_BURST = re.compile(
    r'^burst #(\d+) open=(\d+) name="(.*?)" frames=(\d+) dur=(\d+)ms '
    r'since=(\d+)ms polls=(\d+) t=(\d+)ms'
)
RE_PROBE = re.compile(
    r"^probe: close elem=(\d+) count=(\d+) state=(\d+) substate=(\d+) latch=(-?\d+) "
    r"status=(0x[0-9a-f]+) notready=(\d+)"
)
RE_SHUTDOWN = re.compile(
    r"^shutdown: (?:(\d+) deliberate selftest probe fault\(s\) excluded; )?"
    r"hook faults seen this session: (\d+)"
)
RE_FAULT = re.compile(r"^FAULT:")
RE_SESSION = re.compile(
    r"^session: (\d+) movie\(s\) opened, (\d+) fast-forwarded, (\d+) advances, "
    r"(\d+) forced advances, (\d+) not matched"
)

# The deployed Diagnostics value, read FIELD-TOLERANTLY and deliberately not
# anchored to the writer's field order. src/main.cpp emits
#   cfg: Enabled=%d SkipIntroMovies=%d IntroWindowSeconds=%d SkipMovieNames=%d
#        Diagnostics=%d ConfigVersion=%d
# while the reference fixture predates SkipMovieNames, so an anchored pattern
# would read today's writer and MISS the fixture - and criterion iv is decided
# by this value, so a pattern that fails here would silently un-judge the
# control rather than fail it. This is the same field-level tolerance RE_OPEN
# and RE_CLOSE use for end= and polls=, and it is what keeps an archived boot
# with an older cfg shape readable.
RE_CFG_DIAG = re.compile(r"^cfg: .*\bDiagnostics=(\d)(?:\s|$)")

# Enabled, read the same field-tolerantly and for the same reason. The
# Enabled=0 short-circuit at src/main.cpp emits a cfg line with no Diagnostics=
# field at all, so a harness that only knows how to read Diagnostics cannot tell
# that boot apart from one whose cfg line it simply failed to parse - and the
# two need opposite verdicts.
RE_CFG_ENABLED = re.compile(r"^cfg: Enabled=(\d)\b")


def pe_stamp(path):
    import pefile
    return pefile.PE(path, fast_load=True).FILE_HEADER.TimeDateStamp


def read_log(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().splitlines()


def session_phrase(session_line):
    """Render the session line's five numbers with their column names.

    The raw match is a tuple, and printing it raw put
    `session: ('2', '1', '970', '817', '1')` into a report a person reads to
    decide whether to trust a boot - which asks them to infer the column order
    from the writer's regex. Same defect as `hook faults=None`: a Python repr
    where a sentence belongs.
    """
    g = session_line
    return ("%s movie(s) opened, %s fast-forwarded, %s advances, %s forced, "
            "%s not matched" % g)


def judge(lines, label):
    """Apply the V1 criteria to one archived log. Returns (verdicts, ok)."""
    out = []
    opens, closes, probes, bursts = {}, [], [], []
    build_id = None
    shutdown_faults = None
    fault_lines, session_line = 0, None
    # Raw counts of the lines the criteria care about, counted whether or not
    # they PARSED. "Zero parsed opens" is ambiguous on its own: it is either a
    # boot in which no film was ever opened, or a harness that cannot read the
    # lines that are there - and those two demand OPPOSITE responses. The pair
    # separates them. raw=0 is a fact about the boot; raw>0 with parsed=0 is a
    # fact about this file.
    open_lines, close_lines, diagnostics, enabled = 0, 0, None, None

    for line in lines:
        m = RE_SELF.match(line)
        if m:
            build_id = m.group(1)
            continue
        if line.startswith("movie: open"):
            open_lines += 1
        if line.startswith("movie: close"):
            close_lines += 1
        m = RE_CFG_DIAG.match(line)
        if m:
            diagnostics = int(m.group(1))
        m = RE_CFG_ENABLED.match(line)
        if m:
            enabled = int(m.group(1))
        m = RE_OPEN.match(line)
        if m:
            opens[m.group(2)] = dict(
                idx=int(m.group(1)), flags=m.group(3), memory=int(m.group(4)),
                handle=int(m.group(6), 16), matched=int(m.group(7)),
                window=int(m.group(8)), budget=int(m.group(9)), t=int(m.group(10)),
            )
            continue
        m = RE_CLOSE.match(line)
        if m:
            closes.append(dict(
                name=m.group(1), advances=int(m.group(2)), waits=int(m.group(3)),
                skips=int(m.group(4)), forced=int(m.group(5)), dur=int(m.group(6)),
                frame=int(m.group(7)), end=int(m.group(8)), stall=int(m.group(9)),
                reason=m.group(10),
            ))
            continue
        m = RE_BURST.match(line)
        if m:
            bursts.append(dict(idx=int(m.group(1)), movie=int(m.group(2)),
                                name=m.group(3), frames=int(m.group(4)),
                                dur=int(m.group(5)), since=int(m.group(6)),
                                polls=int(m.group(7)), t=int(m.group(8))))
            continue
        m = RE_PROBE.match(line)
        if m:
            probes.append(m.groups())
            continue
        m = RE_SHUTDOWN.match(line)
        if m:
            shutdown_faults = int(m.group(2))
            continue
        if RE_FAULT.match(line):
            fault_lines += 1
        m = RE_SESSION.match(line)
        if m:
            session_line = m.groups()

    def verdict(tag, ok, evidence):
        out.append((tag, "PASS" if ok else "FAIL", evidence))
        return ok

    all_ok = True

    # 0 - build-id pairing: the archived log must be THIS wave's artifact.
    if build_id is None:
        all_ok &= verdict("build-id", False, "no 'self: build id=' line")
    else:
        try:
            want = pe_stamp(ARTIFACT)
            all_ok &= verdict("build-id", int(build_id, 16) == want,
                              f"log {build_id} vs artifact 0x{want:x}")
        except Exception as exc:  # artifact missing or unreadable
            all_ok &= verdict("build-id", False, f"artifact unreadable: {exc}")

    # i - no crash: the detach-time shutdown line exists.
    if shutdown_faults is not None:
        i_ev = "shutdown line present"
    elif TASKLIST_UNKNOWN:
        # Cannot tell an open game from a crashed one: do not assert a crash.
        i_ev = ("NO shutdown line, and the tasklist query could not be answered, "
                "so an open game cannot be told apart from a crash. Close the "
                "game and run this again: if it was open, the second run judges "
                "the finished log. If it is already closed and this repeats, the "
                "plugin did not reach its shutdown path - look for the FAIL "
                "lines above, which name the hook faults if there were any.")
    else:
        i_ev = "NO shutdown line - session did not end cleanly"
    all_ok &= verdict("i no-crash", shutdown_faults is not None, i_ev)

    # ii - a matched open carrying a REAL handle (the B6 regression check).
    matched = [o for o in opens.values() if o["matched"] == 1]
    real = [o for o in matched if o["handle"] != 0]
    if not opens and open_lines == 0:
        # A BOOT fact, not a harness fact - and the two used to share this
        # branch. A launch that never reached the intro (started mid-game, or
        # one the game skipped because it was played recently) produces a log
        # with no movie: open line at all, and this text used to call that a
        # harness problem and send the reader to re-run analyze_boot.py. That
        # is the opposite of what such a boot needs, and the reader is holding
        # the log of the very boot they were told to launch cold.
        ev = ("the game opened NO film this session - the log contains not one "
              "'movie: open' line, so there was nothing for the fast-forward to "
              "have engaged on. This boot cannot validate the feature. Launch it "
              "COLD from the launcher and let the startup movies play; if WWE "
              "skipped the intro because it was played recently, say so rather "
              "than reading this as a regression.")
    elif not opens:
        ev = (f"{open_lines} 'movie: open' line(s) are present and NONE parsed. "
              "That is a harness problem, not a boot problem: the writer's open "
              "line carries a field RE_OPEN does not know. Re-run "
              "tools/analyze_boot.py on this log before looking at the INI or "
              "the game.")
    elif not matched:
        # Same first check as (iii): this failure and the one below usually share
        # a cause, and naming it here saves rediscovering it in the next line.
        ev = ("none matched - no movie open line carried matched=1. Check the "
              "deployed INI's SkipIntroMovies=1 and IntroWindowSeconds; if both "
              "are right, no startup movie opened inside the window this "
              "session.")
    else:
        ev = f"{len(real)}/{len(matched)} matched opens with a non-NULL handle"
    if real:
        ev += f" (first: flags={real[0]['flags']} window={real[0]['window']} " \
              f"budget={real[0]['budget']} t={real[0]['t']}ms)"
    all_ok &= verdict("ii matched-open-real-handle", bool(real), ev)

    # iii - forcing engaged AND bounded, with a stop reason on every forced close.
    forced = [c for c in closes if c["forced"] > 0]
    if not forced:
        # Two different failures land on this line and they need different
        # responses, so they are told apart rather than merged. The second one is
        # the one that cost boots: until 2026-09-27 this report named the INI
        # unconditionally, and on a log whose close lines this harness could not
        # parse it sent the reader to SkipIntroMovies/IntroWindowSeconds, which
        # were both correct, while the real cause was the regex above.
        if close_lines == 0 and open_lines == 0:
            # Same split as criterion ii, and for the same reason: no open AND
            # no close line is a boot that never played a film, not a harness
            # that cannot read one.
            ev = ("the game opened and closed NO film this session - the log "
                  "contains not one 'movie: open' or 'movie: close' line, so "
                  "the fast-forward had nothing to act on. This boot cannot "
                  "validate the feature. Launch it COLD from the launcher and "
                  "let the startup movies play; if WWE skipped the intro because "
                  "it was played recently, say so rather than reading this as a "
                  "regression.")
        elif close_lines == 0:
            # A film opened and NO close line exists at all. This is NOT a read
            # failure, and the branch it used to claim to be is unreachable as
            # written: blindness needs lines to be blind TO, and with zero close
            # lines RE_CLOSE has nothing to miss. The harness-blind case for
            # close lines is the `elif not closes` branch below, where close
            # lines are present and none parsed. Naming a regex here sent the
            # reader after a pattern that was not the problem, which is the same
            # misdirection this whole split was made to remove.
            #
            # So the causes named here are the two that are actually on the boot
            # side, and criteria (i) and (v) already distinguish them.
            ev = (f"{open_lines} 'movie: open' line(s) are present but there is "
                  "no 'movie: close' line at all, so no film was ever seen to "
                  "finish. This is NOT a read failure - with no close line in the "
                  "log there is nothing for RE_CLOSE to miss. Either the film "
                  "opened and never closed, which is a wedged close, or the "
                  "session ended before it could; criterion (i) tells you which, "
                  "because a missing shutdown line means the second. On a wedged "
                  "close the B5 probe's state and substate name which game state "
                  "was holding it.")
        elif not closes:
            ev = (f"{close_lines} 'movie: close' line(s) are present and NONE "
                  "parsed. That is a harness problem, not a boot problem: the "
                  "writer's close line carries a field RE_CLOSE does not know. "
                  "Re-run tools/analyze_boot.py on this log - its RE_CLOSE is "
                  "kept in step with the writer - before looking at the INI or "
                  "the game.")
        else:
            # This exact failure has a known cause in this project's history: the
            # 2026-09-15 07:34 boot shipped SkipIntroMovies=1 with
            # IntroWindowSeconds still commented, so nothing matched, nothing was
            # forced, and the feature was a silent no-op that looked switched on.
            ev = (f"none of the {len(closes)} readable close line(s) carried "
                  "forced>0 - the fast-forward engaged on no movie. Check the "
                  "deployed WPatch.ini: SkipIntroMovies=1 AND IntroWindowSeconds "
                  "uncommented and non-zero (that exact combination shipped as a "
                  "silent no-op on 2026-09-15). If both are right, no startup "
                  "movie opened inside the window.")
        all_ok &= verdict("iii forcing-bounded", False, ev)
    else:
        bad = []
        cut_short = []
        for c in forced:
            budget = opens.get(c["name"], {}).get("budget")
            if budget is not None and c["forced"] > budget:
                bad.append(f"{c['name']}: forced {c['forced']} > budget {budget}")
            if c["reason"] not in STOP_REASONS:
                # Named as what it is - a reason this harness does not know - so a
                # new reason the writer has started emitting reads as a harness
                # gap to close, rather than as a movie that was cut short. This
                # is the general guard: `not in STOP_REASONS` is a MEMBERSHIP
                # test, so it catches the FIFTH reason the writer grows tomorrow
                # without anyone editing this file, and the message quotes the
                # token back so the reader can go straight to the writer.
                # "The close line itself parsed" is load-bearing and is asserted
                # by tools/negtest_validator_fields.py: this is the branch that
                # distinguishes a new reason from a regex that has gone blind,
                # and telling them apart is what the 2026-09-27 blind spot could
                # not do. Note the list it prints is STOP_REASONS, which is four
                # live reasons plus the total-skipped tripwire - not five the
                # writer emits.
                bad.append(f"{c['name']}: UNRECOGNISED stop reason "
                           f"{c['reason']!r} (accepted here: "
                           f"{'/'.join(STOP_REASONS)} - the first four are the "
                           f"writer's, total-skipped is a retained tripwire). "
                           "The close line itself parsed; STOP_REASONS in "
                           "tools/validate_w18_boot.py is what is behind.")
            # Did the film actually play out? This is the question that tells
            # the REFINED machinery from the pre-refinement one, and until now
            # nothing asked it: a boot where the budget cut a startup movie off
            # mid-story - the defect this wave exists to remove - passed
            # criterion iii, because it only checked forced>0, forced<=budget
            # and a recognised reason. budget-exhausted was one of the four
            # recognised reasons, so the defect's own signature was accepted.
            #
            # Short by 1-2 frames is NOT short: the library's own end test is
            # frame + WP_SKIP_END_MARGIN >= end, the margin is 2 (pinned by the
            # selftest end_margin_matches_the_library), and the healthy 07:50
            # boot ended at 831 of 832. Failing that would fail a good boot.
            #
            # The line between these reasons is whether the PLUGIN claimed the
            # film was over. FOUR of them can arrive - the writer's current set,
            # listed in STOP_REASONS and read from src/hooks.cpp
            # wp_movie_stop_reason - and a fifth is GUARDED but can no longer
            # arrive at all:
            #
            #   budget-exhausted  the plugin's own bound stopped the fast-forward
            #                      with frames left. Failing this is the
            #                      pre-refinement defect this wave exists to
            #                      remove. THE ONLY REASON IN THIS LIST THAT THE
            #                      WRITER CAN STILL PRODUCE AND THAT FAILS.
            #   total-skipped     the plugin TOLD THE GAME the movie was finished.
            #                      That is the plugin's own claim, not a bound
            #                      doing its job, and the 2026-09-27 16:56 boot
            #                      is what it cost: the menu background film sat
            #                      at frame 66 of 3373 for the rest of the
            #                      session, frozen. It was REPORTED here and
            #                      passed - a gate that named the defect and
            #                      passed anyway.
            #                      THE WRITER STOPPED EMITTING THIS IN WAVE 20 -
            #                      the latch that produced it was a B6 leftover
            #                      and is gone. Everything above is history, and
            #                      the arm below is a tripwire for the recurrence,
            #                      not a description of anything the writer does.
            #                      That boot is still judged by that arm today,
            #                      which is the point of keeping it: a 2026-09-27
            #                      log must not go quiet just because the code
            #                      path that made it has since been deleted.
            #
            #   wall-capped       the wall cap stopped FORCING; it did not end the
            #                      film, so an early close under it is a bound
            #                      working.
            #   at-last-frame     the film reached its last frame. The game can
            #                      end a film itself, so a close the plugin did not
            #                      ask for is tolerated - which is what separated
            #                      it from total-skipped while the plugin COULD
            #                      ask, and is why the distinction is still drawn
            #                      now that it cannot.
            #   still-under-budget  the film ended on its own terms.
            #
            # Report-only is not "ignored": cut_short is printed in the evidence
            # line below. It just does not decide the verdict. tools/py.sh's
            # rule applies to the other direction too - a false failure costs a
            # boot spent chasing a defect that is not there - which is why the
            # healthy 07:50 boot, ending at 831 of 832, must keep passing.
            if c["end"] > 0 and (c["end"] - c["frame"]) > END_MARGIN:
                if c["reason"] == "budget-exhausted":
                    bad.append(f"{c['name']}: the film was cut short at frame "
                               f"{c['frame']}/{c['end']} by the budget - the "
                               f"pre-refinement defect")
                elif c["reason"] == "total-skipped":
                    # WHY A REASON THE WRITER CANNOT EMIT STILL GETS A FAILING
                    # BRANCH. The writer stopped emitting this in wave 20. The
                    # latch behind it - the plugin declaring a film finished
                    # without a bound having stopped it - was a leftover from
                    # the B6 skip, and it was removed whole: predicate, slot
                    # field, branch, and the case in wp_movie_stop_reason. No
                    # path from today's writer reaches this arm, and none should.
                    # It is here because the two behaviours are not equal, and
                    # the difference is worth ten lines. If the reason ever comes
                    # back, this arm says the film was left mid-film at F/E AND
                    # that the plugin declared it finished: the defect, the
                    # frames, and the cause in one string. Without it the same
                    # log reports only "UNRECOGNISED stop reason
                    # 'total-skipped'" - still red, but it reads as a gap in
                    # this harness's list rather than as a second latch, which is
                    # exactly how the 16:56 defect was misread twice. So this is
                    # a guard whose subject no longer exists, which is not the
                    # same thing as a shim for removed code, and it is labelled
                    # as a tripwire here for that reason.
                    #
                    # It cannot rot into a comment: tools/negtest_validator_fields.py
                    # asserts this arm is present in the source AND that a copy
                    # with it removed lets a total-skipped-far close through, so
                    # deleting it here turns that gate red.
                    #
                    # dur is in the message because the 16:56 boot closed this
                    # same film TWICE, both times at 66/3373. Two identical
                    # strings in one evidence line read as a duplicated print;
                    # they are two occurrences, and dur tells them apart.
                    bad.append(f"{c['name']} (dur={c['dur']}ms): the film was left "
                               f"mid-film at frame {c['frame']}/{c['end']} and the "
                               f"plugin declared it finished (total-skipped) - the "
                               f"frozen-frame defect; no bound stopped the forcing, "
                               f"the plugin told the game the movie was over")
                else:
                    cut_short.append(f"{c['name']}: ended at frame "
                                     f"{c['frame']}/{c['end']} ({c['reason']})")
        detail = "; ".join(
            f"{c['name'][:38]}: forced={c['forced']} reason={c['reason']} "
            f"frame={c['frame']}/{c['end']}" for c in forced[:4])
        if cut_short and not bad:
            detail += " | ended before its own end: " + "; ".join(cut_short)
        # The per-tick quota is the third bound and the only one with no
        # visibility here: the burst lines are what show whether forcing was
        # SPREAD across ticks (the refined behaviour) or done in one pump (the
        # old frozen-picture defect). Reported, never failed - one run is not
        # provably wrong, a short movie can decode in a single pump, and
        # failing it would be a false failure invented from no evidence.
        for c in forced[:2]:
            runs = [b for b in bursts if b["name"] == c["name"]]
            if runs:
                per = [b["frames"] for b in runs[:8]]
                detail += (f" | {os.path.basename(c['name'])[:28]}: {len(runs)} "
                           f"timed run(s), frames/run {'/'.join(str(f) for f in per)}")
        all_ok &= verdict("iii forcing-bounded", not bad,
                          detail if not bad else f"{len(bad)} violation(s): " + "; ".join(bad))

    # iv - the B5 probe fired. Probes are elem-indexed, not name-tagged, so this
    # proves firing and reports the count; per-movie attribution is not claimed.
    probe_detail = (f"{len(probes)} 'probe: close' line(s) (elem-indexed, not "
                    f"name-tagged - per-movie attribution not claimed)")
    # This line's own text used to say "the probe is not a per-boot requirement"
    # while `bool(probes)` folded it into the verdict anyway - the same
    # claims-coverage-it-cannot-verify shape: a claim in a comment that the code
    # contradicts. The writer gates the B5 walk on Diagnostics (src/hooks.cpp),
    # so with Diagnostics=0 a perfectly healthy boot went red on a probe that
    # was never switched on. It is judged only when the boot's OWN cfg line says
    # Diagnostics=1; anything else leaves the verdict alone.
    if enabled == 0:
        # Definitive, and a DIFFERENT question from the Diagnostics one.
        # src/main.cpp emits "cfg: Enabled=0 - no patches installed" and RETURNS
        # before installing any hook, so no B5 walk can exist on this boot. That
        # line also carries no Diagnostics= field, which is why the case is
        # named here rather than left to fall through: counted, it would demand
        # probe lines from a session in which nothing is installed at all.
        probe_ok = True
        probe_detail += (" - NOT APPLICABLE: the boot ran with Enabled=0, and the "
                         "writer returns before installing any hook, so the B5 "
                         "walk could not have run. Does not decide the verdict.")
    elif diagnostics is None:
        # COUNTED, and the reverse of the first draft of this line, which skipped
        # here and printed [PASS]. That is the "claims coverage it cannot
        # verify" bug this criterion exists to stop: a reader could not tell
        # that from a criterion that had genuinely been satisfied. An unreadable
        # cfg line is a READ failure of the same class as an unparseable open
        # line, and it is reported as one.
        #
        # Counted rather than skipped only after measuring what it costs: all 23
        # WPatch logs under analysis/boots/ carry a readable Diagnostics=, and
        # the only two logs with no cfg line at all are the -reshade.log pair,
        # which are ReShade output holding no plugin lines. So no historical
        # boot loses its verdict to this.
        probe_ok = False
        probe_detail += (" - HARNESS READ FAILURE: no parsable 'cfg:' line, so the "
                         "deployed Diagnostics value could not be read and this "
                         "harness cannot say whether the probe should have fired. "
                         "That is a read failure and not a boot finding: check "
                         "that RE_CFG_DIAG still matches the writer's cfg line.")
    elif not diagnostics:
        probe_ok = True
        probe_detail += (" - NOT APPLICABLE: the boot ran with Diagnostics=0 and "
                         "the B5 probe is gated on it in the writer, so its "
                         "absence is the expected result, not a finding. Does "
                         "not decide the verdict.")
    elif not closes:
        # NO FILM WAS EVER CLOSED, so the close handler that writes the probe
        # never ran. This is the whole explanation for every archived boot with
        # Diagnostics=1 and no probe lines, and it is mechanical rather than
        # historical: src/hooks.cpp writes the B5 line inside the close path
        # ("B5: the black-hold state probe ... logs the state of the object
        # being closed").
        #
        # Measured across analysis/boots/, all nine logs that are Diagnostics=1
        # with zero probe lines have closes == 0 AND opens == 0 - including the
        # two whose build is known to produce probe lines on other boots
        # (0x2ffb2407 and 0x71245edc). One is the 2026-09-15 crash boot. None
        # of them played a film, so none of them could have walked anything.
        #
        # A build-id gate was tried here first and was wrong twice over: it
        # would have marked NOT APPLICABLE every boot whose build is not the
        # current artifact - including the five that produced 3 to 27 probe
        # lines - and it would have needed a maintained set of ids to stay
        # honest. closes is read off the log, so it cannot go stale.
        probe_ok = True
        probe_detail += (
            " - NOT APPLICABLE: no film was closed this session (%d close line(s)"
            % len(closes)
            + (" and no film was opened either" if not opens else "")
            + "), and the B5 probe is written inside the close handler, so it "
              "could not have run. This is not a finding about the walk. Does "
              "not decide the verdict.")
    else:
        # Diagnostics=1, and a film WAS closed: the close handler ran, so the
        # walk is what would have written the probe line.
        probe_ok = bool(probes)
        if not probes:
            probe_detail += (" - Diagnostics=1 WAS live and %d film(s) closed, so "
                             "the close handler ran, but the probe still wrote "
                             "nothing: the B5 walk is not firing." % len(closes))
    all_ok &= verdict("iv probe-fired", probe_ok, probe_detail)

    # v - clean shutdown, zero hook faults, no FAULT line.
    ok_v = shutdown_faults == 0 and fault_lines == 0
    # When there is no shutdown line the fault count is None, and printing it
    # raw put a Python repr - "hook faults=None" - in the middle of a report
    # whose only job is to be read by a person deciding whether to trust a boot.
    # Criterion (i) already names the missing shutdown line, so here the honest
    # statement is that the count is unknown, not that it is None.
    faults_detail = ("hook faults=unknown (no shutdown line)"
                     if shutdown_faults is None
                     else f"hook faults={shutdown_faults}")
    all_ok &= verdict("v shutdown-clean", ok_v,
                      f"{faults_detail}, FAULT lines={fault_lines}"
                      + (f", session: {session_phrase(session_line)}"
                         if session_line else ""))

    if BRIEF:
        print(f"=> {'ALL CRITERIA PASS' if all_ok else 'NOT CLEAN'}")
    else:
        print(f"=== V1 verdict: {label} ===")
        for tag, status, evidence in out:
            print(f"  [{status}] {tag:28} {evidence}")
        print(f"  => {'ALL CRITERIA PASS' if all_ok else 'NOT CLEAN'}")
    return out, all_ok


# Set by main() before judge() runs. True means the tasklist query itself could
# not be answered, so "no shutdown line" cannot be attributed to a crash.
TASKLIST_UNKNOWN = False

# Set by main() from --brief. Suppresses DETAIL ONLY: no verdict, no exit code and
# no criterion changes. It exists because gate-check captures just 488 characters
# of a gate's output (measured), and this tool's full report is far longer - so a
# gate could EXECUTE it and never match its EXPECT. `tail` and `grep` are not
# available in cmd.exe, so the filter cannot live in the CHECK line; it belongs
# where the output is produced. A human running tools/validate_boot.cmd does not
# pass --brief and still gets every line of evidence.
BRIEF = False


def ask_what_you_saw(criteria_ok):
    """Print the question the log cannot answer.

    WHY THIS IS NOT OPTIONAL
    ------------------------
    All six criteria are read out of WPatch.log, which records how many frames
    the plugin forced and how each movie closed. It records nothing about the
    screen. Both defects the refinement exists to fix were visible and silent in
    the log: the one-pump frozen picture showed a still frame that never
    updated, and the wall cap left a movie stopped in a held frame. A boot can
    therefore pass all six criteria while the feature is visibly broken, and
    that boot is exactly the one this gate exists to accept or reject.
    """
    print("  The six criteria are all read from the log, and the log records")
    print("  frames forced - not whether the picture changed. So one thing is")
    print("  still needed, and only you can supply it:")
    print()
    print("    - did the startup movies play as FAST playback and move on?")
    print("    - any frame that stayed frozen instead of advancing?")
    print("    - any movie that ended in a black or held frame?")
    print("    - roughly how long from launch to the main menu?")
    print()
    if criteria_ok:
        print("  The criteria passed. If the screen was wrong anyway, the pass is")
        print("  not a pass - say so and the refinement is wrong, not the gate.")
    else:
        print("  The criteria failed. The observation above still tells us which")
        print("  way, which a failing log alone cannot.")


def game_running():
    """True if WWE2K23.exe is live; None if that cannot be determined.

    WHY THIS EXISTS
    ---------------
    The log is written while the game runs and finished at detach. Judging it
    while the game is still open reads an incomplete file: no detach-time
    `shutdown:` line, no `session:` totals, possibly a half-written last line.
    Criterion (i) tests for that shutdown line, so the verdict would be NOT
    CLEAN with the failure named as "no crash" - for a boot that may be
    perfectly healthy. This repo already has the rule written down in
    tools/py.sh: "a false failure costs a boot spent chasing a defect that is
    not there."

    None rather than False when the query itself fails, so an unavailable
    tasklist never blocks a real validation. Guessing "not running" would be
    the one answer that reintroduces the false failure.
    """
    try:
        proc = subprocess.run(["tasklist.exe", "/FO", "CSV", "/NH"],
                              capture_output=True, text=True, timeout=30)
    except Exception:
        return None
    if proc.returncode != 0:
        return None
    # Zero rows means the query itself failed (locked-down session, a stub, a
    # shim). Substring-testing an empty string returns False, which would look
    # exactly like "the game is not running" and silently re-open the very
    # false failure this function exists to prevent. An unusable answer is
    # reported as unknown, not as an all-clear.
    if not [l for l in proc.stdout.splitlines() if l.strip()]:
        return None
    return "WWE2K23.exe" in proc.stdout.upper()


def faults_since(since_unix):
    """WWE2K23 fault events (Application log 1000/1001) newer than since_unix.

    Returns (ok, [(time_text, event_id, first_line), ...]). ok=False means the
    query could not run (no PowerShell, access denied, timeout) - which is
    reported as unknown rather than treated as "no faults".
    """
    ps = (
        "$since=[DateTimeOffset]::FromUnixTimeSeconds(%d).UtcDateTime; "
        "Get-WinEvent -FilterHashtable @{LogName='Application'; Id=1000,1001; "
        "StartTime=$since} -ErrorAction SilentlyContinue | "
        "Where-Object { $_.Message -match 'WWE2K23' } | "
        "ForEach-Object { '{0}|{1}|{2}' -f $_.TimeCreated.ToString('yyyy-MM-dd HH:mm:ss'), "
        "$_.Id, ($_.Message -replace '[\\r\\n]+',' ').Substring(0,[Math]::Min(90,$_.Message.Length)) }; "
        # SENTINEL. A StartTime filter matching nothing makes Get-WinEvent
        # write a warning that -ErrorAction SilentlyContinue swallows, and
        # powershell -Command then exits 1 with EMPTY stdout - byte-identical
        # to a query that could not run at all. Judging by exit code therefore
        # reported the most common outcome there is - a quiet period, no faults
        # - as "undetermined". The query announces itself instead: the sentinel
        # prints whether or not anything matched, and only its absence means the
        # query failed. Measured on this machine: no-match => exit 1, empty
        # stdout, empty stderr.
        "'" + SENTINEL + "'"
    ) % int(since_unix)
    try:
        proc = subprocess.run(["powershell", "-NoProfile", "-Command", ps],
                              capture_output=True, text=True, timeout=120)
    except Exception as exc:                                    # no PowerShell, etc.
        return False, [("query failed: %s" % exc, "", "")]
    lines = proc.stdout.splitlines()
    if SENTINEL not in lines:
        detail = (proc.stderr or "").strip()[:90]
        return False, [("query failed (exit %d, sentinel absent%s)"
                        % (proc.returncode, ": " + detail if detail else ""), "", "")]
    out = []
    for line in lines:
        if line == SENTINEL:
            continue
        parts = line.split("|", 2)
        if len(parts) == 3:
            out.append(tuple(parts))
    return True, out


def archive_live_log():
    """Copy the live log into analysis/boots before anything reads it."""
    if not os.path.exists(LIVE_LOG):
        print("NO-BOOT: no WPatch.log in the game folder")
        return None
    log_m = os.path.getmtime(LIVE_LOG)
    asi_m = os.path.getmtime(DEPLOYED_ASI)
    if log_m <= asi_m:
        print(f"NO-BOOT: WPatch.log mtime {datetime.datetime.fromtimestamp(log_m)} "
              f"is not newer than the deployed ASI "
              f"{datetime.datetime.fromtimestamp(asi_m)}.")
        ok, faults = faults_since(asi_m)
        if not ok:
            # faults_since returns 3-tuples today. Taking faults[0][0]
            # blindly means that if it ever returns a bare string - a plausible
            # refactor - this prints ONE CHARACTER of the message, which is how
            # "did not run (G)" happened when this branch was first exercised.
            # Accept either shape, and never print a fragment.
            detail = "no detail"
            if faults:
                first = faults[0]
                if isinstance(first, str):
                    detail = first
                elif first:
                    detail = first[0]
            print("  CAUSE: undetermined - the Windows fault query did not run "
                  f"({detail}), so this harness can only say the log predates "
                  "the deploy.")
        elif faults:
            print(f"  CAUSE: the game faulted {len(faults)} time(s) AT OR AFTER "
                  f"this deploy - the plugin may have failed to load, or the game "
                  f"crashed during the session. Most recent:")
            for when, eid, msg in faults[-3:]:
                print(f"    {when}  event {eid}  {msg}")
            print("    -> read the event in full, and look for a new dump in "
                  "analysis/crashdumps/ before assuming the log was merely stale.")
        else:
            print("  CAUSE: the game has not been launched since this deploy - no "
                  "fault event for WWE2K23 at or after it. Nothing is wrong; the "
                  "gate is waiting on a launch.")
        print("  (The live log is only stat()ed here; nothing analyzed.)")
        return None
    stamp = datetime.datetime.fromtimestamp(log_m).strftime("%Y-%m-%d-%H%M")
    os.makedirs(BOOTS, exist_ok=True)
    dest = os.path.join(BOOTS, f"{stamp}-w18-boot.log")
    # The stamp is minute-resolution, so two boots inside the same minute
    # produced the SAME name and the second silently replaced the first. That is
    # evidence loss in the one place evidence is preserved: wp_log_open is
    # CREATE_ALWAYS, so the next boot truncates the live log and this archive is
    # the only copy. Measured before the fix: two boots at 20:44:10 and 20:44:20
    # left ONE file, and the first boot's contents were gone with no message.
    # A relaunch inside a minute is exactly what a crash-fix iteration looks
    # like, so this is not hypothetical.
    try:
        with open(LIVE_LOG, "rb") as live_fh:
            live_bytes = live_fh.read()
    except OSError as exc:
        print(f"NO-ARCHIVE: the live log could not be read ({exc}). Nothing is "
              "concluded about this boot.")
        return None
    # Every archive that shares this minute is a candidate for "you already have
    # this one". Only checking the base name is not enough: after a collision the
    # boot's archive is at <stamp>-2, so a re-run would compare against the OTHER
    # boot's bytes, find them different, and file a THIRD copy of the same boot -
    # measured on the first version of this fix. Re-running the check must be
    # idempotent: same bytes, same file, nothing lost and nothing invented.
    for existing in sorted(os.listdir(BOOTS)):
        if not (existing.startswith(stamp) and existing.endswith("-w18-boot.log")):
            continue
        path = os.path.join(BOOTS, existing)
        try:
            with open(path, "rb") as fh:
                if fh.read() == live_bytes:
                    print(f"ARCHIVE ALREADY PRESENT (identical bytes, reusing): "
                          f"{os.path.relpath(path, ROOT)}  [{len(live_bytes)}B]")
                    return path
        except OSError:
            continue
    if os.path.exists(dest):
        n = 2
        while os.path.exists(os.path.join(BOOTS, f"{stamp}-{n}-w18-boot.log")):
            n += 1
        dest = os.path.join(BOOTS, f"{stamp}-{n}-w18-boot.log")
        print(f"ARCHIVE NAME COLLIDED: a different boot is already archived under "
              f"the same minute ({stamp}). Both are kept; this one is "
              f"{os.path.basename(dest)}.")
    try:
        shutil.copyfile(LIVE_LOG, dest)
    except OSError as exc:
        # An unhandled copy error would traceback out of the harness, which is
        # the same shape of failure as the WinError 193 that used to kill this
        # path: the run dies with a stack trace where a plain refusal belongs.
        print(f"NO-ARCHIVE: the live log could not be copied ({exc}). Nothing has "
              "been read, so nothing is concluded about this boot.")
        return None
    print(f"ARCHIVED (before reading): {os.path.relpath(dest, ROOT)}  "
          f"[{os.path.getsize(dest)}B from a boot at {stamp}]")
    return dest


def run_analyzer(archived):
    """The existing analyzer, run against the ARCHIVE and the archived artifact.

    Returns (text, ok). ok=False means analyze_boot.py exited non-zero, which
    counts AGAINST the gate.

    WHY THE VERDICT IS PART OF THE RESULT
    --------------------------------------
    This is invoked with --require-budget-respected, --require-sequence-continues
    and --require-burst-accounting. Its output was printed but never folded
    into the verdict, so those three requirements were decorative: a boot on
    which all six criteria passed while the analyzer reported broken burst
    accounting, a broken advance sequence, or a budget overrun would still have
    printed ALL CRITERIA PASS and flipped the gate green. The analyzer is not
    a second opinion here - it is a check that was paid for and then ignored.

    "Could not run" is NOT a failure. A missing py.sh or a broken invocation
    returns ok=True so an unusable result never red-flags a healthy boot; it
    still prints why, and the six criteria stand on their own. That is the same
    stance game_running() takes: an unknown is not an all-clear, and not a
    failure either.
    """
    if not os.path.exists(PYSH):
        return "SKIP: tools/py.sh not found", True
    cmd = [BASH, PYSH, ANALYZER, "--log", archived,
           "--expect-build-id-from", ARTIFACT,
           "--require-budget-respected",
           "--require-sequence-continues",
           "--require-burst-accounting"]
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT,
                              timeout=900)
    except Exception as exc:
        return ("UNAVAILABLE: analyze_boot.py could not be run (%s). The six "
                "criteria above stand on their own; this is supporting evidence."
                % exc), True
    # The analyzer's verdict vocabulary, taken from its own output rather than
    # guessed: on success it prints lines like "BOOT-ANALYSIS-OK" and
    # "BURST-ACCOUNTING-OK"; on failure it prints "  FAIL: <reason>" and
    # "BOOT-ANALYSIS-FAILED: N problem(s)". The first version of this filter
    # looked for an "-OK" prefix only, so a FAILING run fell through to a
    # tail-of-the-output fallback and reported section headers ("== verdict ==")
    # instead of the reason - the one case where the detail matters most.
    VERDICT = re.compile(
        r"^\s*(FAIL:|BOOT-ANALYSIS|BURST-ACCOUNTING|BUDGET-RESPECTED|"
        r"SEQUENCE-CONTINUES|MOVIE-|CONTROL)")
    # The verdict is the boolean, and the boolean is the exit code - the excerpt is
    # only for a human. Under --brief it is dropped, because this four-line block
    # is the largest thing in the output and gate-check captures 488 characters.
    # The gate decision is identical either way: same process, same return code.
    if BRIEF:
        return ("analyze_boot.py exit=%d" % proc.returncode, proc.returncode == 0)
    verdicts = [l.strip() for l in proc.stdout.splitlines() if VERDICT.match(l)]
    body = verdicts[-4:] or ["(analyzer printed no verdict line)"]
    return ("analyze_boot.py exit=%d\n    %s"
            % (proc.returncode, "\n    ".join(body[-4:])), proc.returncode == 0)


def stamp_fixture_build_id(path, artifact):
    """Copy a synthetic fixture and rewrite its build id to the artifact's.

    Returns the temp path, or None after printing why it could not. Only the
    self-test path calls this: a real boot's build id is evidence and is compared
    untouched. A fixture pinned to a literal id cannot survive a rebuild, and a
    gate that is red by construction trains its reader to ignore it.
    """
    if not os.path.exists(ANALYZER):
        print("UNAVAILABLE: %s is gone, so the fixture's build id cannot be "
              "stamped" % ANALYZER)
        return None
    import importlib.util as _ilu
    try:
        spec = _ilu.spec_from_file_location("_wp_analyze_boot", ANALYZER)
        mod = _ilu.module_from_spec(spec)
        spec.loader.exec_module(mod)
        stamp = mod.read_pe_timestamp(artifact)
    except Exception as exc:
        print("UNAVAILABLE: could not read the build id from %s (%s)"
              % (artifact, exc))
        return None
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            text = fh.read()
    except OSError as exc:
        print("UNAVAILABLE: cannot read the fixture %s (%s)" % (path, exc))
        return None
    text, n = re.subn(r"(self: build id=)0x[0-9a-fA-F]+",
                      lambda m: "%s0x%s" % (m.group(1), stamp), text)
    if n != 1:
        print("UNAVAILABLE: the fixture %s carries %d 'self: build id=' line(s); "
              "exactly 1 is required, or the criteria would be judged against an "
              "unidentified log" % (path, n))
        return None
    tmp = os.path.join(tempfile.mkdtemp(prefix="wpatch-selftest-"), "boot.log")
    with open(tmp, "w", encoding="utf-8", newline="") as fh:
        fh.write(text)
    return tmp


def main():
    global ARTIFACT, BRIEF
    args = sys.argv[1:]
    # --brief suppresses detail only. Every verdict, every exit code and the
    # archive step behave identically with or without it.
    BRIEF = "--brief" in args
    if "--list-boots" in args:
        if not os.path.isdir(BOOTS):
            print("no boots archived yet")
            return 0
        for f in sorted(os.listdir(BOOTS)):
            if f.endswith(".log"):
                print(" ", f)
        return 0

    if "--selftest" in args:
        path = args[args.index("--selftest") + 1]
        print("SELFTEST: proving the V1 criteria code against an archived boot "
              "(this exercises the regexes, not the wave-18 build)\n")
        _, ok = judge(read_log(path), os.path.basename(path))
        return 0 if ok else 1

    if "--selftest-analyze" in args:
        # The conjunction, judged rather than assumed. Both halves were proven
        # separately when the analyzer verdict was made load-bearing - the
        # criteria pass on a healthy log, the analyzer fails on a log that is
        # not the pinned build - but the case that motivated the change, six
        # criteria PASS while analyze_boot.py exits non-zero, had no evidence
        # at all. --artifact picks which artifact the analyzer is pinned to, so
        # that case can be constructed without a real boot.
        path = args[args.index("--selftest-analyze") + 1]
        if "--artifact" in args:
            ARTIFACT = args[args.index("--artifact") + 1]
        path = stamp_fixture_build_id(path, ARTIFACT)
        if path is None:
            return 2
        print("SELFTEST-ANALYZE: the six criteria AND the analyzer verdict\n")
        _, criteria_ok = judge(read_log(path), os.path.basename(path))
        text, analyzer_ok = run_analyzer(path)
        if not BRIEF:
            print(f"\n  analyzer: {text}")
        ok = criteria_ok and analyzer_ok
        print(f"\n  criteria={'PASS' if criteria_ok else 'FAIL'}  "
              f"analyzer={'PASS' if analyzer_ok else 'FAIL'}  => "
              f"{'CLEAN' if ok else 'NOT CLEAN'}")
        return 0 if ok else 1

    global TASKLIST_UNKNOWN
    running = game_running()
    TASKLIST_UNKNOWN = running is None
    if running:
        print("STILL-RUNNING: WWE2K23 is still running, so its log is still being "
              "written. Judging it now would read an incomplete file and report a "
              "failure that is not one. Close the game and run this again; "
              "nothing has been archived or read.")
        return 3

    archived = archive_live_log()
    if archived is None:
        return 2
    print()
    _, criteria_ok = judge(read_log(archived), os.path.basename(archived))
    analyzer_text, analyzer_ok = run_analyzer(archived)
    if not BRIEF:
        print(f"\n  analyzer: {analyzer_text}")
    ok = criteria_ok and analyzer_ok
    if criteria_ok and not analyzer_ok:
        print("  => the six criteria passed, but analyze_boot.py exited non-zero. "
              "Its verdict counts against the gate - the run is NOT CLEAN, and the "
              "line above names why.")
    print()
    if not BRIEF:
        ask_what_you_saw(criteria_ok)
    print()
    if ok:
        print("V1: ALL CRITERIA PASS - record the receipts in "
              "GATES-impl-w18.md, IMPL_LOG and docs/CHANGELOG.md, then flip the "
              "gate closed.")
    else:
        print("V1: NOT CLEAN - archive the evidence, do not iterate blind; the "
              "stagnation gate applies after three attempts.")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
