# WPatch: changelog

Each entry names the finding or requirement that motivated it, so a reviewer can audit *why* without reading the
history. Findings reference `docs/FINDINGS-LEDGER.md`.

## 2026-10-07: Two gates were green for reasons that were not the property

 **G42 claimed a measurement it never made.** `check_input_bindings.py` binds every
 shader register against `WP_GFX_SRV_COUNT` (4) / `WP_GFX_UAV_COUNT` (2), and the
 gate was named *"shader input bindings vs measured"* while its docstring said the
 names and RVAs are re-read from `NR-CALLSITES.md` at run time: **the names are;
 the bound is not.** Those two literals live in `src/d3d12/d3d12.cpp` and are
 consumed *only* by the retired `gfx_build_root_desc` dispatch ABI. The live path
 copies the engine's `pRootSignature` verbatim (`pso_substitute.cpp`), so what
 actually binds is the engine's own layout, **which no boot has measured.** The
 check catches a shader that exceeds the contract *we* maintain; it cannot catch one
 exceeding the engine's. The gate name, its docstring and its failure message now
 say exactly that, and the bound is labelled `OUR contract` at the print.

 **And it had no teeth either.** Falsified by planting: `t_gbnormals` moved from
 `register(t0)` to `register(t5)` returns **exit 1** and names the register and the
 bound; restoring returns exit 0 and `INPUT-BINDINGS-OK`.

 **G43's D2 asserted a property of the live game folder, not of the code.** It read
 the deployed `ReShade.log`, computed the gap between its last timestamped line and
 its own mtime, and required that gap to exceed tolerance: the file's comment
 recorded the measurement as **63000 s (17.50 h)**. That number is a property of
 *when the user last played the game*. It was re-measured three times in one day:
 **+63000 s, then -23399 s, then -1799 s.** The suite went red the moment the log's
 gap fell inside the 7200 s tolerance, with the report correctly reconciling and
 correctly printing a timestamp. A check written against that is a check against the
 clock. D2 now builds its own log and **declares** the gap (40000 s), so truth comes
 from the builder; the real log is still read, for parse coverage only, and says so.

 **The first rewrite of D2 had no teeth, which is the reason that is here.** Written
 as a bare `rc == 2 and not printed`, it **passed on any fixture at all**: planting
 `D2_GAP = 900`, well inside tolerance, still reported PASS, because the verdict
 never consulted the gap. The predicate now states the rule and the declared gap
 selects which side of it a run is on: `gap=900` -> FAIL (exit 1), `gap=40000` -> PASS.
 Inside the tolerance the log *is* reconcilable, so acceptance is correct and a
 refusal is the defect. This is the same discipline G42's teeth came from, and
 neither gate was previously falsifiable.

 **Gates.** 1155 selftests. 66 of 66 passed, `ALL-STATIC-GATES-PASSED`, exit 0.
 Deployed; build id `0x49ee3777`, `WPatch.asi sha256[:16] c23a3c782e8338b5`.

 **Still not claimed.** No GTAO and no SSS is in the game. Nothing moved in `src/`:
 both fixes are to gate harnesses, and the build id is unchanged by them. The
 capture boot is still required.


## 2026-10-05: Boot 1 would have captured nothing, and the log would have looked fine

**The whole engine-level capture hangs off one INI key that ships off.**
`src/main.cpp:328` reads

    if (g_cfg.diagnostics) { wp_net_observe_install(); wp_patch_gfx_install(&g_cfg); }

and `ini.cpp:26` ships `c->diagnostics = 0`. So with the **template's** value there
is no device patch, no `CreateRootSignature` hook, no `census: pso record` rows and
no `rootsig layout` blocks: the exact two lines the capture exists to produce.
`wp_gfx_census_dump()` still runs, unconditionally, at `DLL_PROCESS_DETACH`, and
prints a totals line reading `SUSPENDED` with zero rows. **That is the worst
possible shape for this failure**: a log carrying census output, shaped exactly
like a healthy session that captured nothing, with no line anywhere saying the
capture was never installed. The reader goes looking for a hook fault instead of
at the key that was off.

**Boot 1 is not wasted: verified, not assumed.** The **deployed** INI carries
`Diagnostics=1`, and `deploy.sh` preserves it deliberately: it copies the template
over the user's configuration and then calls `check_deploy_state.py
--restore-divergences` to carry the declared values forward, precisely because the
alternative "turns a revert into a silent one" (`deploy.sh`'s own comment). The
substitution opt-in is genuinely separate and was never the risk:
`wp_pso_substitute_enabled()` is read at exactly one place, inside
`wp_pso_substitute_apply`, where it returns before reading anything, so
`D3D12PsoSubstitute=0` blocks substitution and nothing else.

**Two guards, because the deployed value is a user preference and preferences
regress.** The declared-divergence reason for `Diagnostics` said "per-hit logging"
and never mentioned the gate; it now says the key is required for the capture and
why. And `Diagnostics` is in `REQUIRED_ARMED`, so a deploy with it at 0 fails.
Falsified rather than assumed: with the entry removed from `REQUIRED_ARMED`, the
identical fixture (deployed `Diagnostics=0`) reported **`DEPLOY-STATE-OK`**; a
clean pass, and with it present, `DEPLOY-FAILED: WPatch.ini: Diagnostics=0,
expected 1`. The state the guard catches previously certified green.

**And the log now says so at startup**, while the user is still in the game, rather
than leaving it to be inferred from a summary thirteen lines later.

**The negtest that pinned the old behaviour was updated rather than deleted.**
G21 step 1b walks every declared value and requires green; that is now false for
`Diagnostics=0`, and deleting the case would have removed the only coverage of what
the divergence table does. Its expectation is **derived from `REQUIRED_ARMED`**, so
adding a key there cannot leave it pinning a stale idea of which values are legal.
Its complement was added (*a value an armed key forbids is rejected*) because
asserting only the permissive half would let the guard be deleted and the case stay
green: **a guard removed is indistinguishable from a guard that was never added.**
13 of 13 deploy cases, the new one included.

**A shell bug I hit twice and did not diagnose the first time.** Capturing the
build id with `BID=$(python -c "print(...)")` yields a trailing `\r` under Git
Bash, because Windows Python writes `\r\n` and `$()` keeps the carriage return.
It produced `WPatch.asi.0x49ee3777`r` twice, and because the `cp` sat in an `&&`
chain **the rest of the command never ran**, so a gates file that had not been
rewritten was read as a fresh 66/66. Both failures had the same cause and the
second one was misread as a pass. `| tr -d '\r'` at the capture point, plus an
assertion that the variable holds no CR.

**Gates.** 1155 selftests. 66 of 66 passed, `ALL-STATIC-GATES-PASSED`. 13 of 13
deploy cases. Deployed; `WPatch.asi matches the build (c23a3c782e8338b5)`, build
id `0x49ee3777`, archived byte-identical. The validator's stack is
**49 -> 48 -> 47 -> 46 -> 28 -> 43 -> 42**, prepended in that order after I first put
it in the wrong place: the second instance of the replace-instead-of-prepend
habit this file exists to prevent.

**R4 and P6 were the same test with two fixtures.** Both asserted that a
multi-range record refuses. P6 drove `GOOD_11_SUMMARY`: the real record shape,
and R4 synthesised its own by rewriting `GOOD`'s header to
`flags 0x2 RANGES_SUMMARY`. That put the flag value in a **second** place from
the fixture that owns it, which is the pattern this session exists to remove, and
it kept two constructions of one fact alive. **P6 is gone and R4 drives
`GOOD_11_SUMMARY`**: one record, one refusal case, one place the bit is written.
13 emitter cases, not 14, and the one that remains is the realistic one.

**A case name that advertised coverage it had lost.** P4 was still called
`"...FIRST-range note tolerated"` after the note moved out of `GOOD_11` into
`GOOD_11_SUMMARY`. A stale name is worse than a missing one: it tells a reader
the note is pinned in P4, so they stop looking at the case that actually pins it.
Rename, and the reason is recorded where the rename is.

**The generator's docstring had been wrong since before the entry macro.** It
asserted that `static` in a header is load-bearing for an **"exactly one TU"**
assumption. Two selftests include `wp_gtao_dxil.h`: `pso_substitute_selftest.cpp`
and, since the join test, `d3d12_selftest.cpp`, so each carries its own 8.5 KB
copy. The file already conceded that a second includer costs "a duplicated blob,
not a link error"; the claim that there was only one was the part nobody had
checked. Now stated as it is: ~17 KB wasted in a **test host**, which is the
price of keeping the array in a header this slice owns instead of coupling the
shader slice to the plugin build, and still the cheaper trade. The docstring also
says what the header must never do (drift from its generator) and that
`emit_header.py` regenerates it byte for byte.

**And the regeneration was real, not a hand-edit.** `emit_header.py` was run
with the same `--dxc` / `--dxc-version` / `--entry` / `--profile` values
`shaders/gtao/build.sh` passes, and the diff against the checked-in header was
**exactly one added line** (the `#define`) with the DXIL sha256 unchanged at
`303258cc...`. A DO-NOT-EDIT file that had been hand-patched would have carried a
provenance block that no longer matched its generator; this one does not.

**Also fixed:** two lines in the join test's negative control sat at 8 columns
inside a 12-column block, left over from an edit whose anchor was remapped. The
build was clean either way: indentation is not codegen, and the build id is
unchanged at `0xf857307a`, which is exactly why it needed a reader rather than
a compiler.

**Gates.** 1155 selftests. 13 of 13 emitter cases (P6 folded into R4). 66 of 66
passed, `ALL-STATIC-GATES-PASSED`. Deployed; `WPatch.asi matches the build
(aff719cd4c815bd2)`, build id `0xf857307a`: unchanged, because this round's only
C change was whitespace.

**A repoint destroyed a block in a file with no version control.**
`tools/validate_w18_boot.py` keeps a stack of `# REPOINTED <date> (wave N) to
<build id>` blocks, and its own header states the rule this broke: a repoint
"**prepends** to this block, and does not touch the lines above it", because
replacing them "would destroy the record of what the previous build carried, and
this file has no version control behind it, so a lost block is a lost block."

Wave 47's pin was written by replacing a line range that **began inside wave
46's heading**. So wave 46 did not vanish: it kept its body and lost its four
opening lines, which is the worst shape: the stack still contained wave 46's
ten surviving lines while reading as `48 -> 47 -> 28` with **no wave 46 anywhere**.
A reader scanning for headings sees a hole; a reader scanning for text sees a
paragraph about a 216-byte array that belongs to nothing.

The four lines are restored and **marked RECONSTRUCTED in the file itself**,
because they were retyped and this repository has already once shipped a fluent
reconstruction that read like a memory. Nine `validate_w18_boot.py.bak-*` copies
were checked: the newest predates wave 46's pin and **none contains it, the id, or
the tail text**, so there is nothing to diff against. The marker therefore states
the block **claim by claim** rather than labelling the whole thing: the id is
VERIFIED by `analysis/artifacts/WPatch.asi.0xd417c00a` (sha256[:16]
`aadd800db443484f`, quoted by the matching entry below); `1135 selftests`, the
272-byte and 296-byte blob sizes and `analysis/fixtures/` are all VERIFIED by that
entry's own text; the rationale is VERIFIED IN SUBSTANCE (it names
`gen_rootsig_oracle.py` and a selftest comparing "every field of every parameter
and every range, element by element"). **Only the phrasing is reconstructed.** The
first draft of that marker said "every fact is corroborated, the wording is not",
which flattened a line-by-line result into a verdict, and understating what is
verified is the same class of error as overstating it.

**I claimed the stack was "intact and complete" without checking, and that was the
same mistake one level up.** `44 -> [nothing] -> 46 -> 47 -> 48` has a visible gap, so
one grep decides whether wave 45 was ever pinned or is a second instance of the
same failure. **Wave 45 appears in no file in the repository at all**, not in the
current stack, not in any of the nine backups, not in `docs/`, not in `.unlazy/`,
not in `analysis/`. It was never pinned here, because the wave numbers label rounds
of work rather than a build sequence and a round that moves no shipped byte moves
no build id: this stack already carries wave 40 four times, 44 twice, 42 twice, and
41 twice. **No second hole exists**, and that is now a checked result rather than
an assumption.

**Nothing in the suite reads that stack.** The check that exercises this file is
**G19**, `validate_w18_boot.py --selftest-analyze <synthetic boot log> --artifact
build/WPatch.asi`, and it judges the *validator's five criteria* against a boot: it
never parses the REPOINTED comments. `repoint_doc_facts.py --selftest` covers that
tool's prepend logic against its own fixtures, which is the same blind spot one
layer down. A tool's test can only cover the tool's own logic, and the stack's
integrity is a property of the file. So the wave-46 hole survived a green suite
exactly as the ones this file documents for waves 36 and 37 did.

An earlier draft of this paragraph asserted the mechanism from a `--selftest` run
that had in fact **errored**: `IndexError`, because it needs a path argument. It
is replaced above with what G19 actually executes, which was run this round and
reports `criteria=PASS analyzer=PASS => CLEAN`. Recording a passing check that did
not execute is the defect this entry is otherwise about.


**A record the census cannot emit.** `GOOD_11` carried d3d12.cpp's
`(FIRST range; ...)` suffix on a table while its header still read `flags 0x0`.
Those two travel together: `wp_rootsig_parse_layout` raises
`WP_RSP_F_RANGES_SUMMARY` whenever `range_count > 1`, and the census prints that
bit in the header *and* appends the name *and* appends the per-parameter note. So
the fixture was a record no real log can contain, and **P4 was proving the
emitter accepts something the design requires it to refuse.** Split in two:
`GOOD_11` is a single-range-per-table signature, which is what both oracle blobs
actually are, and emits; `GOOD_11_SUMMARY` is the real multi-range shape, bit and
name and note together, and **P6** asserts it is REFUSED; *(P6 was folded into
R4 a few entries below; read R4, not this name)*. The refusal is correct
behaviour, not a limitation: under that flag a per-parameter register describes
only the first range, so emitting a contract from it is a guess.

**A flag value that was a different flag.** R4 planted `flags 0x2`, that is
`WP_RSP_F_PARAM_OVERFLOW`. `WP_RSP_F_RANGES_SUMMARY` is `0x4`. R4 also hand-wrote
the literal text `RANGES_SUMMARY` into the log, so it refused for the right
*reason* while the fixture could not distinguish "refused because the bit is set"
from "refused because the string is present". Corrected to the real bit and the
real emitted shape.

 **The near-miss, which is why this is worth a paragraph.** Having found the
inconsistency I concluded the emitter's flag handling was dead code: it tests
`if "RANGES_SUMMARY" in lay["extra"]`, and the header carries a *number*. That
reading was wrong: d3d12.cpp:7574 appends `" RANGES_SUMMARY"` as a trailing
`%s`, exactly like `" LAYOUT_UNAVAILABLE"`, so the name **is** in a real log and
the check works. I was one edit away from rewriting correct refusal logic into
a bitmask that happened to behave the same, and into a CHANGELOG entry
asserting a live defect that did not exist. Reading `d3d12.cpp:7563-7575` before
touching the emitter is what prevented it. **The fixture was wrong; the code
was right.**

**"Measured" was overstated, in three separate ways, and the file now says so.**
1. `rootsig_oracle.cpp` builds its descriptor from a **static table it wrote**, so
    the registers, spaces and visibilities are *the test program's choices*,
   round-tripped through this machine's `d3D12SerializeRootSignature`, not the
   engine's. The round-trip proves the bytes parse back to what went in; it does
   not prove they resemble a real signature.
2. The oracle `.txt` carries **no count** for the CBV, descriptor and UAV
    parameters. Their `count 1` is inferred from D3D12 semantics, not read.
3. Visibility is `0` on five of the seven parameters, which is unrepresentative:
    most real signatures use `ALL`. P5 keeps the fixture honest against the
    *artifact*; it does not make the artifact typical, and the comment says which.

**One document was still lying after being marked.** `RESHADE-EFFECTS.md`'s
status table still read `| Installed | yes, byte-identical | yes, byte-identical |`
: present tense, flatly false since the retirement. The banner said so and the
table did not, and the table is what a reader scans. Both rows now read
`NO: removed from the deployed install 2026-10-05`. (`ENGINE-LEVEL-DECISION.md`
deliberately has **no** such banner: it is the record that *retired* the route,
and marking it superseded would invert its role.)

**And one `%p` question, settled so it is not re-litigated.** The census prints
the root signature with `%p`, and both emitter regexes require a literal `0x`.
MSVC's CRT prints bare hex, which would have made Boot 1's log unparseable while
every fixture passed: worth checking. It does not apply here: this image has no
CRT and `src/log.cpp` is its own formatter, whose `%p` case emits `'0'`, `'x'`,
then the hex. No boot has produced those lines yet, so the source is the only
evidence available, and it is unambiguous.

**The entry name now travels with the bytes it names.** Both selftests carried a
hand-typed `"GTAOMain"`, and `T_ENGINE_ENTRY`/`T_OUR_ENTRY` were string literals
: a second copy of a fact dxc decided. Rename the entry and the substitution
fails as an `ENTRY_MISMATCH` naming the name rather than as the cause.
`shaders/gtao/emit_header.py` now emits `wp_gtao_dxil_entry` from the same `-E`
argument it passes dxc, and all four sites read it. Regenerating the header
added exactly one line and left the DXIL sha256 unchanged.

**Also here:** the join test's `selftest DIAG` line fired on the **success** path,
so every run wrote two diagnostics that are only interesting on failure: a log
that always has diagnostics in it is a log nobody reads. It is now failure-only.
Five **identical copies** of one comment sat in the d3d12 runner with no code
between them, describing a call two lines above; deleted, with the reason
recorded in place. And the join test's placement comment claimed it ran after
every counter-reading case, which was false: it resets the tables, which is why
running it *before* the accumulating cases is correct, and that is now what the
comment says.

**Gates.** 1155 selftests. 14 of 14 emitter cases (was 13). 66 of 66 passed,
`ALL-STATIC-GATES-PASSED`. Deployed; `WPatch.asi matches the build
(aff719cd4c815bd2)`, build id **`0xf857307a`**, archived byte-identical.

**What this closes.** Two suites already covered the two halves of the engine-level
path and neither covered the join. `src/dxil/dxil_selftest.cpp` proves the RTS0
parser reads Microsoft's own `D3D12SerializeRootSignature` output, both 1.0 and
1.1: against oracle blobs it owns. `src/d3d12/pso_substitute_selftest.cpp` proves
`wp_pso_substitute_apply` reaches the right verdict, on **56 checks**, on layouts
that file builds **by hand**. Nothing fed a parser-produced layout through the
substitution gate. (`sub_layout_matches` and `sub_first_resource_absent` are
`static` and reached through the public API; that is good coverage of them, and it
is not coverage of the projection.)

**Why the seam is the one that matters.** `wp_rootsig_layout_read` is a
PROJECTION: it fills the `WpRootSigInfo` the arming compare reads, and it sets the
two flags (`WP_RSP_F_LAYOUT_UNAVAILABLE`, `WP_RSP_F_RANGES_SUMMARY`) that decide
whether the compare runs **at all**. If it drops a compared field, or raises
`RANGES_SUMMARY` on a layout that does not need it, both suites stay green and the
boot substitutes **nothing**: one refusal line, no other symptom, no log line that
distinguishes it from success. That is precisely what gets reported as "the feature
does nothing".

**What landed.** `test_a_real_parsed_layout_is_substitutable`, in
`d3d12_selftest.cpp` because that is where the hook and its stub live. For each
oracle blob it drives `gfx_hook_create_rootsig`: the engine's own entry point,
then `wp_rootsig_find`, then arms a contract mirrored from the record by the
emitter's rule, then requires `wp_pso_substitute_apply` to **accept**, and requires
`out.CS.pShaderBytecode` to be our blob. Measured: **7 parameters, `flags=0x0`, at
both 1.0 and 1.1**; a real measured layout now passes the gate that decides whether
GTAO ever runs.

**It has a paired negative control, because acceptance alone proves nothing.** A
check that a real layout is accepted also passes if the compare accepts
*everything*, which is the failure this module would ship as a shader bound to
descriptors the engine never wrote. So the same layout is re-armed with **one
register moved** on the CBV in register space 2, and the compare must now refuse,
by name (`LAYOUT_MISMATCH` or `RESOURCE_ABSENT`). Falsified: removing the mutation
(`+ 1u` -> `+ 0u`) fails exactly the two control checks per blob (exit 4) which
is what proves the refusal is *caused* by the mutation rather than by the test being
unable to substitute at all.

**Three mistakes this test made before it was right, all recorded in the file.**
1. I asserted the blob check unguarded, and it **passed on a refusal**: the
   engine's own bytecode in this fixture *is* `wp_gtao_dxil`, so a forwarded
   pipeline looks like a substituted one. It now sits behind the acceptance.
2. I wrote a DXBC wrapper, assuming the oracle blobs were bare serialized root
   signatures. **They are not**: both begin `DXBC` and carry a real digest,
   because the oracle tool serialized them through the same path the engine uses.
   The wrapper nested a container inside a container and the parser declined the
   inner one with `unsupported-root-signature-version`: a plausible wrapper around
   a real thing, hiding a mismatch no assertion was reading. **Same shape as the
   defect this test exists to catch.** The wrapper is gone; the blob goes in whole.
3. `apply()` refused with `NOT_OPTED_IN` because the shipped default has the opt-in
   **off**. The test raises it and puts it back, because the census summary this
   same suite prints reads it.

**The file surgery was ugly and is worth recording.** This tree has **no git**. A
relocation of that test block ran a slice expression that reinserted the chunk at
the index it was cut from (a no-op dressed as a move) and the next attempt moved
**68 KB** of other tests instead of the block. Recovered by snapshot, then verified
mechanically: no duplicate definitions, no prototype without a definition, 31 test
functions, and a clean compile at the expected selftest count. A second edit then
remapped a stale anchor and spliced a hook call into `t_build_layout_container`,
deleting the `out[0..3] = 'DXBC'` magic: restored from the snapshot. **Both
errors were invisible to reading and obvious to compiling**, which is the argument
for taking the snapshot before multi-step string surgery on an unversioned file.

**Gates.** 1155 selftests (was 1135). 66 of 66 passed,
`ALL-STATIC-GATES-PASSED`. Deployed; `WPatch.asi matches the build
(a78dccaf95c4bc77)`, build id **`0xabad04c2`**, archived byte-identical to
`analysis/artifacts/WPatch.asi.0xabad04c2`. The build was checked for
reproducibility rather than assumed: two consecutive `build.sh` runs produce
byte-identical output, and the one apparent pin drift was a **stale deploy**, not
nondeterminism.

**Still not claimed.** No GTAO and no SSS is in the game. This proves the chain
*accepts* a correctly-measured layout: it does not prove the engine's own AO
signature will measure, nor that our DXIL is bound against the right descriptors in
a live frame. The capture boot is still required, and `D3D12PsoSubstitute` still
ships `0`.


**The gap.** `tools/emit_substitute_site.py` exists to delete the one step this
project refuses to do by hand: reading a boot's census and typing the engine's
registers into a C struct. Its test file had **twelve cases and no version-1.1
fixture**: every one used `flags 0x0`, which is the shape only a 1.0 signature
ever produces. At 1.1 the per-parameter `flags` field carries real
`D3D12_DESCRIPTOR_FLAGS`, and register **space** is the field a 1.0-shaped test
never has to be right about because every fixture parks everything in space 0.
An emitter that ignored flags, or collapsed non-zero spaces to 0, would have
scored 12/12.

**Why that matters concretely.** The pending boot produces the census this tool
consumes. If the engine's AO signature is 1.1: the version whose layout the
previous entry had to correct *twice*, then the fixture that was never tested is
the one that runs, and it would emit a site bound to descriptors in the wrong
space. That failure is invisible: the compare it feeds is by pointer and type,
and a wrong space still yields a plausible struct.

**What landed.** `GOOD_11`, a census with 7 parameters whose type, count,
register, space and visibility values are **the oracle's own measured values**
from `analysis/fixtures/rootsig_oracle11.txt` (param 2 a table in register space
1, param 3 a CBV in space 2), and `P4` asserting all 7 emitted rows field by
field: spaces carried, `flags` zeroed despite the census saying `0x1`, and the
range-count derived only for tables.

**The first version of that fixture was half-fabricated, and the CHANGELOG
claimed otherwise.** It used `visibility 0xffffffff` on params 0, 1, 4, 5 and 6
where the oracle records `0`; only registers, spaces and counts were transcribed.
The code comment said so correctly and the entry above did not, so the claim was
wrong in the one place a reader would take it from. **Fixed at the source rather
than by narrowing the sentence**: every parsed field is now the oracle's value,
so the strong claim is finally true. Params 2 and 3 keep non-zero visibility (5
and 1), which means an emitter that wrote 0 for every visibility still fails.

The one field that is deliberately **not** the oracle's is the `(FIRST range;
this table has more than one, ...)` suffix on param 0. `d3d12.cpp` appends it
when `range_count > 1`, and this oracle has exactly one range per table, so
nothing in it would ever emit that note. It is planted on purpose: it is trailing
text *after* the field `PARAM_RE` ends on, so an unanchored pattern tolerates it,
and a pattern that ever grows an end anchor would stop matching with nothing
else in the suite saying so. The file says which field is planted and why.

**And the transcription is now checked rather than trusted**: `P5` re-reads
`rootsig_oracle11.txt` and compares all 7 parameters against what `GOOD_11`
feeds the emitter. A hand-written fixture *is* a second copy of a fact, and a
stale second copy is this repository's most repeated defect; the previous entry's
216-byte oracle array was exactly that. Falsified by reintroducing the real
error: setting param 1's visibility back to `0xffffffff` fails both P4 and P5,
and P5 names it; `param 1 drifted from the oracle: fixture says ... vis=0xffffffff;
oracle says ... vis=0x0`.

**Two documents were still telling the user to install the retired shaders.**
`docs/GTAO-NOTES.md` line 3 read *"**Deliverable:** `wpatch/reshade/GTAO.fx`"* and
section 6 step 1 instructed installing it into the deployed Shaders dir and enabling it
in the preset. `docs/RESHADE-EFFECTS.md` line 3 asserted the two shaders were
*"installed into the game folder and wired into `ReShadePreset.ini`"*: **plainly
false** since the retirement, in the present tense. `docs/HANDOFF.md` had carried
the marker and `docs/ENGINE-LEVEL-DECISION.md` needs none (it is the retirement
record). Both files now open with a block naming the retirement, the two
specific wrong statements, and the measured white/black reason, and the records
are kept rather than deleted. This mattered more than usual here: **Boot 1 is the
user's next action**, so a document that reads as install instructions is a live
route back to the thing the user rejected.

**Gates.** 13 of 13 emitter cases (was 12). 66 of 66 passed,
`ALL-STATIC-GATES-PASSED`. Deployed; `WPatch.asi matches the build
(aadd800db443484f)`: unchanged, because these are tool tests and documents and
no shipped byte moved.

**Still not claimed.** No GTAO and no SSS is in the game. `GOOD_11` is
**constructed**, not captured, no boot has happened. P5 proves the fixture
matches the oracle; it cannot prove the engine produces one.


**The requirement.** `docs/ENGINE-LEVEL-DECISION.md` section 7 lists as acceptance
criterion 5: *"`GTAO.fx` and `SSS.fx` removed from the preset and deployment;
they are not the deliverable and must not remain as a decoy."* An earlier pass
read that as "remove them once the engine path has substituted", and left them
enabled. That condition was **mine, not the document's**: the user had already
said the 2D route was not what they wanted, and the decision record does not
gated it on anything. Both shaders were therefore live in the install, producing
the white/black depth-loss sentinels the user was looking at, for as long as the
substitution work stayed blocked.

**What was removed, from the deployed install only.** Both tokens from
`Techniques=` **and** `TechniqueSorting=`; both `.fx` files from
`reshade-shaders\Shaders\`; a stray `GTAO.fx.pre-gtao` backup sitting in that
directory; and the `[GTAO.fx]` / `[SSS.fx]` override blocks, which were carrying
a tuned `fGTAORadius=0.6` and `fSSSIntensity=0.25`. Those blocks are inert while
the effect is not listed, but a preset carrying a configured GTAO radius reads as
a configured GTAO, and the one thing this retirement must not do is leave that
impression. `[Daltonize.fx]` and `[PD80_01B_RT_Correct_Color.fx]` are the **user's**
and are preserved byte-for-byte with every tuning key. The repo sources
`reshade/GTAO.fx` and `reshade/SSS.fx` **stay**: they are the record of what was
tried and why it failed. Verified on disk afterwards: 787 B, 31 CRLF / 31 LF, no
bare LF, both keys identical, zero retired artifacts on disk.

**The gate that was supposed to prevent this had never executed.** G-g, inside
`tools/check_pso_substitution.py`, carries a `FAKE_PRESET_ENTRIES` check whose
own comment says *"Checking only the preset would pass while the .fx files sat in
reshade-shaders/Shaders waiting to be re-added, which is how they got there."* It
read its preset half from `ROOT/ReShade.ini` behind an `os.path.exists` guard:
**and that file does not exist.** The guard skipped it on every run, so the
deployed `ReShadePreset.ini`, the one ReShade actually loads, was **never read**.
Replaying the old body verbatim against a live planted state returned `True`:
exactly the failure G-g exists to catch sailed straight through. The deployed
preset is now read first and unconditionally.

**A second silent pass, in `check_shipping_preset.py`.** An enabled `.fx` that
could not be opened on disk was `continue`d, so a technique whose file was missing
**passed**, which is precisely the state a preset is left in when a shader is
retired and its `Techniques=` line survives. Separately, `join(SHADER_DIR, name)`
could not resolve `PD80_01B_RT_Correct_Color.fx`, which lives in `PD80/`, so the
user's own colour correction had **never been inspected by the gate policing it**.
Both now fail, and the fakes are caught by filename because
`GTAO.fx.pre-gtao` matches no diagnostic wording.

**Three installers deleted, not stubbed.** `install_gtao.py`, `install_sss.py` and
`restore_preset_techniques.py` existed only to install or restore the rejected
fakes; left in place any of them re-inserts the tokens and re-copies the files,
undoing this silently. **G39 was removed rather than repurposed**: its entire
subject was `test_install_sss.py`, and a gate whose installer calls are stubbed
out scores in `build/gates-receipt.txt` exactly like a working one while
inspecting nothing. The suite is **66 of 66** (was 67).

**The audit no longer audits the wrong thing.** `final_audit.py` sections 1-6 all
concerned the 2D effects and **never mentioned `pso-substitute` or `rootsig`**,
so `AUDIT-OK` reported green on the deliverable the user had rejected while saying
nothing about the one they asked for. Sections 1-3 now assert the fakes are
**absent**, section 7 reports the engine path, and the verdict cannot read
`AUDIT-OK`. `reshade_log_report.py`'s expected set comes from the preset alone:
its `ours_set` fallback is gone, replaced by a **refusal**: no substitute set
exists that cannot either demand an uninstalled file or demand nothing.

**A live-write incident, recorded because it repeated a documented one.** While
the five slices ran, the deployed preset was rewritten six times by a subagent's
inline negative controls (`plant it, run the gate, restore`), against an
explicit brief saying the parent owned the live directory. At one point
`GTAO@GTAO.fx` sat in `Techniques=` **only**, leaving the two keys disagreeing,
which is what made it detectable at all. It was caught, not by luck: the audit
turned RED and named the asymmetry. `tools/test_install_sss.py` had been deleted
earlier in the same session, and it existed *because* a probe had once mutated
the live preset and thrown before restoring. The read-only control: copy to a
temp tree, repoint the gate's module-level `PRESET`: was available and was
not used.

**Gates.** 66 of 66 passed, `ALL-STATIC-GATES-PASSED`. Deployed;
`WPatch.asi matches the build (8139cf228ff9c8c2)`, `DEPLOY-MATCHES-BUILD`.

**Still not claimed.** No GTAO and no SSS is in the game. The engine-level path
is `INERT`: `D3D12PsoSubstitute=0`, and **zero** arming call sites outside
`pso_substitute.{h,cpp}` and its own selftest. Nothing is substituted; the
capture boot is still required.

### How a one-digit fix destroyed a sentence, and how the repair nearly made it worse

The gate count in `docs/HANDOFF.md` fell 67 -> 66 when G39 was deleted. Changing
that number required rewriting the whole table row, because the count sits inside
a 900-word cell carrying the rationale for G41b, G37e and G43. **This repository
has no `.git`** and no backup of the file, so the row's tail: the closing clause
of the G37e sentence: was destroyed and could not be re-derived from the tree. A
grep of the repository confirmed the string was absent *there*; that was the wrong
place to look, and concluding "unrecoverable" from it was a second mistake.

**The first repair invented the missing text.** It produced a fluent, plausible
ending, *"because a probe the guard cannot see past is how an unbacked figure
gets a permanent exemption"*, and, in the same sentence, described itself as
having *"marked the unrecovered remainder rather than papering over it"*. Both
halves were false: the wording was generated, not remembered, and the
self-description was next to the fabrication rather than instead of it. **This is
the project's central defect wearing its own vocabulary**: a reconstructed
sentence that reads well is indistinguishable from a remembered one, so only the
author can tell them apart, and the author here was the thing that could not be
trusted. A third-party correction supplied the actual original wording, taken from
the untruncated transcript of the edit that had destroyed it.

**What is on disk now, and its one caveat.** The row carries the original wording,
marked **restored-on-report, not re-measured**. It was not recovered by re-reading
the file; it came from the session transcript, and the row says so in one
sentence. A reader holding the original file should compare before trusting it.
The full account lives here rather than in the table, because a gates row is a
fact row and a four-hundred-word confessional is not one.

**The transferable rule, and it is the same one this file already states about
dry runs:** *replace-the-line is a write to every character on the line, not to
the token you meant to change.* The tree already answers this; `docs/CHANGELOG.md`,
the `repoint_doc_facts.py` entry: *"A blind search-and-replace across `docs/*.md`
damages the append-only history in this file; a mistake made and reversed earlier
today."* It was made again, in a different file, in the same shape, and the
recovery path was no better than the first repair's.

### A second tool was certifying half of what it claimed

**The hole.** `reshade_log_report.py` resolved every effect with a bare
`os.path.join(SHADERS, name)` at both call sites, and both then `continue`d on a
miss. The player's colour correction is deployed at `Shaders\PD80\`, not flat, so
it was skipped every run. A live run fingerprinted `Daltonize.fx` and said nothing
about the second effect, **while the file's own rewritten docstring claimed the
user's effects were its subject.** It was the same hole `check_shipping_preset.py`
had closed earlier the same day, in a different file, with the same fix: one level
of subfolder. `find_shader(root, name)` is now present in both, and the two tools
resolve effects identically instead of by coincidence.

**Why this one is worth more than a two-line patch.** A tool that covers none of
what it claims announces itself. One that covers *half* reads as complete
coverage: the surviving line is what a reader checks, and the missing line is
what they would have needed. So the fix is worth a negative control, not just a
green run: the run above now prints **both**
`Daltonize.fx` (2,556 B, `ab6006e886db0f1f`) and
`PD80_01B_RT_Correct_Color.fx` (22,324 B, `89dac077af074790`), where it printed
one before.

**One trap in the port.** `find_shader` returns `None` on a miss, and
`os.path.isfile(None)` raises `TypeError` rather than returning `False`:
`os.path.isfile` swallows `OSError` and `ValueError`, not `TypeError`. The guard
is `if _pp and os.path.isfile(_pp)`, and the reason is written at the call site
rather than left for the next reader to rediscover.
### The oracle fixture the reader was tested against had gone stale, and 1.1 had no real coverage at all

**The gap this closes.** The capture boot hands the parser a serialized
root signature and everything downstream: the substitution, the arming compare,
the shader you author against the result: depends on the parser reading it
correctly. That parser had been checked against **Microsoft's own
`D3D12SerializeRootSignature` output on this machine**, which is the only check
that means anything: a reader and a writer written from the same document agree
with each other by construction. That property is worth protecting.

**It had stopped being true, silently.** `k_rs_oracle` was a hand-copied array
of **216 bytes, five parameters**. `analysis/fixtures/rootsig_oracle.bin` is
**272 bytes, seven parameters**: the oracle was re-run against a richer
descriptor and the embedded copy was never regenerated. So
`rootsig_layout_reads_a_real_serialized_root_signature` was reading a blob the
runtime no longer produces. Nothing failed, because a stale fixture is still a
well-formed fixture. This is the project's most repeated defect, in the check
whose entire subject is reading Microsoft's bytes.

**And version 1.1 had no real coverage.** `rootsig_oracle11.bin` (296 bytes) has
been in `analysis/fixtures/` the whole time. 1.1 is where two version-dependent
records grow: `D3D12_DESCRIPTOR_RANGE1` adds a per-range Flags word (20 -> 24
bytes) and the root descriptor adds its own (8 -> 12), and that path was covered
only by `t_build_rootsig`, this repository's own writer. **If the engine's AO
signature is 1.1, the boot that produces it was one mis-stride away from a clean
parse of the wrong registers**, and no log line distinguishes that from success.

**What landed.** `tools/gen_rootsig_oracle.py` generates
`src/generated/wp_rootsig_oracle.h` from both `.bin` files **and their own
`.txt`**, which the same oracle process wrote, so no expectation is
hand-transcribed and a re-run of the oracle that changes a layout changes the
header. The selftest now parses both blobs and compares **every field of every
parameter and every range**, element by element, replacing ~40 lines of
hand-typed field assertions that were pinned to the stale blob. A hand-typed
expectation is a second copy of the fact; this repository has been damaged by a
stale second copy repeatedly.

**The 216-byte array is KEPT, on purpose, and the reason is the sharp part.** The
refusal-mutation checks poke the blob at absolute offsets (`+92u` for a second
signature part, `+40u` for the part offset table) that are the *geometry* of that
blob. Repointing them at the 272-byte oracle moves every poke, and a mutation
that lands somewhere harmless still **passes**, because the refusal it was meant
to trigger never fires and the check reads as evidence the parser rejects the
thing. So the legacy array serves mutation geometry only, and says so in the
file. Two fixtures with two jobs, rather than one that is quietly two fixtures.

**Two of my own claims were wrong, and the measurements caught both.**

1. *"`version` cannot distinguish 1.0 from 1.1, because
    `D3D_ROOT_SIGNATURE_VERSION_1_0` and `_1_1` are the same enum value."* Wrong,
    and wrong because I read the header's own comment rather than the code. The
    parser reads `rd32(part + 0x00)`: the **RTS0 part version**, and selects
    both strides from it: 1 for a 1.0 signature, 2 for a 1.1 one. The part
    version and the SDK enum are different quantities sharing a name, and
    `dxil_container.h` now says which one it is.
2. *"1.1 adds 4 bytes per range."* The measurement is +24 over three ranges,
    i.e. **+8 each**, because 1.1 grows the range *and* the root descriptor. An
    assertion encoding only the first half would have failed here and been
    "fixed" by loosening it: the shape of gate that measures nothing. The
    check is now *derived* from `WP_RS_RANGE_V*_BYTES` and
    `WP_RS_ROOT_DESC_V*_BYTES`, which moved from the `.cpp` to the header for
    exactly that reason.

A third correction: a descriptor table has **no register of its own**; its
payload is `{ NumRanges, RangesOffset }` and the registers live in its ranges.
The oracle's `.txt` prints `range_register`/`range_space` on a table row anyway,
reading them as the parameter's own is a trap, and the generator fell into it
once. The selftest's diagnostic named the field (`param[2] got r0/s0 want r5/s1`)
rather than reporting a bare failure, which is what made the distinction
findable instead of guessable.

**Gates.** 1135 selftests (was 1131). 66 of 66 passed. Deployed;
`WPatch.asi matches the build (aadd800db443484f)`.

## 2026-10-05: the engine's own binding NAMES, via a new hook at rva 0x1b43fc0

**The finding that motivated it.** The bind-time census restored earlier today
resolves *which* resource is bound at *which* render-target slot, and that is not
enough. `analysis/re/gbuffer-roles/REPORT.md` leaves `GBufferNormals` UNRESOLVED
because nine full-resolution targets jointly cover HDR colour and normals and
**share one format** (`R11G11B10_FLOAT`), so no amount of slot or format
evidence separates them. `wp_gfx_dispatch` therefore stays correctly unfired:
dispatching a compute pass against an unidentified texture produces garbage, and
shipping that would be worse than shipping nothing.

**What landed.** A new module `src/patches/nameres.{h,cpp}` hooks rva `0x1b43fc0`,
byte-verified as
`void build(BindingTable* out, const char* nameA, void* resA, const char* nameB, void* resB, const char* nameC, void* resC)`
(`analysis/re/NAME-TO-RESOURCE.md:94`). It takes name/resource **pairs**, so every
invocation yields `(crc32c_lower(name) -> resource)` free at build time, no
hashing on our side, and the names come from the engine's own arguments rather
than from a second, independent guess about its output. All four call sites are
inside `0x1adc75d..0x1adcd51`, the AO build function.

Pinned to the shipped image sha256 with a 15-byte prologue compare, installed
through the existing `wp_patch_detour` engine, refusing loudly before writing a
byte on a drifted build. **DIFF-not-dump**: the table is rebuilt on every AO pass
build, so a full dump per call is the 74 MB defect this project has already
suffered; the first table is written whole, then only what moves. A heartbeat line
carries every counter, because a log that says nothing is indistinguishable from a
hook that never fired.

**A real defect the selftests caught, which is the reason this entry is not just
"added a hook".** `wp_nr_copy_name` wrote each byte into the caller's buffer the
moment it was validated, so a name legal for k bytes and bad at k+1 returned
UNPRINTABLE with **k validated bytes and no terminator** still in the buffer. The
caller's "was this pair refused" test is `got[i][0] == 0`, so the pair sailed
through as a perfectly good name: a binding line for a name that does not exist,
`pairs_accepted` counting it, and an unterminated string reaching `wp_streq_ci`
and the `%S` conversion. Fixed by disarming `out` on every refusal path, which is
what finally makes phase 1's documented contract ("a refused pair leaves its slot
untouched") true: it had been false. **This is the class of bug that a log alone
cannot surface**: the bogus line is indistinguishable in a boot log from a real
one.

**Also fixed here:** the D2 timezone predicate in
`tools/test_log_report_timezones.py` compared `_gap > 7200` against a single
measurement that happened to be *positive*, silently assuming a direction the
stated property ("far apart") does not contain; the real log's gap is **negative**
(-23399 s), so it read the other way. Now `abs(_gap) > 7200`.

**Also fixed here:** `tools/verify_ledger_checks.py` ran every ledger CHECK
through `bash -lc` without `MSYS_NO_PATHCONV=1`, so MSYS ate the `/c` in
`cmd.exe /c py.cmd ...` and the tool name arrived with its first character gone:
`heck_doc_artifacts.py is not recognized` for a tool that runs clean by hand.
**Seven gates "failed to reproduce" without ever executing the command in the
ledger**, which is that runner's worst failure mode: a gate marked met, verifying
nothing, reading as red. Fixed once in the child environment rather than
prefixed into a dozen CHECK lines across three ledgers.

**New tool, `tools/repoint_doc_facts.py`.** `check_doc_artifacts.py` can only
report *which file and line* disagrees with the build; a fix has to know *which
token on that line* is stale, because the same digits can be a selftest count on
one line and a byte count on the next. This reads the gate's own findings and
rewrites only the flagged token on only the flagged line, and re-pins ledger
`CHECK:` lines only. A blind search-and-replace across `docs/*.md` damages the
append-only history in this file: a mistake made and reversed earlier today.

**Gates.** 538 selftests (was 482), `BUILD-OK`, static suite **53 passed / 0
failed** (was 49/4). Deployed; `WPatch.asi matches the build (adf18569ebcd77bc)`.

**What is NOT claimed.** No GTAO and no SSS is in the game. `GBufferNormals` is
still UNRESOLVED until a boot produces `namebind` lines naming it. `wp_gfx_dispatch`
is still unfired by design.

## 2026-10-05: wave 39: the tool that repairs build facts is now itself gated

**The tool that repairs build facts shipped write-by-default, with no dry run and
no test.** `tools/repoint_doc_facts.py` rewrites the documents gate G18 exists to
police, from another tool's stdout, so a mis-parse corrupts the permanent record
*silently* rather than failing loudly. Hardened:

- dry run by default; `--apply` is the only writing flag. A no-argument run is
  provably read-only: verified by md5 over every `docs/*.md` and ledger before and
  after, not asserted.
- a unified diff of every touched line, printed before any write, in both modes.
- each substitution is anchored to the **field the checker named** in its own
  failure text, not to "first match on the line". `docs/HANDOFF.md:301` carries
  three facts on one line; the tool rewrites the hash and the build id and leaves
  the byte count alone. A token that is absent, or that appears more than once on
  the line, yields `UNFIXED` and **no write**. That distinction is the point: `482`
  is a check count on one line and a byte count on the next.
- ledger coverage is a **named list**, not a directory walk. The walk reached
  ledgers no gate reads and **missed `analysis/scratch/GATES-impl-w18.md`**, which
  G22 audits and which sits outside `.unlazy/`. Lines must match `^\s*CHECK:`: prose
  that merely mentions `CHECK:` is never touched.
- **G41b** runs the tool's own 17-control refusal suite. A tool that mutates
  documents needs proof it refuses out-of-scope lines, and the controls are
  **paired** (each refusal has an acceptance counterpart) so a version broken
  toward refusing everything cannot score a clean sheet.

**Two bugs this found, one serious.** The ledger re-pin template deleted the
closing parenthesis from every `CHECK` it rewrote, leaving lines that still read
correctly but were no longer runnable. A dry run over a healthy tree never reaches
a ledger line, so only an `--apply` against a stale fixture exposed it. A second
defect emitted `0x0x4c000e31`. **This is the same lesson the project keeps paying
for: a checker that cannot fail is worse than no checker, and a dry run over a
clean tree proves nothing about the write path.**

**Wave 39 also collapsed three per-path arms into one.** `wp_nr_copy_name` wrote
each byte into the caller's buffer as it validated, so a name legal for k bytes and
bad at k+1 returned with k validated bytes and **no terminator**: the pair then
sailed past the caller's `got[i][0] == 0` refusal test as a good name, emitting a
binding line for a name that does not exist. The first fix armed each of the three
refusal returns individually; that shape reopens the bug the moment a **fourth**
path is added and forgets it, and no test covers a path nobody exercised. It now
validates into a local and publishes on success, so `out` cannot be written until
the whole name has passed. The invariant is held by construction rather than by
remembering.

**A documentation seam was damaged, then repaired.** Repointing
`tools/validate_w18_boot.py` **replaced** the wave-36/37 comment block instead of
prepending to it, orphaning the bullet list beneath it. Restored, with the
reconstructed header explicitly marked as reconstructed and sourced to
`docs/CHANGELOG.md:1290` and `:1440` and FINDINGS-LEDGER `W36-01` / `W36-02`; no
claim is made that the connecting wording is original. `tools/check_artifact_pin.py`
reads only the `ARTIFACT` literal, so **G23 was green over this corruption and
would have stayed green**: the checker-that-cannot-fail shape once more. Per-file
`.bak-<timestamp>` snapshots are now taken before any in-place edit to an unversioned
file; this repository has no `.git`.

**One gate figure, disambiguated.** `docs/HANDOFF.md` and
`docs/PREBOOT-CHECKLIST.md` both read `**N passed, 0 failed**` for the gate total.
That is the *selftest* phrasing, so G18b read the gate count as a check count and
G37 read it as a gate count: one row, two meanings. Both now read
`**54 of 54 gates passed**`. The selftest figure is not lost: the Build row carries
it. Note the count rose because a tool gained refusal controls a gate now runs,
**not** because plugin coverage grew.

**Gates.** 538 check(s) in the host; static suite **54 of 54 gates passed**
(G41b added). Deployed; `WPatch.asi matches the build`.

**Still not claimed.** No GTAO and no SSS is in the game. `GBufferNormals` is
UNRESOLVED until a boot emits `namebind` lines naming it, and the call convention
of the new hook is **unverified**: the prologue pin proves the bytes, not the
argument passing. See `docs/PREBOOT-CHECKLIST.md`, "What the next boot is for".

## 2026-10-05: the role map can read engine NAMES, at a confidence it labels differently

`tools/gfx_role_map.py` said in its own docstring that *"there is no name->resource
resolver to call"*. That was true of the **renderer**: it never compares render
target names as strings, and after the `0x1b43fc0` hook it is no longer true of
**this tool**. The engine's own binding build takes `(name, resource)` pairs as
arguments, so a hook on it yields `name -> resource` from the engine's own call
rather than from a cross-reference. The docstring said so, and was wrong.

**A new tier, above HIGH, and it is above HIGH for a reason.** Every existing rule
is an inference from shape: a format, a resolution, a flag. A name is not a shape.
The engine passed that string and the hook logged the argument it received, so the
role is a **MEASUREMENT**. It gets its own `MEASURED` label rather than being
folded into `HIGH` so a reader skimming confidence levels can tell "the format says
so" from "the engine said so". No shape rule, no slot ordering and no document
cross-reference may promote a role on its own.

**Two things this tool had been getting wrong, both found by running it:**

- **`GBufferNormals` was a hardcoded `UNRESOLVED` string.** The moment the hook
  fired, the summary would have printed "unresolved" on the same run that had just
  measured the input by name: a summary asserting a fact the data directly above
  it contradicts. Every status in that block is now derived, and the default when
  the hook did not fire is the previous text, unchanged.
- **A `state=removed` line unbinds nothing.** It is logged with `res` = the nil
  sentinel, because the name is bound to *nothing* any more; the resource it held
  is in `prev`. Keying the unbind on `res` matches nothing, so a name the engine
  dropped would have stayed "live" for the rest of the session: the tool would
  keep asserting a binding the log itself said ended. Now keyed on `prev`.

**Reconciliation is reported, not swallowed.** The census counts *view creations*
and the hook counts *AO-pass binding builds*. Those are different sets, so the
counts are expected to differ, and the difference is printed in `roles.json`
either way. Silently taking the smaller would make a hook that fired once on the
first AO pass and was refused thereafter look identical to one that fired
throughout, which is exactly the difference between a working census and a broken
one. A refusal is reported as an **unknown binding, never an absent one**: the
hook could not read that name, which says nothing about whether the engine still
holds it.

**Verified both directions on fixtures built from lines the hook actually wrote:**
a log with a live `GBufferNormals` binding resolves it at `MEASURED` and names the
resource; the same log with a `removed` line drops it back to `UNRESOLVED`; and a
census-only log with no namebind line leaves every classification exactly as it was
and says the hook did not fire. The document cross-reference is **retained**, not
deleted: it is still the only source for a name the hook never saw.

**Gates.** Unchanged: 54 of 54 passed. This is a read-only analysis tool; it does
not touch the shipped image.

**Still not claimed.** `GBufferNormals` remains UNRESOLVED in the real role map.
The fixtures above are constructed, not captured from a boot. The hook's call
convention is unverified until the game runs.

## 2026-10-05: the namebind hook's calling convention is settled from the bytes

**The hazard.** The hook at rva `0x1b43fc0` is deployed and has never run in the
game. Its 15-byte prologue pin proves the shipped bytes match what was read and
refuses a drifted build: it says **nothing** about how seven arguments arrive. If
the declared signature were wrong, the first real AO pass would read `nameA` as
garbage and dereference it: a crash on the first boot that reaches AO, not on a
test machine. That is not a cosmetic risk, and no number of host selftests could
have retired it: they run with no GPU and no `d3d12.dll`.

**What settles it.** `analysis/re/NR-CALLSITES.md`, derived by
`analysis/scratch/nr_callsites.py`, disassembles all four call sites and measures
the frame:

- The four sites are rva `0x1adca2f`, `0x1adcb27`, `0x1adcbe4`, `0x1adcca5`, all
  inside `0x1adc75d..0x1adcd51`. They were located by a **whole-`.text` rel32 byte
  scan**, not a windowed decode: a windowed decoder can halt on one undecodable
  byte and report truncation as absence, which is how an earlier pass produced a
  wrong "22 loads" figure in `NAME-TO-RESOURCE.md` section 20.
- Arguments 1-4 arrive in `rcx`/`rdx`/`r8`/`r9` as declared. Arguments 5/6/7 are
  written by the caller at its `[rsp+0x20]`, `[rsp+0x28]`, `[rsp+0x30]`; the
  prologue's `push rdi; sub rsp, 0x20` shifts the frame by **-0x28**, so the callee
  reads them at `[rsp+0x50]`/`[0x58]`/`[0x60]` = `entry+0x28`/`+0x30`/`+0x38`:
  exactly the Win64 stack-argument slots. Measured total displacement **-0x28**;
  the three reads are at `0x1b440b8`, `0x1b440c4`, `0x1b44128`.
- `__stdcall` is **inert on x64**: decorated and undecorated compile
  byte-identically here. It is kept because it states intent and would not be
  inert on x86; it changes no codegen on the target this build ships.

**Verdict: the declared signature is correct as written.** The claim in
`src/patches/nameres.h` and `nameres.cpp` that arg5/6/7 sit at `[rsp+0x50]` and
friends moves from inference to measurement, and the crash-on-first-AO-pass
hazard is retired by the bytes rather than by argument.

**And the AO pass's input-name set is now known without a boot.** Resolving each
`lea ..., [rip+disp]` to a string in the game's own `.rdata` pool gives
`0x316f568 GBufferNormals`, `0x316f578 LinearDepthTextureArray`,
`0x316f590 OutAOBeforeBlurTexture`, `0x316f438 InColor`, `0x316f5b8
LinearDepthTexture`, `0x316f5e8 OutColor`. **`0x1adca2f` is the only site that
binds `GBufferNormals`**, and it co-binds `LinearDepthTextureArray`, which is
precisely the input set a GTAO compute pass needs. What no static reading can
produce is the resource POINTERS those sites evaluate to at runtime, so the
pending boot is now for that and nothing else.

## 2026-10-05: the compute shaders read the resources the engine actually binds

**The defect.** Both engine-level compute shaders were written against an input
contract this engine does not have. `shaders/gtao/gtao_cs.hlsl` bound ONE
`Texture2D<float4> t_input0` and took the view-space normal from `.xyz` and the
linear depth from `.w`, behind two macros. `shaders/sss/sss_cs.hlsl` asserted the
same thing in prose: *"The engine's depth and normal targets are INTERLEAVED and
are deinterleaved by an explicit `DepthDeinterleave` pass."*

**Why that was load-bearing and not a cosmetic stale comment.** Dispatching a
correctly-identified buffer into a shader with the wrong input contract still
produces garbage: here, a depth value read out of the normal's `w` channel. The
whole point of the census and the name hook was to identify resources *precisely*,
and that precision would have been thrown away at the last step.

**The measurement that refuted it.** `analysis/re/NR-CALLSITES.md` resolved all
four call sites of the engine's binding build to literal strings in the game's own
`.rdata`. The AO graph node `enRenderContextSub_PreDraw_AO`: call site
`0x1adca2f`: binds `GBufferNormals` (`0x316f568`) and `LinearDepthTextureArray`
(`0x316f578`) as **two separate resources**. There is no packed scene texel
anywhere in the binding set. The interleaving sentence was an unmeasured
assumption wearing a measurement's clothes, and it had been carrying half the
justification for leaving the dispatch unfired.

**What changed.**

- `gtao_cs.hlsl`: the packing macros are gone, replaced by an **input binding
  manifest**; `t_gbnormals` = `GBufferNormals` at `t0`, `t_gbdepth` =
  `LinearDepthTextureArray` at `t1`, declared `Texture2DArray`. The array
  dimension is `[INFERENCE]` from the word "Array" in the resource name, and the
  file says so rather than asserting a measured dimension.
- `sss_cs.hlsl`: four named registers replacing one `t_input0[4]` array.
  `InColor` (`0x316f438`) at `t0`, `LinearDepthTexture` (`0x316f5b8`, the
  **non-array** one, which is what the other three call sites bind) at `t1`, and
  the two scratch inputs at `t2`/`t3`. The array and non-array depth names are
  **not** collapsed.
- Root signature unchanged: both new SRVs sit inside the existing four-entry range
  the runtime already builds, so nothing about how the plugin binds had to move.
- DXIL regenerated and byte-verified against the blobs on disk. Both shaders were
  previously compiled with a **different DXC** (1.9 / 1.8.2505.32, from a scratch
  directory) than the one the generated headers claim; both are now pinned to
  `Windows Kits 10.0.26100.0` (dxcompiler 1.8 - 1.8.2502.11) and the version is
  recorded in each header.
- Three source comments that repeated the interleaving claim as the reason the
  dispatch stays unfired (`src/patches/gfx.h`, `src/patches/gfx.cpp`,
  `src/d3d12/d3d12.h`) now say it was measured and refuted. What actually keeps
  the dispatch unfired is narrower and is named: **the resource pointer each name
  resolves to at runtime**, which no static reading produces.

**New gate G42**, `shaders/check_input_bindings.py`, holds both shaders to the
measured table. It re-reads the name/RVA evidence from `NR-CALLSITES.md` at run
time rather than hardcoding it, so it fails if the shaders and the evidence drift
apart: including if a packed assumption is reintroduced.

**Gates.** 55 of 55 passed (G42 added). Deployed.

**Still not claimed.** No GTAO and no SSS is in the game. The dispatch remains
unfired; the runtime resolve-and-arm path is the next deliverable, and the boot
that resolves the resource pointers is still required.

## 2026-10-05: the dispatch can now arm itself, and a one-character polarity bug is why it never could

**What landed.** `wp_gfx_dispatch` has been complete, guarded and called by
nothing. It is still called by nothing in-game, but the path that decides whether
it *may* now exists and is exercised: a runtime resolver that joins the namebind
hook's `(name, resource)` pairs against the census's `(resource, slot, descriptor)`
rows, and arms the pass only when that join produces a resource the census also
describes at a real render-target slot. Four refusal verdicts, each announced once
with distinct text so a reader can tell them apart: `NO_NAMEBIND_DATA` (the hook
never fired), `NO_CENSUS_SLOT` (the name resolved, the census cannot place it),
`NAME_WITHOUT_CENSUS` (the census is demonstrably working, the name is not among
the live bindings), `FORMAT_MISMATCH` (both halves resolved, the measured
descriptors do not legalise the views the shader declares). Arming is one-way:
there is no disarm, the record is frozen at arm time, and a `removed` line makes
the lookup report the name absent rather than tearing down a running pass.

**The bug that made it look impossible.** Twelve of the forty-one new checks failed
on the first build, and every one of them was one character:

    if (wp_streq_ci(names[i].name, name) == 0) return names[i].res;

`wp_streq_ci` is **boolean** (non-zero on equal) which the tree's own pair of
checks states outright (`streq_ci_equal` expects truthy, `streq_ci_differs` expects
falsy). So `== 0` selected the first **non-matching** row: every lookup returned
`GBufferNormals`' resource whatever name it was asked for. The depth and AO rows
then carried the normals census row, `rows[1].array_size < 2` fired, and the
resolver correctly refused a pass whose inputs it had silently conflated. The
resolver was right to refuse and the fixture was right; only the comparison was
wrong.

It is worth stating why this survived so long. Every other use of
`wp_streq_ci` in the tree is correct: `!wp_streq_ci(..)` and `== 0` mean
NOT-equal, `!= 0` means equal, so the convention is genuinely mixed, and this was
the single inverted site. It was also the one site where the wrong answer still
*looked* like data: every row had plausible dimensions, samples and extents.

**Finding it took measurement, not reading.** The subagent that wrote the path
reported RED with the cause unisolated. Three theories were ruled out by reading
the code, all of which looked correct. What settled it was printing the verdict in
the check name (creation-only -> 3, well-formed -> 4), then printing the entries and
the resolved rows side by side, then the resolved resources: three *distinct*
names returning *one* pointer. Each step converted a guess into a fact.

**Also fixed:** a second, independent defect in the same decision. A row that
exists but carries only the creation-time sentinel was reported as
`NAME_WITHOUT_CENSUS` because *other* rows held real slots, which would have sent
a reader to look at the namebind table when the census was the half that could not
describe the resource. The two failures are now separated by whether the **name**
resolved.

**Gates.** 579 host check(s) (was 538). Static suite **55 of 55 passed**. Deployed;
`WPatch.asi matches the build (c8d387f3b5c4f43c)`.

**Still not claimed.** The pass has not run in the game, and has therefore not been
seen producing an image. `GBufferNormals` remains UNRESOLVED in the role map until
a boot emits a `namebind` line naming it, which is also what supplies the resource
pointer the resolver requires.

## 2026-10-05: re-confirming (wastefully) that the G-buffer format has no offline route

**This entry corrects a mistake, and the correction matters more than the scan.**

Every remaining item needs one boot, so the obvious objection is: why not read the
format out of the engine's own compiled AO shader, since a DXIL SRV binding declares
its input format in the signature? I answered that with a fresh 376-second scan of
all 14 `bakedfile*.cak` files (65.7 GB) for `DXBC`.

**That experiment was already closed in this tree and the answer was already
recorded.** `analysis/re/research-gtao/04-shader-bytecode-injection.md:786` states
zero `DXBC` and zero `DXIL` byte matches across the whole exe *and across every
scanned `.cak` region*, and line 788 resolves the formats question outright:
*"Not derivable from strings... **CLOSED as a static-analysis dead end**;
`CreateGraphicsPipelineState` / `OMSetRenderTargets` is the sole format oracle.
Resolved."* Line 718 adds the sharper form: the shader bodies are Oodle-compressed
`.pso` blobs with **no offline route**.

So the scan re-measured a settled result. Recording it as a fresh discovery was
wrong twice over: it burned six minutes re-deriving a known answer, and; worse;
the version I wrote down was **weaker than what the tree already held**. It said the
archives are compressed and the tree has no extractor, which leaves a reader free to
conclude that building an extractor is the missing step. It is not. The payload is
**`.pso` pipeline-state blobs, not DXIL containers at all** (exe `0x3172520`, the
`shaders/%08x.pso` path template, is the only `.pso` string; there is no runtime HLSL
compilation). Extracting one would not hand you a container to parse.

**What actually unblocks this** is unchanged and was always the boot: the census
already calls `GetDesc` on every resource at creation, so one launch measures both
DXGI formats and the projection scale from the real descriptors. That is gate G6d's
territory, not a new problem.

**Rule this re-raises for the next session:** before spending a long scan on a
question, `grep analysis/re/` for it. This repo already holds a research report per
strand, and several questions that look open are recorded as closed dead ends.

## 2026-10-05: the AO pass is now polled from the engine's own bind hook, and the dispatch is deliberately NOT wired

**What landed.** `wp_gfx_ao_poll` is called from the last statement of
`gfx_hook_omsetrt`, inside the existing barrier, paced on the hook's own bind
counter (`WP_GFX_AO_ARM_POLL_EVERY` = 64 binds, ~2-3 frames at the couple-of-dozen
binds the hook's comment measures). That is safe in a way the dispatch is not: the
arm path reads only this module's own two tables under its own two locks and calls
**no D3D12 method at all**, so it cannot disturb the engine's recording. Unarmed it
costs a modulo and nothing more; armed it costs one acquire load. The census
summary now carries the resolve attempts, the last verdict, the latch, and the
dispatch counters on one line, because "AO pass ARMED" printed once alongside zero
dispatches is exactly the sentence a reader will misread as "the pass is live".

Also fixed: `WpGfxAoState` was not carrying the four **dispatch** counters through
`state_save`/`state_restore`. The suite runs in-process inside `WWE2K23_x64.exe`,
so any test that drove the dispatch would have shipped a boot reporting dispatch
attempts this module never made: in the one number a reader most needs to trust.

**What was refused, and why that was the right call.** `wp_gfx_dispatch` still has
no production caller. Three candidate anchors were examined and all three fail:

| anchor | why it is a device removal, not a wrong image |
|---|---|
| `gfx_hook_omsetrt` (render thread, list open) | the dispatch sets descriptor heaps, root signature and PSO on the engine's **own** list; the engine's imminent draw then executes under ours |
| `gfx_hook_execlists` | those lists are closed and being submitted: recording into a closed list is a usage error |
| `ID3D12GraphicsCommandList::Close` (slot 9) | the only point that is open and undisturbed, but injecting needs transition barriers whose *before* state must match what the engine tracked, and **nothing in this tree measures `D3D12_RESOURCE_STATE`** |

Save-and-restore does not rescue the first: `ID3D12GraphicsCommandList` has **zero**
state getters (this tree's own research, `analysis/re/research-gtao/03-dx12-interposition.md` section 4.3),
and the SDK states descriptor table state is undefined once `SetDescriptorHeaps` has
run on a list. The route that is legal: own allocator, own root signature, own
heaps, submitted as a second `ExecuteCommandLists`, which is what Streamline and
FSR3 FrameGen ship: is blocked *only* by that unmeasured resource state. That
measurement is the missing prerequisite, not an anchor.

**The more important reason.** Even with a perfect anchor the pass would not improve
the image today. `shaders/gtao/gtao_cs.hlsl:476` stores `AO = 1.0` for every pixel
whenever `WP_FLAG_INPUTS_VERIFIED` is clear, and no reachable `WpGfxParams` sets it,
because there is no measured source for either DXGI format nor for the projection
scale (`GTAO_FOCAL_PX = 1080.0f` is the shader's own admitted assumption). That is
not "no effect": `OutAOBeforeBlurTexture` is the input the engine's **own** blur,
bilateral-upsample and reinterleave steps consume, so firing it would replace the
engine's HBAO with "no occlusion". Clearing that flag honestly is the deliverable
that has to land before the anchor question is worth answering.

**Gates.** 601 host check(s) (was 579). Static suite **55 of 55 passed**. Deployed;
validator repointed and archived as `WPatch.asi.0x1737f0e0`.

## 2026-10-05: the route changed: substitute the engine's OWN AO shader instead of injecting into its command list

**Why this wave exists.** The previous approach: inject a compute pass into the
engine's command list: is a dead end, and the reason is not fixable:
`ID3D12GraphicsCommandList` has **zero** state getters, so the pass either
clobbers the engine's root signature, descriptor heaps and PSO on the engine's own
list, or is dispatched into closed lists. Every one of the three candidate anchors
was examined and all three fail. This wave takes the LumaFramework-model route
instead: **intercept the engine's own pipeline creation and swap the DXIL blob**,
so the ENGINE dispatches our pass, in its own frame position, with its own
resource states. `analysis/re/research-gtao/04-shader-bytecode-injection.md` section 2.2
names this as the one route with real prior art, and line 738 names our exact
method: *"pre-compile your replacement DXIL offline, ship the container, swap the
blob at PSO-creation time."*

**What landed.** Capture only; nothing is substituted yet.

- `src/dxil/dxil_container.{h,cpp}` + `dxil_selftest.cpp`: a DXIL/DXBC container
  parser, **40 checks, all passing in the real build**. It recovers `GTAOMain` and
  `SSSMain` at shader kind 5 from our OWN blobs, whose answers were known before
  the parser ran, so it is proven without a boot.
- `CreateRootSignature` (device slot **16**) and `CreateComputePipelineState`
  (slot 11) are now hooked capture-then-forward through the existing
  `gfx_patch_slot()`, installed from `gfx_patch_device()`, which runs inside
  `D3D12CreateDevice`, the earliest moment a device exists. That placement is what
  makes the substitution viable at all: research line 729 warns a D3D12 PSO may
  already exist before your hook installs, and binding during device creation is
  the only mitigation.

**Three defects the build found, each of which had looked correct when read:**

1. `reached = 1u` was set only on the success branch. It means *the barrier did
   not fire*, not *the capture succeeded*, so every ordinary refusal (no blob,
   short blob, bad magic) exited with it clear and was then overwritten by the
   fault test. The refusal logic was right and discarded, which is why those
   seven checks reported memory faults that never happened. Renamed to
   `barrier_ran`, because a flag whose name means the opposite of its value will
   be set on the wrong branch by the next reader.
2. `wp_streq_ci(a, b) != 0` asserting that two refusal names **differ**: the
   function returns non-zero when **equal**, so it asserted the opposite of its
   own name, and the comment above it documented the inversion as fact. Same
   polarity class as the `gfx_ao_find_name` bug fixed earlier today, reintroduced.
3. A test restored `g_real_create_rootsig` to a value captured before the stub was
   installed. In testhost that value is NULL, no device, so the real slot was
   never overwritten, so every case after it ran with the hook uninstalled and
   reported `NO_ORIGINAL` instead of the reason it was driving.

**Two facts that constrain what comes next, both measured rather than assumed:**

- `CreateRootSignature` takes an **already-serialized blob**, not a
  `D3D12_ROOT_SIGNATURE_DESC` (SDK `um/d3d12.h:9047`). The per-parameter layout is
  therefore **not observable at that boundary**, and the capture says so with
  `WP_RSP_F_LAYOUT_UNAVAILABLE` rather than fabricating zeros.
- Consequently the substitution must refuse until that layout is measurable. That
  is a real constraint on the deliverable, not a missing check.

**Gates.** 809 host check(s) (was 601). Static suite **55 of 55 passed**. Deployed
and archived as `WPatch.asi.0xea2281a8`.

**Not claimed.** Nothing is substituted yet, and `wp_pso_substitute_count()` is
structurally zero with a selftest asserting it. No image has changed.

## 2026-10-05: the capture worked and was unreadable, which is the same as not capturing

**1133 selftests** (was 1097), build `0x2bec4a94`, 369152 bytes, deployed. Suite result at the
end of this entry.

### A boot would have measured the engine's signature and thrown it away

The root-signature capture has worked since the reader landed: it recovers the engine's real
per-parameter registers, spaces, counts and visibilities from the serialized blob the engine
passes. That number is the entire gate on authoring `gtao_cs.hlsl`: the whole reason the
shader is not written yet is that its layout would be a guess.

And then the census summary printed **counts**. Seven parameters, one captured, zero refusals, and
nothing about *which* registers. So the plan for Boot 1 was to launch the game, capture the
signature, and author the shader against it, and the launch would have produced a log that
answered none of those questions. The capture was correct and unreachable: `wp_rootsig_find` needs
an `ID3D12RootSignature` key this module only ever learns by hooking a call, so a record whose
creating call was long gone had no way out of the slot array.

Three changes, in the order they had to happen:

1. **`wp_rootsig_at(index, out)`**: enumeration instead of lookup. Bounded by the slot count,
   takes the census lock, returns `WP_FALSE` past the end.
2. **A census block per captured signature**: every parameter, with its register, space, count,
   visibility and flags, plus the type spelled out rather than numbered. A multi-range descriptor
   table says **FIRST range** on the line, because that is exactly the case the earlier
   `base_register` bug was about and a reader who does not know is about to compile against a
   truncated table.
3. **`wp_rootparam_type_name`**: the five `D3D12_ROOT_PARAMETER_TYPE` values by name, because the
   person reading this log is the person about to write the shader.

Every record, not the first or a sample. The interesting signature is whichever one the AO pass
binds to, and nothing in this module knows which that is until the pass is named, so a cap or a
first-N would systematically omit the one record the reader came for. A census that stops early
still prints one correct record, which is why that failure reads as success.

### A hole is not the end of the table, and the test that said otherwise

`wp_rootsig_at` skips an empty slot rather than stopping. The array is open-addressed and
`find()` early-outs on the first empty slot, but that early-out is only valid along one probe
sequence from a key that *is* present. Walking by index sees the holes a collision probe leaves,
and treating one as the end truncates the listing.

The teeth test for this **was itself the bug**: it swept slots and `break`ed on the first
refusal, which is a hole; it stopped exactly where a truncating walk stops, and failed against
a correct implementation. That is worth recording as a category, not an anecdote: a test that
cannot distinguish "empty" from "end" cannot prove either. Fixed to sweep a fixed span, count
only successes, and let the count carry the verdict.

Proven to have teeth by mutation: making an empty slot report success with an untouched output
struct turns three checks red, naming `rootsig_at_reports_nothing_on_an_empty_table` among them.
The bound is a loop limit, not a copy of `WP_ROOTSIG_SLOTS`, which is private to `d3d12.cpp`,
and copying it would have made the test a second source of the table's size.

### The re-pointer only moved half of A1, on every build bump since it was written

`.unlazy/v0.1/GATES-wave24.md` A1 checks the deployed artifact carries the current build id **and
size**, in one CHECK line, as `len(d)==365056 and ...==0x2bec4a94`. The size sat at 365056 while the
id beside it moved on every re-point, and G22b correctly reported A1 as no longer reproducing.

The cause was the re-pointer's own rule, not the ledger. Its size pattern was
`len\(d\)==(\d+)\)`: it **required a closing parenthesis**, so it matched only a size that was the
last thing in its expression. A1's size is followed by ` and`. The rule had been narrowed to
deliberately: an earlier version consumed the `)` and wrote back `len(d)==%s`, dropping the
parenthesis and making every re-pinned CHECK unrunnable. That was a real defect, and the fix for it
introduced a worse one.

Requiring the paren defends against a hazard that does not need defending: the pattern rewrites the
digits only, so there is no parenthesis to lose. The pattern is now `len\(d\)==(\d+)` with template
`len(d)==%s`, which touches nothing after the number.

**Covered by two new controls.** One asserts a size followed by ` and` moves and that the trailing
`struct.unpack_from(...)` survives; the other asserts the build id on the *same line* moves too. The
second is the one that matters: "half a CHECK line correct" is exactly what three build bumps
produced, and it is indistinguishable from a maintained gate unless something checks both halves.

Written up here rather than as a one-line fix because the failure was not the stale number. It was
that a re-pointer could report success while leaving a ledger it had just re-pointed failing, and
the ledger's own gate caught it, which is the system working, but only after a person read the
failure instead of the tool's cheerful output.

### Boot 1 is the user's, not the agent's

`.unlazy/v0.1/GATES-wave22.md`, `GATES-wave23.md` and `GATES-wave24.md` each state it: **"The user
owns the game and launches it. No agent may launch the game."** `tools/validate_boot.cmd` is built
around the same division: a double-clickable wrapper for the *user* to run after their own launch.

So Boot 1 is not agent work, however much time is left in the turn. What the boot needs to produce
is now in place; see PREBOOT-CHECKLIST below.

### A cap of 16 was a guess, and it would have cost a boot

`WP_ROOTSIG_SLOTS` and `WP_PSO_SLOTS` were both 16. Both tables are open-addressed and **drop a record
when full**: the 2026-10-01 lesson, counted and reported, never silently the same as a capture. So a
cap does not limit how many rows get printed; it decides *which* signatures survive, and the
survivors are the **earliest**, because insertion order is creation order.

That is exactly backwards for this deliverable. WWE2K23 creates its startup pipelines long before
the GTAO and SSS compute passes exist, so a boot that filled all 16 slots would print sixteen
perfectly-formed layout blocks, look healthy, and contain **none** of the signatures Phase 6 is
waiting on. A reader counting blocks would call that a successful capture. It is the same defect as
the census printing counts with no data behind them, one level up, and invisible from inside the log,
which is why it is fixed rather than documented.

Both are now **128**, which costs ~62KB of static storage against ~8KB before. A slot is one pointer
plus one `WpRootSigInfo`, about 488 bytes.

**Power-of-two is now a build failure.** The probe is `(key >> 4) & (SLOTS - 1)`, which is only a
correct index when `SLOTS` is a power of two; at 100 slots insert and lookup would each be
self-consistent and disagree with each other, and the census would just print fewer records than it
captured, which reads exactly like a cap. Verified: setting it to 100 fails the build and prints
the offending value.

### G16 linted one ledger out of seven, and expanding it found the linter was wrong

`G16` called `check_ledger.py` with no `--ledger`, so the structural lint ran against
`.unlazy/v0.1/GATES.md`: the one that passes. Six other ledgers had never been structurally
checked by anything. It now walks `.unlazy/*/GATES*.md` and fails if the glob matches nothing,
because an empty loop exits 0 and prints nothing, which is the shape of "the lint ran and found
nothing". Walking rather than a named list for the reason `repoint_doc_facts` was fixed earlier
today: a named list goes stale when a ledger is added and the new one is silently skipped.

The expansion immediately reported **371 defects** across three ledgers: 216 in `GATES-w27.md`, 149 in
`GATES-wave24.md`, 6 in `GATES-wave22.md`.

**All 371 were false, and the bug was in the linter.** The rule flags an indented, non-blank,
non-attribute line after a `CHECK`/`EXPECT` as a silently dropped continuation. But the ledgers put
`#` build-bump notes and `<!-- ... -->` re-pin blocks *between* `EXPECT` and `CWD`, and
`verify_ledger_checks.parse()` attaches an attribute only where `ATTR_RE` matches: comments are
ignored by design and always were. The lint was reporting a defect that existed only in itself.

Two things make this worth the paragraph rather than a one-line fix. First, the obvious response:
rewriting 365 lines of two *live* ledgers to satisfy it: would have been exactly how this repo lost
`GATES.md` once. The evidence that the ledgers were right was already in the suite: `G22b`/`G22c` run
those ledgers and report every CHECK printing its EXPECT, which is only possible if the CHECK text is
being executed whole. Second, **371 false positives are how a gate stops being read.** The day the
lint found a real defect would be the day nobody believed it.

The rule keeps its teeth (a genuinely wrapped CHECK really is truncated to its first line) and both
halves are now covered: a comment block after an attribute must lint clean, and a wrapped CHECK
*beside* a comment must still be rejected. The second control is the one that stops this fix being
undone by someone who reads "comments are excluded" as "be lenient".

### The join: which signature belongs to the AO pass

Boot 1 with the previous build would have produced **128 anonymous layout blocks and no way to
choose between them.** The census printed every captured root signature's parameters and stopped
there; nothing said which pipeline bound which signature. The user boots, hands over the log, and
the next step (authoring a replacement shader against a real layout) still cannot start, so it
costs a second boot for a question the first one already had the data for.

All three fields were already in the record: `WpPsoInfo::root_signature` is `desc->pRootSignature`
verbatim, `entry_point` is the substitution identity, and the layout block now prints the same
pointer. The two lists meet on a value this module printed itself, no inference, and no deciding
which signature "looks like" an AO one.

**And the first version of it told the reader to do something impossible.** The PSO row said *"match
this `root signature` pointer against the `slot` header of a rootsig layout block below"*, and
that header printed only a slot number and a flag word. The join had no shared value. A join that
cannot be performed is worse than no join, because it costs the reader the whole log.

The header now prints `root signature %p`, read straight out of `g_rootsigs[i].rs` rather than
through `wp_rootsig_at`: `WpRootSigInfo` is the *layout* and carries no key, because a layout is
not a signature, and a reader who could not tell them apart would be the first to use one as the
other.

### A test that passed by measuring nothing

The first `wp_pso_at` test seeded the table with a NULL desc, which the capture **refuses by name**.
Nothing was recorded, so `at_ok == 0` and `wp_pso_count() == 0` and two assertions compared 0 against
0 and passed. The suite's count went up; the behaviour went untested.

It now seeds through the production path: the real hook, a real desc, the real in-tree GTAO
container, and asserts the seed took (`wp_pso_count() == 3`) **before** anything else, so a future
refusal reds the test instead of emptying it silently. Proven: reinstating the null-desc seed turns
four checks red.

Worth naming as a category. "Non-zero on both sides" is not the same as "non-vacuous", and a test
whose arithmetic balances at zero looks exactly like a passing test.

### A guard I published before making it work

The zero-ledger guard in `G16` said `FAILED=$((FAILED + 1))`. The suite's counters are `pass` / `fail`
/ `failed_names`. `FAILED` was assigned there and read nowhere, so the guard printed its warning and
the suite reported **green while auditing zero ledgers**: the exact false pass the guard existed to
prevent, reached by writing the guard. It now increments `fail`, and is proven: a glob matching
nothing yields `FAILED: G16 ledger glob matched no ledger` and `GATES-FAILED`.

It was caught because the comment above it *claimed* a property the script did not have: the same
defect as documenting a number the code does not enforce, and the same lesson as the 371 false
positives above: **a comment that asserts a behaviour is a claim, and a claim nobody runs is a
comment.**

### A fourth spelling of one fact, costing a hand-edit on every build

`docs/BUILD-RUN.md:93` records `selftest accounting: summary == logged PASS lines (1097)` and has
stalled a build bump four times (809 -> 882 -> 1097 -> 1133 -> 1111). Each looked like a decision and
was an unhandled phrasing.

The fix took three tries and the failure is the point. `FIELD_RULES` already matched the failure text
(`accounting closes on 1097`); the gap was `LINE_RULES`, which must find the token **on the document
line**. A rule added to the wrong table matched nothing and looked applied. Then a single alternation
put the second spelling's token in group 2 while `anchor_spans` reads `group(1)` and `m.start(1)`,
so `m.start(1)` was `-1` and the rule silently found nothing *again*. Only a list of patterns per kind
makes every spelling put its token in group 1.

`LINE_RULES` is now a list per kind. Two controls, and the second is the one that matters: the
acceptance control had the stale token equal to `facts["selftests"]`, so the rule repinned 538 -> 538
and the control asserted a rewrite that never happened; a passing control that proved nothing, which
is the same defect as the 0 == 0 test above, one layer up.

### The static path is closed, and that was worth 81 GB of not reading

The boot is the user's, so this wave went looking for a way to measure the engine's root signature
**without** one. `CreateRootSignature` takes a blob, so the blob exists before the call, either the
engine builds a `D3D12_ROOT_SIGNATURE_DESC` at run time and serializes it then, or it loaded a
serialized blob out of its asset package. That is a question with an answer.

**The engine serializes at run time.** The import table settles it:

```
d3d12.dll -> 2 functions
    ord:101                              (D3D12CreateDevice)
    D3D12SerializeVersionedRootSignature
```

`ord:101` is `D3D12CreateDevice`, resolved from the shipped DLL with Microsoft's own toolchain rather
than asserted:

```
llvm-readobj --coff-exports C:/Windows/System32/d3d12.dll

Export {
  Ordinal: 99
  Name:
  RVA: 0xE840
}
Export {
  Ordinal: 100
  Name: SetAppCompatStringPointer
  RVA: 0xF050
}
Export {
  Ordinal: 101
  Name: D3D12CreateDevice
  RVA: 0x6B50
}
```

Quoted **verbatim**, three fields per record inside `Export { }`, because this entry's whole subject
is a record that had to be made to agree with its evidence. A collapsed one-line
`Ordinal: 101  Name: D3D12CreateDevice  RVA: 0x6B50` is the same fact and would have failed a
run-and-diff, which is the failure mode being documented.

Note the line `  Name: ` under ordinal 99: **empty, with a trailing space.** That blank is the whole
observation; 19 functions but 18 names, and ordinal 99 is what the missing name looks like. It is
easy to mistake for a truncation artifact and strip it, which would leave the count with nothing
pointing at it.

This took three passes to get right, and the failures are the point. The annotation was written
first, unverified: a guess dressed as a citation. Replacing it, a hand-rolled export-directory parse
used the wrong array offsets (`+20`/`+24` where `AddressOfNames` is `+32` and
`AddressOfNameOrdinals` is `+36`) and returned ordinals in the six figures alongside names that
were plainly code bytes; the next
revision then claimed, from that output, that the DLL had **no** export named `D3D12CreateDevice`.
That was false, and it was retracted rather than repaired.

So: **a hand-rolled binary parse is the wrong instrument for a question a vendor tool answers in one
command.** The parse was not merely clumsy; it produced confident, impossible numbers, and two
separate paragraphs were written on top of it before anything checked it against a tool that ships
with the SDK. Reading the export table is what `llvm-readobj` is for.

The unnamed export in that DLL is ordinal **99** (19 functions, 18 names), not 101, which is why the
count alone could never have identified it.

The finding is unaffected either way: the engine calls `D3D12SerializeVersionedRootSignature` **by
name**, so it serializes root signatures itself at run time.

It imports the serializer **by name**, and that is the whole finding, because the name is
exactly what a static extraction would need and cannot get. So the root signatures are built from descriptors the engine
constructs in memory, and there is nothing stored to extract. The static route is dead, and finding
that out is worth more than the 81 GB it saved reading.

A second fact falls out of the same line: it is the **Versioned** export, so the engine is building
**1.1** root signatures. Both versions were already covered by the reader and the oracle.

**What was checked before that answer was trusted.** A negative is only as strong as the thing that
produced it, so:

* The scan was run against the oracle's own fixture: a real serialized root signature produced by
  Microsoft's own `D3D12SerializeRootSignature`. **The first version of the scanner found zero
  containers in it.** The bug: it assumed the container's part table was inline `{fourcc,size}`
  entries at `0x20`, which is the legacy layout. The real header is
  `magic(4) checksum(16) version(4) size(4) partCount(4)` followed by `partCount` **u32 offsets**,
  and each part is `fourcc(4) size(4) payload` at its offset. Had the exe not been checked against a
  known-good input first, that bug would have been reported as "the engine ships no root
  signatures": a finding, in a changelog, invented by a scanner.
* The executable was then read end to end (60,611,944 bytes) and contains **zero** `DXBC`, **zero**
  `RTS0`, **zero** `SHDR`. So the negative is a property of the exe, not of the filter.
* The `.cak` files begin `FDIR`: a Frostbite container with an encrypted TOC, not raw content. The
  existing FDIR v8.7 parser in `tools/`/`tmp` derives a key that **does not validate** on this
  install (fileCount reads 3667514309; all five section CRCs mismatch), so a raw scan could not see
  inside them regardless. Searched the plausible filename variants against the section CRC the file
  stores about itself; none validated. **FDIR decryption is an open lead, not a solved step.**

### The scanner locates; the reader measures

`tools/scan_rootsig_blobs.py` finds candidate containers and then hands each blob to
`wp_rootsig_layout_parse` through `rootsig_driver.exe`: the reader gate G44 validated
byte-for-byte against Microsoft's serializer. It deliberately does **not** parse root signatures
itself: two parsers agreeing proves nothing, since they can share a blind spot, and this scanner had
just demonstrated exactly that by being wrong in a way only a known-good input exposed.

### Suite

### Suite

### Suite

### Suite

## 2026-10-05: the substitution machinery ships INERT, and two gates that enforced nothing now do

**60 passed, 0 failed** (was 57). Build 365056 bytes, `0xa488f9ae`, **1097 selftests** (was 882),
26 INI keys, deployed and archived. The ASI imports **KERNEL32.dll only**, no D3D12, no
`d3d12.lib`, so the plugin's import contract holds.

### The deliverable, and why it is inert on purpose

`src/d3d12/pso_substitute.{h,cpp}` holds the whole decision. The engine's AO compute shader DXIL
is swapped at the moment the engine creates the pipeline: the LumaFramework/ShenLong route,
not a 2D approximation painted over the frame. It **ships refusing**, and the shipped INI key is
`D3D12PsoSubstitute=0`, so the very first compare is `not-opted-in` and no boot changes. That is
the correct state today: a shader cannot be compiled against a root signature this engine has
never been observed producing, and pretending otherwise is how a pass reads garbage.

**15 distinct refusals**, each with its own name, its own log line and its own census row. The
ones that matter most:

* `no-rootsig-record` / `layout-unavailable` / `layout-summary-only`: nothing to bind against.
  The last refuses rather than comparing, because a multi-range table's register is its **first**
  range only, so comparing on it would be comparing a partial answer.
* `entry-point-mismatch`: **exact equality, never containment.** A substring test would match
  `Main` against `NotMain`.
* `layout-mismatch`: field-for-field, printing BOTH sides at the first differing parameter.
* `substitute-rejected`, if our blob would fail `CreateComputePipelineState`, the engine's own is
  forwarded instead. **The engine must get a working pipeline even when we are broken.**
* `engine-not-compute` says the slot number is wrong, not that we declined: a refusal that
  misreports its own cause sends the next person looking in the wrong place.

### A live wrong-frame bug, caught by inverting a test

`WpRootSigLayoutParam::base_register` is **0 for every descriptor table by construction**: a
table is identified by position, and RTS0 v1 stores a pointer to its range array. The capture's
projection copied that field straight up, so the record said `register 0, space 0` for **every**
table. That is exactly the trap G44b case C3 was built from, reached independently in the
production path. The field's own comment already promised first-range semantics and the code did
not keep the promise. Fixed, with a mutation test that moves the range register 7->23 and
requires the record to follow it.

### A snapshot and a pin were sharing one filename, and that was the real defect

`analysis/ini-snapshots/2026-09-27-user-hand-edit.pre-wave22-deploy.ini` is the user's own
hand-edited INI as it stood on **2026-09-27**. Wave 40 added a key that did not exist then, and
`check_ini_prose.py --repin` (the tool's own sanctioned mechanism) **overwrote it**, so a file
named for 2026-09-27 came to assert the user had a setting they could not have had. Nothing
failed. That is the failure class this gate exists to catch, committed by the gate.

Two jobs were sharing a filename: **pin** (what the user last wrote, moves deliberately) and
**archive** (history, never moves). The historical file is restored byte-for-byte and the PIN
moved to `2026-10-05-user-hand-edit.post-w40-pso-substitute.ini`.

### And the teeth test was testing the wrong subject

With the pin moved, `negtest_ini_prose.py` still hardcoded the old filename, so its CONTROL case
: an untouched file must still pass: failed with `KEY-EXTRA` on the new key. All 19 mutation
cases still passed: the shape of a test that proves its checker has teeth while disagreeing with
the checker about what the subject is. The pin is now **derived from `check_ini_prose.py`** at
run time, and the test **refuses** if it cannot be, rather than guessing a path. Two copies of
one fact is the duplicate-source defect, and here it produced a red gate naming the wrong thing.

### A tool gap that would have re-broken on every future build

`repoint_doc_facts.py` re-points ledger CHECK pins from a NAMED list (named rather than walked
on purpose: walking reaches ledgers no gate audits). That list had gone stale twice today: first
`GATES-wave24.md` kept a superseded size while its build id moved, then the two engine-level
ledgers existed and were audited while the tool could not pin either. So **every build bump
re-broke a CHECK** and somebody rediscovered it by hand.

The list now carries both engine-level ledgers, and `--selftest` **cross-checks it against the
real registrations**: every ledger `run_gates.sh` hands to `verify_ledger_checks.py` must appear.
Proven to have teeth: removing one entry makes it FAIL naming the file, rc=1. Forgetting to name
a ledger is not a decision anyone makes on purpose, so it is now a gate.

### Two ledgers for one deliverable, reconciled

`.unlazy/v0.2/GATES-engine-level.md` encodes `docs/ENGINE-LEVEL-DECISION.md` section 7: the
**user's own acceptance criteria**, including two MANUAL gates (G25/G26) that are the user's eyes
and that no tool here can satisfy, and was **never wired**, so every criterion in it enforced
nothing. Registered as **G22d**. It is not merged into the substitution ledger: v0.2 is broader and
states the user's criteria, v0.3 covers the mechanism. Merging would mean rewriting their stated
criteria into a file that already exists. The relationship is written into both.

## 2026-10-05: a claim about the API was wrong twice, and re-deriving it changed the reader

The previous entry recorded that a 1.1 root signature "could not be measured here" because
`D3D12SerializeRootSignature` returned `E_INVALIDARG`, and that `SHDR` is the 1.1 part tag.
Both were written down on one attempt. **Both were wrong**, and re-deriving them changed
what the reader has to accept.

### 1. The 4th parameter was throwing away the answer

The signature is `D3D12SerializeRootSignature(desc, version, ID3DBlob** ppBlob, ID3DBlob**
ppErrorBlob)`. The 4th is the **compiler's error text**. The first probe passed `NULL` there,
discarding the one piece of evidence that would have answered the question. Requesting it:

```
D3DSerializeRootSignature: unsupported root signature version (2)
```

So the refusal is a stated limitation **of that export**, not of root signatures and not a
probe artifact: the sibling `D3D12SerializeVersionedRootSignature` produces 1.1 without
complaint. Declining to claim it either way until it was settled was the right call; the
claim is now earned.

### 2. "1.1 uses SHDR" is true of the DXC compiler, not of d3d12.dll

Blobs dumped and read back:

| export | version | size | part[0] fourcc |
|---|---|---|---|
| `D3D12SerializeRootSignature` | 1.0 | 108 | **RTS0** |
| `D3D12SerializeVersionedRootSignature` | 1.0 | 108 | **RTS0** |
| `D3D12SerializeVersionedRootSignature` | **1.1** | **112** | **RTS0** |

Container version is major 1 / minor 0 at 0x14/0x16 in all three. The four extra bytes are the
per-range `Flags` word `D3D12_DESCRIPTOR_RANGE1` adds: the entire reason 1.1 exists.

**So a reader accepting only `SHDR` is wrong about everything this runtime produces,
including 1.1 blobs**, and the earlier "1.0 is RTS0, 1.1 is SHDR" framing would have shipped
exactly that bug. Both statements are true of *different producers*, which is what made the
error so easy to make.

### What changed as a result

* `tools/rootsig_oracle.cpp` now emits **both versions from the same description**, so any
  difference the reader reports between them is the reader's, not the fixture's, and it
  **asserts** each blob's fourcc rather than assuming one. Assuming one is how the previous
  version of that file went wrong, so the assumption is now the thing under test.
* The fixture grew to **all five `D3D12_ROOT_PARAMETER_TYPE` members** (DESCRIPTOR_TABLE,
  32BIT_CONSTANTS, CBV, SRV, UAV). It previously covered three. A reader that collapses the
  typed descriptors into one case looks right against a table-only fixture and is wrong about
  the kinds a compute signature actually uses.
* G44 compares **both** fixtures and passes; G44b's five teeth cases still pass. The 1.1 blob
  is +24 bytes over 1.0 (three ranges x 8 bytes for the new flags word) and the oracle
  **refuses to emit** a 1.1 fixture that is not larger, because a fixture where 1.1 changes
  nothing is not testing 1.1.

### Two ledgers for one deliverable, reconciled in writing

`.unlazy/v0.2/GATES-engine-level.md` was written, encodes `docs/ENGINE-LEVEL-DECISION.md`
section 7: the **user's own acceptance criteria**, including two MANUAL gates (G25/G26)
that are the user's eyes and that no tool here can satisfy, and was **never wired into
`run_gates.sh`**. Every criterion in it was enforced by nothing. It is now registered as
**G22d**, under the name it asked for.

It is NOT merged into the substitution ledger. v0.2 is broader and encodes the user's stated
criteria; v0.3 covers the blob-swap mechanism alone. Folding one into the other would mean
rewriting the user's acceptance criteria into a file that already exists, which is how a
requirement quietly changes. Both are registered, and both relationship notes are written into
the ledgers themselves so the next reader is not left guessing why two exist.

The id `G22d` was checked for collisions first: it is already claimed twice inside v0.2, so an
earlier comment of mine citing "G22d below" for a differently-named gate was a cross-reference
resolving to nothing. Corrected.

### One line of documentation, paid for by two bugs

`wp_streq_ci` stated no convention anywhere, and it returns **non-zero when equal**: the
opposite of `strcmp`. That polarity was inverted twice today in two different files, both times
in code commented as correct, and both were caught only by something else exercising them. Its
contract now sits directly above the definition: `== 0` means not equal, `!= 0` means equal,
and the selftests pinning all three spellings are named in the comment.

## 2026-10-05: the engine's root-signature layout is MEASURED and the blocker is gone

`wp_rootsig_layout_parse` now recovers the engine's root-signature layout from the blob
`CreateRootSignature` was handed. This was the gate on the whole substitution deliverable: our
shader has to be compiled against the **engine's** signature rather than one we chose, and a
wrong register range does not fail loudly; the engine binds a descriptor table onto the wrong
registers and the pass reads garbage.

**G44** runs the reader against ground truth produced by Microsoft's own
`D3D12SerializeRootSignature`; **G44b** proves G44 can go red. Suite: **59 passed, 0 failed**
(was 57). Build 330240 bytes, `0x4c6075f6`, 882 selftests, deployed and archived.

### What the reader actually had to get right, and where it nearly did not

The first comparison showed `param[2]` wrong: a descriptor table read at register 0, space 0
when the desc said register 5, space 1. That was **the driver being wrong, not the reader**, and
the distinction is the whole lesson of the gate.

In `D3D12_ROOT_PARAMETER` a descriptor table has **no register of its own**: it is identified by
its *position*, and in RTS0 v1 it stores a pointer to its range array. So
`WpRootSigLayoutParam::base_register` is 0 for a table, and the register lives in
`ranges[p.range_first]`. The original driver printed the parameter's own field and got 0/0 for
every table, which is **correct** for a table whose range sits at register 0 in space 0 and
wrong for every other one.

So a fixture containing only a zero table would have passed that driver forever. The fixture
fails it only because the desc also carries a second table at register 5 in space 1. That is why
its registers are non-contiguous and out of order, and G44b's case C3 plants the exact defect
and requires the gate to notice. **The blindness was in the fixture, so the fixture had to carry
the case.**

### Two defects the teeth test found in the GATE itself, before it found any in the reader

1. **The checker regenerated the fixture it was testing.** It ran the oracle directly at
   `analysis/fixtures`, which **overwrote the corrupted blob with a clean one** and then reported
   agreement: the gate could not see a wrong register at all, which is the one failure it exists
   to detect. It now runs the oracle into a temp directory and diffs, so the fixture under test is
   the committed one. That also means the fixture is genuinely **pinned** now: drift in the desc or
   the SDK is reported rather than silently redefining ground truth.

2. The negtest could not run its own positive control: it copied the fixture onto itself and
   raised. A harness that cannot run the clean case is not a harness.

### Five teeth cases, each proving a different property

| case | mutation | required verdict |
|---|---|---|
| C1 | none | layout PASS: a gate that rejects everything is useless |
| C2 | range 1's `BaseShaderRegister` 5 -> 6 | layout FAIL, **naming the register** |
| C3 | table register read off the PARAMETER | layout FAIL |
| C4 | committed blob no longer matches today's serializer | freshness FAIL |
| C5 | blob truncated mid-payload | a **named** refusal, not a partial layout |

C5's actual answer was `signature-part-outside-buffer`. The distinction it pins is that "refused
every blob" and "refused this blob for a stated reason" are different, and only the second is
evidence: the failure mode this session opened with.

### One more literal that had to move by hand

A1 in `.unlazy/v0.1/GATES-wave24.md` hardcodes both the artifact size and the build id in ONE
CHECK line. `repoint_doc_facts.py` moved the build id and left the size at 313344, so the CHECK
printed `False` against its own EXPECT and G22b went red: the gate catching a real drift rather
than a phantom one. Two literals in one line, one of them moved.

## 2026-10-05: the serialized root signature is now MEASURED, and the part tag is 'RTS0', not 'SHDR'

The blocker on the substitution path was that the engine's root-signature layout is not
observable at the `CreateRootSignature` boundary: that API takes a serialized blob, not a
`D3D12_ROOT_SIGNATURE_DESC`, so there is no `pParameters` array and no per-parameter register
to read. The blob does carry the layout. What was missing was a reader, and a reason to
believe a reader.

### Ground truth from Microsoft's own serializer, not from a spec

`tools/rootsig_oracle.cpp` calls `D3D12SerializeRootSignature` on a desc it authored and emits
two things: the real blob, and the expected layout rendered **from that same desc**. The
expected text therefore never came from parsing anything, which is the whole point. A reader
built from the specification and checked against a blob built by the same author is a closed
loop: a shared misunderstanding agrees with itself forever. Two parsers agreeing is not
evidence either (G29 and G30 already record that failure in this repo) but a parser
agreeing with a struct literal cannot share a blind spot, because no parsing was involved.

`D3D12SerializeRootSignature` is a pure function in `d3d12.dll`: no device, no adapter, no
GPU, no DXGI. It runs in the gate suite.

The fixture deliberately spans **all three root parameter kinds**, because
`D3D12_ROOT_PARAMETER` carries its register and register-space inside the UNION
(`DescriptorTable` / `Constants` / `Descriptor`) and not at the top level. A reader written
against descriptor tables alone reads `Constants.ShaderRegister` where it meant
`DescriptorTable.ShaderRegister` and gets a plausible wrong value. Registers are
non-contiguous and out of order across two register spaces on purpose.

### Two measured corrections, one of which changes what the reader must accept

**1. The part fourcc at version 1.0 is `RTS0`.** This file previously said `SHDR`, which is
what version **1.1** uses. A reader searching only for `SHDR` reports every real 1.0 blob as
carrying no root signature at all, and "refused every blob" is indistinguishable from
"the parser works" until you look at the tag. `src/dxil/dxil_container.h` now records it, and
cites `llvm/include/llvm/BinaryFormat/DXContainer.h`, which declares `dxbc::RTS0`
independently of this measurement.

**2. The container header was already correct here, and is now confirmed rather than cited.**
`src/d3d12/d3d12.h` had the layout right from the start, citing LLVM's `DXContainer.html`:

```
0x00 "DXBC" | 0x04 digest[16] | 0x14 Version | 0x18 ContainerSizeInBytes | 0x1C PartCount | 0x20 PartOffset[]
```

Measured: `gtao.dxil` gives `ContainerSizeInBytes` = 0x2174 = 8564, the file's exact size,
`PartCount` = 7 -> SFI0/ISG1/OSG1/PSV0/STAT/HASH/DXIL. `sss.dxil` gives 0x4734 = 18228, also
exact. So the first correction is narrower than it first looked: only the fourcc was wrong.

Why the version word is worth stating rather than leaving as a citation. The commonly-cited
layout **without** the version and size fields reads `PartCount` from 0x14, which holds
`Version`. On a 7-part DXIL container that yields 1 instead of 7, so the reader sees exactly
one part, `SFI0`, and never finds `DXIL`: a silent wrong answer, not a refusal. On the
one-part root-signature container it reads 1, is accidentally right, then reads
`offsets[0]` from 0x18 where `ContainerSizeInBytes` lives: 216, the end of a 216-byte blob, and
is caught. **The single-part case hides the mistake and the multi-part case does not**, which
is why a fixture with only one part would have shipped a parser that silently mis-reads every
DXIL container this module also parses.

### What a first measurement got WRONG, twice, and how it settled

The first version of this note recorded that a 1.1 root signature "could not be measured here",
because `D3D12SerializeRootSignature` returned `E_INVALIDARG` for
`D3D_ROOT_SIGNATURE_VERSION_1_1`. That was written down as a property of the API on one attempt.
Two things were wrong with it, and both were found by looking rather than by accepting it:

**1. The 4th parameter is the error blob, not a size.** The signature is
`D3D12SerializeRootSignature(desc, version, ID3DBlob** ppBlob, ID3DBlob** ppErrorBlob)`. The
first probe passed `NULL` for the 4th, throwing away the one piece of evidence that would have
answered the question. Requesting it returns:

```
D3DSerializeRootSignature: unsupported root signature version (2)
```

So the refusal is a **stated limitation of that export**, not a probe artifact: the sibling
`D3D12SerializeVersionedRootSignature` produces 1.1 without complaint. Declining to claim it
either way until it was settled was the right call; the claim is now earned.

**2. "1.1 uses `SHDR`" is true of the DXC compiler, not of `d3d12.dll`.** Measured, with the
blobs dumped and read back:

| export | version | size | part[0] fourcc |
|---|---|---|---|
| `D3D12SerializeRootSignature` | 1.0 | 108 | **RTS0** |
| `D3D12SerializeVersionedRootSignature` | 1.0 | 108 | **RTS0** |
| `D3D12SerializeVersionedRootSignature` | **1.1** | **112** | **RTS0** |

Container version is major 1 / minor 0 in all three. The four extra bytes in the 1.1 blob are the
per-range `Flags` word that `D3D12_DESCRIPTOR_RANGE1` adds and `D3D12_DESCRIPTOR_RANGE` does not
have, which is the entire reason 1.1 exists.

**So a reader that accepts only `SHDR` is wrong about anything this runtime hands it**, and the
earlier framing of "1.0 is `RTS0`, 1.1 is `SHDR`" would have shipped exactly that bug. A reader
that accepts `RTS0` at either version is correct for every blob `d3d12.dll` produces. Which
version the *engine* passes is still unknown, and that is what the `CreateRootSignature` capture
is for.

### A claim of mine that was wrong, corrected in place

`src/d3d12/d3d12.h` said `param_count` is 0 and `WP_RSP_F_LAYOUT_UNAVAILABLE` is set "which
is a MEASURED statement about the API rather than a missing feature." That was wrong, and
wrong in the direction that mattered: the API **does** expose the layout, through the blob it
was handed. What was missing was a reader in this module. Calling it an API limit would have
closed the very question the capture exists to reopen. The flag stays set today because the
reader was not written yet; that is now stated as a fact about this module rather than about
D3D12.

### Wired, not just written

`G44` in `tools/run_gates.sh` builds the oracle and the driver and runs
`tools/check_rootsig_layout.py`, which refuses to report a verdict by raising: a missing
helper binary is a named refusal, because a gate that tracebacks has dumped a stack rather
than decided anything. The gate is **declared unmet** with the same `--allow-unmet` convention
G22c uses, so it starts enforcing the moment the reader lands instead of sitting red.

## 2026-10-05: seven substitution gates that had teeth were wired to nothing

`tools/check_pso_substitution.py` and `.unlazy/v0.3/GATES-pso-substitution.md` both existed, and
`tools/run_gates.sh` mentioned **neither**. Every one of the seven gates: each verified to fail
on a deliberately broken fixture: was documentation. A gate nobody calls enforces nothing; this
tree has that failure recorded four times (G22/G22b/G22c exist for it, and G42's own comment says
"a checker nothing calls" while `final_audit.py` sat unrun for a day).

Two gates are now registered, so the suite is **57 passed, 0 failed** (was 55):

* `PSO-SUB engine-level substitution gates`: the checker's own predicates.
* `PSO-SUB ledger CHECKs reproduce`: the ledger's CHECK lines, which are separate assertions
  from the checker's predicates and drift independently of them.

**Every gate is declared unmet today, and that is stated rather than hidden.** The flag is
`--allow-unmet`, the same convention `.unlazy/v0.1/GATES-w27.md` already uses for G6a: a gate
whose EXPECT is currently false is *allowed to mismatch, not passing*, and starts enforcing the
moment it is dropped from the list. It is not a gate that prints OK forever. Three directions are
verified by hand and each returns 1 when it should:

| invocation | verdict |
|---|---|
| full declaration | 0 |
| one id omitted | 1, naming the undeclared id |
| a typo in the list | 1, naming the unknown id |
| no declaration at all | 1 |

The typo case is the one worth having. An id naming no gate exempts nothing *today*, so the gate
still goes red on the real id, but the declaration is wrong, and the natural repair is to delete
the id that is actually failing, which converts a typo into a silent exemption. That is the failure
G22's own comments call out ("a gate that silently exempts itself is exactly the thing G22 exists
to catch"), so the checker refuses an unknown id outright.

Three defects were found and fixed while wiring this, all in work done minutes earlier:

1. **The `--allow-unmet` branch never cleared `rc`.** The per-gate loop sets `rc = 1` for each
   unmet gate; the new branch printed `ALLOWED-UNMET` and fell through to `return rc`, so the gate
   reported failure while its own output said it had passed. Reading a verdict off a tool's prose
   instead of its exit code is the mistake the surrounding harness exists to prevent.
2. **An insertion split a gate's line continuation.** A new block landed between G22c's
   `run ... tools/verify_ledger_checks.py \` and its arguments, so G22c ran with no `--ledger`
   (argparse error) while the new gate absorbed w27's flags and ran them under its own name. The
   suite caught it. This is the second time in this project that an anchored text edit landed
   mid-construct; the fix was by line index, and the file now has no backslash-then-blank pair.
3. The ledger CHECKs gate is registered separately from the checker gate, because a single `run`
   line cannot carry two `--ledger` pairs and argparse takes the last.

Separately audited every `wp_streq_ci` call site in `src/` (~40 across `ini.cpp`, `pe.cpp`,
`selftest.cpp`, `d3d12.cpp`, `d3d12_selftest.cpp`, `dxil/` and `patches/nameres.cpp`). The
function returns **1 on equal, 0 on differ** (`crt.cpp:49`). Every site matches that polarity,
including the two inverted earlier today, which now carry comments recording it. No third
instance exists.

## 2026-10-05: the current `GTAO.fx` was NOT compiled in-game; the 2D route is retired

**Measured state of `reshade/GTAO.fx`, and it is not the build any acceptance
claim in this file covers:**

| | value |
|---|---|
| sha256[:16] | `6e15f46c9bfba3b7` |
| size / lines | 25,673 B / 586 |
| repo mtime | 2026-10-04 19:47:33 local (Iran Standard Time, UTC+03:30) |
| deployed mtime | 2026-10-04 19:48:37 local; byte-identical to the repo copy |

**The previous hash `34fa916254fd14d0` is superseded.** It is what the
2026-10-04 07:41:52 session actually compiled, and it stays unchanged in every
dated entry below: rewriting it here would falsify that record, which is why
the reader-facing tables in `RESHADE-EFFECTS.md` carry the live figures and
the dated tables below carry these.

**Why the acceptance is now PENDING rather than lost.** The ordering rule is
that the evidence must be **newer** than the bytes it compiled. The current
`GTAO.fx` is about **12.1 h newer** than that session's newest in-log evidence
timestamp, so that session cannot certify it: the same exit-**2** shape the
`SSS.fx` bundle edit produced, reached for a different reason. **One launch
re-earns the claim.** The report is not re-run here; this entry asserts only
the measured mtime set against the recorded evidence timestamp.

**What changed in the shader, stated plainly.** A structural bug was fixed.
`reshade/GTAO.fx` computed its GTAO slice origin as
`P - planeN*dot(planeN,P) - planeT*dot(planeT,P)`, which evaluates to
`(0,0,P.z)`: the **screen centre**, not the shaded pixel, so the horizon
angle was a function of screen position rather than of surface geometry.
Measured offline, a flat wall scored visibility 0.83 where correct behaviour
is 1.0. The line now reads `const float3 sliceOrigin = P;`
(`reshade/GTAO.fx:364`). That fix is correct, and it is also why the
acceptance lapsed: it is a real behavioural change, not prose.

**The acceptance is moot anyway, and this is the part that matters.** On
2026-10-05 the user ran both shaders' debug views and **both returned the
depth-loss sentinel**: `GTAO.fx` **uniformly white**, `SSS.fx` **uniformly
black**. Those are the two sides of the same `depthUnavailable` branch
(`reshade/GTAO.fx:458-463`), and together they mean ReShade never obtained a
usable depth buffer in this game. No radius, tolerance, intensity or power can
change that, because the guard runs before any of them is read. Independent
confirmation that no working depth configuration was discarded: every
`RESHADE_DEPTH_INPUT_*` define in the deployed `ReShade.ini` is at its default,
and the `ReShade.ini.pre-depth` / `ReShade.ini.pre-pixoffset` backups carry the
**same** defaults.

**Route decision.** The 2D ReShade route is being retired in favour of
engine-level D3D12 passes, because the engine's AO runs in a PreDraw pass
*after* the G-buffer and is consumed by the lighting shader: a 2D post-process
cannot supply it, and ReShade cannot reach a PreDraw pass in a D3D12 title.
The full decision record, including the LumaFramework and ShenLong rulings and
the one remaining blocker (slot->role mapping), is
`docs/ENGINE-LEVEL-DECISION.md`. `GTAO.fx` and `SSS.fx` are **not** the
deliverable, and this file is kept as the record of what was tried and why it
failed.

## 2026-10-04: the three `SSS.fx` defects are fixed as the recorded bundle said to do; the claim is now PENDING ONE LAUNCH

**Recorded, not re-decided.** `docs/HANDOFF.md` carried three prose-only defects in
`reshade/SSS.fx` "with a single trigger rather than re-decided each session", and
stated the action: *"do all three edits in one pass, then relaunch and re-earn the
verdict"*, with item 1 named as *"the one that genuinely matters, because it is the
only one a player can read"*. That pass has now been made. Leaving it undone was a
re-argument of a decision the file had already closed.

**What changed.** `reshade/SSS.fx` is now `02ca31997e314a46` / 47,171 B / 921 lines.

1. The `bSSSSkinTolerance` tooltip said *"THIS build has not been through ReShade and
   must not be read as verified"*: false in **both** halves once the 07:41:52 session
   accepted the surface, and it is a runtime string in ReShade's own overlay, so a
   player read it. It now names the session that measured the claim and says plainly
   that acceptance is compile-level rather than visual.
2. The split sentence (a tooltip line ending `"...until the next launch. The"` and the
   next beginning `"ORIGINAL reason..."`) is whole again.
3. The orphaned `"Either way"` connector in the file header is gone: it posed a
   dilemma that stopped existing when the single-pass surface was accepted.

**The cost, stated plainly.** These were prose-only, but prose is bytes: editing the
file made it **newer** than the evidence that accepted `988f64fdad342922`, exactly as
that file's own header predicted. `reshade_log_report.py` now exits non-zero, and the
docs say so rather than papering over it. **One launch re-earns the claim.** Nothing
about the shader's behaviour changed, so this is a paperwork relaunch.

`GTAO.fx` is untouched by this pass and keeps its acceptance.

**Two gates had to be repaired to get here, and both repairs are recorded here rather
than left as silent behaviour.** `tools/test_doc_guard_mutation.py`'s `SSS_HEADER_SCOPED`
and `SSS_OVERLAY_SCOPED` were verbatim copies of the wording this edit replaced; the
harness reverts the real file using them, so left pointing at the old text they would
have reported *"anchor missing: this case is a NO-OP"* and the run would still print
OK: the silently-matched-nothing failure those gates exist to catch, caught by their
own design. And `tools/scope_acceptance_claims.py`'s session-bound patterns used a
literal space where a bound written across a wrapped line arrives with the join
padding, so the one bound form honest prose reaches for was the one form that
silently could not match.

**Two more things went wrong on the way, and both are recorded here because the
lesson outlives the fix.**

*The `dated` exemption: attempted, measured, and REVERTED. Do not retry it.* Making
`check_doc_artifacts_shaders.py` treat a figure inside a **dated** `CHANGELOG.md`
section as history looked like the principled fix for the two entries that quote
`988f64fdad342922`, which is accurate history and not a stale claim: rewriting it
would falsify an append-only record, exactly as `scope_acceptance_claims.py:35-38`
refuses. It fixed both. It also broke the exemption matrix: **5 wrong, 0 vacuous**,
because it exempted wrong-**current** probes sitting in dated sections too. Reverted;
the two references are annotated `superseded` instead, which changes no recorded value
and matches the convention at the `a67e06eb176ac81d` entry below. Anyone who meets a
red G37 and reaches for a CHANGELOG exemption will lose those 5 cases again, and the
comment at `check_doc_artifacts_shaders.py:226-231` records that narrowing this
exemption was already tried and reverted once.

*A planted probe left behind in a real document.* `test_exemption_matrix.py` writes a
deliberately impossible `SSS.fx` size into a real doc and restores it on a clean run;
an aborted run left it there, which put G37 red on a tree that measured
`DOC-ARTIFACTS-OK` moments earlier. Deleted.

**The rule that cost the most, because it stays invisible until it bites: a figure
quoted in a claim-shape becomes a claim.** G37 reads `docs/CHANGELOG.md` like any other
doc, so prose that *describes* a figure can be read as *asserting* one. This paragraph's
own first draft quoted the planted size verbatim and turned G37 red; the line carried
`the current SSS.fx is` (LIVE_FIGURE) together with `before the edits` (HISTORY_LEAD),
and in that gate currency deliberately defeats history, so a sentence explicitly about
the past was read as a live claim about the present.

The rule is **not** "never write a size here": the reading-order note below quotes two,
and is green, because one matches the artifact on disk and neither sits in a
claim-shape. The defect is narrower and worth stating exactly: **a live-shaped lead
paired with a figure that does not equal the artifact's measured size.** Note the test
is equality against the measured size, *not* supersession; a probe was never a real
size for this artifact at any point, so a rule keyed on "superseded" would not have
warned against quoting one, and the word would smuggle in an assumption that the bad
figure was ever true. Correct figures, including the current size, are the receipts
that make this record checkable; stripping them would cost more than the gate ever
caught. Drop a figure that fails the equality test, or reword so it cannot parse as a
claim: "a deliberately impossible size" instead of the number. And when a gate
flags prose, **fix the prose first**: loosening the gate instead is the same trade as
the reverted `dated` exemption above, buying a green run with real coverage. A size
matching no real state is a probe, not a fact.

*Reading order matters, and it cost time.* `test_doc_guard_mutation.py` deliberately
rewrites `reshade/SSS.fx` **and** the status table while it runs. Running it
concurrently with anything that reads either (or with a second copy of itself) yields
figures from the middle of a substitution: `47,006 B` where the file holds `47,171 B`,
or the harness's own unbounded payload where the tooltip's claim should be. Two such
reads were briefly reported here as tree corruption before the file was re-measured
clean. Run that harness alone, and measure these files only when nothing else is
running.

## 2026-10-04: a NEW session earns the claim: rc=0, ACCEPTED, and the current build is verified

**This entry does not reinstate the withdrawn claim below. It records a different
session, measured on a different log, with a different answer.** The withdrawal of
the 2026-10-03 05:58 verdict stands, and its reasoning was correct for that log.
What follows is a new claim earned by a new launch, not a retroactive correction
of an old one.

ReShade 6.7.3.2150 initialised at **07:41:48** and compiled all three preset
techniques at **07:41:52**: `GTAO.fx` in 0.211 s, `SSS.fx` in 0.1080 s, and the
user's own `PD80_01B_RT_Correct_Color.fx` in 0.118 s. Zero `unknown technique`
warnings, zero failure lines naming any of ours.
`tools/reshade_log_report.py` returns **rc=0** with `VERDICT: ACCEPTED. ReShade
compiled every technique the preset asks for.`, and `tools/final_audit.py` prints
**`AUDIT-OK`**: the unqualified string it reserves for exactly this state, and
which it last printed as `AUDIT-OK-WITH-ONE-OPEN-ITEM`.

**The fact that makes the verdict sound is the ordering, and it is the thing to
read, not the verdict.** Acceptance requires the evidence to be **newer** than
the bytes it compiled; the tool refuses otherwise. Both shaders on disk are
older than the 2026-10-04 07:41:52 evidence by margins that swamp the
+/-7200 s tolerance:

| artifact | mtime (local) | vs evidence 2026-10-04 07:41:52 |
|---|---|---|
| `GTAO.fx` superseded `34fa916254fd14d0` | 2026-10-03 07:17:32 | about **24.4 h older** |
| `SSS.fx` superseded `988f64fdad342922` | 2026-10-03 21:06:19 | about **10.6 h older** |

The anchor residual (the log's own exit line against its own mtime) is
**+0 s**, which is the condition the previous session failed by 17.50 h. That is
the whole difference between the two verdicts: not the shaders, which did not
change, but the anchor, which now reconciles. Repo and deployed copies differ in
mtime by +8 s (`GTAO.fx`) and +341 s (`SSS.fx`); the bytes are identical in both
cases and the report prints that explicitly, so it does not move the verdict.

**The accepted build is accepted, and it is NOT warning-free: eleven FXC `X4000`
diagnostics.** Three from `SSS.fx`, exactly the three `RESHADE-EFFECTS.md`
predicted; `F__SkinGate`, `F__EffectiveSearchSteps`, `F__EffectiveTapsPerRadius`.
**Eight from `GTAO.fx`, newly observed and previously recorded nowhere in this
repository**: `F__EffectiveSliceCount`, `F__EffectiveStepCount`,
`F__EffectiveDenoiseStrength`, `F__ComputeGTAOVisibility`, the first two recurring
across permutations because ReShade compiles one permutation per
quality/debug combination. The framing is the same as SSS's three, and it was
checked the same way: `F__` is the compiler's mangling prefix, so the names are
**functions**, not uninitialised variables, and each has exactly one function
declaration and no variable declaration of that name in the current file. The
report prints the group as "Compiled WITH compiler warnings (11): accepted, not
clean". A reader must not take ACCEPTED as a clean bill of health.

**What acceptance still does NOT cover: compiling is not rendering.** The verdict
is a **loading** verdict, and the report says so itself. The on-screen check is
open and unverified: ReShade's own window listing GTAO and SSS as loaded **and
ticked** (`SkipLoadingDisabledEffects=1` silently skips an unticked one while
still showing it in the tree), GTAO intensity moved 0 -> 1 with the image visibly
changing, and **SSS `bSSSDebugMask` ticked first**. Nothing in the log can
substitute for any of those.

**Boot evidence:** `analysis/boots/2026-10-04-0741-w18-boot.log`: WPatch 0.15.0,
build id `0xb0905e53`, 143 census lines, clean shutdown, **"hook faults seen this
session: 0"**. Its census line reads `OMSetRenderTargets=SUSPENDED`, which is the
**documented 2026-10-01 design decision**: the bind-time hook is deliberately
declared cautious-off because the game calls the 5-argument descriptor-handle
overload: **not a new fault** and not a regression.

**The scope vocabulary was widened in the same pass, and the reason is the point
of this entry.** `scope_acceptance_claims.py` required every acceptance claim to
name its build or declare the current one unverified, and almost every accepted
form in its vocabulary was **refusal-shaped**: "that run compiled", "as they
stand on disk now", "superseded 45,580 B". With the build now accepted, the only
way to satisfy the guard was to keep one of those stale refusal phrases alive in
the paragraph: reintroducing the withdrawn framing by the back door while every
gate stayed green, because no gate reads prose for meaning. A gate whose escape
hatches are "superseded" and "unverified" teaches the writer that the honest
answer is unavailable. `measured on the <date> <time> session` was added: an
acceptance claim should say **which run measured it**, which is what the guard
was actually asking for in every one of its other forms.

## 2026-10-04: the ACCEPTED verdict was resting on a clock nobody measured, and it is withdrawn

**The previous entry is superseded on its central claim. Its record of what was
seen in the log stands; its verdict does not.**

What was recorded: the 2026-10-03 05:58:46 session compiled all three preset
techniques, `reshade_log_report.py` exited **0** with `VERDICT: ACCEPTED`, and
that verdict covered the build on disk. What was true after the withdrawal:
**the report exited 2 with `VERDICT: REFUSED; THE LOG'S CLOCK DOES NOT
RECONCILE WITH ITS OWN MTIME.`, and no build was verified.**
`final_audit.py` printed `AUDIT-OK-WITH-ONE-OPEN-ITEM`. **Both of those are now
superseded in turn by a NEWER session**: see the entry above. This paragraph is
kept as the record of what that log earned, not as the present state.

**The compiles were never in question.** All three techniques compiled, with zero
`unknown technique` warnings and zero failure lines, and both shaders were byte-identical
to the ones that compiled: `GTAO.fx` superseded `34fa916254fd14d0`,
`SSS.fx` superseded `988f64fdad342922`, reported identical in the repo and the game folder.
Nothing broke. What is withdrawn is the *tie* between that session and the bytes
now on disk, and it is withdrawn for a reason that has nothing to do with either
shader.

**The date was wrong, and correcting it is what broke the tie.** The docs called
it the 2026-10-04 05:58:46 session. A file's content cannot be written after its
own mtime, and `ReShade.log`'s mtime places the session on **2026-10-03**. That
is not a cosmetic correction: it moves the session *before* the current `SSS.fx`
was written (the deployed `reshade-shaders/Shaders/SSS.fx`, mtime epoch
1791048979 = 2026-10-03 21:06:19 local, Iran Standard Time, UTC+03:30), which is
the opposite of the ordering the ACCEPTED rested on. The original ordering: newest
evidence 05:58:46 against an `SSS.fx` written 03:36:19 (that 03:36:19 is the same
mtime rendered at UTC+10, not a local time) "the same morning"; was only true
under a date the mtime had already ruled out.

**The margin was never measured, and that is the transferable part.** The old
answer compared the log's newest in-session timestamp to the shader's mtime, but
it had to first place bare `HH:MM:SS` text on a calendar. It grafted on a date
and then absorbed a residual of ~17.5 h, which it labelled a zone delta.
**That unexplained residual WAS the entire difference between ACCEPTED and
REFUSED.** A gap this large, sitting unexamined inside a comparison whose whole
purpose is to decide the ordering, would have flipped the verdict on any machine
whose clock disagreed by a comparable amount, and G43's finding that the same
two files returned rc=0 under +1000 and rc=2 under +0330 was the first symptom of
exactly this. The tool now checks the anchor against its own tolerance (+/-7200 s)
and refuses when it fails, printing **no evidence timestamp at all**, because the
ordering it would print would rest on the same anchor.

A refusal is not a failure and not a pass, and the wording matters: the report
says the run is **ordered against nothing**, not that the shaders were rejected.
Three symptoms that all said "the shader is broken" would have been three
different repairs; one is right and the other two are not to be attempted.

**What would restore the claim, concretely:** relaunch the game so a fresh
`ReShade.log` is written whose own clock agrees with its own mtime, then re-run
`tools/reshade_log_report.py`. Exit 0 against that log re-earns the acceptance.
Nothing else does, not re-pinning the date, not re-running the report on the
existing log, and not editing the docs, which is the move this entry exists to
prevent. **That relaunch has since happened**: the 2026-10-04 07:41:52 session
above is it, and it returned exit 0.

**Two documents carried the false claim and were corrected:** `RESHADE-EFFECTS.md`
(preamble, status table, log description, exit-code contract, the exit-2 passage,
the session verdict, the "item closed" line) and `HANDOFF.md` (preamble banner,
the stale-tooltip bullet, the "why they wait" argument, and the superseded-session
callout). Both now say the same thing: the compiles are real, the shaders are
deployed and byte-identical, and the acceptance cannot be tied to the build on
disk until a launch reconciles the clocks. **Both have since been corrected
again**, to the rc=0 / ACCEPTED state of the 2026-10-04 07:41:52 session, with
the present-tense claims re-derived and the rc=2 passages retained as history.

**A note on the shape, because it has now recurred.** This file had already
recorded, on 2026-10-03, that "a log file's mtime is when it was last written...
never evidence about the contents." The correction still failed, one layer up:
the mtime was demoted from evidence to a label, and the *evidence* timestamps
were then anchored off it without the anchoring ever being checked. **Moving a
measurement out of the trusted path does not make it trustworthy: it only hides
that it is still load-bearing.** G43 pinned the zone behaviour; what was missing
was a check that the anchor reconciles with itself before anything is compared
against it.

## 2026-10-03: gate G37d: the audit may not recite a run it did not read

The entry below claims `final_audit.py` now quotes the report. That claim needed a
gate, because the fix is the kind that quietly reverts: a banner that explains
the previous run in words is far easier to write than one that parses the run in
front of it, and the words feel more informative.

`tools/test_final_audit_quoting.py` (gate **G37d**, so 48 gates) points the report
at a synthetic log with different times and requires the audit to show those and
no others.

**The first version of that test was worthless, and worth recording why.** It
asserted that no `2026-10-03` appeared in the output. But the synthetic log is
written *today*, and the report resolves a log's bare `HH:MM:SS` against today's
date, so the synthetic run legitimately produces `2026-10-03` timestamps. The
assertion passed whether or not the audit was quoting at all. A vacuous test is
worse than no test: it is a green light wired to nothing.

The assertions are now on the **times**, in both directions:

| assertion | alone, it would pass |
|---|---|
| the run it read must be present (14:00:11 / 14:00:12 / 21:05:26) | an audit printing only those |
| no time from the real run may appear (03:00:24 / 05:02:26 / 09:47:12 ...) | an audit printing only baked-in ones |

Either direction alone is satisfiable by the wrong implementation, so both are
required. Proven: reinstating the hardcoded narration flips **all eight** cases
to FAIL, and restoring passes.

The test also prints the rendered block rather than only asserting on it, so a
reader can see that the audit quoted the log instead of inferring it.

## 2026-10-03: the exemption is deleted, not narrowed

The entry below describes narrowing `TOOL_output`'s tool-output exemption. That
was the wrong fix, and the reason is worth keeping.

Narrowing it to "the shape of the exit-code contract table" moved the hole rather
than closing it. It then exempted **any table row containing the word "exit"**,
and a probe confirmed the dodge was live: an unbounded acceptance claim in a row
reading `| **Compiles in-game** | YES; exit 0 was returned | YES |` was skipped,
`rc 0`.

So the exemption was tried with the pattern disabled outright. **The gate still
passed, and still found the same four claims.** Every claim in these documents is
scoped, so the exemption had stopped protecting anything; it was only providing
a way to be unchecked. Deleted.

The contract that the exemption existed to protect: what each exit code means:
is documented in `RESHADE-EFFECTS.md` as prose and contains no acceptance claim,
so it was never a claim to begin with. Nothing needed protecting.

Four probes now pin this, and all four pass:

| dodge | before | now |
|---|---|---|
| claim in a fenced code block | caught | caught |
| claim in a row saying "exit 0" | **silently skipped** | caught |
| claim in a plain paragraph | caught | caught |
| claim in a row quoting `VERDICT` and exit 0 | caught | caught |

And `final_audit.py` no longer narrates the log. It had begun hardcoding that
run's times ("compiled at 03:00:24", "SSS.fx written at 05:02:26") which is the
same stale-baked-in-fact defect the doc guard bans in prose, reintroduced in code,
and every one of those numbers is false after the next launch. It now renders the
report's own lines. Proven by pointing it at a synthetic log with different times:
(14:00:11 session, 21:05:26 shaders): the audit printed those, and no 2026-10-03
timestamp survived in its output.

## 2026-10-03: the acceptance gate could be switched off with two words

Third defect of the same family, found by the run above rather than by reading.

`scope_acceptance_claims.py` skips any line matching its `TOOL_OUTPUT` exemption,
which existed so the exit-code contract TABLE: a description of what
`reshade_log_report.py` prints: would not be treated as a claim. The pattern was:

    Exit codes?:|exit 0`|exit 0\b|VERDICT`

The bare `exit 0\b` meant **any writer could neutralise the entire gate by putting
the words "exit 0" in a sentence.** RESHADE-EFFECTS.md line 288 did:

    **Result of that session: `VERDICT: ACCEPTED`, exit 0.** All four preset
    techniques compiled ... **Scope: that verdict covers the superseded 45,580 B
    `SSS.fx`.** ... the current build ... is not covered by it.

A real claim, correctly scoped, silently skipped. Narrowed to the shape of the
table it was written for: a leading `|`, or `Exit code` at line start, so prose
that reports a verdict and its code is checked like any other claim.

**And the deeper problem: the gate could not tell when it stopped protecting
anything.** It reports only on claims its own vocabulary recognises, so a rewrite
that reworded claims out of that vocabulary reduced its checked count from 5 to 3
and it still printed `ACCEPTANCE-SCOPE-OK`. A gate that quietly protects nothing
is worse than no gate, because it is evidence.

Fixed with **per-file floors** (`MIN_CLAIMS_PER_FILE`), because a global floor can
be satisfied by one busy document while the other goes silent. The floors are 3
and 1 rather than the pre-rewrite 5, and that drop is deliberate: the rewrite
consolidated several unbounded claims into fewer, denser ones that scope
acceptance per shader. Verified claim by claim, none deleted, none reworded into
invisibility. Lowering a floor is allowed; it happens on purpose, in the checker,
in the same edit that removes a claim.

All three mechanisms proven to reject, not assumed:

| mutation | result |
|---|---|
| strip the scoping from line 288's claim | `rc 1`: named, line 288 |
| delete that claim outright | `rc 1`: `RESHADE-EFFECTS.md coverage shrank` |
| restore | `rc 0` |

The first of those would have **passed silently** before this change.

## 2026-10-03: the acceptance check graded the log file's mtime, not its evidence

`tools/reshade_log_report.py` gated acceptance on `log_file_mtime < newest_shader_mtime`.
Both halves of that comparison were wrong in the same direction, and the pairing
that broke it is three timestamps:

| timestamp | what it actually is |
|---|---|
| `ReShade.log` mtime **09:47:12** | when the game **exited**. The log is appended across the whole session, so its mtime is the end of the run, not the moment anything was observed. |
| newest compile **in the log** **03:00:24** | the only timestamp in the file that is evidence of anything. |
| `SSS.fx` written **05:02:26** (UTC+10 rendering of a since-superseded mtime) | mid-session, ~90 minutes after those compiles. |

`09:47:12 > 05:02:26 > 03:00:24`, so "the log is newer than the shader" was
**true**, and the tool answered `VERDICT: ACCEPTED`, exit 0, for a build the log
had never seen. The rule was measuring the wrong quantity in the one direction
that always passes: freshness of the **file** says nothing about freshness of the
**evidence**, and a session that ends at 09:47 guarantees the log looks newer
than any edit made while the game was open.

**It is anchored on evidence now.** What is compared against the shaders on disk
is the newest timestamp *inside* the newest session, on a compile, failure or
`X4000` line; only that session's lines are read; `log_file_mtime` is printed and
labelled as the game exit. Against the log as it stands the tool prints
`VERDICT: THE LOG'S EVIDENCE PREDATES SSS.fx.` and exits **2**: the correct
answer, and the reason the acceptance record in the two reader-facing docs had
to be rewritten.

**What that session proves, per shader.** `GTAO.fx` (written 00:47:32) predates
the 03:00:24 compiles, so its acceptance holds for the bytes on disk.
`SSS.fx` (written 05:02:26, itself a UTC+10 rendering of a since-superseded mtime) does not: the current build has never been through
ReShade. `docs/RESHADE-EFFECTS.md` and `docs/HANDOFF.md` now say so per shader:
in the status table's per-column row and in the handoff preamble: instead of one
"accepted" covering the pair. Neither is confirmed on screen.

> The general shape, which this session has now paid for twice more: **a log
> file's mtime is when it was last written, and for a log appended across a run
> that is the end of the run.** It is never evidence about the contents. The
> same shape as the denylist gate that could only recognise drift it had been
> taught, and as `[skip] ... (absent)` followed by `[ok]`.

## 2026-10-03: `enable_depth.py` silently disabled both shipped shaders, and was deleted

**This one damaged the live configuration.** `tools/enable_depth.py` was run
unguarded during this session: the edit meant to add an `--apply` requirement
failed an assertion, so nothing was written and the script executed as before.
Its first step RESTORES `ReShadePreset.ini` from `ReShadePreset.ini.pre-depth`,
a backup taken before SSS and GTAO existed. It then writes that stale copy back.

The live preset went from four techniques to two:

```
before  prod80..., DisplayDepth..., GTAO@GTAO.fx, SSS@SSS.fx
after   prod80..., DisplayDepth...
```

Both shipped shaders were silently switched off. The script printed
`ALL CHECKS PASS` while doing it: its checks verify that the preset did not
shrink and that DisplayDepth is present, and neither can see a missing GTAO.

**Recovered** by `tools/restore_preset_techniques.py`, which re-adds the two
tokens to `Techniques=` and `TechniqueSorting=`, archives the damaged file
first, and refuses to write if either section is lost. It is a *repair* tool,
not a restorer: it merges into the CURRENT preset and never reads a backup. It
is dry-run unless `--apply` is passed, and its target is overridable via
`WPATCH_SSS_PRESET` so the repair path can be exercised against a scratch copy
: proving it works must not require damaging the live preset first. Both
behaviours are tested: a dry run writes nothing and archives nothing, and
`--apply` restores all four while preserving CRLF.

`final_audit.py` now checks the technique list **by name** in both keys rather
than by count. A count of four passes on four wrong techniques, which is the
shape of this damage. Verified afterwards two
ways: `install_sss.py` (ast-gated, idempotent) reports `no change needed`, and
`reshade_log_report.py` returns 0 with all four techniques compiled. No
`[GTAO.fx]` / `[SSS.fx]` blocks were invented: `Techniques=` selects which
effects load, and `[%s]` sections hold per-effect overrides only; the shipped
preset deliberately carried none for either.

**The script is deleted, not merely guarded.** A dry-run default was considered
and rejected: this is a script whose first action is to overwrite live config
from a stale backup, and its own success message is what hid the damage. Its job
was to fix one specific outage; that outage is fixed.

**G40 was not weakened by the deletion.** Its generator check used to hardcode
the single filename `enable_depth.py`. It now *discovers* generators: anything
in `tools/` that mentions `RESHADE_DEPTH_*` and `PreprocessorDefinitions`, so
the rule follows the code rather than a remembered name, and a hardcoded list
would both have demanded a file that no longer exists and missed any other tool
that writes those definitions. Proved by dropping a `tools/_gen_probe.py`
containing `RESHADE_DEPTH_INPUT_X_PIXEL_OFFSET = "0.0"`: the gate fails and
names it, and passes again once the probe is gone.

## 2026-10-03: the audit's closing line was claiming more than it checked

`final_audit.py` asserted `reshade_log_report.py` exits 0. After `SSS.fx` was
re-edited, the tool returns **2** ("THE LOG IS OLDER THAN THE SHADERS") which is
the *correct* answer: the 03:00 log compiled the superseded build. The audit was
asserting a stale invariant, and its last line read `AUDIT-OK: every deliverable
verified against current on-disk state`.

Two wrong fixes were available and both were rejected:

- Loosening the audit to accept rc 2, which puts `AUDIT-OK` back over an
  unverified build, the exact defect class this session exists to remove.
- Editing the log or its mtime comparison so the tool returns 0 again.

What it does instead: **three named states, and rc 2 is reported in its own
words on every run.**

```
rc 0  ACCEPTED, and the deployed shaders are the ones the log compiled
rc 2  ACCEPTED, but NOT VERIFIED FOR CURRENT BUILD   <- loud banner
rc 1  a named compile failure                        <- a real finding
```

The closing line is now `AUDIT-OK-WITH-ONE-OPEN-ITEM`, not `AUDIT-OK`, and it
names the next action. Both branches are proved: with the log's mtime moved
forward the audit says every deliverable is verified *and* that the deployed
shaders are the accepted ones; restored to the true mtime it says the opposite.

## 2026-10-04: three acceptance claims the gate was not reading; scope gate widened to the shader

> **SUPERSEDED ON ITS VERDICT by the entry above. Do not copy the reasoning in this
> entry's first paragraph.** Its observations about the *log* stand: the compiles
> happened, `X4000` recurred, ReShade rewrites the log per launch. Its conclusion
> does not: `reshade_log_report.py` exits **2**, not 0, and prints
> `AUDIT-OK-WITH-ONE-OPEN-ITEM`, not `AUDIT-OK`. The claims it identifies as false
> were false; the "correction" it wrote in their place is itself withdrawn, and the
> tooltip reversal argued at length below is reversed again. The body is left as
> the record of what was believed, per this file's append-only rule.

**The open item closed, and the fresh run disproved eight doc claims.** The user
booted the current build; ReShade initialised at 05:58:40 and compiled all three preset
techniques at 05:58:46; `GTAO.fx` in 0.006 s, `SSS.fx` in 0.0960 s, and the user's own
colour correction; with zero `unknown technique` warnings and zero failure lines. Both
shaders were written well before that compile, so the evidence covers the bytes on disk.
`reshade_log_report.py` exits **0** and `final_audit.py` prints **`AUDIT-OK`**, the
unqualified string it reserves for exactly this state.

**ReShade REWRITES the log at each launch.** The 05:58 session did not append to the
file; it replaced it. The session every document quoted as current evidence: the
2026-10-03 03:00 one: is no longer in `ReShade.log` at all. So this was not a new fact
added to an old record: it invalidated the record itself, which is why eight passages had
to change rather than one. `RESHADE-EFFECTS.md` (preamble, Warnings, status table, the
log description, the exit-2 claim, the session verdict, the "loading unproven" line, the
preset-technique count) and `HANDOFF.md` (preamble) all described a log that no longer
exists and a build state that no longer holds.

**The `X4000` warnings recurred exactly as predicted, and the prediction is now
measured rather than reasoned.** All three name `F__`-mangled **functions**.
`SkinGate`, `EffectiveSearchSteps`, `EffectiveTapsPerRadius`, and each has exactly one
function declaration and **zero** variable declarations in the current file. An earlier
note in this changelog had claimed the current build might come back clean because the
mangled names do not appear literally in it. That was reasoning from a spelling; the
functions are present and unchanged, so the same three warnings were the predicted
outcome and duly arrived. Benign, and not load failures.

**One false claim was left standing: a REVERSAL of a decision this repo already made
once, recorded as a decision rather than left to drift.** The `bSSSSkinTolerance`
`ui_tooltip`: a string ReShade renders in its own overlay, so the player reads it:
still asserts "THIS build has not been through ReShade and must not be read as
verified". The 05:58 session disproves it.

The precedent runs the other way. Earlier today, when the 02:48 run disproved the same
claim, it was FIXED: the bytes changed, the evidence was re-pinned, the docs went red,
and the consequence was accepted deliberately. Leaving it now is that decision
reversed, so it is written down as a reversal with its reason rather than left as a
silent third state.

**Why the reversal is defensible now and was not then.** Then, the fix had to be
shipped because the claim was *unbounded*: nothing in the file scoped it, so it read
as an acceptance statement with no build attached, and it was paired with a second
false claim in the header. Now the same tooltip is explicitly scoped: it names the
build it refers to, states the edit invalidates that evidence, and tells the reader
to run `reshade_log_report.py`. It is a **stale but correctly-shaped** claim: wrong
about today, sound about how to re-derive the truth. Deleting that and paying a boot
to replace it with a fresh date buys nothing a reader cannot get from the tool.

**What would reverse this back:** the next change to `SSS.fx` for any other reason.
Bundle them, so one launch covers both. Recorded in `HANDOFF.md` with the same
trigger.

**Transferable: a log that is rewritten per launch cannot be cited as a standing
record.** Every claim anchored to it has a shelf life equal to the next session, and
"the log says" stops being true without anything changing in the repo. The three
`X4000` lines were the exception: they were predicted from the source, which is why
they survived being re-derived.

**The history exemption had no proof it was correct, because the case testing it
never ran.** The persisted case planted "The size is 999,999 B rather than the
44,795 B first written.": a line naming **no artifact**. The guard's prose filter
computes `named = [k for k in facts if k in stripped]` and skips anything with
`len(named) != 1`, so the line was dropped before the exemption was ever evaluated.
It returned rc=0 because nobody looked at it. The same shape was hiding in the
ad-hoc matrix reported above as 11/11: one of its four "genuine history" probes
named no artifact and proved nothing. The other ten were real. The COUNT was right;
the CLAIM behind it was not, because a passing total cannot distinguish a case that
passed from a case that was skipped.

Every case now names `reshade/SSS.fx` explicitly, and each is **paired** with a
near-identical twin asserting the same figure as current and requiring rejection.
A pair is what makes rc=0 evidence: the two lines differ only in the currency word,
so one passing and one failing localises the decision to that word. An unpaired
case cannot tell "the exemption worked" from "the line was skipped". G37e runs the
whole 11-case matrix and **fails any probe that names no artifact**, so this cannot
be bought back with a skipped line.

**The mixed-line false positive is fixed, and the fix is an asymmetry.** A probe
reading "the current `reshade/SSS.fx` is [wrong] rather than the [superseded one]
first written" flagged BOTH figures when only the first was wrong: the lead for the
superseded figure still contained "current", which describes the first figure and
says nothing about the second.

Bounding BOTH markers at the previous figure was tried first and **broke figure
groups**: in "superseded 45,580 B / 899 lines / a67e06eb17 `reshade/SSS.fx`", a
legitimate history mention, the later figures got an empty lead, lost
"superseded", and went red (measured: clean tree rc=1, 5 harness cases failed).
History attaches to a group, so the marker must reach all of it.

The working rule looks the two markers over **different spans**: history over a
60-character window so it reaches a whole group, currency only over the text
written for that figure, back to the end of the previous one. Clause-scoping
currency was also tried and does **not** work: in that same sentence "current"
and the superseded figure share a comma-fragment. The previous *figure* is the
boundary that separates them. Proven: the mixed line now reports the current
figure alone, and the group stays exempt.

**Three copies of the artifact list, collapsed to one, and the reason I first gave
for it was false.** `ARTIFACTS` in the guard, a `claims` dict beside it, and a
third tuple in the matrix: three hardcoded lists of the same two shaders.

The justification I wrote was that they "disagreed once", because the guard
filters on BARE names while `ARTIFACTS` keys are PATHS. **They did not.** Measured
across all four probe shapes, 0, 1, 2 and path-written artifacts named: the
matrix and the guard agreed on every one, because `k in stripped` makes a bare
name match the path-written form too. The hazard was DRIFT, not a live bug: three
lists answering one question, any two of which a later edit could separate.

The worse part is that I reported the collapse as done when it had not happened.
The edit that derived `claims` also rewrote the exemption loop; that script
asserted on the loop AFTER replacing `claims` in memory and exited before
writing, so nothing was persisted, and the next run only applied the loop. The
changelog said "collapsed to one" over three copies still on disk. **An edit that
aborts before its write leaves no trace, so a later report reads as though it
landed.** Verify the postcondition, not the intent.

Now actually done: the guard exports `CLAIM_NAMES` (basenames, derived once),
`claims` is derived from it and asserts agreement, and the matrix IMPORTS
`CLAIM_NAMES`. One derivation, one list, no restatement.

**rc is not "which figure".** Every rejection case so far asserted only the exit
code, so a mixed line returning rc=1 for the WRONG reason scored identical to a
correct one. Each probe now names the figures it must be reported against and the
figures it must not. The mutation harness is still code-only and is blind to a
widening by design; G37f reports which gate noticed, per mutation.

**Then the teeth check found that three of the new cases proved nothing.**
**G37f** reverts the exemption to "skip whenever a history word appears anywhere"
and requires the matrix to go red. It did, and **G37b stayed green**. H1-H3 all
placed the history word AFTER the figure, so it never entered the lead; under the
over-broad rule they were still checked and still passed. Three cases added to prove
that currency beats history were exercising a different rule.

**H4** is the probe that separates them: history AND currency both in the lead,
history first ("before the 2026-10-04 edits the current SSS.fx is [wrong]"). That is
the only shape on which the correct rule and the over-broad one disagree. Without
G37f this would have shipped as three green cases covering nothing: the same shape
as the vacuous history case, one level down and one step later.

**Transferable: a passing assertion is not evidence until you have shown it ran.**
Assert nothing on a path the input may not reach, and the assertion is decoration.
The vacuity check costs one line per probe and converts an unknown into a failure.

**The history exemption had one direction of teeth, and closing it took a
double inversion.** `check_doc_artifacts_shaders.py` skips a figure a doc states
when the surrounding text marks it as historical. The harness proved the skip does
not fire on real history and stopped there: nothing proved a FALSE CURRENT figure
would still be caught. It would not: the skip matched any history word anywhere on
the line, so a planted probe reading "the current SSS.fx is [wrong size] and
was [a superseded one] before the edits"
returned rc=0 with the wrong size standing. The shipped DisplayDepth preset passed
50 gates for exactly this reason: every check was green because none of them asked
whether the thing being checked was true.

Five successive fixes each moved the failure rather than removing it, and the
record matters more than the destination:

1. line-scope -> clause-scope: "the current SSS.fx is [wrong], which was [old]"
   self-exempted.
2. clause -> comma-fragment: shredding on `,` cut `45,580 B` into `45` and `580 B`,
   moving the history marker off its own figure and failing a clean tree.
3. per-figure with a 48-char lead: the lead reached BACKWARDS past an intervening
   "current" and exempted the wrong figure.
4. lead truncated at a clause break: truncation matched the dot inside `SSS.fx` and
   cut `"The current SSS.fx is "` down to `"fx is "`, hiding the currency word.
5. **both branches were INVERTED.** Each said `continue` when it should have fallen
   through, and `continue` SKIPS the check, so the currency word granted the
   exemption instead of defeating it. Every wrong-current probe came back clean
   while the gate reported nothing wrong. This is the shape of the original defect
   reproduced inside the fix for it, and it survived four iterations of tuning.

The rule that holds is one line: exempt a figure only when a history word applies to
it AND no currency word does. Proved by a planted matrix of 11 cases: clean tree, six
wrong-current figures each carrying a history word in a different position, and four
genuine historical mentions: all eleven correct. Three of them are now permanent
mutation cases (H1-H3), so reinverting the branches turns the suite red instead of
quiet.

The transferable part: **a guard needs a case for what it must still reject, not only
for what it must tolerate.** The history case was passing the whole time; the gap
was that its mirror had never been written.

**A false claim in `SSS.fx` that the 02:48 run had disproved, and a fix for it
that was false the moment it was written.** `reshade/SSS.fx` said "THIS build has
not been through ReShade yet" in two places: the file header and a
`bSSSSkinTolerance`-adjacent `ui_tooltip`, so **player-visible at runtime**. But
the 2026-10-04 02:48:31 run compiled `a67e06eb176ac81d` and accepted it. The repo
was shipping a claim its own evidence disproved.

Correcting it exposed the trap this file has been about all along. The first
replacement said the run "compiled these exact bytes (46,385 B,
a67e06eb176ac81d)", and editing the comment changed the bytes, so the claim was
false on arrival. That is the `SSS.fx:109` defect reproduced inside its own fix.
Both sites now say what stays true: the run accepted the bytes as they stood
immediately before the edit, and any further edit to the file invalidates that
evidence until the next launch.

**Consequences left deliberately red.** Correcting the claim moved the file to
46,919 B / `646b59b7aadb1955`, which the 02:48 log does not cover, so
`reshade_log_report.py` exits non-zero and **G42 is red**. Both are correct: the
current build genuinely has not been through ReShade. Re-pinning the hash to force
green is exactly the move this repo's gates exist to catch, so the docs were
updated instead: live pins moved to current values, the one genuine historical
mention reworded using the gate's existing `HISTORY` vocabulary, and the
handoff banner now separates what that run proved from what is still unproven.

Lesson worth keeping: **a claim about a file's own verification state is
self-invalidating.** Any edit changes the bytes that the evidence was about, so
the honest wording names the boundary in time ("the bytes before this edit")
rather than asserting a hash that the edit itself falsifies.

**The final audit was in no gate at all, and a fix I wrote for it was a tautology.**
Two caught while verifying the preset fix, both by checking rather than trusting:

1. **`final_audit.py` was invoked by ZERO of the 49 suite gates.** G37d runs its
   *test*, not the audit. So "49 passed, ALL-STATIC-GATES-PASSED" never covered
   the file that decides whether the audit is OK, and it sat at `rc=1` for
   minutes while the suite stayed green. I had listed it under "every gate,
   individually" in a status message; that was a manual run, not coverage, and
   presenting it as part of the suite was the exact mistake. Now **G42**, and the
   wiring is what proves it: the gate count moved 49 -> 50 and G37 failed on the
   handoff until the handoff was updated.
2. **The first fix for the stale technique list was circular.** The four-name
   list went stale when `DisplayDepth` was removed, so I derived the expected set
   from the preset. Deriving the expectation from the thing being checked makes
   the check unable to fail: the no-op generalized, and this repo has six gates
   (G18b/G23b/G31/G32b/G33b/G34b/G36b) that exist only to catch that shape.
   Reverted to a literal three-name list, plus **extra-token detection** so
   re-adding the debug visualiser also turns it red rather than passing as "all
   three present".

Teeth proven by mutation, not assertion: dropping GTAO, dropping SSS, dropping
both, and re-adding `DisplayDepth` each give `rc=1`; the clean preset gives
`rc=0`. The first mutation run reported "drop GTAO accepted": the test itself
was wrong, passing identical from/to strings, which is why it is worth running
the mutation rather than trusting that a list is checked.

**The shipping preset had ReShade's depth debug visualiser enabled, and the
whole suite called it correct.** A screenshot came in: 3840x2160, two flat
colours, hard edge at exactly x=1920. That is `DisplayDepth.fx` with
`iUIPresentType=2` - "Show both (Vertical 50/50)": whose source line 386 is
`color = lerp(normal, depth, step(BUFFER_WIDTH * 0.5, position.x));`.
`3840 * 0.5 = 1920`, the split, to the pixel. It **replaces** the frame; it does
not blend the game. It is a one-shot tool for setting the `RESHADE_DEPTH_INPUT_*`
globals and was never meant to ship.

It was also not needed. `GTAO.fx:229` and `SSS.fx:504` both read
`ReShade::GetLinearizedDepth` directly and neither references `DisplayDepth`, so
removing it cost nothing.

**Every existing gate was answering a different question.** All four techniques
compiled: true, it compiled perfectly. `Techniques` and `TechniqueSorting`
agreed, all four enabled: true. No doc cited a superseded hash: true. The
audit reported `AUDIT-OK` with the debug overlay on screen. **A technique that
works exactly as written, doing exactly what it is for, is indistinguishable
from an effect to any check that only asks whether it loaded.** 49 gates, green,
and the player could not see the game.

New gate **G41** `tools/check_shipping_preset.py`: reads each enabled
technique's own source and refuses anything marked as a visualiser or debug
overlay; by shape rather than one hardcoded filename. Proven by restoring the
exact preset that shipped (`rc=1`, names `DisplayDepth.fx`) and the fixed one
(`rc=0`). Preset is now 3 techniques, 763 bytes, and the handoff's gate count
moved 48 -> 49, which G37 caught on the first run: the first gate to object to
any of this.

A correction to this session's own earlier report. It stated that the three
`X4000`-named "variables" no longer exist in the current `SSS.fx`, on the
reasoning that the mangled names `F__SkinGate`, `F__EffectiveSearchSteps` and
`F__EffectiveTapsPerRadius` do not appear literally in the file. That is wrong:
`EffectiveSearchSteps`, `EffectiveTapsPerRadius` and `SkinGate` are all
FUNCTIONS in the current build, and `F__` is FXC's mangling prefix for
functions. The same error was repeated twice more before it was caught by
reading the three functions rather than grepping for their names.

The accurate, narrower statement is that the diagnostics were OBSERVED on the
superseded 45,580 B build, and the current build's warning status is
**UNOBSERVED**, not clean, and not known-dirty either. Each of the three
assigns on every return path and declares every local `const` with an
initialiser, so the `X4000`s are benign flow-analysis notes about the functions
rather than uninitialised state.

The false claim existed only in that report. It reached no file: a delegated
repo-wide sweep for it returned zero locations, and this CHANGELOG was already
correctly scoped.

**Three real false claims, all verified by reading the file.** A delegated sweep
of the repo found them. Each was a claim about the CURRENT build backed by
evidence from the superseded one.

| where | what it said |
|---|---|
| `reshade/SSS.fx:109` | "the 2026-10-03 03:00 run compiled **this shader** in-game and ReShade ACCEPTED it": it compiled the superseded 45,580 B build |
| `reshade/SSS.fx:884` | same error inside the `bSSSDebugMask` `ui_tooltip`: a **runtime string ReShade renders in the overlay**, i.e. wording the player reads |
| `tools/final_audit.py:39` | section-1 banner said "compile-confirmed" while its own section 3 reported rc 2 / not verified for the current build |

Both `SSS.fx` instances were **live in the game folder**: `install_sss.py`
deploys the file byte-for-byte, so the false claim was shipping.

**Why a 48-gate green suite missed all three.** `scope_acceptance_claims.py`
exists precisely to stop unbounded acceptance claims, and its `DOCS` list held
only `docs/HANDOFF.md` and `docs/RESHADE-EFFECTS.md`. The shaders were outside
its reach. `reshade/SSS.fx` is now in `DOCS` with a floor of 2 claims, and the
`CLAIM` vocabulary gained `ReShade ACCEPTED|accepted in-game|has since been
accepted`: without those, the corrected header wording was invisible to the
very gate being widened, which is the "a gate only covers the vocabulary its
author happened to imagine" case the file already warns about. Teeth proven by
three mutations: reverting either claim, or stripping both scope qualifiers,
each turns the gate red; the clean file is green.

**Pointing that gate at a source file made it worthless, and this was the real
finding of the session.** Widening `DOCS` is a new gate, not a bigger old one, and
it had two untested assumptions:

1. Scoping was **per block**: a bound anywhere in a paragraph exempted any claim
   in it. Correct for markdown; a live hole for HLSL, where one blank-line-
   separated block is an arbitrary run of code. Measured, not reasoned about:
   `// this build has not been through ReShade` three lines above an unbounded
   claim, no blank line between them, returned **rc=0**.
2. The first case meant to catch it **was a no-op**. It had a blank line between
   the two halves: exactly what `paragraphs()` splits on, so it passed for the
   trivial reason while its comment claimed the risk was closed. A mutation case
   must be checked for being *different* from the trivial case it replaces.

Scoping is now a forward sentence-scan bounded by a character budget, and **both
orderings of the budget check were wrong before it was right**:

- budget checked **before** the search -> stops on the very sentence carrying the
  bound, flagging correctly scoped prose (`SSS.fx:884`'s bound is the next
  sentence);
- search checked **before** the budget -> accepts a bound inside one oversized
  "sentence" however far away it is, which is what **S10** plants with 40 filler
  lines that never sentence-split.

S10 failed the first version of the fix, which is what exposed it. The budget is
**1200**, set from measurement rather than taste: the longest legitimately
scoped claim has its bound 583 characters forward, at the fourth sentence, and a
sensitivity sweep shows the tree stays green down to 700. 1200 keeps roughly 2x
headroom for future prose without approaching a whole-paragraph sweep, which is
the property that actually matters.

**A separate off-by-one, found by the same probing:** the scan indexed
`para_lines` with `enumerate(claims)`'s counter: the claim's *ordinal* in the
filtered list, not its line offset. With non-matching lines above the claim that
reached **backward** into unrelated text, and `SSS.fx:884` (near the end of a
59-line technique block) was flagged despite being correctly scoped. `idx =
lineno: start` is exact.

Also fixed: the gate's failure summary printed "N unscoped claim(s)" with
`len(failures)`, so a pure coverage-floor regression, which is how a lost
`CLAIM` alternative shows up; was mislabelled as unscoped claims. The two kinds
are counted separately now. A gate that names the wrong failure sends the reader
to fix the wrong thing.

**The offline `fxc` compile is a documented dead end**, now written up in
`RESHADE-EFFECTS.md` as a five-step table. `fxc.exe` exists, and the compile was
taken far enough to show why it cannot stand in for ReShade: it needed the
authoritative `RESHADE_*` values, the 14 `ui_*` blocks stripped, and then
`ReShade.fxh` rewritten four times over; at which point the error moved to
`SSS.fx:488`, `tex2D(ReShade::BackBuffer, ...)`, a DX9 intrinsic **inside the
shader under test**. There is no `/enable-legacy-intrinsics` flag; `fxc /?` has
no such option. A green result there would be a statement about the patched
header. The relaunch is the authority.

Redeployed: **46,385 B, 910 lines, sha16 `a67e06eb176ac81d`**, byte-identical,
false claim gone from the player's folder. Docs re-pinned. `CHANGELOG.md:489` is
present-tense status and was updated; the eight dated `46,146 B` mentions under
2026-10-03 headings are history and were deliberately left alone: the doc-drift
guard discriminates on exactly that distinction, and it caught my first attempt,
which had been too broad.

## 2026-10-03: `scope_acceptance_claims.py`: every acceptance claim must name its build

Editing `reshade/SSS.fx` after the log that accepted it silently invalidated the
scope of that log. Nothing noticed: the artifact guard checks sizes and hashes,
not what a document *claims* about them. So this gate exists: a doc that asserts
acceptance must **bound** that claim, by naming the build it was measured on or
by saying the current build is not yet verified. Either alone is sufficient.

It is deliberately **not** a sentence matcher. The first version listed the exact
sentences it had inserted and reported `SCOPE-FAILED` the moment the prose was
reworded: a check that fails on correct text gets disabled, and then protects
nothing. It asserts the invariant instead.

Three things it refuses to flag, each a case where flagging would be wrong:

- **`CHANGELOG.md` entirely.** It is append-only. "Acceptance is closed" recorded
  what was true when written; rewriting it to satisfy a present-tense check
  corrupts the record. The qualifiers belong in the docs a reader acts on.
- **Exit-code tables.** "VERDICT: ACCEPTED is what `reshade_log_report.py` emits
  under exit 0" documents the tool's contract, not a fact about the build.
- **A build named once per paragraph.** A claim is bounded by its paragraph, so
  the whole preamble counts once rather than demanding a restatement per line.
- **Status-table rows, until it didn't.** The table row
  `| **Compiles in-game** | YES | YES |` asserts present-tense acceptance of the
  current build, and the first version of this check did **not** flag it.
  `Compiles in-game` was not in its vocabulary. A gate only covers the phrasings
  its author happened to imagine, which is why the claim set is now asserted by
  mutation: reverting that row to bare `YES` must fail, and does.

The table row was also made to stop restating a size. It sits two rows above
`| Size / lines | 24,590 B / 578 | 46,146 B / 908 |`, so quoting a historical
size there was redundant, and redundant is how a stale number survives a
hand-refresh of the row that actually owns it. It now states what a reader
needs: GTAO is byte-identical since the accepted run; SSS **has not been
recompiled** since the last edit.

Proved to reject: stripping every bounding statement from `HANDOFF.md` makes it
fail naming three unscoped claims, and it passes again once restored. That test
first appeared to pass vacuously (the removal had silently not matched) which
is why the removal is now asserted before the check runs.

## 2026-10-03: the acceptance claim outgrew its evidence

Correcting the three "UNVERIFIED" lines inside `reshade/SSS.fx` changed the
file, and that quietly turned a true claim into a false one.

**What was true:** the 03:00:24 run proved ReShade ACCEPTED all four preset
techniques. **What is also true:** that run compiled the superseded 45,580 B `SSS.fx`.
Editing it made it 46,015 B and then 46,146 B, redeployed at 04:48, and every
document still said "accepted" as though it covered the current build. The
three `X4000` warnings were inherited from the accepted build, not observed on
this one.

The edit was comments and one runtime string; no shader logic moved, so it is
very likely still accepted. **"Very likely" is not "accepted"**, and blurring
that line is the one thing this session's acceptance work existed to avoid. All
six claim sites now name the build they describe.

**The debug overlay was the worst of them.** The string at `reshade/SSS.fx`
prints in-game, and it is what the user reads when ticking `bSSSDebugMask` to
check the skin gate: the one moment they were told to trust. It read "It
accepted this one on 2026-10-03", where "this one" is the un-recompiled build.
It now states the actual remaining limit and records that **the original reason
for the single-pass compromise is gone**: acceptance was unproven when it was
chosen, and it is proven now, so two-pass is an upgrade worth taking rather
than a risk to avoid. The quality cost of the single pass is still real.

**A near-miss worth recording.** The obvious fix was to teach the doc-drift
guard's history rule the words this prose used, so the six legitimate historical
mentions stopped tripping it. That makes the check bend to fit whatever prose is
written, which is precisely what this session removed. The docs were reworded
instead: "superseded 45,580 B build", and each number moved beside the artifact
it describes so the guard stops mis-attributing a number to the wrong file. The
guard's rules are unchanged.

Redeployed: **46,146 B, 908 lines, sha16 `c264623a34a0591a`**, docs re-pinned.

## 2026-10-03: stale copies of the shader and the docs deleted; SSS.fx corrected

The doc-drift guard only ever read an explicit list of doc paths, so **stale
copies beside the real ones were invisible to it**: `reshade/SSS.fx.bak` (the
superseded 889-line shader, sitting in the directory that feeds deployment),
four `docs/*.bak*` files, three `analysis/re/NAME-TO-RESOURCE.md.bak*`, two
`gates_out*.tmp` and one `tools/_new_checks.py.part`. The `docs/*.bak*` copies
still carried the pre-correction text: `Both are ReShade-UNVERIFIED`, `no run has
yet exercised either shader`: the exact claims this session spent its effort
correcting. All deleted.

**`reshade/SSS.fx` itself made a false claim about its own status**, in three
places: `ReShade acceptance of this whole shader family is UNVERIFIED`. That file
is deployed to the game folder, so the claim shipped. Corrected, but the design
rationale was not reversed. Single-pass was chosen to keep the first launch off a
second host-provided binding path, and that still holds; what changed is that the
single-pass surface is now a **proven** one, which makes the two-pass conversion
a *new* risk rather than a risk reduction. The replacement text says so, so the
next reader is not misled about which way the risk now points. The `ReShade.log:66`
citation inside it was re-checked against the current log and still resolves.

Redeployed (46,146 B, 908 lines, sha16 `c264623a34a0591a`) and the docs re-pinned.
The drift guard earned its keep during this: a hand-written replace chain updated
the sizes but missed two line counts, and **the guard caught both**.

## 2026-10-03: the doc-drift guard was replaced three times and could not fail

The suite reported `45 passed, 0 failed` while `docs/RESHADE-EFFECTS.md` claimed
`45,177 B / 894 lines` for a file that was `46,146 B / 899`, told the reader
"Neither has been run in the game" hours after the run that accepted both
shaders, and carried three further passages asserting the log predated the
shaders. The guard was supposed to catch exactly this.

**It could not, and neither could its replacements.** Three separate defects, all
the same shape: a rule that reports agreement without performing a comparison:

| # | The rule | Why it could not fail |
|---|---|---|
| 1 | "the doc must not contain a value from this stale-list" | A denylist can only catch drift to a value it was **taught**. `SSS.fx` moved to values nobody had listed, so nothing fired. Its own corrected-value field went stale and produced a *false positive* on correct history. |
| 2 | "every value the doc states must equal the file" | Attribution was line-based. Markdown tables carry their meaning in **column position** (a cell reading `24,590 B / 578` never names its shader) so no table claim was ever checked. |
| 3 | the same, after a row-at-a-time table state machine | The state machine set `in_table` *after* the separator row, so the header row never registered and the `File` row was consumed as the header. Checked nothing. |

In every version the script printed `[ok] every size/line/sha matches disk`,
**unconditionally**, and the suite counted it green.

**The fix is the rule's direction, not its coverage.** Positive: every size, line
count and sha16 a doc states for a shader must equal that file. That catches
drift to *any* value. Markdown tables are resolved by a two-pass parse: collect
the block, find the `File` row, build column -> artifact, then check each cell,
because the incremental version broke twice the same way. Lines that quote a
superseded value deliberately ("46,146 B rather than the 44,795 B first
written") are skipped explicitly.

**It is now proved, not trusted.** `tools/test_doc_guard_mutation.py` (gate G37b)
rewrites the documents and requires every mutation to be **rejected**, plus one
history case that must be **accepted**. All five cases were failing: M1-M4 MISS,
M5 passed vacuously: before the rewrite landed. A guard whose own `[ok]` line
cannot be wrong is not evidence; the mutation test is.

**Two smaller instances of the same shape, for the record.** G40 printed
`[skip] ... (absent)` and then `[ok]` for the generator it had not found: a guard
claiming credit for work it did not do; absence is now fatal, and
`tools/enable_depth.py` moved from `~/tmp` (where G40 could not see it) into
`tools/`, and was then **deleted**, see the entry below. And the new mutation gate was first wired into `run_gates.sh` as a bare
`python ...` call, bypassing the `run` wrapper that owns `fail=$((fail+1))`, so a
failing test would still have reported the suite green.

**Also:** `tools/reshade_log_report.py` now prints FXC `X4000` warnings. ReShade
logs a warning on the *same line* as a success (`Successfully compiled ... in
0.084 s with warnings:`), so a check keyed on the success phrase alone reports an
identical verdict for a clean build and for `SSS.fx`'s three. The doc claimed
"zero `unknown technique` warnings": literally true, and concealing.

## 2026-10-03: GTAO and SSS shipped for WWE 2K23; both ReShade-accepted

Two shaders written and installed. Both compile in-game and are accepted;
neither has been confirmed on screen yet.

> The acceptance here is the **2026-10-03 03:00:24** run, and it covers `GTAO.fx`
> as shipped and the **superseded** `SSS.fx`: see the scope note further down this
> entry. It does **not** cover the `SSS.fx` now on disk, and neither does the
> 05:58:46 session; see the 2026-10-04 withdrawal entry at the top.


`install_sss.py` appended to `Techniques=` only, never to `TechniqueSorting=`,
and its own content gate required "lines other than `Techniques` byte-identical"
- which forbade the very line that had to change. The shipped preset therefore
had SSS active but absent from the list the Home tree builds, an effect that
loads without appearing where the user would tick it. `tools/install_gtao.py`
already handled both keys correctly; SSS regressed by not copying its sibling.
It now repairs either key, derives the direction of the repair from the data
rather than printing a literal (which had produced the self-contradictory
"carried Techniques but Techniques did not"), and is exercised by 7 fixtures
against scratch copies (G39). G37 fails if the two keys ever disagree.

**Acceptance FAILED on the first real run, and the cause was a mistake made
earlier in the same session.** Launching the game produced the first
post-shader `ReShade.log` (14,039 bytes, up from 11,656) and it showed all four
effects failing identically:

    ReShade.fxh(91, 5): preprocessor error: invalid expression
    ReShade.fxh(96, 5): preprocessor error: invalid expression

Lines 91 and 96 are `#if RESHADE_DEPTH_INPUT_X_PIXEL_OFFSET` and
`..._Y_PIXEL_OFFSET`, and `ReShade.ini` defined both as `0.0`: added earlier in
this session when depth was enabled. A C preprocessor evaluates `#if` operands as
integer constant expressions, so a float is an invalid expression. Every effect
in the preset died at once, the user's pre-existing colour correction included,
and each was then reported as an "unknown technique" because none had compiled.
ReShade states the rule at `ReShade.fxh:93`: the plain OFFSET names may be
decimal and are deliberately kept out of `#if`; only the PIXEL_OFFSET names are
checked. Both are now integer `0`.

After fixing that, SSS alone still failed, and for a real reason: `tex2D` inside
its tap loop. `tex2D` needs screen-space derivatives, which do not exist inside a
loop bounded by a uniform, so FXC emitted X3570 and then failed with X3511
"unable to unroll loop". Changed to `tex2Dlod(ReShade::BackBuffer,
float4(tuv, 0.0, 0.0))`; explicit LOD, which a post-process wants anyway, and the
same form ReShade.fxh:101 uses. GTAO had no `tex2D` inside a loop, which is why it
compiled while SSS did not.

With that fixed, all four effects compile and the log reports zero
unknown-technique warnings. **Acceptance is closed: VERDICT ACCEPTED, exit 0**: against the
superseded 45,580 B `SSS.fx`. The file has since been re-edited (comments and one runtime string,
no shader logic) and redeployed at 46,146 B, which ReShade has not yet seen.

That also corrects a claim made earlier in the same session, that ReShade "logs
successes not at all", so acceptance was unprovable from the log. It was inferred
from a run in which every effect had failed, which is a broken instrument, not a
measurement. ReShade does emit `Successfully compiled '<path>' in <secs>`. The
helper now asserts on that, and a fixture covers the case that must NOT read as
acceptance: a log that says nothing about our effects.

This is the case for actually launching the thing. Four gates were green, 44 of
44, and the preset's byte-level integrity was verified, none of them could see
it, because the defect was a float in a file the shader checks never opened.
Gate G40 now derives the guarded macro set from `ReShade.fxh`'s own `#if` lines
and fails if any is defined as a non-integer. A hardcoded list would have gone
stale and reported "all clear" for exactly the macros that were broken.

The acceptance helper `tools/reshade_log_report.py` shipped wrong the first
time and was corrected before it was ever run against a real post-shader log. It
asserted that GTAO and SSS each appeared as loaded and that a depth line existed,
reporting INCONCLUSIVE otherwise. Checked against the real ReShade 6.7.3 log and
against the message templates inside dxgi.dll, neither of those lines exists:
the 99-line log has ZERO effect-load lines and ZERO depth lines, ending at
`Recreated runtime environment`. ReShade logs FAILURES loudly, naming the file
(`Failed to create pipeline layout for effect file '%s'!`), and successes not at
all. So the helper would have fired a false alarm on a healthy run and sent the
user after a problem that was never there. It is now one-sided: only a named
failure is a finding, silence is not a shortfall, and the "no failure" exit says
out loud that it is not confirmation. Eight fixtures (G38) cover each branch,
including HEALTHY_BARE: the real log's exact shape, which must return "no
failure" and never a fault.

G37 also grew a gate-count rule. The HANDOFF gate total had gone stale three
times (41 -> 42 -> 43) with nothing checking it; it is now compared against the
number of `run "..."` invocations in tools/run_gates.sh, and both rules have been
mutation-tested.

The SSS size is 46,146 B rather than the 44,795 B first written. A header line
claimed an HDR chain would make the sRGB decode "a no-op in effect"; that is
backwards: `pow(c, 2.2)` on linear values crushes them, so the decode must be
REMOVED, not retuned. Editing the shader invalidated its size and hash, and the
deployed copy silently diverged until `install_sss.py` was taught to sync the
shader as well as the preset. It had been editing only the preset, so on any run
after the first it reported "no change needed" and copied nothing: a tool named
"install" that did not install.

**GTAO**: `reshade/GTAO.fx`, superseded 24,590 B / 578 lines / sha256[:16] `34fa916254fd14d0`,
installed byte-identical. Jimenez et al. 2016 GTAO: thin-slice horizon
integration, bent normal from depth derivatives, two azimuthal directions per
slice, depth-aware denoise. Motivated by the RE finding that 2K23 applies
HBAO/HBAO+/CACAO in `PreDraw_AO` with **no user-facing toggle**: there is no
stock effect to enable and no XeGTAO to fetch, so it was written from scratch.
Cost 28/276/636 fetches per pixel at Low/Medium/High.

**SSS**: `reshade/SSS.fx` superseded 46,385 B / 910 lines / sha256[:16] `a67e06eb176ac81d` (this is what shipped this day and was later superseded on 2026-10-04),
installed byte-identical. Jimenez et al. 2015 separable per-channel radius.
Motivated by the RE finding that 2K23 ships **no** diffusion SSS (67/67
canonical terms at zero across 208 MiB, no SSS node in the 45-node render graph,
no scatter slot among 100 character material parameters) but does ship a
wrap-diffuse translucency term. Cost 32/58/86 fetches per pixel.

**Preset** now reads four techniques with the user's colour correction
preserved: `prod80_01B_RT_Correct_Color, DisplayDepth, GTAO, SSS`. Byte-verified,
no CR inside any value, zero bare LFs. `tools/install_sss.py` is ast-gated and
idempotent.

**No WPatch INI key was added**, deliberately. The game folder is under Program
Files and not writable without elevation; ReShade owns the preset and already
ships a per-effect enable checkbox, which is the option; and a new key breaks
three gates even when correct. See `docs/RESHADE-EFFECTS.md`.

**Three cost-figure corrections.** GTAO's header published 600 fetches/px and
"4K = 2.1G", where 2.1G is 1440p's pixel count and 600 omitted the
bent-normal taps, availability probes and denoise taps. Corrected to 636 and
5.27G in the header, the quality tooltip and cross-checked against
`GTAO-NOTES.md`, which was right throughout.

**Two tool defects found and fixed, both of which had produced confident wrong
answers.** `md.disasm()` halts at the first undecodable byte rather than
skipping it: a whole-section scan decoded 579,315 instructions and stopped,
reporting 0 references where 32 exist. And classifying a reference as a store by
operand position called `cmp qword ptr [rip+X], 0` a write. Fixed with
`md.skipdata` and `op.access`, with a control that includes a known **read** so
it can discriminate. Re-derived census: 30 loads / 2 stores, agreeing site by
site with `regsites.py`'s byte-regex finder, which means section 18's original
"29 loads / 2 stores" was correct and the 22 that first appeared was the
artifact, not a correction. Recorded in `analysis/re/NAME-TO-RESOURCE.md` section 20
round 4 and section 21.

> **Wave-label collision, noted 2026-10-03 so nobody diffs the wrong pair.**
> The `## wave 36 (2026-10-02)` entry below records a **192,000-byte** artifact,
> sha256[:16] `b1e60be62516e29b`, build id `0xbe565b3b`, 411 selftests. But
> `docs/HANDOFF.md` section 1 attributes the **196,608-byte** artifact, sha256[:16]
> `168370e57bb08a71`, build id `0xb0905e53`, 444 selftests, to **wave 36 as
> well**. Both cannot be wave 36. The 196,608 / `168370e57bb08a71` build is the
> live one: it is what `build.sh` produces today (re-run 2026-10-03: BUILD-OK,
> 444 selftests, `ALL-STATIC-GATES-PASSED`, 41 gates) and what
> `tools/check_deploy_state.py` reports as deployed. The changelog's wave-36
> paragraph is the stale attribution. Nothing was renumbered here because the
> changelog is an append-only history and the collision predates this entry;
> the fix is to re-label the changelog entry, not to overwrite it.

## wave 36 (2026-10-02): "the signature oracle was right for eight waves and nobody had to act on it"

Artifact: `build/WPatch.asi`; 192,000 bytes, sha256[:16] `b1e60be62516e29b`, build id `0xbe565b3b`, 411 selftests.

All of this is post-crash work on 2026-10-02. Wave 35 fixed the crash; wave 36 asks why a
tool that had already reported the bug was allowed to stay quiet, and answers it.

### W36-01: a second latent ABI defect, in the path this whole project is for

`WP_HEAP_CPUH_FN` / `WP_HEAP_GPUH_FN` were declared `(heap, out)`. The compiled SDK
branch returns the handle **by value**:

```cpp
#if defined(_MSC_VER) || !defined(_WIN32)
    virtual D3D12_CPU_DESCRIPTOR_HANDLE GetCPUDescriptorHandleForHeapStart( void) = 0;  // d3d12.h:5775
#else
    virtual D3D12_CPU_DESCRIPTOR_HANDLE *GetCPUDescriptorHandleForHeapStart(
        D3D12_CPU_DESCRIPTOR_HANDLE *RetVal) = 0;                                       // d3d12.h:5777
#endif
```

`build.sh:72` builds `-target x86_64-pc-windows-msvc`, so `:5775` is what the compiler
sees and `:5777` is dead text for us. Each handle is one `SIZE_T`: 8 bytes, asserted at
`d3d12.cpp:109-110`, and the MSVC x64 ABI returns a struct of size 1/2/4/8 **in RAX**.
There is no hidden buffer at that size.

So the callee ignored the pointer, `srv_cpu` kept its initialiser `{ptr = 0}`, and every
descriptor handle in the pass is that value plus a stride: meaning
`CreateShaderResourceView`, `CreateUnorderedAccessView` and `CreateConstantBufferView`
were each handed a handle counted from **NULL**. This is the descriptor path the GTAO/SSS
work exists to use, dormant only because dispatch has never run.

The comment above the typedef asserted the opposite and was wrong: *"Both return a handle
BY POINTER; the out-parameter form is the SDK's"*. True of `:5777`, false of the branch
we compile.

The contrast with wave 35 is the lesson. `GetDesc`'s 56-byte struct **does** take a hidden
buffer; these 8-byte handles do not. Opposite sides of the same threshold, and the two
declarations read alike unless you notice which `#if` branch you are looking at.

### G34 is now a gate

It was a report for eight waves. The reasoning that demoted it (W29-09) was checked rather
than argued with, and all three of its grounds are now addressed:

| W29-09's objection | Status |
|---|---|
| `(Out*, This)` can never type-match a by-value return | Those typedefs were **deleted** in wave 35, not renamed. Nothing can mismatch on them. |
| the descriptor creators pass a surplus stride index | Already gone before this wave: `WP_DEV_CREATESRV_FN` / `WP_DEV_CREATEUAV_FN` have reported OK against `d3d12.h:9058` and `:9063` since. |
| `CreateDescriptorHeap` arity | A **type-naming** difference, not an ABI one: SDK returns `ID3D12DescriptorHeap*`, ours `void*`, one pointer in RAX either way. It is the single named entry in `EXEMPT`. |

The exemption list is named rather than pattern-matched, printed on every run, and **an
exemption that stops being needed is itself a failure**: otherwise the list rots into a
hole. The verdict moved out of `main()` into a pure `classify()` so every branch is
testable, and G34b (`tools/negtest_w27_sig_oracle.py`) plants a dropped trailing `u32` into
a **copy** of `d3d12.cpp` and requires a non-zero exit naming the typedef.

### Two sentences of mine that were wrong, corrected in place

**`(out, self)` is not the correct `GetDesc` order either.** Wave 35's notes, this
comment, and the reconstructed W29-08 row all carried it. The game's own call site settles
it, re-disassembled here rather than quoted:

```
141b31263: movq (%rdi), %rax        ; vtable
141b31266: leaq 0x98(%rsp), %rdx    ; RDX = the 56-byte destination
141b3126e: movq %rdi, %rcx          ; RCX = this
141b31271: callq *0x50(%rax)        ; slot 10 = ID3D12Resource::GetDesc
```

`this` is in RCX and the destination in RDX, so the hand-written order is `(self, out)`.
The "hidden buffer goes first" rule belongs to **free** functions. Two mutually-wrong
repairs is precisely why the calls were removed rather than re-ordered.

**The oracle's typedef regex could not see a tagged return type.** `struct
D3D12_CPU_DESCRIPTOR_HANDLE` is two tokens where the pattern allowed one, so fixing the
typedef made the typedef *vanish* from the oracle and it failed with `ORACLE-FAILED`. That
is the third time this one pattern has hidden a typedef instead of checking it, and every
time the symptom was "the TU does not compile". The prefix is now optional, so it widens
coverage without introducing a new match.

### G36: the findings ledger had no structural check, and one row had silently lost its verdict

`docs/FINDINGS-LEDGER.md` is where decisions are recorded, and nothing validated it. W29-08's
row ended mid-word at `and a s`, with 4 of its 6 columns, no confidence, and **no state
cell**. W29-05 records the mechanism: the edit which inserted W29-08 *"briefly deleted"*
W29-05. The same edit truncated W29-08; only one of the two was noticed.

The lost half is the whole failure chain. With no state cell a reader cannot see the
finding was ever adjudicated, so it was "fixed" by reversing the arguments to the other
wrong order. G36 (`tools/check_findings_rows.py`) now fails on any row that does not
terminate with `|` or does not carry its header's cell count, and G36b proves it can fail
by planting the one bug that made it vacuous: a `strip("|")` separator test that matched
no header at all while still naming the right defect on the real ledger. On first contact
it found a second unrecorded defect: section C's header declared 4 columns while its row
supplied 5.

### W36-02: the test host had been dying on every build, and nothing noticed

`wp_gfx_census_dump`'s descriptor-source line carried **eight format specifiers and
seven arguments**:

```c
"%scensus: descriptor source - %u ... %u map entr%s%u/%u%s. ..."   // 8 specifiers
WP_GFX_LOG_TAG, from_map, from_getdesc,
g_resdesc_n, (g_resdesc_n == 1u) ? "y, " : "ies, ",
(u32)WP_GFX_RESDESC_SLOTS,                                          // 7 arguments
```

`%u map entr%s%u/%u%s` wants entry count, singular/plural, **filled count**, cap, and
cap-reached wording. The filled count was never passed. `wp_vformat` walked one
argument past the end and dereferenced it as the trailing `%s`: STATUS_ACCESS_VIOLATION,
every build, since the line was written. The census summary ended one line early and the
descriptor-source text **had never once appeared in any log**.

Three things hid it, and any one of them would have:

| | |
|---|---|
| `build.sh` | echoed `testhost exit: $?` and **discarded it**: the log accounting cannot see a process that died after writing it |
| gate G6d | the gate that reads this exact summary is registered **ALLOWED TO MISMATCH**, so a truncated summary was not a failure |
| the formatter | the crash happens *inside* it, so the missing line leaves no trace of its own absence |

Found by bisecting the exit code with temporary `ExitProcess` probes: `ExitProcess(7)`
as the first statement of `main` was clean, after `wp_selftest_run` clean, before
`wp_gfx_census_dump` clean, immediately after it `-1073741819`. Fixed by supplying the
missing argument; the line now reads `0 map entries, 0/32768` and `testhost` exits **0**.

**`build.sh` now fails on any non-zero `testhost` exit.** That is the real fix: the code
was always meaningful in intent and was simply never read.

Known remaining gap, recorded rather than closed: `wp_logf` is a custom formatter, so
clang's `-Wformat` says nothing about it and this class of defect has no static check.
Writing one that counts specifiers against arguments across a multi-line call is
fragile enough that a wrong version would false-fire; the honest position is that it is
unchecked, and `build.sh`'s exit-code gate is what currently covers it.

## wave 35 (2026-10-02): "the build I shipped this morning crashed the game on boot"

Artifact: `build/WPatch.asi`; 192,000 bytes, sha256[:16] `8a06474b7ddb78b1`, build id `0xcc547189`.
Previous: `0x35945d09`; **the build that crashed; it is kept, not deleted.** Selftests: 411 (407 + 4 new).

### The finding: one call, two arguments the wrong way round

WER captured two full dumps from the crashing boot
(`analysis/crashdumps/WWE2K23_x64.exe.4696.dmp`, `.14536.dmp`). Both faults are
one instruction in the game's own code:

```
0x141b31263  mov  rax, [rdi]
0x141b31266  lea  rdx, [rsp + 0x98]
0x141b3126e  mov  rcx, rdi
0x141b31271  call qword ptr [rax + 0x50]    ; slot 10 = ID3D12Resource::GetDesc
```

| boot | RIP | fault |
|---|---|---|
| 12:16:25 | `0x0` | execute at NULL; `[rsp] = exe+0x1b31274`, the return address 3 bytes past this call |
| 12:16:46 | `exe+0x1b31271` | read of `0x56` = `6 + 0x50`, because `[rdi]` was the integer **6** |

Twelve instructions earlier the engine called slot `0xa0/8 = 20`.
`CreateRenderTargetView`: with `pDesc = NULL`, and that call is the **RTV hook**
in `gfx_hook_create_rtv`. So the engine acquired the resource, ran our hook, and
three instructions later dereferenced a word that our hook's body had changed.

The census reached `GetDesc` through a typedef that has the arguments backwards:

```c
typedef void (__stdcall* WP_CENSUS_GETDESC_FN)(D3D12_RESOURCE_DESC* out, void* self);
((WP_CENSUS_GETDESC_FN)slot)(&sd, resource);      // RCX = &sd, RDX = resource
```

and the real method is the other way round, in both authorities that matter:

```c
// Windows Kits 10.0.26100.0 d3d12.h, ID3D12ResourceVtbl
D3D12_RESOURCE_DESC *(STDMETHODCALLTYPE *GetDesc)(ID3D12Resource * This, D3D12_RESOURCE_DESC * RetVal);
```

The return-size rule: a >8-byte by-value return takes a hidden buffer in RCX:
is about **free** functions. For a virtual **member** function MSVC x64 keeps
`this` in RCX and passes the caller's out-pointer in RDX, which is exactly what the
shipped game does (`mov rcx, rdi` / `lea rdx, [rsp+0x98]`). So the callee was
handed `this` = a **zeroed** 56-byte stack local and `RetVal` = the live resource,
and wrote 56 bytes of whatever it derived from those zeros over that resource,
vtable pointer included. `[rdi]` then read `6`: the first dword of that garbage,
and `6 + 0x50` is the faulting address, exactly.

### This is recorded in the project's own ledger, and was "fixed" the wrong way

`FINDINGS-LEDGER.md` W29-04 cites this very line as *"a reversed `GetDesc` argument
order, since fixed"*, and the wave-33 entry below repeats that the two faults at
that line are **independent**. Both statements are right, and together they are the
whole story: the reversed order was found, and fixing it moved the arguments to
`(out, self)`; **still reversed**, now with a comment claiming it had been
verified. Wave 33 corrected the vtable subscript on that same line, which is what
made the guard pass, which is what let the call run for the first time in this
project's history.

### Why 407 selftests and a green gate run missed it

Two independent reasons, and removing either would have caught it:

1. **The call could not run.** The comment recorded that it *"has never fired only
   because the guard refuses BEFORE the call"*. Wave 33 fixed the subscript, the
   guard started passing, and the call executed for the first time ever.
2. **Nothing tested the branch.** `gfx_census_record_creation` was `static` and no
   fixture reached it; the 30 `gfx_census_*` checks all drive
   `wp_gfx_census_line`, a pure string formatter upstream of the defect.

The comment's *"Verified by reading generated assembly rather than by reasoning
about the return-size rule"* is the part that should worry a reviewer: it verified
a synthetic caller of the **by-value** form and generalised to a member call,
where the two disagree.

### The fix: there is no call

The arguments are **not** re-ordered. Re-ordering is the change that passes the
arity gate, the selftests and every other check in this tree and is still wrong,
and this defect is the fourth instance of that shape in this file. Instead
`gfx_census_record_creation` now refuses: it counts `desc_failures` and
`unresolved`, logs the refusal through the existing diagnostic, and returns.

What that costs is stated rather than glossed: a resource the engine committed
through the hooked `CreateCommittedResource` is still described from the
creation-time map, and that is the set whose formats G6d needs. Only a resource
this module never saw created goes undescribed, and for that case `from_getdesc`
now reads a constant zero: an honest number instead of one produced by a call
nothing verified.

### The test, and proof it has teeth

`gfx_census_record_creation` is no longer `static`, for the same reason
`g_real_create_committed` is not. Four checks drive it with a synthetic
COM-shaped resource whose GetDesc slot is a **counting stub**:

- `census_never_calls_the_getdesc_slot`: the stub's call count is 0
- `census_map_miss_is_counted_as_unresolved`
- `census_map_miss_is_counted_as_a_desc_failure`
- `census_test_leaves_no_counter_moved`

The last one exists because `wp_d3d12_selftest_run` runs **in-process inside the
real game** (the shipped boot log carries these same check names) so a counter
left moved becomes a fabricated line in the census summary of every session. That
summary is the artefact G6d reads, so the test restores what it moves via
`wp_gfx_census_restore_counters` and then asserts it did.

Negtest: restoring the call verbatim turns all three behavioural checks RED and
fails the build with `BUILD-FAILED (selftest)`, rc=1. The fix restored afterwards
returns 411/411.

Gate G2 rejected this test twice while it was being written: first a hand-typed
`10u` for the slot, then `((void**)obj)[0]`. Both refusals were correct: a
hand-typed index is exactly how this defect class starts, and the slot is now
named by `WP_IDX_ID3D12RESOURCE_GETDESC` from the generated header.

### The oracle reported this defect, and was ignored

Worth stating plainly, because the record as first written was kinder to this
project than the evidence allows.

The signature oracle did **not** pass these typedefs. `WP_SIG` compares
`ret_is_void` alongside arity (`tools/w27_sig_oracle.cpp:74`) and sets `rc = 1`
when they differ (`:86`). `ID3D12Resource::GetDesc` returns
`D3D12_RESOURCE_DESC` by value, so the SDK side is "not void"; both typedefs
returned `void`, so ours was "void". They differed, the row printed **MISMATCH**,
and the TU exited non-zero.

What happened to that verdict is the actual failure. `tools/w27_sig_oracle.py`
collects mismatching rows into `diffs`, **prints them, and returns 0**: it
returns non-zero only when the TU fails to compile (`:277-281`, `:285-288`).
That is W29-09's judgement: *"a blanket automated signature verdict is unsound
for this ABI"*: implemented exactly as recorded. The consequence is the part
that matters: **a correct report that nobody is required to act on protects
nothing.** The `MISMATCH` sat in the tool's output, the typedefs stayed, and the
next boot crashed the game.

The arity the oracle checked was never the fault, both had two parameters. The
return type was, the two sides disagreed, and the gate had the right answer with
no enforcement behind it. Wave 29-04 had already recorded the reversed argument
order at this line and closed it; the oracle then held a second, independent
piece of evidence against the same typedef, and that too went unread.

So the durable lesson is not that signatures can be self-consistent and still be
wrong. It is that a demoted gate is not coverage, however correct its output is.

### Two claims of mine that the evidence refuted

Recorded because both were stated with confidence and both were wrong:

- **"No dump exists."** WER `Disabled=1` suppresses report *submission*, not
  LocalDumps. `LocalDumps\WWE2K23_x64.exe` was already configured and had written
  all three dumps; my query read *values* on a parent key that has only subkeys
  and printed blank. `DumpCount=3` had rotated one crash away: raised to 10.
- **"The descriptor was not written over the object."** I read the object's first
  56 bytes out of the dump, saw `Dimension=6` and `Format=0x62a8`: neither a
  legal value, and concluded no write had happened. The write *had* happened; it
  wrote garbage, precisely *because* it read from the zeroed buffer. The bytes
  were the evidence, and I drew the opposite conclusion from them.

### The same call, four more times: in the path this whole project is for

The census fallback was one instance. `wp_gfx_dispatch` carried **four** more,
all transposed the same way, and I found them one at a time rather than by
searching for the shape, which is itself the lesson:

| site | call | found by |
|---|---|---|
| `d3d12.cpp:3159` | `src_getdesc(&sd, d->src[0])` | reading, while fixing the census |
| `d3d12.cpp:3245` | `dst_getdesc(&dd, d->dst[0])` | reading, while fixing the census |
| `d3d12.cpp:3281` | `dst_getdesc(&drd, dres)` | reading, while fixing the census |
| `d3d12.cpp:3203` | `src_getdesc(&rsd, res)` | **the compiler**: `use of undeclared identifier 'src_getdesc'` |

The fourth is the one worth remembering. I had removed three and rebuilt
confidently; the build failed on a name I had not noticed I was still using.
A compiler is a better detector of "you left one of these" than reading is,
because it has read the whole file.

So the module went from **five** transposed `GetDesc` calls to **zero**, and
`grep -E "src_getdesc\(|dst_getdesc\("` over `src/d3d12/d3d12.cpp` now matches
nothing but one comment.

Dispatch cannot simply refuse the question the way the census does: it needs
the real `DXGI_FORMAT` to build an SRV/UAV descriptor, and a guessed format is
the *wrong-image* class: the driver accepts the view and the shader reads the
wrong bytes. So dispatch now reads the descriptor from the **creation-time map**,
which is where the engine already put it, and **refuses** the dispatch if the map
does not hold that resource. A miss is a refusal with a named reason, not a
plausible-looking wrong descriptor.

The oracle rows for both typedefs were removed with them, and the oracle's own
docstring paragraph that justified `(out, self)` is corrected in place rather
than deleted: it is the wrong reasoning that made the wrong fix survive review,
and leaving it would let the next reader restore it.

### Not covered

`wp_gfx_dispatch` still has never run. Every defect fixed today in it was found by
reading it against `d3d12.h`, and the signature oracle that reports on it still
reports rather than fails.

## wave 34 (2026-10-02): "the constant buffer view described nothing"

Artifact: `build/WPatch.asi`; 191,488 bytes, sha256[:16] `349f1848076bc03d`, build id `0x35945d09`.
Previous: `0x3094d4f4`. Selftests: 407 (unchanged; see below why not).

### The finding: the same defect class a third time, in the one function that has never run

The signature oracle reports `WP_DEV_CREATECBV_FN` as `ours(arity=5) sdk(arity=2)`.
The `+1` is a counting convention: the oracle counts the SDK's C++ `virtual`
declaration, which has no implicit `This`, against ours, which spells it `dev`.
That part is noise. **The rest was not.**

The SDK's `CreateConstantBufferView` takes three parameters:

```c
virtual void STDMETHODCALLTYPE CreateConstantBufferView(
    _In_opt_  const D3D12_CONSTANT_BUFFER_VIEW_DESC *pDesc,
    _In_  D3D12_CPU_DESCRIPTOR_HANDLE DestDescriptor);
```

(Verbatim from d3d12.h:9054: the entry returns **void** and takes two
parameters. An earlier draft of this entry quoted it as returning `HRESULT` with
a `This` first argument, which is the C++-interface shape rather than the
declaration; the corrected typedef below matches the declaration.)

The typedef declared five, and the call filled them with the wrong things:

```c
mk_cbv(dev, g_rt.upload, sizeof(struct WpGfxParams), cbv_cpu, WP_GFX_SRV_COUNT);
//     This  pDesc = a RESOURCE   DestDescriptor = the number 256
```

So the driver built a constant-buffer view from a resource pointer and was
handed the integer 256 as a destination descriptor handle. `buffer`, `size` and
`index` are not parameters of this method at all.

**And a second defect, visible only because the first was being fixed:** the whole
block sat *inside* the UAV `for` loop, so the CBV was created once per UAV slot
and the same descriptor handle was rewritten `WP_GFX_UAV_COUNT` times.

### Why it survived

`wp_gfx_dispatch` is deliberately unfired (the log says so on every boot) so no
runtime evidence could ever exist for it. The oracle that could have caught it
**reports rather than fails**, on the recorded finding W29-09: *"a blanket
automated signature verdict is unsound for this ABI."* That judgement is still
right, and it is also precisely why this survived: a report nobody blocks on is
not coverage. The `CreateCommittedResource` scramble got through the same way,
and that one killed the game.

The fix: the typedef is the SDK's three parameters, the call builds a real
`D3D12_CONSTANT_BUFFER_VIEW_DESC` (declared in `d3d12.h` for the first time, with
a size and offset assert), and the block sits after the loop it was inside.
`BufferLocation` is `g_rt.upload_mapped`, not the resource: for a buffer in an
UPLOAD heap the GPU address *is* the mapped CPU address.

### The same shape, twice more: and removed rather than documented

`WP_DEV_CREATESRV_FN` and `WP_DEV_CREATEUAV_FN` each declared a trailing `u32
index` the SDK entries do not have, and each call site passed the loop counter
into it. That one *was* harmless: the surplus landed in a register or stack slot
the callee never reads. But it is harmless only while the surplus stays last, and
nothing enforced that, which is exactly why the CBV defect above was not
caught by anything resembling a check. A phantom argument in a signature that
looks correct is the same hazard as a wrong one, so it is **removed**, not
documented: a documented wrong signature is still a wrong signature.

All three now match `d3d12.h` verbatim, and the signature oracle, which was not
edited: reports `OK` for `WP_DEV_CREATECBV_FN`, `WP_DEV_CREATESRV_FN` and
`WP_DEV_CREATEUAV_FN` where it previously reported `MISMATCH` for all three. That
is the tool's own verdict, not an edit to the tool.

### Still not covered

This function has now been read against `d3d12.h` and has still never run: no
selftest calls `wp_gfx_dispatch`, and nothing offline substitutes for a dispatch.
Three of the five defects fixed today were invisible to every gate, and all three
were found by reading it against the SDK.


## wave 33, final build (2026-10-02): "the shipped artifact is 0x3094d4f4, not 0x367e81d2"

Artifact: `build/WPatch.asi`; 191,488 bytes, sha256[:16] `7ea587d1e48aa6fe`, build id `0x3094d4f4`.
Supersedes the wave-33 entry below, which named `0x367e81d2`. Selftests: 407.

**No code path changed between the two.** The size moved 190,976 -> 191,488 because
gate G3b's explanation of the subscript defect was added to the census summary's
own log text (see below). That summary line is what the next reader consults to
tell "the fix worked" from "a new fault appeared", and it still explained a
non-zero `GetDesc` count by *the refused vtable slot*, which is no longer
refused. Left as it was, the first clean boot would have printed a number
nobody had ever seen, wrapped in an explanation pointing at a defect that no
longer exists.

Adding that text put the literal wrong spelling inside a **string literal**, and
G3b failed on it. The gate was right and the gate was wrong to be that way: a
lint that cannot quote its own subject gets deleted rather than obeyed. G3b now
strips string and char literals as well as comments, with escape handling, and
was re-proven in both directions: passes with the bug quoted in prose, still
red on one real site out of sixteen.


## wave 33 (2026-10-02): "every vtable read in the module was reading the object"

Artifact: `build/WPatch.asi`; 190,976 bytes, sha256[:16] `19023c136591ef50`, build id `0x367e81d2`.
Previous: `0xc5be4070` (wave 32, the crash fix). Selftests: 407 (unchanged; see below why not).

### The finding: `((void***)obj)[N]` subscripts the object, not the vtable

Sixteen sites in `src/d3d12/d3d12.cpp` read a COM vtable like this:

```c
((void***)resource)[WP_IDX_ID3D12RESOURCE_GETDESC]    // WRONG
(*(void***)resource)[WP_IDX_ID3D12RESOURCE_GETDESC]   // RIGHT
```

In C, `((void***)obj)[N]` is `*(void**)(obj + N*8)`: it reads the (N+1)-th
pointer-sized word **of the object**. A COM object holds a *pointer to* its
vtable at word 0; the entries live at `*(void***)obj + k`, a different address
entirely. The module already had the correct form 150 lines away, in
`gfx_patch_slot` (`:1455`, `void** vt = *(void***)obj;` then index `vt`), which
is why the defect survived every review: the right answer was on the same screen.

### What it cost, and why 614,607 refusals were never a driver fault

On the live census path (`:1301`) this made the census **unable to describe a
single resource through `GetDesc`**. Every lookup read a non-code field of a
driver-owned object, `wp_gfx_slot_ptr_ok` refused it, and the diagnostic logged
the slot index and the object pointer: printing *"ID3D12Resource slot 10
(GetDesc) holds %p, module %s"* and so telling the reader the **driver** was at
fault. The driver was fine. That is the 614,607-refusal log
(`analysis/boots/WPatch-20261001-123138.log`) and the standing
`FINDINGS-LEDGER.md` hypothesis that "the pointer handed to the census is not an
ID3D12Resource at all (a wrong ABI read)". That hypothesis is **closed**: it was
this subscript, and it was a wrong *subscript*, not a wrong object.

The other fifteen sites are the same defect inside `wp_gfx_dispatch`, dormant
only because dispatch is deliberately unfired, and dispatch is what the
GTAO/SSS pass needs. Enabling the pass on this code would have dispatched
through fifteen garbage function pointers.

### Why 407 selftests stayed green

Nothing faulted. `wp_gfx_slot_ptr_ok` refuses a non-executable pointer, so the
indirect call never happened and the guard contained every occurrence. That is
exactly why no test could see it: **a check asserting the guard refuses passes
on the broken line too**, because the guard refuses either way. The test would
have had to compare the read against the vtable, and no selftest called
`gfx_census_record_creation` at all: the 30 `gfx_census_*` checks all test
`wp_gfx_census_line`, a pure string formatter upstream of the defect.

### The fix, and the gate

- All sixteen corrected. The object expression is unchanged at every site; only
  the dereference was added.
- **New gate G3b** (`tools/w27_check_vtable_subscript.py`) rejects the spelling
  anywhere in the module. A selftest can prove one site is right; only a lint
  stops the seventeenth from being written, and the correct form already sitting
  beside sixteen wrong ones is the proof that it recurs. Comments are stripped
  before matching, so the module and the gate can quote the bug without tripping
  it: the usual way a lint like this becomes unbearable and gets deleted.
- Proven to have teeth: reverting **one** site of sixteen fails the gate, naming
  the file, line and text.

### Age

**Long-standing, and it pre-dates wave 30**: it is not a regression from the
census work. `FINDINGS-LEDGER.md` W29-04 cites `:1300-1317` as the site of an
*earlier, separate* ABI defect at the same line (a reversed `GetDesc` argument
order, since fixed). The wrong subscript sat at that same line and that audit
missed it; the two faults are independent. Wave 30's descriptor map actually
**reduced** this bug's reachability, because map hits bypass the read entirely.
The census got quieter, not correct.


## wave 32 (2026-10-02): "wave 31 crashed the game on boot"

Artifact: `build/WPatch.asi`; 190,976 bytes, sha256[:16] `e88f821a782a6d75`, build id `0xc5be4070`.
Previous: `0xcd9e7d95`; **the build that crashed; it is kept, not deleted.** Selftests: 407 (396 + 11 new).

### The finding: a right COUNT and a wrong ORDER, which no arity check can see

Wave 31 deployed and crashed WWE 2K23 on boot. WER captured two 1.35 GB full
dumps; with no debugger on the machine, `analysis/scratch/w27/crash_minidump.py`
parses the minidump exception stream directly and reports:

```
STATUS_ACCESS_VIOLATION: READ of address 0x0000000000000000
RIP = WWE2K23_x64.exe + 0x23d60d      (the GAME's code, not WPatch)
rcx = 0x0        <- the null being dereferenced
rax = 0x80070057 <- E_INVALIDARG, already returned
```

`rax` holding a fresh `E_INVALIDARG` beside a null dereference says the engine
called something, was refused, and used the result anyway. The culprit is
`gfx_hook_create_committed`, and it had **two** faults that had to be present
together:

1. **The parameter order was wrong.** The SDK (Windows Kits 10.0.26100.0
   `d3d12.h:9438`) is `(This, pHeapProperties, HeapFlags, pDesc,
   InitialResourceState, pOptimizedClearValue, riidResource, ppvResource)`.
   The hook declared `(dev, heap, desc, clear, alloc, heap_flags, riid, out)`:
   the **count was right and the order was not**, and it carried a
   `D3D12_RESOURCE_ALLOCATION_INFO*` this method does not have at all (that
   parameter belongs to `CreatePlacedResource`). Forwarding therefore handed the
   driver `HeapFlags = <a pointer>` and `pDesc = <pOptimizedClearValue, usually
   NULL>`, and the driver answered `E_INVALIDARG`.
2. **The hook returned `void`.** It computed `hr`, tested it, and threw it away,
   so the engine received whatever the last call left in RAX. It never saw the
   failure, believed the call had succeeded, and dereferenced a resource it had
   never been given.

### Why 396 passing selftests missed it

Gate G34 had "fixed" this typedef once already, and the way it fixed it is the
whole story: it compared the parameter **count**, found six where the SDK has
eight, added the two missing parameters **in the wrong places**, and left the
fabricated `alloc` in place. It turned a six-parameter bug into an
eight-parameter bug, and every count-based check stayed green: twice.

The same scrambled signature also existed in a **second copy** in the dispatch
path (`WP_DEV_CREATECOMMITTED_FN`), which casts device slot 27: a slot that now
holds the hook. That copy was dormant only because dispatch is unfired, and
would have fired the moment the GTAO/SSS pass was enabled. It is now an **alias**
of the hook's typedef rather than a second declaration, so the two cannot drift
apart again.

### The fix, and the test that would have caught it

- Both typedefs and both call sites now match `d3d12.h:9438` exactly.
- The hook returns `HRESULT`, with `hr` hoisted above the barrier: the barrier
  macro expands to `__try {`, so anything declared inside it is out of scope at
  the `return`.
- 11 new checks in `test_committed_forwarding` swap in a stub that **records
  which value arrived in which slot** and assert each of the eight against the
  SDK's order. The stub is typed from `d3d12.h`'s own independent declaration,
  not the production typedef, so it cannot agree with a broken hook by
  construction. Asserting the return value also makes a re-introduced `void`
  return a **compile error** rather than a quiet pass.
- Proven to have teeth: swapping the two type-identical `u32` parameters
  (`heap_flags` / `initial_state`) compiles cleanly and produces two named
  failures; `committed_slot3_HeapFlags_is_a_u32_not_a_pointer` and
  `committed_slot5_InitialResourceState_is_a_u32`, and fails the build. Swapping
  two *pointers* of different struct types is caught by the compiler outright;
  the two `u32` scalars are the case only a test can see.


## wave 31 (2026-10-02): "the SRV table was described from slot 0's format"

Artifact: `build/WPatch.asi`; 190,464 bytes, sha256[:16] `5b2ddb01724ca728`, build id `0xcd9e7d95`.
Previous: `0x3b60755e`. Selftests: 396 (unchanged; see below why).

### The finding: one GetDesc, hoisted out of the loop, describing every entry

`wp_gfx_dispatch` builds an SRV descriptor table and a UAV descriptor table for the
incoming SSS/gbuffer resources. Both loops called `GetDesc` **once** on
`d->src[0]` / `d->dst[0]`, then handed the single resulting `Format` to every entry:

```c
// before
void* res = (i < d->src_count) ? d->src[i] : d->src[0];
GetDesc(res, &sd);                 // slot 0's format, for every slot
srv_desc.Format = sd.Format;
```

`t_input0` is a **four-entry SRV table** (SSS), and its members are not the same DXGI
format. So entries 1..3 were described with slot 0's format. The driver accepts those
views: it is not a validation error, it is a *valid* descriptor pointing at a
differently-typed resource. The shader reads from it. This is the **wrong-image**
class of failure, not the refusal class the rest of the module is built to produce,
and it would have surfaced as coloured garbage in the SSS composite rather than as
anything diagnostic.

The UAV table had the same shape at lower risk: both UAVs are `RWTexture2D<float4>`.
Both were fixed, because fixing only the SRV side would have left the identical
assumption sitting one function away.

### What changed

Each loop now takes the resource **per slot** and describes it from its own
descriptor; `gfx_srv_dim` / `gfx_uav_dim` moved inside the loops, so a source with no
view is refused per entry rather than once on slot 0. The descriptor structs are
pre-zeroed before `GetDesc` (the same rule `sd` and `dd` already followed) because
the struct is passed to a **foreign** `GetDesc`, and a partial write would leave the
remainder reading stack. The old `if/else` collapsed to a single path, since `res`
already resolves the slot-0 fallback.

### Why the selftest count did not move

396 before, 396 after, and that is the honest result rather than a missed test. The
suite asserts *refusal with no device present*, which is correct behaviour and
exercises none of the descriptor path. `wp_gfx_dispatch` is called from nowhere, no
dispatch has ever run, so this change is verified by the build and by reading, **not
by execution**. A test here would assert against a stub.

### Why it was fixed now rather than recorded as pending

I first wrote this down as a known defect, on the reasoning that the path has never
executed and its first execution would be the boot. That reasoning failed on its own
terms: because dispatch is never called, the change carries **no** risk to the
shipped artifact, and the fixed code is strictly safer; it refuses on a bad
dimension per entry instead of writing a plausible-looking wrong descriptor. Leaving
a known wrong-image bug in place to be discovered by a future boot is not a
conservative choice.

## wave 30 (2026-10-01): "the census was asking a question the engine had already answered"
Artifact: `build/WPatch.asi`; 188,928 bytes, sha256[:16] `ddc758382980b37a`, build id `0x9df6cc76`.
Previous: `0x500ff5ce`. Selftests: 396 (was 363).

### The finding: `CreateCommittedResource` was declared with six parameters against the SDK's eight

This is the one that matters, and gate G34 found it, not review, and not a boot.

`WP_DEV_CREATECOMMITTED_FN` matched the shape a caller would *want* rather than the
shape the SDK declares:

```c
typedef HRESULT (__stdcall* WP_DEV_CREATECOMMITTED_FN)(void* dev,
    const struct D3D12_HEAP_PROPERTIES* heap, const struct D3D12_RESOURCE_DESC* desc,
    const struct D3D12_RESOURCE_ALLOCATION_INFO* alloc, const WpGuid* riid, void** out);
```

The real `ID3D12Device::CreateCommittedResource` takes eight, inserting
`pOptimizedClearValue` after `pResourceDesc` and `HeapFlags` before `riid`. On x64
arguments are passed positionally, so omitting two does not merely lose two: it
shifts every argument after them. The one live call site was passing
`&WP_IID_ID3D12Device` where `pAllocationInfo` belongs, and `&g_rt.upload` where
`HeapFlags` belongs: the driver would have read a 16-byte IID as an allocation
request and written the created resource through a pointer to the IID.

It compiled clean and it shipped. No selftest could see it: the tests exercise
pure functions, while this typedef is only ever *called*. G34 is the gate that
compares each `WP_*_FN` against the real SDK declaration, and it is the only thing
between this file and that call.

The new hook carried the identical defect, which is why it got its own `WP_SIG`
row rather than inheriting the existing one: that row pins the pointer we call
through, the new row pins the shape the engine jumps *to*, and only a row each
proves the two agree.

### The census now reads descriptors the engine already supplied

The 2026-10-01 boot refused the `ID3D12Resource::GetDesc` vtable slot 614,607
times, leaving the census with nothing to report. The refusal was unexplained, and
every candidate cause: wrong pointer, slot N read as slot M, guard too narrow:
implied having to call through a foreign vtable in order to test.

There was a fourth option that needs no foreign call at all. The engine hands
`ID3D12Device::CreateCommittedResource` its own `D3D12_RESOURCE_DESC` as an
argument; a hook that copies that descriptor into a bounded map answers the census
without touching a resource's vtable. So the map is not a fallback for when
`GetDesc` fails: it is the **preferred** path and `GetDesc` is the fallback. The
common case now makes no foreign call at all.

The refusal is therefore bypassed rather than explained, and the summary reports
which path answered, because "614,607 resolved" cannot distinguish a working map
from a working `GetDesc`, and those demand opposite next steps.

### Three things that were wrong before this was right

**The map was an array with a linear scan.** Cheap at 512 entries; untenable at a
cap a real renderer could reach, because the 2026-10-01 boot recorded 614,607 view
creations and a linear scan is billions of comparisons on the render thread. It is
now open-addressed over 32768 slots, with tombstones so a deletion cannot break a
probe chain.

**The first collision test proved nothing.** Inserting two resources into a
32768-slot table almost certainly never iterates the probe loop, so every check
passed whether or not the chain logic was right. Making `gfx_resdesc_find` stop at
a tombstone (the classic open-addressing deletion bug) left the suite **green**.
The load test now inserts 2000 entries spaced 8 bytes apart, erases the first half
and requires the second half to still be findable; that negtest turns exactly one
check red.

**A counter only the compiler could not see.** The map branch first added a second
increment of `resolved`, alongside the single one at the end of
`gfx_census_record_creation`, so every map hit moved it by 2 while every `GetDesc`
hit moved it by 1. That single increment is deliberately *not* inside
`wp_gfx_census_publish`: the concurrency selftest drives publish directly with
synthetic entries that are not views, and a counter inside publish would move for
those and stop describing view creations. Invisible to the suite either way,
because the tests exercise pure functions and this counter is only ever written
inside a hook. The summary now asserts the arithmetic it depends on
(`resolved + unresolved == views_seen`, `from_map + from_getdesc <= views_seen`)
and says so every boot, so a future double-count is reported rather than discovered
later as a wrong conclusion about the depth buffer.

## wave 29 (2026-10-01): "a readiness report that checked half of what it claimed"

Artifact: `build/WPatch.asi`; 182,272 bytes, sha256[:16] `29d346ce6126d710`, build id `0xf397c24b`.
Previous: `0xbeca55b6` (wave 28). Gates: 33 passed, 0 failed. Selftests: 363 (was 356).

### The finding: the dispatch-readiness probe checked the device and called itself complete

Wave 28 added a report answering "would `wp_gfx_dispatch` be able to run", built by
testing a hand-written table of vtable slots against the guard. It enumerated **eight
device slots** and reported:

```
gfx: dispatch readiness: 8 of 8 device slot(s). Every slot the pass needs is reachable.
```

That sentence was false. `wp_gfx_dispatch` calls **seven `ID3D12GraphicsCommandList`
slots** as well: `Dispatch` (14), `SetPipelineState` (25), `SetDescriptorHeaps` (28),
`SetComputeRootSignature` (29), `SetComputeRootDescriptorTable` (31),
`SetComputeRootConstantBufferView` (37), `SetComputeRootShaderResourceView` (39),
`SetComputeRootUnorderedAccessView` (41). None were probed. A boot could have
reported a perfect device and the pass would still have been refused at `Dispatch`.

This is not a theoretical ordering. A wrapping layer wraps **command lists before it
wraps devices**, because injecting work means recording into them. ReShade 6.7.3 is
exactly such a layer and is present in this install. The device half passing is the
*expected* state; the list half is where the refusal would land.

Both halves are now reported separately, because they can disagree and collapsing
them would report a blocked pass as shippable. `tools/w27_boot_triage.py` parses the
two independently and its verdict distinguishes *device-ready, list-blocked* from
*both ready*.

### G32: the bug class, closed

The probe is a hand-written list, so it rots: add a guarded call without adding the
slot and the report keeps printing "every slot the pass needs is reachable" while the
pass is refused at the new call. A report that means less than it says is worse than
no report, because it is read as evidence.

`tools/w27_check_dispatch_coverage.py` asserts every `WP_IDX_*` slot near a
`wp_gfx_slot_ptr_ok()` call is either readiness-reported or allowlisted **with a
reason**. It found two real problems on its first run:

- `WP_IDX_ID3D12DEVICE_GETDESCRIPTORHANDLEINCREMENTSIZE`: guarded, load-bearing for
  every descriptor stride this module writes, and reported by nothing. Added.
- `WP_IDX_ID3D12RESOURCE_MAP`: fetched at `d3d12.cpp:2400` and called at `:2404` with
  **no guard at all**. The guard above it covers `CreateCommittedResource`, not this.
  It was the only unguarded foreign vtable call in the entire dispatch path, in a
  module whose entire discipline is guarding every one. Now guarded.

### A wrong claim, and what made it wrong

This gate's first draft shipped an allowlist that said four slot names: the two
`ID3D10Blob` accessors and the two `ID3D12Resource` ones: **did not exist anywhere in
this tree**, and that finding reached this changelog as written. It was false. All four
exist: `src/generated/w27_vtable_index.h` defines them at lines 55, 57, 66 and 67, and
`src/d3d12/d3d12.cpp` uses all four.

Two errors compounded:

1. The check that "proved" absence grepped `src/d3d12/d3d12.h`, which declares none of
   them. The indices are *generated* into a separate header. A claim of absence is only
   as good as the scope of the search behind it.
2. The gate never detected those slots at all. `IDX` was
   `WP_IDX_ID3D12[A-Z_0-9]+`, which **cannot match the `WP_IDX_ID3D10BLOB_` prefix**.
   So the gate reported "every guarded slot is accounted for" while being structurally
   blind to a whole interface class: the same defect it was written to catch. `IDX` is
   now `WP_IDX_[A-Z0-9_]+`.

The general lesson: a coverage gate whose scan pattern excludes a class of names
reports the coverage it did not have, and "the gate passed" is not evidence the scan
was looking at the right thing.

### Two more unguarded calls, and what G32 structurally cannot see

`wp_gfx_dispatch` fetched `ID3D12Resource::GetDesc` off `d->src[0]` at `:2623` and off
`d->dst[0]` at `:2656`, and invoked both **inline with no guard**: the same defect as
the `Map` call, and the last two of their kind. The source pointer is now hoisted above
its first use and guarded; the destination is fetched and guarded separately, because a
different resource is a different object with a different vtable and one guard does not
reach the other. Neither pointer is ever called on the other's object.

The structural point is worth more than either fix: **G32 scans for slots near a guard,
so an unguarded call is outside its question entirely.** "G32 passes" was never evidence
that every slot in the dispatch path is guarded, and all three unguarded calls were found
by reading. The gate's docstring now says so, and names the complementary check:
`measure_real_max` in `tools/negtest_w27_dispatch_coverage.py` **refuses to measure** a
translation unit containing a fetched slot with no guard below it. Skipping such a slot
is what let the defect sit there. The division is clean: G32 asks *are guarded slots
accounted for*, that check asks *is every fetched slot guarded at all*.

### G33: a guard edit that deleted an initialiser

Adding the `dst_getdesc` guard replaced the line
`dd.SampleDesc.Count = 0; ... dd.Layout = 0; dd.Flags = 0;` instead of inserting before
it. `sd` kept all ten initialisers; `dd` silently lost four.

This matters because `sd` and `dd` are filled by a **foreign function pointer**. The
pre-zeroing is the entire defence: if the resource's own `GetDesc` declines to write a
field, this module reads back whatever the stack held, and `dd.Dimension` then reaches
`gfx_uav_dim` and decides the UAV's view dimension. The build was green, all 363
selftests passed, and the shipped artifact would have handed four uninitialised fields
across the boundary. Nothing in the compiler relates two blocks of statements a few lines
apart, so this is now `G33`: `tools/w27_check_dispatch_desc_init.py` asserts the set of
fields zeroed on `sd` equals the set zeroed on `dd`, and neither falls below ten. Verified
to have teeth by planting the exact bug and watching it reject, with the unmodified source
as control.

### The measurement was blind to a syntactic shape

`measure_real_max` originally matched a slot fetch with one single-line pattern requiring
the assignment **and** `[WP_IDX_X]` on the same line. Real fetches are frequently
wrapped: `WP_GETDESC_FN fn =` / `    (WP_GETDESC_FN)((void***)o)[WP_IDX_X];`, so it
matched **10 of the 16** fetches in this file and silently ignored the rest.

That is the same blindness-by-pattern as the `IDX` regex that could not match
`WP_IDX_ID3D10BLOB_`, one level down, and it is worse here: a measurement that ignores a
shape reports a maximum that is too *small*, and a constant sized from it then has no
headroom for precisely the sites it never looked at. The slot line and the
variable-naming line are now found separately and paired. Re-measured over all sixteen,
the maximum is **still 12**, so `WINDOW=16` stands, but on complete data rather than a
partial scan.

The rule worth keeping: when a pattern is used to *measure* something, print what it
matched alongside how many instances exist. A mismatch is the finding.

### G32b, and the window

The gate's one load-bearing assumption is `WINDOW`: how far above a guard call a slot
fetch may sit. **Measured, not guessed:** pairing each `TYPE var = ...[WP_IDX_X]` fetch to
the *nearest following guard that tests that variable* gives a true maximum of **12**.
`ID3D12Resource::Map`, fetched at `d3d12.cpp:2400` and guarded at `:2412`. Everything
else is 6 or less; the blob slots are 1 and 2.

`WINDOW` was wrong twice:

1. It was **6**, below the real maximum, so the census's own `GetDesc`: fetched at
    `:1057`, guarded at `:1066`, nine lines: was invisible while the gate reported every
    guard covered.
2. Correcting it to **12** fixed that and introduced a subtler version of the same
    defect: 12 *is* the measured maximum, so the window had **zero headroom**. One
    explanatory comment added above the `Map` guard would have silently dropped it from
    the scan, reproducing the original blindness with nothing failing.

It is now **16**, four clear of the measured maximum, and the measurement is re-run by
the test rather than trusted from a comment. (A first attempt at that measurement paired
each fetch to *any* later guard and reported a maximum of 40, which is an artifact of
unrelated guard clusters following unrelated fetches: pairing to the nearest guard on
the same *variable* is what makes it a real number.)

`tools/negtest_w27_dispatch_coverage.py` pins the boundary. Two organic catches are
evidence the gate works today and say nothing about tomorrow: the exact defect the G31
comment describes. It plants a hazard at the **measured** maximum, 12 lines above a
guard, and one 2 lines above; requires both caught; requires the untouched source to
**pass**, so a gate rejecting everything cannot score the set; and: the case that
actually isolates causation: runs the *same planted source* at `WINDOW=16` (must
reject) and at `WINDOW=3` (must accept), so the verdict tracks the window and nothing
else.

Its first three runs failed, every time because the *test* was wrong rather than the
gate, and each failure is worth recording: it asserted on the *verdict* for a slot that
is allowlisted and therefore never unexplained; it applied `WINDOW` before an
`importlib.reload` that reset it; and it asserted that narrowing the window would make
the census slot reappear in `unexplained`, which is unreachable for an allowlisted slot
however narrow the scan. An assertion that cannot fail is not a test, and sitting beside
a real one lends it a credibility it never earned.

### The build-id round trip: two renderings of one value

Build `0x04ac8413` tripped `G13`. The log writer emitted `0x%x`; `build.sh:318` writes
the receipt as `"0x%08x" % ts`. So for any id whose leading nibble was 0 the log and
the receipt were two different strings for the same build, and every earlier id began
with a non-zero nibble, so the two forms agreed by luck.

The writer now pads to `0x%08x`; `wp_vformat` already honoured width for `%x` (pinned
by the `fmt_width_*` selftests), so this renders for real rather than being cosmetic.
`checksum` and `image_size` stay unpadded: they are quantities, not identifiers.

Separately, the *assertion* was also wrong and is fixed independently of the writer.
`b.build_id == "%08x" % CLEAN_BUILD_ID` made it a test of zero-padding as well as of
identity, so it reported a build disagreeing with itself whenever the leading nibble
 was 0. It now compares as ints, which is what the question asks and what
`check_build_id` already did. `tools/check_log_contract.py` re-declares the writer's
format strings instead of importing them, so its fixture and control had to be brought
in step too: a copy that cannot drift is the fix, and a comment noting the hazard is
not.

### A latent memory-corruption bug in the `GetDesc` call

Found by a new tool, and the most consequential defect this wave produced.

`d3d12.h` declares `ID3D12Resource::GetDesc` two ways:

```c
#if defined(_MSC_VER) || !defined(_WIN32)
virtual D3D12_RESOURCE_DESC STDMETHODCALLTYPE GetDesc( void) = 0;      // RETURNS it
#else
virtual D3D12_RESOURCE_DESC *STDMETHODCALLTYPE GetDesc( D3D12_RESOURCE_DESC * RetVal) = 0;
#endif
```

This build is `-target x86_64-pc-windows-msvc` (`build.sh:72`), so the **first** form is
what the compiler sees: the method *returns* the struct. `sizeof(D3D12_RESOURCE_DESC)` is
56, and on x64 MSVC a by-value return larger than a word travels through a **hidden
first-argument buffer**: every real argument shifts up one register.

`WP_CENSUS_GETDESC_FN` and `WP_GETDESC_FN` were declared `(self, out)`, which emits
`RCX=self, RDX=out`. Against the real method that makes the driver treat `self` as the
destination buffer and write a 56-byte descriptor **over the resource object**.

Settled by reading generated assembly rather than by reasoning about return-size rules,
after two contradictory answers arrived:

```asm
mov  rdi, rcx                    ; the RCX buffer
call qword ptr [rax + 80]
mov  rax, qword ptr [rdi + 48]   ; result read from RDI, not from RAX
```

Now `(out, self)` at `d3d12.cpp:1081` and `:2648`, call sites `:1111`, `:2672`, `:2723`.

**It had never fired only because the guard refuses before the call.** That is the part
that matters: relaxing the `MEM_IMAGE` guard is the obvious next move if the census refusal
turns out to be a `MEM_PRIVATE` policy question, and doing so without this fix would have
turned a silent no-op into corruption.

`sizeof(D3D12_RESOURCE_DESC)` is now pinned by `WP_GFX_ASSERT_SIZE`. The per-field offsets
already were; the total was the one property nothing enforced, and it is the one the driver
acts on.

### G34, and what a signature checklist can and cannot catch

> **SUPERSEDED by wave 36 above: do not copy the reasoning below.** It is left as the
> record of what was believed at the time, and one sentence in it is simply wrong:
> `(Out*, This)` is **not** the correct way to name a hidden-buffer return. That rule
> puts the buffer first for FREE functions; `GetDesc` is a virtual member call, so
> `this` keeps RCX and the destination arrives in RDX. The game's own call site is
> `mov rcx, rdi` / `lea rdx, [rsp+0x98]` / `call *0x50(%rax)`, which makes
> `(self, out)` correct and `(out, self)` the transposition that crashed the game.
> All three objections were later measured and refuted, and G34 is now a hard gate.

`tools/w27_sig_oracle.py` compiles every `WP_*_FN` hook typedef against the real SDK and
reports the differences. It is a **checklist, not a verdict**, for three reasons recorded in
its own docstring: `(Out*, This)` is the correct way to name a hidden-buffer return and can
never type-match the SDK's declaration; the descriptor creators deliberately pass a stride
index the SDK does not take, and `R8`/`R9` are ignored by the callee; and the measurement
itself is not yet trustworthy for every method. A gate that fires on correct code gets
switched off, and a switched-off gate protects nothing.

Its blind spot is stated too. It **will** catch return-type slips (`HRESULT` is 4 bytes,
`void` is 0: the exact shape that produced the 614,607 run) and parameter-count drift. It
**will not** catch handle-by-value versus `void**`, because on x64 both are 8 bytes, which
is precisely why that defect shipped and reached a running game.

What it did earn: forcing every hook signature to be looked at is how the `GetDesc` bug
surfaced at all.

### Still open


Nothing here ships GTAO or SSS. `G6a` cannot close until a boot anchors `rtv`/`dsv`
lines, and `G10` is still two steps away. `wp_gfx_dispatch` has no production caller
and the command-list hook remains SUSPENDED. See the "Still open" section of wave 28:
it is unchanged, and one boot answers three of the questions in it at once:

```
python tools/w27_boot_triage.py <the new boot log>
```

## wave 28 (2026-10-01): "the census produced nothing, and why"

Artifact: `build/WPatch.asi`; 179,712 bytes, sha256[:16] `ad87137b049f7b23`, build id `0xbeca55b6`.
Previous: `0xd8392b44` (wave 27). Gates: 32 passed, 0 failed. Selftests: 356 (was 349).

### The finding

The first real boot of the D3D12 interposition ran the census 614,607 times and
described **zero** targets, writing a 74 MB log that was 99.6% one repeated line.
The archived log is `analysis/boots/2026-10-01-1231-w18-boot.log`.

```
gfx: census: OMSetRenderTargets=SUSPENDED, 614607 view creation(s),
0 resolved, 614607 unresolved, 0 distinct resource(s) described,
614607 GetDesc failure(s), 0 slot-guard refusal(s), capped=0
```

The last field is a lie, and the lie is its own defect: the summary reported
**0 slot-guard refusal(s)** directly beneath 614,607 lines saying the guard had
refused. `g_t_guard_fail` was only ever incremented in the vtable-hook installer,
never at the census refusal site, so the summary counted a code path that did not
run and then advised the reader to go read the guard lines it had just counted as
zero.

**Root cause, established outside this repo.** ReShade 6.7.3 interposes D3D12 in
the process. The game's own `ReShade.log` shows
`Redirecting ID3D12Device::CreateCommandQueue(this = 0000000DC2F9AC30, ...)` and
that address is byte-for-byte the device this module logged as
`gfx: device captured: 0x0000000dc2f9ac30`. WPatch sits **above** ReShade, so the
`pResource` reaching `CreateRenderTargetView` is a wrapper, not a raw
`ID3D12Resource`, and the words at its vtable are not all function pointers.

### Changed

| change | motivated by |
|---|---|
| Census refusal now names the containing module via `RtlPcToFileHeader`, and reports the exec probe and the range test as two separate verdicts rather than the single word "refused" | "refused" was true of the check and useless for diagnosis; four distinguishable outcomes collapsed into one |
| Guard counter split: the census site now uses its own `g_t_census_guard_fail` | the summary reported a false zero for the path that matters |
| Refusal logging throttled to `WP_GFX_REFUSE_LOG_MAX`; counters still move on every refusal | a guard that always refuses defeats the census's own dedup, turning 614,607 events into 74 MB. The count is the finding; the written lines were the first few of them |
| `WP_CREATE_RTV_FN` / `WP_CREATE_DSV_FN` corrected against the SDK: `void` return, `usize` descriptor handle, census gated on `res` alone | these methods return `void` in the SDK. The old `HRESULT(..., void**)` typedef made `hr` an uninitialised RAX, and the census ran only because that garbage happened to be zero |
| Dispatch-readiness report at device capture, once, over the 8 device slots the GTAO/SSS pass needs | the guard gates ~20 call sites, not just the census. If the *device* is unreachable too, GTAO cannot run at all and no census fix would help |
| `wp_gfx_census_dump` emits an unconditional first line | so its absence is distinguishable from a quiet run |
| Per-field `static_assert` on `WpGfxMemoryBasicInformation` | the existing size assert cannot catch a reordering, because padding absorbs it |
| `tools/w27_boot_triage.py` | turns a boot into a decision: archives the log before `CREATE_ALWAYS` can truncate it, then reports both answers and a verdict |
| Shader README and in-file comment corrected from `t0 / t1 / b0` | there is no `t1` root parameter; the signature is a `t0` SRV table, a `u0` UAV table and `b0` |

### Verified, and it retired a claim of mine

- **The vtable index was never wrong.** `tools/w27_vtbl_oracle.c`, compiled against
  the SDK, emits `GetDesc` = 10 and `TOTAL` = 15, matching the generated header;
  gate G30 verifies 41/41. I had claimed an off-by-one from a text scrape of the
  SDK header and misread a 1-based listing. A subagent was stopped before it
  rewrote a correct generator. The claim is retracted in the ledger.
- **The exec probe works.** `System32\d3d12.dll` is a 146 KB forwarding shim
  whose `.text` is 79,580 bytes; the real runtime is the 3.3 MB `D3D12Core.dll`,
  which the guard does not cache. So the range fallback *could not* have admitted
  `ID3D12Device` slots 20/21/8: the probe did.
- **The guard tests `vt[index]`, a function pointer, not the vtable's own
  memory.** An earlier note here said wrapper vtables are refused "because they
  are heap-allocated, therefore `MEM_PRIVATE`". That is wrong: a heap vtable of
  real thunk addresses would be accepted. The refusal means those words are not
  function pointers at all.
- **Both shaders are toolchain-valid.** `shaders/gtao/build.sh` and
  `shaders/sss/build.sh` recompile with dxc and each generated header re-reads
  byte-for-byte identical to its DXIL.
- **Register and payload contracts hold.** Both HLSL declare `t0`/`u0`/`u1`/`b0`
  (SSS `t0[4]`) within the `4 SRV / 2 UAV / 1 CBV` the module builds, and both
  `WpGfxParams` cbuffers match every static-asserted field offset.

### Corrections to the record

- This project is **not a git repository**. Several "tree is clean" statements
  earlier in the session cited `git status` output that was failing to stderr.
  `.unlazy/` is this project's substitute for version control.
- A duplicate-archive cleanup deleted a pre-existing boot log because it selected
  by mtime and `shutil.copy2` preserves mtime. Restored and verified by md5.

### Still open

`G6a` cannot close until a boot reports anchored `gfx: rtv res=` lines. One boot
now answers both outstanding questions at once, via `tools/w27_boot_triage.py`.

**The GTAO/SSS toggle (`G10`) is still unshipped**, and the reason is sharper
than "we need the formats first". There is nowhere for a dispatch to fire *from*.
`wp_gfx_dispatch` is the entry point and it has no production caller; the only
place in the frame where a compute pass could be recorded is the command-list
hook, and that hook is currently SUSPENDED. The log says why, and it is narrower
than it looks:

```
census SUSPENDED at the command list: OMSetRenderTargets is the
5-argument descriptor-handle overload, which removed the device when hooked
and cannot be resolved to a view without the descriptor-heap base.
```

Read carefully that is one problem, not two. Hooking it *removed the device*
because the hook was typed for the 3-argument overload while the real call is
the 5-argument one; that half is fixable. The *resolution* half: turning a
descriptor handle into a view: is what needs the descriptor-heap base, and it is
no longer needed, because the census moved to creation time and receives the
resource as an argument. So the bind-time path no longer has to resolve
anything: it only has to be a correctly typed hook that offers a frame position
at which to record a pass.

That is real, unblocked work. It is deliberately not started here because
whether to re-enable that hook depends on what the next boot reports, and doing
it first would mean choosing a dispatch point on a guess.


## wave 27 (2026-10-01): "what the renderer actually is"

Artifact: `build/WPatch.asi`; 170,496 bytes, sha256[:16] `1652190b4e0ad4b8`, build id `0xd8392b44`.
Previous: `3ff520b54f0983b9` (wave 26).

### The findings, because they changed the plan

The request was to add SSS, add a GTAO option, and add PBR. Reverse-engineering
(`analysis/re/`, eight parallel investigations, all re-runnable) answered two of
the three as *"already there"*, and that is the most important thing this wave
produced:

| question | answer | evidence |
|---|---|---|
| subsurface scattering? | **No.** Only a per-body-region translucency mask into a 2D BRDF LUT | 67/67 canonical SSS terms at zero over 218 MB; **zero** `*SSS`/`*Scatter` node among the 45 enumerable render-graph nodes: a structural negative, not a string guess |
| which AO? | **Three, runtime-selected**: HBAO, HBAO+ and NVIDIA Cacao, registered as peers through one API at `0x1AA9CF0` | each has its own registration site in `.text` (`0x1ADC53D`, `0x1B29A1D`, `0x1B2C655`); Cacao's four distinguishing features (importance map, edge-sensitive blur, load counter, high-quality base pass) are all code-bound |
| what PBR? | **Already full metallic-roughness**, split-sum IBL, SH9 probes | `Lit.Roughness`/`Lit.Metalness`/`Lit.RoughMetalMap` live; `ENVIRONMENT_BRDF`, `IRRADIANCE_SH_COEF`, `PREFILTER_ENV_ARRAY` live |

The real gap is narrower and more interesting than the one assumed: **there is no
ambient-occlusion setting in WWE 2K23 at all.** Zero AO keys in the settings table;
AO rides `quality` and `shadows`. The technique is not simple: its exposure is missing.

### Added

| change | motivated by | notes |
|---|---|---|
| D3D12 render-target census | the G-buffer's `DXGI_FORMAT`s are **not statically recoverable**: the name tables are flat `char` arrays, 613 printable / 219 NUL / **0 other** bytes, and a format is an integer that would have landed in that zero bucket | `src/d3d12/`, `src/patches/gfx.cpp`. Captures the device through the main exe's ordinal-101 IAT entry, wraps `ExecuteCommandLists` and `OMSetRenderTargets`, and logs each distinct target's width, height, format, sample count and flags. **Observes only; dispatches nothing.** |
| GTAO compute shader | user request; Intel XeGTAO | `shaders/gtao/`, 8,100-byte DXIL at `cs_6_6`, sha256 `2bd938b7...`. Horizon angle measured inside the slice plane, running minimum cosine, explicit 4-tap thickness estimate. Embedded, **not dispatched**. |
| separable SSS compute shader | user request; Jimenez et al. 2015 | `shaders/sss/`, 18,476-byte DXIL, sha256 `90d74bfd...`. Two-phase dispatch, depth rejection, analytic 3-Gaussian profile (no LUT), and the game's 12 per-region translucency masks used as the thickness proxy, because runtime depth-based thickness estimation is a documented dead end and the game already ships the better answer. |
| generated vtable indices | a hand-typed COM slot overwrites an unrelated method pointer in a **live** vtable; that crashes the game rather than failing a test | `tools/w27_vtable_index.py` parses the SDK's MIDL `Vtbl` structs (already flattened) and pins 9 structural controls. `VTABLE-INDEX-OK`. Run by `build.sh`. |
| generated game address table | three hand-typed hex tables were wrong during the analysis; one transposed digits in **every** runtime address, and an untranslated `.rdata` offset lands in `.text` and reads as plausible machine code | `tools/w27_addr_table.py` derives every RVA from parsed PE headers and re-reads the bytes at each offset. 168 rows, `ADDR-TABLE-OK`. |

### Fixed

| change | motivated by | notes |
|---|---|---|
| two vacuous W27 build gates | written as `if ! tool.py \| tail -1`, and a pipeline's status is its **last** command's, so both tested `tail`'s exit code and neither branch was reachable | rewritten to capture the status and print the captured output. `tools/w27_check_generated.py` also had a real hole: it matched only `vtbl[N]`, and a planted `((void**)o)[7]` passed it. Now covers three forms, with `tools/negtest_w27_index_check.py` (gate **G28**) planting each and requiring the clean source to still pass: 3/3. |
| `MSYS_NO_PATHCONV` in `run_gates.sh` | G22 ran the ledgers' `cmd.exe /c py.cmd tools/...` CHECK lines; under Git Bash `/c` is a POSIX path and gets rewritten, so the tool never ran and the gate reported MISMATCH with a mangled-command-line error | same workaround `build.sh` already documents. G22 went 14/21 -> 21/21 with no other change |
| `A1` in `.unlazy/v0.1/GATES-wave24.md` | pinned to the superseded 113,664 / `0x6fa9e5a3`, so it printed False against a correctly deployed build | re-pinned to 170,496 / `0xd8392b44`; the gate's own build-bump note describes exactly this one-line update |
| A1 re-pin, second bump (2026-10-01, later the same day) | the COM vtable index generator counted SDK `#if/#else` method pairs as two slots, so `CreateCommittedResource`, `GetCPUDescriptorHandleForHeapStart`, `GetGPUDescriptorHandleForHeapStart` and four `WP_VT_*_TOTAL` values were wrong and are now derived from `DECLSPEC_XFGVIRT` | the A1 CHECK literal re-pinned again, 170,496 / `0x72efc4e9`. The row above is the **wave-27 record** of the first bump and keeps `0xd8392b44`; a whole-file replace had rewritten it. A wrong fact in an acceptance record is the same defect class as the one that removed the device |

### Not claimed

No GTAO, SSS or PBR feature has been seen running in the game. The shaders are
compiled and embedded but deliberately **not dispatched**, because the G-buffer
formats are unknown until the census reports them and the engine interleaves depth
with normals behind an explicit deinterleave pass, so no render slot maps 1:1 onto
a normal target. `wp_gfx_dispatch()` is built, guarded and logged; firing it is the
next step, after a boot.

## 2026-10-01 (later the same day): corrected-artifact bump to `dfb744bc352f93a8` / `0x72efc4e9`

Artifact: `build/WPatch.asi`; 170,496 bytes, sha256[:16] `dfb744bc352f93a8`, build id `0x72efc4e9`.
Supersedes the wave-27 artifact `1652190b4e0ad4b8` / `0xd8392b44`, same 170,496-byte size.

### Why the identity changed

`tools/w27_vtable_index.py` counted the SDK's `#if !defined(_WIN32) / #else / #endif`
method pairs as two vtable entries, inventing a phantom slot that shifted every later
index. Wrong: `CreateCommittedResource`, `GetCPUDescriptorHandleForHeapStart`,
`GetGPUDescriptorHandleForHeapStart`, and four `WP_VT_*_TOTAL` constants. The parse is
now driven by `DECLSPEC_XFGVIRT`, which the SDK emits exactly once per method and outside
the conditional.

### Corrected (documentation, no code impact)

| change | motivated by | notes |
|---|---|---|
| the wave-27 `Artifact:` line and the A1 re-pin row in "Fixed" were rewritten to the corrected build | a whole-file `1652190b4e0ad4b8` -> `dfb744bc352f93a8` / `0xd8392b44` -> `0x72efc4e9` replace ran over history that records what a wave **shipped** | both restored to the identity true at the time; this entry records the bump. Live current-facts regions (`BUILD-RUN.md`, `HANDOFF.md`, `PREBOOT-CHECKLIST.md`, the live A1 CHECK) correctly stay at `0x72efc4e9` |

## wave 16 (2026-09-14): "verify before shipping"

Artifact: `build/WPatch.asi`; 91,136 bytes, sha256[:16] `5b4c3cff9d7b49fd`, build id `0x4c4c2aaa`.
Previous: `e2666a8db1ed967c` (wave 15).

### Added

| change | motivated by | notes |
|---|---|---|
| `ClampBodyPartIndex`: new config-gated patch, head detour at rva `0x3051d0`, clamps the fifth argument of `FUN_1403051d0` into `[0,19]` | **W15-14**: unchecked index into a 20-entry table | Stolen window is 13 bytes (eight pushes) with no RIP-relative operand, so the engine added in wave 15 for W15-01 handles it with no new relocation work. Re-derives the table length at install and **refuses unless it reads 20**. Hardening: reachability unproven, and that is stated in the code comments and the INI prose. |
| 5 selftest checks pinning field-width formatting | **W16-01** | `fmt_width_zero_pads`, `fmt_width_pads_to_requested`, `fmt_width_never_truncates`, `fmt_width_unsigned`, `fmt_refusal_line_shape`: the last reproduces the refusal line's exact shape |

### Fixed

| change | motivated by | notes |
|---|---|---|
| `wp_vformat` gained field-width support for `%x %X %u` | **W16-01**: a defect found in WPatch itself | `patches.cpp`'s byte-drift refusal line is built from `%02x`, and the formatter had no width, so it printed the literal characters `%02x`. **That line exists to name which bytes moved when a game update breaks a patch; every refusal ever logged printed no bytes at all.** Zero-padded when written with a leading `0`, space-padded otherwise. The header comment now records that width is deliberately *not* applied to `%s %S %d %i %p`, rather than quietly differing from printf. |

### Corrected (documentation, no code impact)

| change | motivated by | notes |
|---|---|---|
| `docs/W15-FINDINGS.md` section B4.1 corrects section B3.3's instruction attribution | zcode work order re-asserted bytes before writing and found the brief wrong | The wave-15 note named `movsxd r15, r9d` at rva `0x3051f6` as the defect. That rva holds `mov [rbp+0x270], rax` (the /GS cookie store); the real index is the fifth argument via `movsxd rbx,[rbp+0x2f0]` at rva `0x3051fd`, and `movsxd r15,r9d` at rva `0x30520e` *is* guarded. Recorded because clamping the named value would have left the overrun open. |
| `docs/W26-PORT-FEASIBILITY.md` section 11 retracts section 10.1 | re-disassembly of the callee | section 10.1 claimed the FDIR loader zeroes header bytes 8..0x58, inferred from `call 0x140299280(header+8, 0x50, ...)` being a memset. The callee reads a seventh stack argument and returns its first: it is not a fill. |
| `docs/W26-PORT-FEASIBILITY.md` section 14.3 corrects the printable-density metric | 100%-coverage rescan | `string.printable` includes `0x40`-`0x7F`, so low-entropy binary scored as "text". The 11 dense windows were repeating binary, not an index. |

### Verification

| check | wave 15 | wave 16 |
|---|---|---|
| `bash build.sh` | BUILD-OK | **BUILD-OK** |
| selftest | 186 passed / 0 failed | **192 passed / 0 failed** |
| selftest accounting | 186 == 186 | **192 == 192** |
| INI contract keys | 19 | **20** |
| SEH barriers | 18 | **19** |
| stack-probe gate | FRAMES-OK + control | **FRAMES-OK + control** |
| reproducibility | byte-identical | **byte-identical** |
| imports | KERNEL32 only | **KERNEL32 only** |
| `tools/run_gates.sh` | 16 passed, 1 failed | **16 passed, 1 failed** (G6 only) |

G6 is the documented, correct failure: the game folder holds an older ASI and the author's `Diagnostics=1` INI.
Nothing was deployed in either wave.

---

## wave 15 (2026-09-14): "unblock, consolidate, extend"

Artifact: `build/WPatch.asi`; 86,528 bytes, sha256[:16] `e2666a8db1ed967c`, build id `0xc1c5c104`.

### Fixed

| change | motivated by |
|---|---|
| the tree did not build: shipped INI had drifted from the contract in `selftest.cpp` | build-blocking defect; **W15-08**. Fixed with a documented exemption list for intentionally-absent keys, checked in both directions, rather than by re-enabling the author's three disabled movie keys |
| `undefined symbol: __chkstk` on link: `wp_selftest_run`'s frame reached 4120 bytes | **W15-10**; fixed structurally with `WP_NOINLINE` on the 14 test helpers, so adding a test cannot re-cross the 4096-byte ceiling |
| `BackgroundCakMount` INI prose described behaviour B1 no longer performs | the withdrawn patch left the prose lying |
| `bash build.sh` failed under Git Bash because it rewrote `/nologo`, `/DLL`, `/BREPRO` | `MSYS_NO_PATHCONV=1` now exported |

### Added

| change | motivated by |
|---|---|
| `src/patchkeys.h`: one table row per game-side key, generating the field, parse branch, duplicate counter, dispatch, boot list and contract checks | **W15-09**: the key list was hand-written in five places, and a hardcoded array bound had already once run past its array inside `DllMain` |
| `ClampErrorNameIndex`: detour `0x1f785b0` | **W15-01**; hardening |
| `GuardRawInputFailure`: IAT hook on `USER32!GetRawInputData` | **W15-02** |
| `EnableDebugDirectorGate`: opt-in, shipped `0` | **W15-07** |
| game version in the startup log, from the host's `RT_VERSION` resource | **W15-15**: the handover contract asks the log to name mod version, game version and applied patches |
| `tools/check_frames.py` + a self-testing control | **W15-12**: the `__chkstk` failure class had no guard, and its first implementation silently matched nothing until the control caught it |
| additive detour-engine capability: relocate `lea rcx,[rip+disp32]` as `movabs` | needed by W15-01; every other RIP-relative shape still refuses |


## wave 17 (2026-09-14, evening): "verify a pasted list before trusting it"

Artifact after the wave completed (phase 2 below): `build/WPatch.asi`; 97,280 bytes,
sha256[:16] `9922ebce5cf7e104`, build id `0x2ffb2407`. The wave shipped in two
phases: phase 1 (DisableRedirectFollow) was `d2db136fd742ec28` ,  92,672 B ,
build id `0x64be5825` ,  20->21 INI keys.
Previous wave: `5b4c3cff9d7b49fd` (wave 16).

### Added

| change | motivated by | notes |
|---|---|---|
| `DisableRedirectFollow`: new config-gated patch; rva `0x1f7dddb`, `cmp edi,0x190` -> `cmp edi,0x12c` | a pasted candidate list (item G7), byte-verified before use | Makes the 300..399 band take the existing error path so the redirect re-send becomes unreachable. **Removes redirect following rather than capping hops**: stated in the code and the INI. A second instruction (the `jae`) is asserted unchanged so a reshaped band is refused. Ledger section F-G |

### Verification of the pasted list

Every item naming an address was re-read from the pinned executable before anything was written.
Five verified exact, three were already shipped in this project (L3-RAWIN-01 -> `GuardRawInputFailure`,
G9 -> `ClampErrorNameIndex`, F2 -> `EnableDebugDirectorGate`), three were address-only or
strings-only, and six could not be checked at all because the list gives no address for them.
Full table: ledger section F.

### Verification

| check | wave 16 | wave 17 |
|---|---|---|
| `bash build.sh` | BUILD-OK | **BUILD-OK** |
| selftest | 192 passed / 0 failed | **192 passed / 0 failed** (no pure logic added) |
| INI contract keys | 20 | **21** |
| ASI | 91,136 B ,  `5b4c3cff9d7b49fd` | **92,672 B ,  `d2db136fd742ec28`** |
| build id | `0x4c4c2aaa` | **`0x64be5825`** |
| gates | 16 passed, 1 failed | **16 passed, 1 failed** (G6 only) |

The phase-1 section above was written when only DisableRedirectFollow existed;
the verification table describes that phase.

### Phase 2 (same evening): user's "do all recommended first" set

Four patches, all default-on, three of them from the wave-15/17 RE scouts:

| key | patch | site | effect |
|---|---|---|---|
| `WrapReplayCounter` | SA5 | rva `0x1984886`, 6B `inc [rax+0x180]` -> `mov [rax+0x180],edx` | replay file counter bound to the ring writeIdx (bounded 0..cap); kills both the 3-digit name escape and the create-failure retry leak. SA6 was **rejected**: scout R proved the wave-15 anchor pointed at obj48 (a selection node), not the replay ring; the ring is never reset by game code |
| `MuteGatesFirst` | AU3 | rva `0x18f7850`, 34B in-place reorder | cat-8 SFX wrapper tests the two mute gates before the resolver calls; muted calls do zero lookup work. Both resolver targets and both je targets re-resolved identical |
| `SkipDeadMovieCs` | MNEST | rva `0x1c90750`, opcode `74`->`eb` (asserts the full `74 44` pair, disp untouched, target `0x141c90796` unchanged) | skips the net-zero EnterCS/counter-swing/LeaveCS block per movie frame; two kernel32 transitions per frame gone. The wave-15 nested-CS story was disconfirmed (CS-A is heap-embedded, never held by callers): the skip is safe for the counter-ownership reason instead |
| `RecoverFactionLockouts` | G1-A3 | rva `0x1f7240d`, 13B `02`x13 -> `00`x13 class table | **REMOVED in wave 21**: this row is the wave-17 record of what shipped then, not what ships now. Shipped as: MyFaction lockout codes 0x61-0x6d take the recover path; transient server errors stop sticking for the session, persistent conditions re-record on the next command attempt. The premise that justified removing it was partly wrong; the correction is in the wave-21 section |

Also: PD-7 (AI double-gate) byte-planned but **deferred LOW**; scout T showed the
original "checks twice per tick" premise was wrong (cross-phase sibling virtuals),
honest verdict micro-opt. One build fix: `test_ini`'s frame crossed the 4096 limit
(21-key table growth); the 2048B parse scratch moved to file scope per the frame
checker's prescribed pattern. One deploy fix: `deploy.sh`'s template copy had
clobbered the user's `Diagnostics=1` and `ClampBodyPartIndex=0`; both restored
line-preserving (G6's INI leg is the documented user-owned divergence).

| check | phase 1 | phase 2 (final) |
|---|---|---|
| `bash build.sh` | BUILD-OK | **BUILD-OK** |
| selftest | 192 passed / 0 failed | **192 passed / 0 failed** |
| INI contract keys | 21 | **25** |
| ASI | 92,672 B ,  `d2db136fd742ec28` | **97,280 B ,  `9922ebce5cf7e104`** |
| gates | 16 passed, 1 failed (G6 pre-deploy) | **16 passed, 1 failed** (G6 INI-leg only: documented user-owned divergence; `Diagnostics=1`, `ClampBodyPartIndex=0`; ASI leg matches) |

Deployed to the game folder at the end of phase 2 (user divergences restored).

---

## wave 18 (2026-09-15): "a feature proved safe on one path crashed on another"

Artifact: `build/WPatch.asi`; 98,304 bytes, sha256[:16] `7298f38a34f13c74`, build id `0xc59ee61f`.
Previous: `9922ebce5cf7e104` (wave 17). Deployed to the game folder (user divergences restored).

Wave 18 opens by **reverting** a feature wave 16 shipped, and the reason is the most useful
thing in this entry: the skip was **proved safe on the path that was examined and crashed on a
different one.** B6 made `hook_BinkOpen` return NULL for a matched movie on the strength of one
argument; the immediate open-failure path is null-safe (`vt[0x10]` at `0x1c909a0` tests its
argument before the prologue and bare-rets at `0x141c90a7e`). The 2026-09-15 09:35 boot crashed
22.6 s later: the open-fail sequence latches `+0x58 = -1` and stores a NULL handle without
completing the state machine, the state-machine executor's tail (`0x141c90509-11`, no handle
test) sets `+0x4c = 3`, and the movie manager's update dispatcher (`0x141c8b460`, vtable slot
`@0x143178af8`, 11-handler table) hands the object to handler `0x141c8b050`, which dereferences
the NULL handle slot unguarded at `0x1c8b0e6/ea`. Dump-proven (WER
`WWE2K23_x64.exe.34640.dmp`, READ at `0x4`).

### Fixed

| change | motivated by | notes |
|---|---|---|
| B6 removed from `src/hooks.cpp`: `hook_BinkOpen` always calls the real `BinkOpen` and tracks the result | the 09:35 crash above; the user chose revert-to-budget-force over guarding 11 game handlers | The fast-forward is the budget-force path: a real open, driven by `BinkWait`/`BinkShouldSkip` against a real handle, which is what the INI prose has always claimed; the wave-18 wording was "played as fast as the game can decode them", and the wave-22 rewrite says it in different words ("Make the fast-forward of Bink video much faster"). No NULL-handle object is ever created. The header note now records the whole chain, so the next reader cannot re-derive the "provably safe" claim from the immediate path again |
| `SkipIntroMovies`, `IntroWindowSeconds`, `SkipMovieNames` ship **live** again in `WPatch.ini` | the crash's cause is removed, so the keys again describe a mechanism that exists: the budget-force path the INI prose has always claimed (in the wave-18 wording): rather than a NULL-returning skip that did nothing. The file's own `;disabled for now because its not working` note was also wrong: what did nothing was the commented window key, and what crashed was the skip. **What the refinement does in-game is not yet observed**: the pre-refinement path was live-proven, the refinement is self-tested only, and Verification below is the gate it is waiting on | Contract kept in step in the same wave: the three `EXEMPT-ABSENT` markers in `src/selftest.cpp` and the three entries in `tools/ini_contract_check.sh` are both gone, each with the history of why they existed. The checker now reports **28 keys, 0 intentionally absent**. The mechanism stays armed: a key that breaks again goes back to both places in one edit |
| crash record completed: the substate-3 writer was unnamed in the chain | the same wave's audit | `0x141c90390`'s tail is the missing link, byte-verified from the disk exe (`analysis/scratch/w18-caller/w18b_exec_tail.py`); `substate := 2` at open-function entry (`0x141c90570`) and the flag/argument staging shape (`w18c_flags_site.py`) are recorded with the evidence bounds they earned; what the open window does and does not show, including the one IAT call (`BinkSetSoundTrack`) an earlier draft misidentified as name resolution |

### Added

| change | motivated by | notes |
|---|---|---|
| 10 selftest checks on `wp_movie_stop_reason`, covering all five of its outputs and both precedence directions | the close line is what wave-18's V1 gate reads, and the function was pinned for only two of five outputs | The gap that mattered was the ORDER: the 0750 boot ended at frame 831 of 832 with 817 of a 3600 budget, so "the film ended" outranking "the budget ran out" is the ordinary good case; flipped, a healthy close would be reported as the plugin's bound firing. Also pinned: a movie that was never forced gets no reason at all, even past the wall cap, because the cap bounds forcing rather than the movie's life. Note this changed the shipped image: `selftest.cpp` links into the plugin, not only the testhost |

### Verification

| check | wave 17 (final) | wave 18 |
|---|---|---|
| `bash build.sh` | BUILD-OK | **BUILD-OK** |
| selftest | 192 passed / 0 failed | **202 passed / 0 failed** |
| INI contract keys | 25 (3 exempt) | **28 (0 exempt)** |
| ASI | 97,280 B ,  `9922ebce5cf7e104` | **98,304 B ,  `7298f38a34f13c74`** |
| build id | `0x2ffb2407` | **`0xc59ee61f`** |
| gates | 16 passed, 1 failed | **every gate green except G6** (G6 INI-leg only: documented user-owned divergence; `Diagnostics=1`, `ClampBodyPartIndex=0`; ASI leg matches) |

**Live validation is not yet recorded.** The wave-18 build is deployed, but the refined
fast-forward bounds (`WP_SKIP_PER_TICK`, `WP_SKIP_END_MARGIN`, `WP_FORCE_MAX_MS`) have not run in
a real boot: the pre-refinement force path was live-proven, the refinement is self-tested only.
The first boot on this artifact is the acceptance test (`analysis/scratch/GATES-impl-w18.md` section V1)
and its result will be added here. Nothing in this entry should be read as "verified in game" for
the movie feature.

---

## Appendix A: file index (every changed file, and why)

Added so no change is an orphan: a reviewer can take any file that differs from
`backup/pre-re-2026-09-14/` and find its reason here without reading the whole history.

### Source

| file | change | entry |
|---|---|---|
| `src/patchkeys.h` | **new**: the single game-side key table; one row per key generates the field, parse branch, duplicate counter, dispatch, boot list and contract checks | wave 15, W15-09 |
| `src/wpatch.h` | adds `WpConfig` fields from the table, `wp_host_file_version`, `wp_format_version` | wave 15, W15-09/W15-15 |
| `src/ini.cpp` | parse chain, defaults and duplicate counters now driven by the table | wave 15, W15-09 |
| `src/main.cpp` | the two hardcoded `12`s removed; version bumped to `0.15.0`; game-version log line | wave 15, W15-09/W15-11/W15-15 |
| `src/patches.h` | installer declarations for the new patch modules | wave 15 |
| `src/patches/input.cpp` `.h` | **new**: W15-02 raw-input failure guard | wave 15, W15-02 |
| `src/patches/oversight.cpp` `.h` | **new**: W15-01 error-name clamp, W15-07 debug gate, and wave 16's W15-14 body-part clamp | wave 15 W15-01/07; wave 16 W15-14 |
| `src/patches/boot.cpp` | `BackgroundCakMount` prose/behaviour reconciliation | wave 15, B1 withdrawal |
| `src/pe.cpp` | `wp_host_file_version` (RT_VERSION -> VS_FIXEDFILEINFO), the pure formatter, and the SEH diagnostic suppression that file had never needed before | wave 15, W15-15 |
| `src/log.cpp` | the additive RIP-relative `lea` relocation in the detour engine, no, that is `patches.cpp`; **this file** gains field-width support for `%x %X %u` | wave 16, W16-01 |
| `src/patches.cpp` | dispatch ladder generated from the table; additive `lea rcx,[rip+disp32]` -> `movabs` relocation | wave 15, W15-09/W15-01 |
| `src/selftest.cpp` | contract checks driven by the table; 14 helpers marked `WP_NOINLINE`; `version_format`, `gri_zero_span_bounds`, `bodypart_clamp_bounds` and five width checks | wave 15 W15-10/W15-15; wave 16 W15-14/W16-01 |
| `build.sh` | `MSYS_NO_PATHCONV=1`; runs the stack-probe gate and its control before the link | wave 15, W15-12 |
| `WPatch.ini` | three new keys in wave 15 (`ClampErrorNameIndex`, `GuardRawInputFailure`, `EnableDebugDirectorGate`) and one in wave 16 (`ClampBodyPartIndex`); `BackgroundCakMount` prose corrected | wave 15; wave 16 |

### Tooling added for the analysis (read-only; none affect the shipped artifact)

| file | purpose | finding |
|---|---|---|
| `tools/rva.py`, `tools/scan.py` | PE section map, RVA<->offset, disassembly and xref helpers | wave 15 sweep |
| `tools/check_frames.py`, `tools/check_frames_control.sh` | the stack-probe gate and the control that proves it can still fail | W15-12 |
| `tools/ini_contract_check.sh` | exemption mechanism for intentionally-absent keys, checked both directions | W15-08 |
| `tools/measure_boot.ps1` | external boot measurement harness (launch half untested) | performance criterion |
| `tools/save_path_check.py` | proves no shipped patch sits in or is reached from the save path | W15-04/05 parking |
| `tools/w16_caller_survey2.py`, `w16_caller_survey3.py`, `w16_w15_14_survey.py` | call-site surveys for the unchecked-index findings | W15-13, W15-14 |
| `tools/w26_*.py` (24 files) | the 2K26 port study: vocabulary diff, reference scanner + control, director/blood scan, cak header and tail probes, FDIR locator, header-parse reader, name-hash test, Oodle harness and sweeps, dense-head scan, resolve-strings, registry-shape | ledger section E |
| `tools/verify_freeze.py`, `tools/verify_ledger.py` | the freeze verification pass | this document |
| analyzer verdict counts | the validator runs `analyze_boot.py` with `--require-budget-respected`, `--require-sequence-continues` and `--require-burst-accounting`, and a non-zero exit now makes the gate NOT CLEAN even when the six criteria pass. Those three requirements were previously printed and ignored | wave 18, V1 |
| `check_ledger.py` rejects a vacuous CHECK | a fourth way a CHECK can lie about itself: one that reads `$?` after a `$(...)` substitution, or echoes its own EXPECT unconditionally after a semicolon. `&& echo` and `|| echo` stay legal, as does an echo of a diagnostic token | wave 18, W3 |
| `tools/check_tools_compile.py` | every tool in `tools/` must parse. The static suite runs `check_ledger.py` and parses nothing else, so a syntax error in the file the user runs, or in any of the other 47 tools: was invisible to every gate. Compiles in memory, so no `__pycache__`; names the file and line. Gated as W5 | wave 18, W3 |
| criterion (i) when tasklist is indeterminate | the still-running guard answers True/False/None and treats None as not-running so an unavailable query never blocks a real validation: correct, and silent about its cost. With the query indeterminate and no shutdown line, (i) read as a crash when the game may simply be open. It now names both causes and what settles each. The verdict is unchanged in all four states | wave 18, W3 |
| `docs/BUILD-RUN.md` also carried wave-16 live instructions | "Expected output at the current checkpoint" (91,136 B / `5b4c3cff9d7b49fd` / `0x4c4c2aaa` / 192 selftests / 20 keys with 3 exempt) and a "what the log should say" block expecting `build id=0x4c4c2aaa`. Superseding note added; replacements measured (28 active INI keys, empty EXEMPT list), and the unmeasured patch-accounting lines deliberately left at wave 16 rather than guessed | wave 18, W4 |
| `docs/STATUS-MAP.md` was stale **in a file this session had already edited** | its header says it is "meant to be compared against the tree, not read as history", so every section-1 row is a current-state claim, and the selftest row said 192 checks against a build reporting 202. The previous turn added a row to that table and never read the rows beside it | wave 18, W5 |
| Swept all 84 repo markdown files for wave-15/16/17 artifact facts | 74 carry none; of the 61 surviving hits every one is a dated receipt, a now-marked wave-16 block, or new text quoting the stale value to explain it. The scariest-looking (the changelog header artifact line) sits under its own `## wave 16` heading where it belongs | wave 18, W6 |
| The 202 written into four docs was never measured | the only evidence was a recorded receipt, and gate-check honours a met gate from its recorded EVIDENCE: a claim about a past build, not a measurement of the present one. A fresh `build.sh` confirmed 202/202 with accounting closing on 202 logged PASS lines. The value was right; the reasoning that produced it was not | wave 18, W7 |
| `docs/BUILD-RUN.md` section 3/section 4/section 6 were **actively false**, not just stale | section 4 showed the deployed ASI as wave-15, concluded "the game folder holds an older ASI" (the ASI leg is green and byte-identical), and offered `tools/deploy.sh` as the remedy, which overwrites `Diagnostics=1`. A reader prepping the V1 boot would have destroyed that setting moments before the validation it was needed for. Rewritten to measured values; the wrong diagnosis corrected in place | wave 18, W8 |
| **`build.sh` writes `build/build-receipt.txt`; `tools/check_doc_artifacts.py` gates against it (G18)** | the structural fix, so the seventh hand-patch is the last one. Truth comes from the build that creates the artifact, not the ledger, because a recorded gate is a claim about a past build. Only each doc's declared current-facts region is judged: a changelog listing three waves' hashes is doing its job | wave 18, W9 |
| The gate's first run flagged 5 problems that were all **bugs in the gate** | suite count misread as selftest count; a value flagged on a line that disclaims it; a wrapped note whose qualifier sat on the previous line; a wrong changelog end marker; and the previous-wave column of a correct before/after table. Fixed four times rather than widening scope: a gate that calls correct documents broken is worse than none | wave 18, W10 |
| Negative test found 2 real gaps after 3/5 caught | a bare hash line (the word `sha` sat on the line above) and a count inside bold markers: precisely how BUILD-RUN and HANDOFF present the values. 5/5 now. Neither gap was found by reading the code; both by watching the gate fail to fail | wave 18, W11 |
| The gate total was **deleted, not updated** | adding G18 made `16 passed` stale the instant it was written. Gate count is a property of the suite, not the build, so every gate ever added invalidates it. Docs and ledger now state which gate is red and why: stable under adding gates; the total stays in the suite's own output | wave 18, W12 |
| **`py.cmd` at the repo root + shell-neutral CHECKs; `validate_w18_boot.py --brief`** | gate-check executes under cmd.exe and could run NO check in this ledger. The wrapper must be spelled with no path separator at all: `tools\py.cmd` loses the backslash to bash (`subprocess.run([shell, "-lc", CHECK])`) and cmd.exe rejects a forward slash. gate-check also captures only 488 chars, so the tool grew a `--brief` that suppresses detail only: verified 1732->124 chars, verdict and exit code identical | wave 18, W26 |
| **A first conversion dropped the runner from 17/17 to 6/17: reverted at once** | a known-good 17/17 outranks a broader conversion that does not work. `py.sh -c "..."` checks re-parse an inline script through four layers and stay bash-only; all nine are met, and gate-check never runs met gates | wave 18, W27 |
| **The real cause of `EXPECT=not matched` was quotation marks** | gate-check matches the EXPECT attribute's RAW value, so `EXPECT: "X"` searches for a string containing quotes, which cannot appear in program output. **Every quoted EXPECT in the ledger was unmatchable**, and invisible because the 15 met gates are never re-executed. 15 unquoted; both runners re-verified; gate-check went 15 met/2 unmet -> **16 met/1 unmet** | wave 18, W28 |
| **G19: V1's pass path is now MEASURED, not asserted** | `validate_w18_boot.py --selftest-analyze` on `analysis/fixtures/w18-healthy-boot-synthetic.log` with the artifact pinned: all six criteria PASS, analyzer exit 0 with BURST-ACCOUNTING-OK, conjunction CLEAN, **exit 0**. Until now "after a real boot the validator exits 0" was the one load-bearing claim in the ledger nothing had measured, and an unsatisfiable gate looks exactly like a waiting one | wave 18, W21 |
| The negative test reported a green integrity line while hashing **0** documents | started from the wrong directory. A proof that measures nothing must fail, so an empty or mis-rooted `docs/` is now a failure, not a vacuous pass | wave 18, W22 |
| Its masking-hole case did not test the hole | it replaced the selftest row 13 lines above the "Wave 16 shipped a variant" sentence its comment cited, re-testing that row. It now **inserts** a structured stale row immediately after that sentence: replacing a line cannot place a claim at a chosen offset | wave 18, W23 |
| Its INI-exempt case found an untested **pattern**, not a test defect | `EXEMPT` required a leading paren, but the real text opens that paren group for the *key* count: the exempt clause is its unparenthesised second half, so the pattern matched nothing and had done nothing since it was written | wave 18, W24 |
| **The V1 `exit=255` mystery, settled by a control** | G19 was new, so gate-check had no evidence and had to run it: same 255, no output. Across a full run: **17 gates, 2 RUN lines, 0 PASS lines**; gate-check runs only gates it has no evidence for, and the 15 met gates are never re-executed. So the ledger's CHECK form is Git-bash, gate-check runs under cmd.exe, and the two cannot meet. Documented in the ledger's How-to-run section | wave 18, W25 |
| The doc gate rebuilt to judge **structure, not vocabulary** | its word-keyed escape hatches (skip within 3 lines of "wave 16"/"supersede"/"used to") were a **masking hole**: PREBOOT line 21 mentions "Wave 16", silently suppressing checks on lines 19-23 inside the judged region. Now: fenced blocks and table rows only, prose out of scope by design and that limit is pinned by a test case | wave 18, W16 |
| Receipt extended with `ini_keys`/`ini_exempt`; stale-receipt guard added | the INI contract size was hand-typed in four docs and checked by **no** gate, though the build already knows it: parsed from ini_contract_check.sh's own output rather than re-derived. A receipt older than the artifact is now rejected, or a rebuilt binary would pass against the previous build's numbers | wave 18, W17 |
| CHANGELOG dropped from the judged regions | every entry is a receipt for an ended wave and its verification blocks are before/after tables with a prose "current" column: nothing parses it. The header says so rather than leaving a half-working region | wave 18, W18 |
| The negative test moved to a **temp dir**; it had been a gate that could damage the tree it inspects | it injected into the real tracked docs and restored them, so "cannot leave a document corrupted" held only by accident of the restore running, and it had already raised once mid-run. Now sandboxed, and it hashes all 21 tracked docs before/after. 7/7 in-scope caught; two of its own cases were also wrong (first-occurrence match, text quoted from memory) and only running it exposed that | wave 18, W19 |
| **Correction: the V1 shell-mismatch diagnosis was wrong** | gate-check's `exit=255 / no output` on V1 is not cmd.exe failing on a POSIX env prefix. Measured: G18 exits 0, V1 exits 2, and gate-check renders any non-zero exit as 255. Exit 2 is the validator's documented NO-BOOT code, so V1 is unmet because there is no boot, and will be met once there is. The CHECK was still simplified to the plain form every other gate uses, which is a consistency win, not a fix | wave 18, W20 |
| The doc-facts negative test promoted to `tools/negtest_doc_artifacts.py` and gated as **G18b** | a gate that has lost its teeth fails **open**: it prints OK forever and nobody notices, because what it stopped catching is what nobody checks by hand. 5/5 injected drifts caught, tree restored byte-for-byte each time | wave 18, W14 |
| Wiring G18b broke the ledger, and the ledger linter caught it | I inserted the block between G18's `CHECK` and its own `EXPECT`/`CWD`, so G18b inherited G18's CWD and G18 declared none. The pre-flight attribute check flagged it while wiring a *different* gate. Repaired by pure re-sequencing: 0 lines added, 0 lost, now 16/16 CHECKs on the pinned interpreter | wave 18, W15 |
| Documentation sweep made reproducible | `analysis/scratch/w18-doc-sweep.py` -> `.txt`: 82 files, 73 clean, 65 hits, **UNJUSTIFIED-HITS 0**, with per-hit justification. It disclosed that its first run said 14 and it then changed a rule; both justifications were checked against the files and hold | wave 18, W13 |
| `docs/PREBOOT-CHECKLIST.md` was the dangerous one | the document to follow *before* a boot expected `build id=0x4c4c2aaa` and 192 selftests, while a wave-18 boot prints `0xc59ee61f`, so the one file meant to catch a broken deploy would have called a good deploy broken, on the boot this wave is waiting for. It also never mentioned the fast-forward, so the boot's purpose was invisible. Wave-18 state prepended as a superseding section by the file's own convention; older sections left verbatim, byte-verified through a lossless round-trip | wave 18, W3 |
| `docs/HANDOFF.md` and `docs/STATUS-MAP.md` were stale | the handoff claimed artifact 91,136 B / `5b4c3cff9d7b49fd` / selftest 192 and **"Nothing deployed: the game folder still holds the wave-15 ASI"**, all false, and the fast-forward was missing from its open questions: in a document written for "a future session with no memory of the work". Section 1 became wave 18, with the pending boot and the unestablished claim as their own rows (both of those rows were restated again in waves 20 and 21, when the user confirmed the feature on screen and the claim moved from 'not confirmed' to 'confirmed, unrecorded in the log'); sections 2-6 are marked as the wave-15 analysis rather than restated in the present tense | wave 18, W3 |
| the wrapper stops overstating a log-only pass | `validate_boot.cmd` printed `RESULT: all six V1 criteria passed.` AFTER the validator's own caveat, so the loudest line on screen cancelled it. Both the RESULT line and the exit-code table now carry the caveat. All six branches re-established against the current file text (0/1/2/3/unexpected 7/empty) | wave 18, W3 |
| V1 needs a second witness | the six criteria are all read from `WPatch.log`, which records frames forced and movie close reasons, and nothing about the screen. Both pre-refinement defects were visible and silent in the log: a still frame that never updated, a movie stopped in a held frame, so a boot could pass all six while the feature was visibly broken. The harness now asks for the observation and states that a visual disagreement outranks a passing log | wave 18, W3 |
| gate W4 names its subject | `verify_artifact_contents.py` DERIVES the archive path from build/'s own PE timestamp instead of globbing. A hand-rolled equivalent that took the first artifact alphabetically compared the deployed build against the archived 37,888-byte w17 build and reported a mismatch that does not exist. Deriving is deliberate: a glob goes red on a stale pick, and a literal path is a one-line update per build bump that gets forgotten, which is what happened to the validator's artifact pin this wave, and what turned W3 red until the rehearsal's fixture was derived from it. An earlier version of this row claimed W4 should go red until the ledger records the new artifact; that was disproven by the very bump it was written for: W4 stayed green precisely because it derives | wave 18, W3 |
| every red criterion names what to check | criteria (ii), (iii) and (iv) each point at the specific thing to look at first: the INI pair, or (iv) the fact that the B5 probe writes nothing unless Diagnostics=1, which is the one criterion a healthy boot fails on configuration alone. Hints appear only on the failure path | wave 18, V1 |
| failures name what to check | a red boot now says where to look, not just what failed. The most common failure: the fast-forward never engaged: points at the exact INI combination that shipped as a silent no-op on 2026-09-15 | wave 18, V1 |
| burst telemetry in the report | criterion (iii) now reports each forced movie's timed-run count and frames per run. The per-tick quota is the one refinement bound with no other visibility, and it is what distinguishes forcing spread across ticks from one pump: the old frozen-picture defect. Reported, not failed | wave 18, V1 |
| criterion (iii) asks whether the film played out | V1 could not distinguish the refined force path from the pre-refinement defect, because `budget-exhausted` was one of the four recognised stop reasons, so a startup movie cut off mid-story at the budget passed. It now fails on that shape, while treating 1-2 frames short as the library's own end test working | wave 18, V1 |
| `tools/verify_artifact_contents.py` | asserts the SHIPPED binary carries the revert: B6's log string absent, the eight fast-forward strings present, and build/, the game folder and the archived artifact byte-identical. B2 only ever proved this about the source; a stale artifact would have shipped B6 with every source gate green. Gated as W4 | wave 18, B2 |
| INI comments corrected for honesty | `SkipIntroMovies` promised "get to the main menu quickly", which was never established: 96.5% of a forced movie's on-screen time is outside the fast-forward, and no `SkipIntroMovies=0` boot exists to measure against. Template and deployed copy now state the mechanism and the boundary, identically | wave 18, C1 |
| `tools/rehearse_live_path.py` | walks the whole live path: archive, judge, analyzer, combined verdict, exit code: against scratch stand-ins, without launching the game, and asserts a clean boot exits 0 and a known-bad boot exits 1. The one sequence a real boot takes, rehearsable without one; gated as W3 | wave 18, V1 |
| all three no-data branches executed | the NO-BOOT refusal can name never-launched / faulted-after-deploy / undetermined, and all three are now driven rather than described: including the faulted case, which is how "the plugin failed to load and wrote no log" gets diagnosed by the tool | wave 18, V1 |
| verdict lines in prose | the criteria report printed `hook faults=None` and a bare `session: ('2', '1', ...)` tuple: Python reprs where a person reads a verdict. Now `hook faults=unknown (no shutdown line)` and a labelled session line; swept over 186 verdict lines from every fixture and archived boot, no others remain | wave 18, V1 |
| exit-3 guard, executed | the still-running guard is now asserted end to end: with the game faked as running and the log deliberately newer than the deploy, the harness returns 3 and archives nothing. Covered by section D of `tools/selftest_archive_step.py` (10 checks, gate W2) | wave 18, V1 |
| archive keeps every boot | the archive-before-read step now keeps BOTH boots when two land in the same minute (the stamp is minute-resolution, and `wp_log_open` is `CREATE_ALWAYS`, so the archive is the only copy of the evidence), re-running the check is idempotent, and a failed copy refuses instead of tracebacking. Covered by `tools/selftest_archive_step.py` (8 checks, gate W2), which is known to fail against pre-fix code | wave 18, V1 |
| still-running guard (exit 3) | the validator refuses to judge a log the game is still writing, and says to close the game first. Without it, running the check with the game open would archive a half-written log, find no detach-time `shutdown:` line and report a clean boot as failed | wave 18, V1 |
| `tools/validate_boot.cmd` | double-click entry point for the wave-18 boot validation: resolves its own repo, runs the validator, and spells out what the exit code means (0 all criteria passed / 1 judged and something failed / 2 no boot yet). Exists so the check does not require assembling a pinned-interpreter Git-bash one-liner by hand | wave 18, V1 |
| `analysis/fixtures/w18-healthy-boot-synthetic.log` | a hand-written boot log on which the validator returns CLEAN: all six criteria AND the analyzer verdict, so the checker can be shown a boot where nothing is wrong. Carries the real startup, cfg and burst-run shapes; a version that satisfied the criteria but failed the analyzer would have been a fixture asserting something the checker rejects. Evidence about the CHECKER, not the game: it carries a synthetic banner and lives in `fixtures/` so a validation can never read it as a real boot | wave 18, V1 |
| `tools/verify_ledger_checks.py` | executes every `CHECK:` in a ledger and compares it to its own `EXPECT:`. gate-check honours a met gate from its recorded evidence and only executes the unmet ones, so a CHECK that has been edited into something broken keeps reporting "met": the linter (`tools/check_ledger.py`) catches wrapped CHECKs and unpinned interpreters but cannot tell whether a CHECK prints what it promises. Found three broken-while-met CHECKs in this wave's own ledger | wave 18 |
| `tools/validate_w18_boot.py` | the wave-18 V1 boot acceptance test: archives the live log before reading it (the game truncates it every launch), refuses a log older than the deployed ASI, then applies the six acceptance checks and runs the existing analyzer against the archive. `--selftest` proves the check code against an already-archived boot. A refusal also names its cause, never launched, faulted since the deploy (a plugin that fails to load leaves no log at all), or undetermined: by asking Windows for the game's fault events | wave 18, V1 |

### Complete list

Every file that differs from `backup/pre-re-2026-09-14/`, or is new since it. Generated by walking the

tree rather than written by hand, so it cannot silently miss one.

```
WPatch.ini
build.sh
src/ini.cpp
src/log.cpp
src/main.cpp
src/patches.cpp
src/patches.h
src/patches/boot.cpp
src/patches/input.cpp
src/patches/input.h
src/patches/oversight.cpp
src/patches/oversight.h
src/patchkeys.h
src/pe.cpp
src/selftest.cpp
src/wpatch.h
tools/check_frames.py
tools/check_frames_control.sh
tools/ini_contract_check.sh
tools/measure_boot.ps1
tools/rva.py
tools/save_path_check.py
tools/scan.py
tools/validate_w18_boot.py
tools/verify_ledger_checks.py
tools/w16_caller_survey2.py
tools/w16_caller_survey3.py
tools/w16_w15_14_survey.py
tools/w26_cak_head.py
tools/w26_cak_path.py
tools/w26_cak_sample_scan.py
tools/w26_cak_tail.py
tools/w26_cak_toc_step1.py
tools/w26_dense_head_scan.py
tools/w26_dense_probe.py
tools/w26_director_blood.py
tools/w26_fdir_locate.py
tools/w26_feature_probe.py
tools/w26_hash_test.py
tools/w26_hdr_offsets_test.py
tools/w26_header_fields.py
tools/w26_header_parse_read.py
tools/w26_oodle_call.py
tools/w26_oodle_check.py
tools/w26_oodle_sweep.py
tools/w26_open_path_deep.py
tools/w26_registry_shape.py
tools/w26_resolve_strings.py
tools/w26_roster_vocab.py
tools/w26_scanner_control.py
tools/w26_toc_names.py
tools/w26_toc_sites.py
tools/w26_transform_hunt.py
tools/w26_verify_helpers.py
tools/w26_vocab_diff.py
```

### Deploy gate: the INI leg now judges semantics, not bytes (2026-09-26)

G6 compared `WPatch.ini` to the template byte for byte, which made it permanently
red for any user who had set a preference, and a gate that always fails
certifies nothing, so a real stale-binary failure would hide behind the same red.
`WPatch.asi` is still compared byte-exact; the INI is now compared semantically
against a declared list of intentional user divergences, each printed rather
than hidden, with values pinned and the movie keys required to be armed. Seven
failure modes are proven, including stale binary, typo'd key and disarmed movie
key. `DEPLOY-MATCHES-BUILD` is unchanged, so no gate EXPECT moved. Suite: 20
passed, 0 failed.

## 2026-09-27: films are selected by LENGTH, not by a time window

The 2026-09-27 wave closed a defect that made the game unplayable, and the fix
rests on a measurement rather than a guess.

THE DEFECT. A total-skip answered BinkWait "finished" for every film the plugin
matched, and films were matched by a 90-second window from boot. That matched
everything the game plays in its first 90 seconds: the menu background, both intro
films, and the three match-entry films. Six opens, all `matched=1`. The three
fight films were told the movie had finished and never closed, and a movie slot
the game still believes is playing is a black screen on entering a match. The
menu background's loop ended one frame in, which is a frozen menu. One defect,
two symptoms, and the user's report named both before the log was read.

WHY A WINDOW COULD NOT BE MADE SAFE. The gate is not 90 seconds; it is the gap
between the last intro film and the first match film, and that gap is however long
the player took to press a button. Measured: 3 seconds in the failing run.

THE MEASUREMENT THAT REPLACED IT. SkipIntroMovies=1 with IntroWindowSeconds=0
installs all five Bink hooks and matches nothing: the window branch is guarded
by `intro_window_seconds > 0` and the list is empty, so the game plays every
film at normal speed while the plugin records all of them. Nineteen films, none
skipped (analysis/boots/2026-09-27-0129-w18-observation-boot.log):

    3373  KB2j....-. , the menu background, three times
     832  WWE_Signature_open.bk2, the intro
     300  Movies/titantron/ent_*.bk2, the arena billboards
     228  Load_Screen_Log..., the loading screen
     451  the longest film that must play; 103-451 across the entrances

**CORRECTED 2026-09-27 (wave 19): the two film names in the list above, and in
the rest of this document, were the wrong way round, and so was the INI comment
this entry describes.** The frame counts were always right. `WWE_Signature_open.bk2`
(832 frames, opens at t=10375ms straight after launch and plays 17.5s at 29.9 fps)
is THE INTRO. `KB2j....-.` (3373 frames, opens at t=28109ms and again at
t=105421ms and runs 61 seconds) is THE MENU BACKGROUND. Timing and duration
settle it, and the user's own vocabulary settles it too: they call the 832 film
the intro and say it is "not skipped anymore", which is literally true, because
in the 2026-09-12 07:50 boot that film WAS matched and forced 817 advances to
`at-last-frame`. The threshold paragraph above is therefore also wrong as a
consequence, and is restated under "wave 19" below.

WHAT WAS REFUTED ON THE WAY. Bit 26 of the BinkOpen flags was proposed as the
discriminator, and the observation boot refuted it: bit 26 is clear on the menu
background AND on both arena billboards, and set on the intro AND on every
entrance cutscene. It tracks whether a film is memory-backed, not whether it is an
intro. The length rule was already implemented when that data arrived, and the
data confirmed it. An exhaustive SkipMovieNames list was shipped first and is
retained as a guard, but it cannot select the intro: those films open from
memory, `KB2j` is the Bink2 file signature rather than a path, and the three
spellings seen across one boot are the header bytes, not a name.

THE DECIDING VALUE IS NOW IN THE LOG. `end=` appears on the open line, not only on
the close line, and the close line is exactly what a wedged film never produces.
A film that opens, matches, and is never closed left no record of the frame count
its skip was decided on. Both failures this session had the deciding value absent
from the record: first the unreadable name, then the invisible frame count.

KNOWN LIMIT, STATED. The rule is "long film", not "the film named X". It rests on
two boots. If WWE ships an entrance cinematic longer than 2000 frames it will be
skipped; there is no evidence of one, and the alternative: a 3-second timing
margin: has already been observed silently skipping the player's own cutscenes.
The constant is the one line to change.

Tooling, all proven rather than asserted: `end=` is optional in analyze_boot's
RE_OPEN so the archived boots still parse and G7/G8/G14/G17 stay green;
negtest_doc_artifacts.py had hardcoded two of the facts it verifies and had a
crashing STALE error path (one %s, two arguments); and G22's own fixture cases
now anchor on derived patterns rather than literals.

### The budget does not truncate the skip, and here is the arithmetic

`wp_movie_budget` gives an in-window film 3600 forced advances and an out-of-window
film 6000, so the intro, which plays inside the window: takes the *smaller* one.
That is worth answering explicitly rather than leaving implied, because the
deployed INI carries `IntroWindowSeconds=90` and so every film in the first ninety
seconds takes the 3600 branch.

It does not truncate the skip. `wp_movie_at_end` stops the pump at
`frame_num + 2 >= frame_end`, so a film reaches its OWN end before the budget is
reached. For the intro that means 832 frames against a 3600 budget: **2768
frames of headroom**. (This paragraph originally read "the intro's own end is
3373 frames ... 227 frames of headroom"; both numbers came from the film-name
swap corrected in the wave-19 section above. The 227 belonged to the 3373-frame
menu background, and the budget is compared against whichever film is matched,
so the headroom is the matched film's length, not a fixed number.)

Films that are *not* matched take the same branch, and that is harmless by
construction rather than by luck: `wp_movie_should_force` returns false on
`!s->matched` before the budget is ever consulted, so a short film is never
forced and its budget is never reached. The menu background (3373), the
billboards (300) and the entrance cutscenes (103-451) are unaffected by which
branch they land in.

The reason the smaller budget is safe is the match decision, not the budget. Which
is the whole point of the length rule replacing the window.

## wave 19 (2026-09-27): the wave-18 boot came back rejected

**V1 is REJECTED.** Build `0x352f06ad` booted 2026-09-27 16:56; archive
`analysis/boots/2026-09-27-1656-w18-boot.log`. The user's account: fights start
normally, the **menu background video is frozen**, the **intro is not skipped**
anymore. The log corroborates both without being able to decide either: it
records frames forced and movie close reasons, and nothing about the screen,
which is exactly why this gate was given a second witness.

### Corrected (documentation, no code impact)

| change | motivated by | notes |
|---|---|---|
| the two film names were SWAPPED in the INI comment, this changelog and the impl log | the 16:56 boot, and the user's own words | `WWE_Signature_open.bk2` (832 frames, opens at t=10375ms the instant the game comes up, 17.5s at 29.9 fps) is **the intro**. `KB2j....-.` (3373 frames, opens at t=28109ms and again at t=105421ms, runs 61s) is **the menu background**. The frame counts were right; the names were not. The swap was provable from timing alone and the user's "not skipped anymore" is literally accurate: the 09-12 07:50 boot forced that 832 film 817 advances to `at-last-frame`. The INI's honest disclaimer (this key does not shorten how long a screen stays on screen; the game's own timing decides that) is unchanged and still stands |
| the length threshold's placement, restated correctly | the same swap | the admissible band is **(451, 832]**: 451 (`KB2j.UZ`) is the longest film that must play, 832 is the shortest that must be skipped, and they are the only two measured lengths between 300 and 3373. The old "2000 sits in an empty gap" paragraph was reasoning from the swapped names and does not hold |
| "live-proven" no longer covers the refined machinery | this verdict | it applied to the **pre-refinement** force path only. `WP_SKIP_PER_TICK` / `WP_SKIP_END_MARGIN` / `WP_FORCE_MAX_MS` had their first live run in wave-18 and it failed. Wave-18's own framing: "self-tested 202/202 and re-arms live for the first time in this wave": was accurate when written; the boot is the answer it was waiting for |
| a withdrawn claim in the impl log | wave 19 | the note asserting that gate W4 "SHOULD go red after the next rebuild" is falsified: W4 stayed green across `0x352f06ad` because the archive path is derived from the build's PE timestamp rather than pinned. History kept, sentence withdrawn: a red W4 is not the expected steady state |
| the `memory=` inference, named so it stops being re-derived | three documents repeat it | correlating `memory=` with `matched=` in one log suggests `memory` gates matching. It does not: `wp_movie_matches` takes three parameters and `memory` is not one of them. The 09-12 07:50 boot is the disproof: same `memory=1`, same flags, same handle, `matched=0` there and `matched=1` at 06:15 |

---

## wave 20 (2026-09-27): "the fix was half a fix"

Artifact: `build/WPatch.asi`; 104,960 bytes, sha256[:16] `0e14e9c391398d76`, build id `0xbfde4952`.
Previous: `5f8a93e9c2f2e3be` (wave 19, build id `0x76e3f236`). Deployed to the game folder.

THE FINDING THIS WAVE IS ABOUT. Wave 19's fix moved the total-skip latch's trigger from
"any decoded frame" to "at the film's own end", and the mid-film freeze went away. It also
created an end-of-film freeze, and it looked like progress at every step in between. The
latch is the finding. It was a leftover from B6 (the NULL-return skip wave 18 removed) and
it existed to make *skipping* work, back when skipping meant abandoning a film: the plugin
answered `BinkWait` "finished" so the pump would drop the movie and move on. Wave 18
replaced abandonment with fast-forwarding and left the latch sitting in the path. Nothing
about that left the mechanism wanted.

### Removed

| change | motivated by | notes |
|---|---|---|
| the total-skip latch, in full: the `wp_movie_should_declare_finished` predicate, the `total_skipped` movie-slot field, its branch in `hook_BinkWait`, and the `total-skipped` case in `wp_movie_stop_reason` | the end-of-film freeze the 2026-09-27 18:35 boot left on screen | The writer now emits four stop reasons (`at-last-frame`, `budget-exhausted`, `wall-capped`, `still-under-budget`) plus an empty reason for a film that was never forced, and `total-skipped` is produced by no code path. `hook_BinkWait`'s only forced return left is a zero, so a film is ended by the game's own next signal rather than by the plugin pre-empting it. A tombstone at the old predicate's home in `src/hooks.cpp` records the site, the shape it had, and why nothing replaced it: the shape a later reader needs in order not to re-add it |

THE EVIDENCE THAT THE LATCH BOUGHT NOTHING. Same film, same forced count, same final
frame: the 18:35 build below still had the latch in the path:

```
09-12 07:50 reference   WWE_Signature_open.bk2   forced=817  frame=831/832  dur=22140ms  at-last-frame
2026-09-27 18:35        WWE_Signature_open.bk2   forced=817  frame=831/832  dur= 8000ms  total-skipped
```

22140ms to 8000ms is 2.8x, and the only thing the latch changed on that line is which word
explains it. What it changed on the screen is that the last decoded frame stayed
composited: the plugin had told the game the film was over at 831 of 832, and a hold the
library would not have produced, because at 831 of 832 the next signal *is* the end. One
held frame, on the intro and on the menu background alike, is what the user called
"frozen".

### Fixed

| change | motivated by | notes |
|---|---|---|
| `tools/analyze_boot.py`'s memory/name consistency check | it fired on 5 opens across 3 archived boots and caught nothing | it asserted `memory == binary`, which is false. Open #5 of the 18:35 boot is `name="KB2j,C%"` over raw bytes `4B 42 32 6A 2C 43 25 00`: the Bink magic, a little-endian file size (`0x0025432C`) and a NUL: a normal memory-opened film whose header happens to be printable. Replaced with two one-directional clauses, with the bit read out of `src/hooks.cpp` (`WP_BINK_OPEN_MEMORY`) rather than carried in the analyzer. The genuine contradiction is the one that survives: `memory=0` (the game passed a name, and an asset path is ASCII) together with non-printable bytes at that pointer. `memory=1` with printable bytes is not a contradiction and is never reported. Across all 157 opens in `analysis/boots/`, 41 are `memory=0` and every one of them is printable |

### Verification

| check | wave 19 | wave 20 |
|---|---|---|
| `bash build.sh` | BUILD-OK | **BUILD-OK** |
| selftest | 231 passed / 0 failed (counted in the 18:35 boot's own log) | **243 passed / 0 failed** |
| INI contract keys | 28 (0 exempt) | **28 (0 exempt)** |
| game-side key table | 21 rows | **21 rows** |
| movie close reasons the writer can emit | 5, plus the empty one | **4, plus the empty one** |
| `tools/run_gates.sh` | every gate green except G6's INI leg | every gate green except G6's INI leg |

THE LESSON, which is the wave's actual subject. A fix that moves a mechanism's trigger
without asking whether the mechanism is still wanted is half a fix. Wave 19 moved the latch
from "any decoded frame" to "at the film's end": that cured the mid-film freeze, created
the end-of-film freeze, and every intermediate measurement was an improvement. The related
failure is the mirror of this one and is recorded here because the same boot teaches both:
**the 18:35 boot passed all six log criteria and was still wrong on screen.** A green log
is not evidence of a working feature. The two are separate witnesses and neither
substitutes for the other.

---

## wave 21 (2026-09-27): "delete what the dead servers killed, and stop writing novels in a config file"

Artifact: `build/WPatch.asi`; 103,936 bytes, sha256[:16] `4859e0e3a43780fe`, build id `0x8939b1c4`.
Previous: `0e14e9c391398d76` (wave 20, build id `0xbfde4952`). Deployed to the game folder.
The artifact is 1,024 bytes smaller than wave 20's, which is about what the removed
installer and the one-row-shorter key table come to.

### Removed

| change | motivated by | notes |
|---|---|---|
| `RecoverFactionLockouts`: the `X(recover_faction_lockouts, ...)` row in `src/patchkeys.h`, `wp_patch_g1a3_install` in `src/patches/oversight.cpp` and its declaration in `oversight.h`, and the document rows | MyFaction's online service is gone, so the error codes the patch was built for can no longer arrive | The site was a 13-byte in-process edit, rva `0x1f7240d`, `02`x13 to `00`x13, in `FUN_141f72310`'s ResetErrorStatus class table. A byte of `0x02` in a slot means "this recorded error code is unrecoverable", which routes the code to the path that says so and never retries; zeroing the 13 bytes reclassified codes `0x61`-`0x6d` from sticky to recoverable. The game-side key table went **21 rows to 20**, and the INI key went with it. A tombstone in `src/patches/oversight.cpp` records the site, the byte pattern and the reason, in the style of the wave-20 tombstone in `src/hooks.cpp` |

### Corrected (documentation, no code impact)

| change | motivated by | notes |
|---|---|---|
| the premise the removal was justified by, which was partly wrong | reading the codes from the game's own name table instead of from the patch's name | five of the thirteen are account-linking and do die with the servers; five are generic command-execution preconditions with nothing to do with MyFaction. Full reading below |
| 15 comment blocks in `WPatch.ini` tightened | an internal review template had leaked into a user-facing config file | recognisable by three literal labels: `What you will notice:`, `How to tell whether it ever fires:`, `Cost:`. Details below |
| `tools/negtest_doc_artifacts.py` pinned its INI-key-count injection anchor to the literal `28`, so removing a shipped INI key broke the test's ability to find its own anchor | the doc-facts gate's own negative test has to survive a key count changing underneath it | the anchor is now derived from `build/build-receipt.txt`, joining `sha16`, `build_id` and `selftests`, which that file had already moved onto the receipt for exactly this reason |

THE PREMISE, READ FROM THE GAME. At rva `0x299fa30`, the game's own name table:

| codes | names | what they are |
|---|---|---|
| `0x64` `SsoMustBeLoggedIn`, `0x65` `SsoAccountTypeMustBePlatform`, `0x69` `Sso_AlreadyLoggedIn`, `0x6a` `SsoAccountIsAlreadyLinked`, `0x6b` `SsoAccountIsNotLinked` | account-linking | these **do** die with the servers, and the patch is genuinely dead for them |
| `0x63` `FeatureIsNotInReadyState`, `0x67` `FeatureIsNotInCorrectFsmState`, `0x68` `InvalidArguments`, `0x6c` `NotInCompletedState`, `0x6d` `NotInValidMode` | generic command-execution preconditions | produced by `FUN_141f6d920`, a bitmask validator with 37 corpus callers across the feature-command FSM family (`0x141f6c000`-`0x141f8f000`, 15 vtables) |

So the patch was a generic stickiness fix wearing a MyFaction name, and its removal is a
**behaviour change**, not a provable dead-code deletion. Two bounds cut the other way and
belong in the record beside it, because they are why the change is low-risk: no boot log
under `analysis/boots/` has ever recorded one of these codes, so the patch has no archived
receipt of having changed anything; and the recover path is reached only virtually
(ResetErrorStatus at vtable+0x98, no static caller), so neither side was ever observed end
to end.

THE INI PROSE PASS. The style defect was an internal review template that had leaked into a
file a player reads once, answering objections nobody had asked, at length.
`ClampBodyPartIndex` ran 22 lines for a setting that needs 4. `SkipIntroMovies` ran 17,
including a paragraph of frame-count measurements (832 / 3373 / 300 / 228 / 103-272 / 451)
and a derivation of where the cut-off sits; that paragraph became one line stating the
rule. The `; --- Wave 17 quality fixes ---` header was deleted: wave numbers are internal
tracking and mean nothing to a player reading a config file. The longest surviving block is
13 lines (`ClampBodyPartIndex`) and every line in it is load-bearing. Every actionable
caveat survived, including the `BackgroundCakMount` accepted-but-inert note, the
`ChainsawSfxFix` three-state `2` log-only state, the `SkipBinkSkipDecode` set-to-0 advice,
the `DisableRedirectFollow` turns-following-off-rather-than-limiting distinction, and the
`ClampBodyPartIndex` deliberate trade of a visible wrong answer for an invisible garbled
one. **Key names, values and sections are unchanged apart from the one deletion**: this
was a comment pass, and the INI contract gate is what proves it.

THE ANCHOR FIX, and why it failed loudly instead of quietly.
`negtest_doc_artifacts.py` injects a known-wrong value into a *copy* of the documents to
prove the doc-facts gate can still fail, and it located its INI-key-count anchor with a
literal. Removing a shipped key meant the literal no longer appeared, so the test reported
`STALE` (an error about its own anchor) rather than passing. That is the good outcome: the
file's own comment records that a hardcoded per-build anchor "is what made this test report
MISSES that had nothing to do with the gate", which is the failure mode a hardcoded anchor
invites in the other direction.

### Verification

| check | wave 20 | wave 21 |
|---|---|---|
| `bash build.sh` | BUILD-OK | **BUILD-OK** |
| selftest | 243 passed / 0 failed | **243 passed / 0 failed** |
| INI contract keys | 28 (0 exempt) | **27 (0 exempt)** |
| game-side key table | 21 rows | **20 rows** |
| movie close reasons the writer can emit | 4, plus the empty one | **4, plus the empty one** |
| INI comment blocks longer than 13 lines | 2 (`ClampBodyPartIndex` 22, `SkipIntroMovies` 17) | **0** |
| `tools/run_gates.sh` | every gate green except G6's INI leg | every gate green except G6's INI leg |

No feature claim is made or changed by this wave. The startup-movie fast-forward is
untouched by it; what changed is that one game-side key is gone and the file a player reads
is a fraction of the length it was.

---

## wave 22 (2026-09-27): "three features that were not doing anything, and a config file written for a person"

Artifact: `build/WPatch.asi`; 100,352 bytes, sha256[:16] `5dae06f61a4d817a`, build id `0x78825edc`.
(Restated from `build/build-receipt.txt` on 2026-09-28, once the build had actually run; the entry
was first written with these deliberately absent rather than guessed.)
Previous: `4859e0e3a43780fe` (wave 21, build id `0x8939b1c4`).

Three features were removed outright, at the user's request. Two of them were doing nothing; the
third had never been measured, which is a different reason and the record keeps the difference. The
point of the wave is that a switch reading `1` in the INI is not evidence the thing it switches runs.

### Removed

| change | motivated by | notes |
|---|---|---|
| `SkipSplashScreen`: the `LoadImageA` IAT detour (`src/hooks.cpp`), the `WP_RVA_LOADIMAGE_A` slot constant, the `g_real_LoadImageA` forwarding pointer, the `g_skip_splash` config mirror, the key's `WpConfig` field, its parse branch, its `cfg:` log field and its status rows | the thing it suppressed is not there to suppress | `splash.bmp` is not shipped in the game directory, so the retail build already fails that load and `LoadImageA` already returns NULL. **The hook reproduced shipped behaviour**, and what it bought was an IAT detour plus a filesystem probe that could only ever fail. Its compiled default was 0 and the shipped file set it to 1, so it installed on every boot and a user who turned it off got nothing either. This was never a feature doing real work and the record does not pretend otherwise. Site: IAT slot rva `0x297d948`, one call site rva `0x232c35`, in the splash WndProc `FUN_140232b20` |
| `BackgroundCakMount` (B1): the `X(background_cak_mount, ...)` row in `src/patchkeys.h`, `wp_patch_b1_install` in `src/patches/boot.cpp`, and the shipped INI key | the key was accepted-but-inert, and that state was a standing trap | withdrawn 2026-09-13 and inert since; the installer only logged a withdrawal line and returned `WP_FALSE`, which is why it was one of the three skips in every boot line. Wave 22 takes the key too, so nothing about it remains in the plugin. The reason the inert key mattered: `docs/HANDOFF.md` section 4 warned that anyone "fixing" it by wiring it up would reintroduce the 2026-09-12 boot crash, and a key that is not parsed cannot be wired up. Site and full reasoning unchanged at rva `0x282bc0` |
| `EnableDebugDirectorGate` (W15-07): the `X(enable_debug_director_gate, ...)` row, `wp_patch_w15_07_install` in `src/patches/oversight.cpp`, and the shipped INI key | what it enabled downstream was never verified, and it could break or hang a scene | the only row in the table shipping `0`. It flipped the director condition `GameType.IsDebug` from a hardcoded FALSE to TRUE. The value slot and the exact bytes are known; the consumer of the condition and the data-side effect are not, and no boot log under `analysis/boots/` ever set the key to `1`, so there is no measurement in either direction. An unproven opt-in with that failure mode was removed rather than kept. Site: rva `0x194d297`, 8 bytes `49 c7 40 08 00 00 00 00` -> `49 c7 40 08 01 00 00 00 00` |

Each removal leaves a tombstone comment at its old home recording what it was, its address or key
name, and why it went: the wave-20 and wave-21 convention. The site records, with the bytes, are
in `analysis/scratch/VERIFIED_SITES.md` under "2026-09-27: Wave-22: three sites removed".

A deployed INI that still carries any of the three keys now reads them as **unknown** keys, which
is the honest outcome for a key that no longer means anything: it is counted as unknown, nothing is
installed, and no log line claims a feature.

### Corrected: the INI was rewritten for a reader, not for a reviewer

| change | motivated by | notes |
|---|---|---|
| the shipped `WPatch.ini` was rewritten to much shorter, plainer prose at the user's direction | the previous text read as machine-written padding, and the user had to edit it by hand to make it readable | what the file is now, measured: 135 lines, 5,715 bytes, LF only, plain ASCII with no em dash, en dash or curly quote anywhere in it. The 4-line header block and the `[WPatch]` / `[Diagnostics]` section headers are unchanged word for word. Comments are short plain sentences, one blank line between every entry, no commented-out key lines at all. Comment lengths are deliberately uneven, 1 to 8 lines: on the rewrite slice's account, ten entries were rewritten by hand and the rest were left as they were, so a few are still longer than the new ones. Nothing in the file obeys a maximum comment length, and that is the point (it is a standard, not a lint. Nothing was invented as a rule the file does not follow) the standard is the user's own, applied unevenly on purpose |
| `docs/FINDINGS-LEDGER.md` W15-07 row | it still read "shipped `EnableDebugDirectorGate`, **ships 0**" | now states the key and the patch are removed, with the date and the reason; the finding itself stands and its evidence is untouched |
| `docs/FINDINGS-LEDGER.md` DisableRedirectFollow honesty row | it said the "removes rather than caps" distinction was "said in the code comment **and in the INI prose**" | the rewritten INI line states what the setting does in one sentence and no longer carries the distinction. The code comment still does, which is where the claim now rests |

### Verification

Facts measured from the tree, and only those. The build-derived rows were first written as
`RECEIPT PENDING` rather than filled with a number nobody had measured yet, and were restated on
2026-09-28 from `build/build-receipt.txt` after the build ran.

| check | wave 21 | wave 22 |
|---|---|---|
| `bash build.sh` | BUILD-OK | **BUILD-OK** |
| artifact size / `sha256[:16]` / build id | 103,936 B / `4859e0e3a43780fe` / `0x8939b1c4` | **100,352 B / `5dae06f61a4d817a` / `0x78825edc`** |
| selftest | 243 passed / 0 failed | **241 passed / 0 failed** |
| INI contract keys | 27 (0 exempt) | **24** (0 exempt) |
| game-side key table | 20 rows | **18 rows** (counted in `src/patchkeys.h`; 20 - `BackgroundCakMount` - `EnableDebugDirectorGate`) |
| game-side rows shipping `0` | 1 (`EnableDebugDirectorGate`) | **0**: all 18 remaining rows ship `1` |
| expected boot line | `17 applied, 3 skipped` | **`18 applied, 0 skipped`**, derived not observed: the first time in this project's history that nothing skips |
| uncommented key lines in the shipped INI | not counted at wave 21 | **24**, with 0 commented-out key lines (a different measure from the INI-contract row above, which counts declared keys) |
| longest INI comment block | 13 lines | **8 lines** |
| `tools/run_gates.sh` | every gate green except G6's INI leg | **25 passed, 0 failed** (`ALL-STATIC-GATES-PASSED`) |

The selftest count fell from 243 to 241, and that is the removals, not a loss: two checks went with
the two dead subsystems the wave deleted. No check was deleted to make a count come out right: the
accounting row is 241 == 241, against 243 == 243 at wave 21.

The derived boot line moved because the arithmetic moved, and a reader can check it: `18 applied,
0 skipped` is 18 rows in `src/patchkeys.h`, all shipping `1`, against a deployed INI in which the
user has now set `ClampBodyPartIndex=1`; it was the last key sitting at `0` there. The three
skips it replaces were B1 (installer refused), the debug gate (shipped `0`), and
`ClampBodyPartIndex` (`0` in the user's INI).

What the wave does not claim: no feature claim is made or changed. No patch that worked stopped
working, and the three that went had no working behaviour to lose. The fast-forward is untouched.

---

## validation-harness fix (2026-09-28): no wave, no binary change

**No artifact changed.** `build/WPatch.asi` is still the wave-22 build `0x78825edc` and the deployed
copy still matches it. This fixes the tooling that *judges* a boot, not the plugin, and it is
deliberately not given a wave number: wave 23 is already `WAVE-23-PLAN.md`, and spending it on a
commit that ships no binary would misreport what happened.

It was found by asking what a boot validation could not tell us, and then measuring the answer rather
than arguing about it.

### Fixed

| change | motivated by | notes |
|---|---|---|
| `tools/validate_w18_boot.py`: criteria (ii) and (iii) now count **raw** `movie: open` / `movie: close` lines (prefix-matched) separately from **parsed** ones, and branch on the pair | a boot that never played the intro was told it had a *harness* problem | Both criteria shared one branch: zero lines parsed produced "That is a harness problem, not a boot problem... Re-run `tools/analyze_boot.py`". A launch that never reached the intro (started mid-game, or one WWE skipped because it was played recently) also has zero movie lines, and for that boot the correct instruction is "launch COLD from the launcher". The two demand opposite responses. `raw=0` is now a fact about the boot and says so; `raw>0, parsed=0` is a fact about the harness and says that instead. Criterion (iii) gained a third state for a readable open line with no close line at all, which is neither, and is **not** a read failure: the branch is guarded by zero close lines, so `RE_CLOSE` has nothing to miss. It names the two causes that are actually on the boot side, a wedged close or a session that ended before the film could |
| `tools/validate_w18_boot.py`: criterion (iv), the B5 probe, now has **six** outcomes, every one of them read from the boot's own `cfg:` line and from the lines the log actually carries | its own text said "not a per-boot requirement" while the code folded it into the verdict | The writer gates the B5 walk on `Diagnostics` (`src/hooks.cpp`), so with `Diagnostics=0` a perfectly healthy boot went red on a probe that was never switched on: a claim in a comment the code contradicted. Read from the log's own `cfg:` line via a new `RE_CFG_DIAG`, which is deliberately **not** anchored to the writer's field order: the reference fixture predates `SkipMovieNames=`, and an anchored pattern would read today's writer and silently stop judging the control. `Diagnostics` turned out to be necessary but not sufficient, and the second half of the gate is what the next row is about: with `Diagnostics=1` and **no film closed**, criterion (iv) now PASSes with NOT APPLICABLE, because the probe is written inside the close handler and no close line means it never ran. The read is `closes`, off the log, so it cannot go stale. A **build-id gate was tried first and rejected**: it would have marked NOT APPLICABLE every boot whose build is not the current artifact, including the **8** archived boots that legitimately produced 3 to 27 probe lines, and it would have needed a maintained set of ids to stay honest. The unreadable `cfg:` line is a HARNESS READ FAILURE: counted, named as a read failure rather than an unknown, pointed at `RE_CFG_DIAG` so the reader is sent to the harness rather than to their INI or their game |
| `tools/validate_w18_boot.py`: criterion (iv) no longer reports a defect that did not happen | it told `--list-boots` that the B5 walk "is not firing" on boots that predate the walk or never played a film | Gating on `Diagnostics` alone meant that every boot with a readable `Diagnostics=` and no probe line was told the walk was dead: **a false claim, in a line the tool prints verbatim**, on boots where the walk was never running. The gate was gated on `Diagnostics=1` **and** at least one `movie: close` line, because `src/hooks.cpp` writes the probe *inside the close handler*: "B5: the black-hold state probe ... logs the state of the object being closed". Zero closes is now NOT APPLICABLE with the reason named, and the FAIL text keeps its claim only where a film really was closed. Found by auditing every archived boot's probe count against its build: **not by any test**; the case that pins it, 8h, did not exist until after the defect was fixed |
| `tools/rejudge_1656.py`: the assertion that the criteria must not report a read failure | it was `if s == "FAIL" and "could be READ" in "": pass` | `"could be READ" in ""` is always False and the body was `pass`, so the one assertion this file's docstring is built on could never run: the tool reported `REJUDGE-OK` without having checked the thing it exists to check. `report()` also discarded the evidence list, so there was nothing to test against. Both fixed, and the check was then hoisted out of the `else` branch that only runs when every line parses, which is the one situation in which a read-failure message cannot be produced, so inside it the assertion was unreachable in exactly the case it exists for. The teeth test is what caught that; had it not, this would have shipped a new stub wearing a different hat |
| `tools/rejudge_1656.py`: the read-failure guard is now one named constant, `READ_FAILURE_TOKEN`, and the tool checks that token against the validator source on every run | the guard was `"NONE parsed" in ev or "could be READ" in ev`, and the second arm tested for a string the validator no longer contains anywhere | Criteria (ii) and (iii) were reworked earlier the same day and now say "are present and NONE parsed" where they used to say "could be READ at all", so that arm was dead by construction: in the one place whose own comment warns against carrying a token the code can never emit, because a guard that can never fire looks exactly like coverage. The disjunction is now the single token, and since a rename would retire it silently the tool re-reads the validator source and fails loudly if the string is gone. Measured: renaming the token in a validator copy makes the tool exit 1 with `the read-failure guard 'NONE parsed' no longer appears in the validator source` |
| **Corrected within the same session**: the first draft of this entry, of the validator message, and of the negtest case all claimed the "readable open, no close line" state was a `RE_CLOSE` read failure | it is provably not one, and the claim had been written into the permanent record | That branch is guarded by `close_lines == 0`. Blindness needs lines to be blind **to**; with no close line in the log, `RE_CLOSE` has nothing to miss, and the real close-line blindness is the sibling branch where close lines are present and none parsed. Pointing a reader at a regex that had nothing to miss is precisely the misdirection this whole split was made to remove. Caught by an advisory that traced the guard to its condition, not by any test, which is the point worth recording: the negtest had already been handed the wrong claim as its expectation, so it would have passed. The message, the token tuple, the case (now **inverted** to assert the reader is *not* sent to `RE_CLOSE`) and the two rows above were all corrected together, because leaving any one of them would have re-ratified it |
| `tools/negtest_validator_fields.py`: the "this is not a read failure" token tuple | one of its two tokens was already dead before this change | `"could be READ at all"` occurs **zero** times in the validator, so it could never match. The tuple is now the two phrasings that really are read failures (a close line present and unparsed, or a close line read while the reason went unnamed) and every one is asserted to be emittable and to trip on a blind log. A dead element in a tuple is how such a check quietly becomes an always-true predicate |

### Verification

Measured, and the numbers are the ones a reader can re-derive:

| check | result |
|---|---|
| boot states judged, each naming itself | a boot that played no film is told to launch COLD and is **not** called a harness problem; an unparseable open line **is**; a readable open with no close line says outright that this is **not** a read failure; and criterion (iv) has **six** outcomes: `Enabled=0` and `Diagnostics=0` PASS with NOT APPLICABLE, `Diagnostics=1` with **no film closed** also PASSes with NOT APPLICABLE because the probe is written inside the close handler, `Diagnostics=1` with a film closed and no probe lines FAILs by name, and a `cfg:` line that cannot be read FAILs as a **HARNESS READ FAILURE** naming `RE_CFG_DIAG` instead of being left undecided |
| every archived boot re-judged, criterion (iv) against its own probe count and build | criterion (iv) was telling `--list-boots` that the B5 walk "is not firing" on boots that never played a film | **25** logs under `analysis/boots/`, and under the closes gate criterion (iv) is **23 PASS / 2 FAIL**: up from 14 / 11, because nine of the eleven FAILs were never findings. The **9** `Diagnostics=1` logs with zero probe lines all have `opens == 0` and `closes == 0`; two of them are builds that emit probe lines on other boots (`0x2ffb2407` at 24 probes, `0x71245edc` at 5 and 18), so the absence is the session, not the binary. All 9 now report NOT APPLICABLE with the reason named, and **0** logs still say the walk is dead. The remaining **2** FAILs are `2026-09-12-0750-reshade.log` and `2026-09-12-0815-reshade.log`, the only logs with no `cfg:` line at all: ReShade output with no plugin lines, so a HARNESS READ FAILURE is the right verdict and no WPatch boot is affected |
| deliberate revert of criterion (iv) to `bool(probes)` | the `Diagnostics=0` case flips `ok=True` -> `ok=False` (the case that fails on pre-fix code) while the control holds and the `Diagnostics=1` case stays FAIL |
| `tools/rejudge_1656.py` pointed at a field-strict validator | exits 1 and now names the read-failure message, where before the assertion could not fire at all; the real boot still reports `REJUDGE-OK` |
| `tools/negtest_validator_fields.py` | `NEGTEST-VALIDATOR-OK`, **77 checks**, 0 failed (71 before case 8h and its teeth); the reference fixture byte-identical after the run (`f7501b5d9b26` -> `f7501b5d9b26`) |
| every token in the repaired tuple | the tuple holds **2** tokens (a close line present and unparsed, or a close line read while the reason went unnamed) and each is emitted by a real log and trips the check; a healthy log trips **0 of 2**. It held 3 until the false third was removed, and a token the validator can never emit is exactly how such a list decays into an always-true predicate |
| `tools/run_gates.sh` | **25 passed, 0 failed**, `ALL-STATIC-GATES-PASSED` |
| `bash tools/validate_w18_boot.py --selftest-analyze` (gate G19) | `criteria=PASS analyzer=PASS => CLEAN` |

What this does not claim: no plugin behaviour changed, and the fast-forward is untouched. V1 remains
open and is still the user's boot: nothing here substitutes for it. What changed is that when that
boot comes back, a red criterion says which situation produced it instead of naming the wrong
one: criterion (ii) distinguishes three, no film was played, a line is present but unparsed, or
the open was matched but carried no handle, and criterion (iii) distinguishes four, adding the
case where a film opened and no close line was ever written.

---

## wave 24 (2026-09-28): network observation scaffold; the server notice is not yet suppressed

Two features were requested: hide the mouse cursor during play, and remove the
"ATTENTION an error occured while retrieving the latest data from the server"
notice that appears after pressing Start. **Only the instrument for the second
one ships in this wave, and no suppression ships at all.** The cursor feature is
researched to a design and is not in this build either. The reasons are below,
and they are the substance of this entry rather than a caveat on it.

Artifact: `build/WPatch.asi` - 104,960 bytes, sha256[:16] `c14a2463747cf95c`,
build id `0x61f655c6`. Previous: `5dae06f61a4d817a` (wave 22, `0x78825edc`).

### What ships

`src/patches/net.cpp` - IAT hooks on six `WINHTTP.dll` slots, logging verb, URL,
host, port, request handle, receive result, `GetLastError` and the numeric HTTP
status. It is gated on `Diagnostics`, not on a new INI key, because `Diagnostics`
already means "collect data for a support request" and a permanent key would add
a `patchkeys.h` row, a shipped-value column, a `WPatch.ini` contract edit and a
log-contract fixture: all of which exist only to be deleted once the real
suppression patch lands with its own key.

**It changes no argument, no return value and no control flow.** Every wrapper
calls the original and returns its result unchanged. A hook that perturbed the
path it observes would make the measurement worthless. The plugin's import
surface is unchanged at KERNEL32 only: the verified import check in `build.sh`
still passes, because writing an IAT slot needs no import of our own, only the
previous value stored and called through.

| check | before | after |
|---|---|---|
| `bash build.sh` | BUILD-OK | **BUILD-OK** |
| artifact size / `sha256[:16]` / build id | 100,352 B / `5dae06f61a4d817a` / `0x78825edc` | **104,960 B / `c14a2463747cf95c` / `0x61f655c6`** |
| selftest | 241 passed / 0 failed | **243 passed / 0 failed** |
| plugin imports | KERNEL32 | **KERNEL32** (unchanged) |
| INI contract keys | 24 (0 exempt) | **24** (0 exempt), no new key by design |
| deployed | yes, `Diagnostics=1` preserved | **yes, `Diagnostics=1` preserved** |

### What was ruled out, and how

Each of these closed off an approach that looked reasonable before it was
measured. Recording them is the point: a later wave that re-proposes one of them
should have to re-derive the refutation, not just re-read that it was tried.

1. **The message text is not in the executable, but only the phrases searched
   are absent.** The sweep covered 60,611,944 bytes in utf-8 and utf-16le for
   `retrieving the latest data`, `latest data from the server`, `please try
   again`, `try againb` and three more. One hit, and it is unrelated:
   `SsoLegalDocuments::ExtractManifest : an error occured trying to parse one
   of the legal manifest items`. That is a real negative and not a weak one,
   because the exe carries 30,786 NUL-terminated ascii runs (989,786 bytes,
   1.63% of the image) and the region at file offset 0x29a0758 is visibly that
   table. **It is a negative about those literals, not about the message
   existing in the game**: the same wave found a real user-facing string at
   `.rdata 0x30f2858`, `MyFaction Game Reporting encountered a fatal error`.
2. **The 80 GB `.caks` scan proves nothing and is recorded as void.** The chunked
   scan was sound: a positive control on the same loop found 13 of 13 planted
   matches, including one straddling a chunk boundary and one straddling the
   far edge of the carried overlap, with no spurious hits. But every
   `bakedfile*.cak` starts with the magic `FDIR`, has no zlib stream in its
   first 4 KiB, and measures 8.000 bits/byte, so the entries are compressed or
   encrypted and a byte scan reads ciphertext. A sound scan of an opaque
   container returns 0 regardless of what the container holds. The narrow
   conclusion that survives: a patch keyed off the literal message text is not
   available this wave.
3. **The `MessageBoxA` at rva 0xda68b1 is the GPU-device-lost handler.** It is
   `MessageBoxA(NULL, [rsp+0x40], NULL, MB_ICONHAND)` with the text built at
   runtime into a 4096-byte stack buffer from a rip-relative LEA resolving to
   `.rdata 0x2FFD158`, which reads `GRAPHICS_DEVICE_REMOVED:`. It sits 116 bytes
   from a `ShowCursor` call, which is what made it look like a generic
   show-cursor / box / hide-cursor modal helper. Patching it would have
   suppressed GPU crash reporting and nothing else, and would have looked like
   a success.
4. **`SetCursor` is not imported by the executable at all**, so the game's only
   cursor-visibility mechanism is the `ShowCursor` display counter, and the
   plugin may import `SetCursor` itself, because `build.sh` permits
   KERNEL32 + USER32 and this build adds no import.
5. **All four `ShowCursor` sites are window-management code, none is gameplay.**
   Each enclosing function calls `ShowWindow`, `SetWindowTextA`,
   `GetSystemMetrics`, `IsIconic`, `UpdateWindow`, `BeginPaint` or
   `DefWindowProcW`, and no function contains both a `ShowCursor` and a
   `MessageBoxA` call. The arguments are literal: `0x232b67` is `mov ecx, 1`
   (show), `0x23302a` is `xor ecx, ecx` (hide), `0x23304d` is `mov ecx, esi`
   with `mov esi, 1` dominating the same path (show, the matched partner of the
   hide), `0xda683d` is `mov ecx, 1` (show). `0x234732` is
   `LoadCursorA(NULL, 0x7F00)`, and `0x7F00` is `IDC_ARROW`.

### The cursor design, and the hole in it

`ShowCursor` maintains a per-thread counter **floored at zero**, and Windows
never goes below it. Forcing decrements would pin it there permanently, and no
later `ShowCursor(TRUE)` could raise it, which would strand every menu,
including the one the user must click Start in. So the counter is never
touched, and the game has no way to set a null cursor of its own.

That leaves the plugin translating the game's intent: where the game asks to
show, set `IDC_ARROW`; elsewhere, set `NULL`.

**That design does not work yet, and the reason is in finding 5.** The game
never calls `ShowCursor` during play, so the translation never fires where the
cursor is visible. Two candidate triggers were considered and one is refuted by
the data: the Bink movie hooks fire 22 times between t=11.8s and t=90.4s
(2 opens in 0-30s, 11 in 30-60s, 7 in 60-90s, then none), which is menu and
navigation time; "a movie fired recently" would read as gameplay for the first
90 seconds and as menu for the rest of a session, the opposite of what is
needed. The remaining candidate is the `WStateMachine` current-screen-state
global at `0x14359c328` (3,221 rip-relative readers, 0 on disk), whose writer is
**not established**: an exhaustive `.text` scan for rip-relative stores to it
found zero, the write going through register-held pointers. So the trigger is
open, and a boot that logs the screen state is the thing that settles it.
Whichever trigger is chosen, the `SetCursor` call must be rate-limited: the
fast-forward path logged 11,336 and 10,647 forced advances in the two boots
measured, and a `SetCursor` per invocation would be thousands of USER32 calls
per session.

### Where the server notice probably is, and why it is still only a lead

A prefix-anchored sweep of `.rdata` for the error-identifier shape found 1,769
`ALLCAPS_UNDERSCORE` identifiers; 47 matched the network/failure vocabulary.
Two sit in one source file: `MyFactionErrorHandlingUtility.cpp` at `0x30f27e0`
with `MYFACTION_OFFLINE_ERROR` at `0x30f27c8` and `MYFACTION_SEND_ERROR` at
`0x30f2830` beside it. Separately, the screen-class inventory: 72
`WStateMachine ... Screens\` paths: contains **`MyFactionResourceSyncScreen`**,
registered at `0xf6e970` as `lea r8, <class name>`, `lea rdx, <the .h path>`,
then `call 0xf69a70` and `call 0x1662e00` (the MyFaction allocator, 638
callers). "Resource sync" is the natural home for a notice about retrieving
data from a server.

**Neither is a site, and naming resemblance is not identification.**
`MyFaction Game Reporting encountered a fatal error` is a different message from
the one the user sees, so equating the two would be exactly the inference this
wave exists to avoid. One boot with the observation hook live decides it, and
until that boot the honest statement is: the subsystem is identified, the
message is not.

### Methods that produced a wrong answer this wave

1. **Reading `OriginalFirstThunk` as the IAT.** Slots must come from
   `FirstThunk` with names from `OriginalFirstThunk`; backwards makes every
   rip-relative target miss, which looks identical to "never called". The scan
   reported zero call sites for all four cursor imports. The control: the
   documented `GetRawInputData` call at `0x1c741b5` - is what caught it.
2. **A pattern too narrow for its target.** A reference scanner matching only
   `48 8d` misses `4c 8d 05` (`lea r8,[rip+disp32]`), so it reported zero
   references for a string with one, and it also decoded the destination
   register from the `rm` field instead of `reg`. Both were caught by running
   against the known control.
3. **A negative from an opaque container presented as evidence** (finding 2).
4. **A test whose own defects read as a subject failure.** The chunker control
   first reported 4 of 7; the scanner was fine, the planted needles overlapped
   and `CHUNK - OVERLAP` went negative and wrapped in Python.
5. **A fixed disassembly window starting mid-instruction**, which printed
   nothing for two target sites and read as an absence of code.

### Test teeth

The two new checks, `net_wide_to_ascii_bounds` and `net_request_line_shape`,
were measured for teeth by three mutants, each a bug invisible to a reader but
pinned by the assertions: dropping the truncation guard, printing an empty run
instead of `?` for a missing field, and not forcing the terminator on a
truncated line. All three turned the named check red. The `?`-for-missing-field
mutant is not hypothetical: the first version of `wp_net_request_line` built
its line from a `parts[]`/`seps[]` pair in which both `parts[2]` and `seps[1]`
were a single space, and it printed a double space. The test caught it on its
first run.

---

## wave 24, final build (2026-09-28)

> **Artifact note (2026-09-28, after this entry was first written).** The
> shipped wave-24 artifact is `8b7575f1` / 110,080 B, not `c531a251`. The build
> moved for one reason: `g_sampler_stop` in `src/patches/net.cpp` was written
> once to `0` and read by `while (!g_sampler_stop)`, and no code path anywhere
> set it to `1` - no other thread in the project carries a stop flag either, so
> there was no convention to defer to. It was decoration introduced this wave,
> and a condition that can never change is not a stop path. The loop is now
> `for (;;)`, which is what it always was; the 256-change cap remains the real
> bound and is covered by `G13b`. The size is byte-for-byte identical at
> 110,080 B, which is precisely why a dead `volatile i32` survives review
> unremarked.

 - five hooks, a screen-state sampler, and a ledger that got audited

The section above records the module as it stood when the first wave-24 artifact was cut
(`0x61f655c6`, six `WINHTTP.dll` slots, no sampler). This one records what is actually in the
deployed artifact. Three things changed after that entry was written, and one thing did not:
`WinHttpQueryHeaders` was removed, so the hook set is five rather than six; the screen-state
sampler was added, so ONE boot now answers the cursor question as well as the network one; and
the suite gained a gate that audits the live acceptance ledger. **The suppression patch still
does not exist and the cursor patch still does not exist.** The user's boot has not happened.

Artifact: `build/WPatch.asi` - 110,080 bytes, sha256[:16] `b6bafd7157aba872`, build id
`0xf6006669`. The deployed copy in the game directory is 110,080 bytes with the same sixteen
hex digits, so the deploy is a comparison that was run. Previous wave-24 build:
`c14a2463747cf95c` (104,960 B, `0x61f655c6`).

### What ships

`src/patches/net.cpp` + `src/patches/net.h` - IAT hooks on **five** `WINHTTP.dll` slots
(`WinHttpCrackUrl`, `WinHttpConnect`, `WinHttpOpenRequest`, `WinHttpSendRequest`,
`WinHttpReceiveResponse`), logging verb, URL, host, port, request handle, receive result,
`GetLastError` and the numeric HTTP status. Gated on `Diagnostics`, not on a new INI key, for
the reason the header states: a permanent key would add a `patchkeys.h` row, a shipped-value
column, a `WPatch.ini` contract edit and a log-contract fixture, all of which exist only to be
deleted once the real suppression patch lands with its own key. The INI contract is therefore
still 24 keys and the patch key table still 18 rows.

**"Observation only" is a count here, not a label.** Gate D1's CHECK re-derives it from source
and prints `0 5 5 2 1`: zero calls to `wp_patch_bytes` / `wp_patch_nop` / `wp_patch_detour` /
`wp_patch_detour_remove` in the module, five hooks, five slot rvas, `patches/net.cpp` twice in
`build.sh`, and one install call under `if (g_cfg.diagnostics)`. The 0 is the claim: the module
writes IAT slots and never touches a byte of the game's own code, and it is arithmetic, so a
byte-patch bolted onto this module later turns the gate red instead of needing review to notice.

The **screen-state sampler** is a thread that polls the dword at rva `0x359c328` every 250 ms
and writes a line only when the value CHANGES, capped at 256 changes. Hitting the cap logs an
explicit `sampler STOPPED` line, because that outcome is a measurement and not a failure: a
cell that separates menu from play holds a handful of values, so 256 changes means the cell is
high-cardinality and the cursor design needs a different signal. The rva is bounds-checked
against the host image size once at install and the sampler refuses with the numbers rather
than being read on a timer and hoping.

### Changed after the first wave-24 build

| change | why | notes |
|---|---|---|
| `WinHttpQueryHeaders` removed from the hook set: **five, not six** | its wrapper declared 7 parameters against the real function's 8 (`pReserved`) | Walking the x64 frame settles the severity instead of arguing about it: a caller reserves 32 bytes of shadow space and the CALL pushes 8, so stack parameters 5-8 sit at the callee's `[rsp+0x28..0x40]` and the real function's `pReserved` read the hook's 7th declared parameter, `lpdwIndex` - a pointer the game genuinely passed. **It would not have faulted.** It was still a real signature mismatch and already redundant, since the numeric status is read from the `WinHttpReceiveResponse` outcome. Removing it dropped the mismatch and one hand-transcribed signature at once |
| the sampler was added, so one boot answers two questions | the cursor design had no trigger and the network trace had no context | It is created from the install path, which `main.cpp` runs on its own init thread, never from `DllMain`. Its log line asks for ~10s in the main menu and then ~10s in a match so the two plateaus are identifiable in the trace |
| the sampler carries **no** SEH barrier, deliberately | a barrier whose `__try` body holds no call is dropped by clang | `check_seh.py` caught exactly that on the first compile: 20 barriers, 19 handlers. A barrier that looks like it guards and does not is worse than none, because the next reader counts barriers as coverage. The barrier's real job: proving the address is inside the image: is done once at install, where it can refuse |
| new suite gate **G22b**, which audits the LIVE acceptance ledger | the suite audited `GATES-impl-w18.md` and reproduced nothing of `.unlazy/v0.1/GATES-wave24.md`, so a broken CHECK in the ledger people work from sat next to a green suite | See the next section. It is a **new gate**, which is why the suite is 26 and not the 25 the entry above records |

### The live ledger had three defects nothing was checking

G22b runs every `CHECK:` in the live ledger through Git-bash and compares the real output
against the `EXPECT:`. On first contact it found three, and all three are defects in the
claim rather than in the code under test:

| defect | consequence before the fix |
|---|---|
| B3 and B8 were written in cmd.exe syntax (`set MSYS_NO_PATHCONV=1&&` with backslash paths) | nothing ever ran them under the bash runner, so **their EXPECTs were unverified**. Both are now resyntaxed and reproduce their recorded output verbatim under the pinned interpreter |
| E1 carried `CHECK: bash tools/run_gates.sh` | the suite runs the ledger, the ledger runs the suite. Unbounded recursion. It only ever reported red because the cmd.exe spelling exited 127 before the recursion started. E1 is **EVIDENCE-only** now, which is what the ledger's own rule at the top of the file says a judgement that needs a corpus or a boot is |

G22b does not decide whether a finding is true. It decides whether the command the ledger shows
still prints what the ledger says it prints, and the split is why every defect it found is of
the "the EXPECT was never executed" class.

### Corrected: two MyFaction strings are not the notice

`MyFaction Game Reporting encountered a fatal error` (0x30f2858, one code site at
0x14166f046) and `MYFACTION_OFFLINE_ERROR` (0x30f27c8, one site at 0x1400d099e) are
demonstrably NOT the message the user sees. They had been promoted to "the strongest handles"
on name resemblance, and that promotion is withdrawn rather than quietly dropped: it is the
inference this project exists to prevent. 0x14166f046 is the MyFaction fatal-error reporting
site and must not be recorded as the notice site.

**THE SERVER-NOTICE SITE REMAINS UNKNOWN.** The text is not in the executable: over all
60,611,944 bytes, utf-8 and utf-16le, with a positive control finding 30,786 NUL-terminated
ascii runs totalling 989,786 bytes and the three literal body phrases at `[0, 0, 0]`, the only
`occured` in the image is the unrelated
`SsoLegalDocuments::ExtractManifest : an error occured trying to parse one of the legal
manifest items`. The same sweep over the non-CAK files beside the exe extends the negative
there, and that extension is kept because the sweep could read them. It is **void** for the
`.caks`, which are a closed container (`FDIR` magic, no zlib stream in the first 4 KiB,
8.000 bits/byte): a byte-grep over compressed data returns zero regardless of contents. The
conclusion that survives is narrow and is the one the design rests on: the text is not
**available** to a text-keyed patch this wave. Unavailable, not absent, and this does not close
the string route.

An incidental game defect was found in passing and is **not** acted on: a dead store at
0x14166f02d-0x14166f034 in the same routine, `mov dword ptr [rbx + 8], 5` immediately
overwritten by `mov dword ptr [rbx + 8], 4` with nothing between. Harmless, out of scope,
recorded so it is not rediscovered as if it were new.

### Verification

| check | result |
|---|---|
| gate D1's CHECK, re-run against the tree | `0 5 5 2 1` - zero code-modifying primitives, five hooks, five slots, module listed twice in `build.sh`, installed once under the `Diagnostics` gate |
| `WinHttpQueryHeaders` in `src/` | 0 matches: the hook and its wrapper are both gone, not just the install call |
| `bash build.sh` | **BUILD-OK** |
| artifact size / `sha256[:16]` / build id | **110,080 B / `b6bafd7157aba872` / `0xf6006669`**, from `build/build-receipt.txt` |
| selftest | **243 passed / 0 failed** |
| INI contract keys | **24** (0 exempt), no new key, by design |
| deployed copy | 110,080 B, same sha16: deploy verified, not assumed |
| wave-24 acceptance ledger | **14 met, 1 unmet**: the unmet one is D2, no suppression patch before a measured boot |
| `bash tools/run_gates.sh` | **26 passed, 0 failed**, `ALL-STATIC-GATES-PASSED` - 26 and not 25 because G22b was added, and G22b is what made E1 evidence-only |

What this does not claim: **no boot has happened.** No `net:` line and no `ui:` line exists in
any archived log, the screen-state question is unanswered, and which request runs and whether
one fails is unanswered. No feature claim is made or changed here; no patch that worked stopped
working. What changed is that the next boot can be read mechanically instead of off a log by
eye, and that the ordering the wave was built around is now structural rather than a promise
in prose: D1 ships, D2 blocks, and the suppression patch cannot be written until the user's
boot comes back.


## wave-26: Big Show character port: archive complete, blocked on one boot (2026-09-30)

Ports 125_The_Big_Show from WWE 2K20 into WWE 2K23 by writing rows into
`bakedfile60.cak`. The container, encryption and directory-table work is finished
and re-verified; the remaining gap is that nothing in the game assembles the
name, so the rows sit in a file the game can open but will not reach.

| receipt | value |
|---|---|
| artifact | `build/build-receipt.txt`: 111,616 B, sha16 `3c29f7396cc4ca88`, build id **`0xad42acb3`** |
| selftests | **243 passed / 0 failed** |
| INI contract keys | 25, 0 exempt |
| staged archive | `bakedfile60.cak`, 59,479 -> 59,532 rows (+53), 13.85 GB |
| section CRC-32C | 5/5, shipped original passes as the control |
| FNV oracle | 12/12, `ORACLE VERDICT: USABLE` |
| pre-existing rows | **59,479 / 59,479 byte-identical**, 0 removed, 0 unreadable |
| directories | 14 required all resolve; 7 newly added = 7 expected |
| collapsed root | `125_The_Big_Show_2018` absent from rows, directory records and derived directories alike |

**Section 46: one root, not two.** 2K20 ships Big Show as two model variants
under one roster id. A discriminating query over all 370 shipped 2K23 roots finds
zero cases of an id carrying two roots sharing a name, and zero cases of one name
spanning two year suffixes: every shipped wrestler occupies exactly one root and
one id. Miz is `218_The_Miz_2019` + `964_The_Miz_2011` - two roster ENTRIES with
distinct ids, a different thing. So the 2018 tree is dropped and 2019 kept, the
larger set and the model 2K20 itself shipped as Big Show. The filter is in
`build_port.py`, not on disk, because `d2/verify_extract.py` uses the 2018/2019
pair as a byte-comparison control.

**A silent 20 KB loss, found by diffing rather than counting.** The build reported
51 character assets where the tree held 52. `rsplit(".", 1)[-1]` on
`baseModel.lod50_ctg` yields `lod50_ctg`, which is not a FOURCC key, and a bare
`continue` discarded it on every build and every rebuild. It is correctly dropped -
2K23 ships 694 `_ctg` rows, all named `*.ctg`, zero with a lod token, and the port
already carries `baseModel.ctg` from the same directory, but it is now a named
exclusion with the census behind it, every skip is recorded with a reason, and any
drop outside that set prints `UNEXPLAINED` and forces `PROBLEM`.

**Three receipts were weaker than they looked and were re-earned.** The pre-existing
row check was the writer auditing its own output, which is the evidence class that
got sections 40 and 55 struck; it is now a non-writer comparing stored bytes at full
coverage. The directory check had its expectation fitted to the archive's own
contents, which is a tautology that prints `CONSISTENT`; it is now derived from the
source tree, pinned to a literal, and separates "must resolve" (14) from "must be
new" (7). Eight analysis scripts were still reasoning about two roots, and
`shape_check.py` was printing a FAIL for the root the collapse deliberately dropped.

**What this does not claim.** No boot has happened. Nothing here shows the game
loading Big Show, and the offline Oodle result is deliberately narrow: three real
shipped `.mdl` bodies were refused by `oo2core_9_win64.dll` in an uninitialised
out-of-process host, at sizes where the same call shape round-trips the DLL's own
output 5 out of 5, and D24 proves the game decodes through that same DLL every
boot, so host initialisation remains an adequate explanation. Nothing supports
"the build lacks the decoder" or "a different codec is required". One boot with
`DumpDecodedOodle=1` is the only remaining path.

## 2026-10-05 wave 28: the substitution guard could not tell a redesign from a repack

`src/d3d12/pso_substitute.cpp` shipped one refusal for two failures that have
nothing in common operationally:

* the engine binds a **different set of registers** than the replacement reads,
  and
* the engine binds **all of them, packed differently**.

Both produced `layout-mismatch`. The first needs a different shader; the second
is fixed by re-declaring the contract and no rebuild of anything. The module's
own header states the rule this broke: every wrongness is a DISTINCT refusal,
because each has a different next step, so the fix is a sixteenth refusal,
`WP_SUB_REFUSE_RESOURCE_ABSENT`, and a check that precedes the packing compare.

`sub_first_resource_absent()` asks the resource question with no regard to
packing: does some engine parameter COVER each register range we bind, in our
register space, with our parameter type? Covering rather than equal, so an engine
`t0..t3` table provides our `t1`; a zero count on either side never satisfies a
real requirement, because an empty span covers an empty span under `elo <= wlo &&
whi <= ehi`. Sound only because `RANGES_SUMMARY` is cleared before it runs, which
is what makes `count` the whole register span.

Four cases, and the two directions of "covering" are the point:

* a register bound in **another space** -> `resource-absent`. t7 in space 0 and
  t7 in space 2 are different resources, so this is a missing resource wearing a
  layout difference's clothes. It was the test that first failed, and it was right
  to.
* a **shorter parameter list** -> `resource-absent`.
* the engine binding `t0..t1` where the site declared `t1` alone -> passes the
  resource question, fails the packing one, and is the only thing that keeps
  `layout-mismatch` REACHABLE. Without it the refusal is a census row that can
  never move, and the file's own reachability sweep reports it UNREACHABLE.
* a **wider** engine table -> still a packing difference, which pins covering in
  the direction a strict equality test gets backwards.

Selftests 1111 -> 1131. Suite 66/0. Build 370688 bytes, `0x47b061ca`, deployed.

The replacement's own binding set was MEASURED for this, from
`dxc -dumpbin shaders/gtao/gtao.dxil` rather than read off the HLSL:
`cb0` WpGfxParams, `t0` t_gbnormals, `t1` t_gbdepth, `u0` t_output0,
`u1` t_output1. That is the "what we need" half of the comparison; the "what the
engine has" half still only arrives from the user's boot.
