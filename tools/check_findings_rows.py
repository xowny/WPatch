#!/usr/bin/env python3
"""check_findings_rows.py - is the findings ledger structurally whole?

A TRUNCATED FINDINGS ROW IS INVISIBLE, AND THE PART THAT GOES IS THE VERDICT.

`docs/FINDINGS-LEDGER.md` is the document this project decides things in. It had
no structural check of any kind - G16's `check_ledger.py` audits the acceptance
ledgers' runnable attributes (`CHECK:`/`EXPECT:` lines under `- [ ] Gn:` headings),
which is a different file in a different format. So the one document that carries
a finding's evidence, confidence and STATE was the one document nothing validated.

The measured instance. W29-08's row ends mid-word:

    | W29-08 | **`ID3D12Resource::GetDesc` takes a HIDDEN FIRST-ARGUMENT buffer.
    The module's `GetDesc` typedefs had the argument order reversed ... | `d3d12.h`
    declares it two ways; ... `sizeof(D3D12_RESOURCE_DESC)` = 56, and a s
                                                              ^^^^^^^^ and a s

It has 4 of its 6 columns. The evidence conclusion, the confidence, and the STATE
column do not exist. The row that names the exact memory-corruption bug that killed
the game on boot has no recorded verdict.

It stayed that way for a day. The chain that followed is the cost:

  * W29-05 carries the mechanism in its own state cell: "This row was briefly deleted
    by an edit that inserted W29-08 in its place; restored." The SAME insert clobbered
    W29-05 AND truncated W29-08. An insert into this table has now destroyed two
    rows on two counts, and only one of them was noticed.
  * With no state cell, a reader cannot see that W29-08 was ever adjudicated. It reads
    as an unfinished draft, not as a finding with a history.
  * It was "fixed" by reversing the arguments to the other wrong order, under a comment
    claiming confirmation by generated assembly. The comment verified a synthetic
    free-function caller and generalised it to a member call.
  * The signature oracle printed MISMATCH for both GetDesc typedefs on its return type
    and exited non-zero. `w27_sig_oracle.py` prints diffs and returns 0, so the report
    was correct and non-blocking, and went unread.
  * The next boot crashed at 0x56 = 6 + 0x50.

Every link was a human judgement made against a row that had lost its verdict. This
tool exists so that the failure underneath all of them is not possible a second time.

The rule is deliberately narrow: a table row must terminate with `|` and must carry
the same number of cells as the header of the table it belongs to. Nothing about the
finding's CONTENT is judged here - that is not this file's business, and a linter
that claims to know whether a finding is true is worse than one that does not.

SELF-TEST
---------
`--selftest` renders a well-formed table and tables carrying each defect, and asserts
this tool accepts the first and rejects the rest. A checker that rejected everything
would satisfy the rejection half, so the acceptance half is what makes the rejection
half mean anything. Two controls exist purely to prove the checker does not cry wolf:
a row containing escaped pipes (which this file uses constantly - `|| _MSC_VER ||`)
must be ACCEPTED, and a document with no table at all must be ACCEPTED.
"""
import re
import hashlib
import argparse
import os
import sys

LEDGER = os.path.join("docs", "FINDINGS-LEDGER.md")

# A separator row: |---|---| or |---|:---|, with optional spaces and alignment colons.
SEPARATOR_CHARS = set("-: ")


def is_row(line):
    """Does this line look like the start of a markdown table row?"""
    return line.lstrip().startswith("|")


def is_separator(line):
    """Is this the |---|---| underline that marks a header?

    Tested per FIELD, not on the row with its edge pipes stripped. `strip("|")`
    removes pipes from the two ends only, so `|---|---|` came back as `---|---|
    the interior pipe failed the character test, and NO header was ever detected -
    every fixture reported rows=0 and this whole checker passed vacuously. A
    separator is a row whose every cell is made only of separator characters.
    """
    if not is_row(line):
        return False
    fields = _split_unescaped(line.rstrip("\r").rstrip())
    inner = [f.strip() for f in fields[1:-1]]
    if not inner or any(not f for f in inner):
        return False
    return all(all(ch in SEPARATOR_CHARS for ch in f) for f in inner)


def has_terminator(line):
    """Does the row close with the `|` that ends its last cell?

    Trailing CR is stripped first: this file is CRLF on disk and a bare `\\r` must
    not be mistaken for the truncation it would otherwise hide.
    """
    return line.rstrip("\r").rstrip().endswith("|")


def strip_terminator(line):
    """Remove AT MOST ONE trailing carriage return - the ONE terminator split("\n")
    leaves behind on a CRLF file.

    Why not `rstrip("\r")`. That removes EVERY trailing CR, so a row corrupted to
    end `|\\r\\r` - a doubled CR, which is the exact damage this ledger took earlier
    on 2026-10-04 - normalises to the same bytes as the clean row and is
    invisible. Stripping one terminator leaves the second CR in the hashed text,
    so a doubled CR becomes a real difference and the content digest catches it,
    which is the whole point of hashing a row's bytes rather than its shape.

    BOTH HASHING SITES CALL THIS, and that is not tidiness. `scan()` and
    `digest_of()` are the only two places a markdown line becomes hashed bytes,
    and if they normalised differently then every deliberate refresh via
    `--digest` would compute a different value from the one the ordinary run
    checks, so each refresh would fail the next run and the guard would be
    unusable within a single edit. One helper, used twice, cannot drift.
    """
    return line[:-1] if line.endswith("\r") else line


def cell_count(line):
    """Count cells, splitting only on UNESCAPED pipes.

    The ledger's evidence cells carry literal C++ conditionals - `\\|\\| _MSC_VER
    \\|\\|` - so a naive split reads one cell as five and reports a perfectly good
    row as short. An escaped pipe is data.
    """
    body = line.rstrip("\r").rstrip()
    if not body.endswith("|"):
        # A row cut mid-cell: its last (partial) cell is still a cell.
        parts = _split_unescaped(body)
        return len(parts) - 1
    parts = _split_unescaped(body)
    # Splitting `| a | b |` on pipes yields a leading and trailing empty field.
    return max(0, len(parts) - 2)


def _split_unescaped(text):
    """Split a table row on pipes that are genuinely cell boundaries.

    Two things are data, not separators:

      * `\\|` - a literal pipe, already handled, and used constantly because the
        ledger quotes C++ preprocessor conditions like `#if defined(_MSC_VER)
        \\|\\| !defined(_WIN32)`.
      * a pipe inside a BACKTICK code span. Evidence cells quote assembly and
        shell, and `foo | bar` inside one is not a column boundary. Ignoring this
        is not a hypothetical: it would make a well-formed row look short, and the
        prescribed remedy for "row looks short" is to go and delete evidence, which
        is a considerably worse outcome than the bug this tool exists to catch.

    A maximal run of backticks toggles the state once, so ``` `x` ``` and ``` ``y`` ```
    both behave. Everything else is a plain scan.
    """
    out, buf, i = [], [], 0
    in_code = False
    while i < len(text):
        ch = text[i]
        if ch == "\\" and i + 1 < len(text) and text[i + 1] == "|":
            buf.append("|")
            i += 2
            continue
        if ch == "`":
            j = i
            while j < len(text) and text[j] == "`":
                j += 1
            in_code = not in_code
            buf.append(text[i:j])
            i = j
            continue
        if ch == "|" and not in_code:
            out.append("".join(buf))
            buf = []
            i += 1
            continue
        buf.append(ch)
        i += 1
    out.append("".join(buf))
    return out


# THE ROWS THAT MUST EXIST. Added after the live instance of the gap this closes.
#
# The structural rules above catch a row that is PRESENT and malformed. They
# cannot catch a row that is ABSENT: a deleted line leaves a shorter, perfectly
# well-formed table, and the gate reports one fewer row and says nothing. That is
# not hypothetical - on 2026-10-02 an edit into this table replaced the `| W29-06 |`
# anchor instead of inserting before it, and the row was gone. It was caught by
# G36 complaining about a DIFFERENT line, and only because that stray fragment
# happened to be malformed too. A clean deletion would have passed silently.
#
# WHY IT LIVES HERE AND NOT IN A SIDECAR. A sidecar listing the required ids can
# be edited in the same breath as the deletion, which is exactly the accident this
# is meant to catch. Here, removing an id is a deliberate edit to a file that is
# itself under test - the same discipline as G34's NAMED exemption: the exception
# is visible in the tool that enforces the rule, not silent in a data file.
#
# ADDING A ROW IS NOT FREE, AND NO LONGER LOOKS FREE. This comment used to say the
# opposite - "adding a row needs no edit here; the check is these must be present,
# never these and no others" - and that was true when written. It stopped being
# true the moment the floor-drift check arrived further down: that check ERRORS
# whenever the document's measured row count differs from MIN_ROWS in EITHER
# direction, so a row added without a matching MIN_ROWS bump is now a failure,
# not a free lunch. The prose kept claiming the old contract after the code had
# changed under it, which is the specific way a reader gets hurt - they trust the
# sentence, add a row, and lose the gate to an error they were told could not
# happen.
#
# SO ADDING A ROW MUST BE COUNTED BY RAISING MIN_ROWS IN THE SAME CHANGE. The
# floor-drift error names the measured count precisely so there is no guessing:
# it prints both the floor and what the document actually measures, and the fix
# is to make them agree. That friction is deliberate, and it is the same
# deliberate cost removing a row already charges here. A floor BELOW the true
# count is worse than no floor at all, because it reads as protection - a reader
# sees MIN_ROWS and assumes deletions are caught - while in fact that many rows
# could be deleted before anything complained. A loose floor is a claim of safety
# written in a constant, and the drift check exists to make it impossible to
# keep making.
#
# REMOVING one is, as ever, a deliberate edit here.
#
# WHICH IS WHY A NEW ROW IS NOT AUTOMATICALLY COVERED, and why this roster is
# extended by hand rather than left to follow the ledger. A row added today
# passes the structural rules above with no edit to THIS ROSTER - that part is
# still the design - so until a separate deliberate edit puts its id in this
# block, the floor is the only thing covering it, and the floor charges for the
# addition anyway (see the paragraph above). W37-01 and W37-02 were added to the
# ledger on 2026-10-04 and rostered here in the same session for that reason.
#
# 83 is the MEASURED row count of the ledger, not len(REQUIRED_IDS). Those two
# must not be conflated: pinning the floor to the roster size would stop it
# catching a deletion of a row that was never rostered, which is the only thing
# it is for. The roster is a subset - it names the rows whose deletion must be
# named individually - and the floor is the total.
MIN_ROWS = 87

# CONTENT DIGESTS. The roster and the floor measure PRESENCE and SHAPE. Neither
# can see a row whose text was rewritten while its id stayed intact - measured on
# 2026-10-04, both of these passed rc=0 FINDINGS-ROWS-OK against a ledger in
# which W37-01's entire claim had been paraphrased to "the timezone thing was
# probably fine" and W37-02 had been gutted to "timestamp mismatch, unexplained".
#
# That is not hypothetical for this project. The ledger has been damaged three
# times in one session (W29-06 deleted by an anchor-consuming edit; a doubled CR
# breaking the table; a row truncated mid-word). Two of those left the row PRESENT
# and well-formed, which is exactly the case the structural rules pass.
#
# So each rostered id carries a sha256 of its own line. Editing a row's substance
# without updating its digest fails loudly, which is the behaviour the three
# injuries all wanted. The digest is data ABOUT the ledger, kept in the tool that
# enforces the rule rather than in a sidecar that could be edited in the same
# breath as the damage - the same discipline as the roster itself (see above).
#
# UPDATING ONE IS DELIBERATE. Run `python tools/check_findings_rows.py --digest
# <id>` to print the current line's digest; paste it in and say in the commit why
# the text changed. Never bulk-refresh after an accident.
CONTENT_DIGESTS = {
    "W37-04": "8a3b0cf7fb955a79",
    "W37-05": "e17a0af31ef65b1d",
    "W37-06": "afcf129f2e027ca7",
}





REQUIRED_IDS = frozenset("""W37-05 W37-06""".split())


# Is this path THE findings ledger, whatever shape it was written in?
#
# NOT a bugfix. LEDGER is relative and run_gates.sh passes the same relative
# spelling, so the plain normcase comparison already matched and the required-id
# check was live. This only removes the dependency on the two spellings
# continuing to agree - an absolute invocation and a relative one are the same
# file, and the gate should not care which one it was handed.
def _is_this_ledger(path):
    return (os.path.normcase(os.path.abspath(path)) ==
            os.path.normcase(os.path.abspath(LEDGER)))

def scan(text, required=None, floor=None, digests=None):
    """Return (errors, stats) for a findings document.

    `required` is an iterable of ids that must be present. `floor` is a minimum
    row count for the same check. It is a parameter and
    not a module constant so the NEGTEST can exercise the deletion case against a
    fixture - a check that only main() can reach is a check nothing can prove has
    teeth, which is the failure this tool exists to prevent.
    """
    errors = []
    lines = text.split("\n")
    expected = None      # cell count of the header of the table we are inside
    header_line = None
    stats = {"tables": 0, "rows": 0, "ids": [], "lines": {}}

    for idx, line in enumerate(lines):
        if not is_row(line):
            # Leaving a table. A table ends where prose resumes.
            expected = None
            header_line = None
            continue

        if is_separator(line):
            continue

        # A header is a row immediately followed by a separator.
        nxt = lines[idx + 1] if idx + 1 < len(lines) else ""
        if expected is None and is_separator(nxt):
            expected = cell_count(line)
            header_line = idx + 1
            stats["tables"] += 1
            continue

        if expected is None:
            # A `|`-leading line that is not part of any table (a stray fragment).
            continue

        stats["rows"] += 1
        ident = line.strip().strip("|").split("|")[0].strip() or "<unnamed>"
        stats["lines"][ident] = strip_terminator(line)
        # Collected BEFORE the terminator and cell-count checks, so an id is
        # recorded for a row that is also reported as malformed. A row that is
        # truncated has not "vanished" - it is still present and still named, and
        # the truncation error says so. Only a row with no line at all is missing.
        stats["ids"].append(ident)
        if not has_terminator(line):
            errors.append(
                "line %d: row `%s` is TRUNCATED - it ends mid-row and never closes "
                "with `|`. Every cell after the cut is gone, including the state "
                "column that records what was decided about this finding."
                % (idx + 1, ident)
            )
            continue
        got = cell_count(line)
        if got != expected:
            # Branch on the SIGN. Telling an over-counting row it "lost interior
            # cells" sends the reader to the wrong side of the defect: W16-01
            # supplied 5 cells against a 4-cell header, so the row was fine and
            # the HEADER was short. A reader who believed the old message would
            # go and delete real evidence to satisfy a header that was wrong.
            if got < expected:
                why = ("the row is SHORT - interior cells are missing. The header "
                       "is right and the row was cut.")
            else:
                why = ("the row supplies MORE cells than the header declares, so "
                       "the HEADER is short, not the row. Add the column to the "
                       "header; do not delete evidence from the row.")
            errors.append(
                "line %d: row `%s` has %d cells, its table's header has %d. %s"
                % (idx + 1, ident, got, expected, why[0].upper() + why[1:])
            )

    del header_line
    # A DELETED ROW IS A CLEAN TABLE AND A SMALLER NUMBER. Neither is a defect on
    # its own, which is why every structural rule above misses it. The message
    # names the ids rather than only the count: "one row fewer" sends a reader to
    # the wrong place, and the whole cost of this class is that nobody noticed
    # until much later.
    # A FLOOR, because the roster above is only as complete as the last time
    # somebody remembered to extend it. A row added today is not in REQUIRED_IDS
    # until a later, separate edit puts it there, and deleting THAT row would pass
    # the roster check on its own.
    #
    # A count alone is not enough either, and the instance says why: the deletion
    # that motivated the roster ADDED one row while removing another, so the
    # total did not move. The floor catches a plain deletion; the roster catches
    # the add-and-delete pair. Neither subsumes the other, so both stay.
    if required and floor is not None and stats["rows"] < floor:
        errors.append(
            "ROW COUNT BELOW FLOOR: %d row(s) scanned, floor is %d. Either a row "
            "was deleted or the floor is stale; the roster check below names the "
            "id when it can, and this one catches a row that was never in the "
            "roster at all. If a row really was retired, drop MIN_ROWS above by "
            "the number of rows you removed - and for most rows that is the ONLY "
            "edit needed, because REQUIRED_IDS does not list every row."
            % (stats["rows"], floor)
        )

    # MIN_ROWS IS A CONSTANT, SO IT DRIFTS. On 2026-10-04 it sat at 73 while the
    # ledger measured 85, because the number was typed from a regex that counted
    # only the main table - and 12 rows could have been deleted without the floor
    # noticing. A floor that is loose is worse than no floor, because it reads as
    # protection. So the drift is itself an error, reported with the measured
    # count: raising it after a legitimate row addition is a one-line edit, the
    # same deliberate cost the roster already charges for adding an id.
    if floor is not None and stats["rows"] != floor:
        errors.append(
            "FLOOR IS %d BUT THE DOCUMENT MEASURES %d row(s). The floor exists to "
            "catch deletions, and a floor below the real count cannot: %d row(s) "
            "could be deleted and this check would still pass. Raise MIN_ROWS to "
            "%d. Every other rule here still passes a short document, which is "
            "the whole reason this floor is not just len(REQUIRED_IDS)."
            % (floor, stats["rows"], stats["rows"] - floor, stats["rows"]))

    if digests is not None:
        _unguarded = sorted(set(required or ()) - set(digests))
        _orphan = sorted(set(digests) - set(stats["lines"]))
        if _unguarded:
            errors.append(
                "DIGEST COVERAGE GAP: %d rostered row(s) have no recorded "
                "digest, so their text is unguarded: %s. The digest table must "
                "cover every id in REQUIRED_IDS. A shrunken table still PASSES "
                "every other rule here, because the comparison walks the digests "
                "and a smaller table simply has less to compare - which is "
                "exactly how 57 entries silently became 2 on 2026-10-04 while "
                "this tool still printed FINDINGS-ROWS-OK. Restore the missing "
                "digests with --digest <id>." % (len(_unguarded), ", ".join(_unguarded)))
        if _orphan:
            errors.append(
                "DIGEST FOR ABSENT ROW(S): %d id(s) are digested but not in "
                "the document: %s. Either the row was deleted or the digest "
                "belongs to an id that no longer exists."
                % (len(_orphan), ", ".join(_orphan)))

    if digests and stats["lines"]:
        _changed = []
        for _rid in sorted(set(digests) & set(stats["lines"])):
            _got = hashlib.sha256(stats["lines"][_rid].encode("utf-8")).hexdigest()[:16]
            if _got != digests[_rid]:
                _changed.append("%s (recorded %s, on disk %s)"
                                % (_rid, digests[_rid], _got))
        if _changed:
            errors.append(
                "CONTENT CHANGED WITHOUT THE DIGEST BEING UPDATED: %d rostered "
                "row(s) no longer match the sha256 this tool records. The row is "
                "still PRESENT and well-formed, which is why the roster and the "
                "floor both pass it - they measure presence and shape, never "
                "substance. Rewriting a row's claim is how this ledger was "
                "damaged three times in one session, and twice the damage left "
                "the row present. If the edit was intended, refresh the digest "
                "deliberately and say why. If it was not, restore the text: "
                "there is no git in this repo and no other copy. Rows: %s"
                % (len(_changed), "; ".join(_changed)))

    if required:
        present = set(stats["ids"])
        missing = sorted(set(required) - present)
        if missing:
            errors.append(
                "MISSING ROW(S): %d required id(s) are absent: %s. A deleted row "
                "leaves a well-formed, shorter table, so every structural rule "
                "above passes it. Restore the row. If it is genuinely retired, "
                "drop MIN_ROWS above by the same amount, and drop this id from "
                "REQUIRED_IDS too - this message appears only for ids the roster "
                "names, so that second edit applies here and nowhere else. The "
                "floor is the real row count, NOT len(REQUIRED_IDS): pinning it "
                "to the roster size would stop it catching a deletion of a row "
                "that is not in the roster, which is the only thing it is for."
                % (len(missing), ", ".join(missing))
            )

    return errors, stats


# Each rejection control carries exactly ONE defect. If a control had two, it would
# be rejected for the wrong reason and would not prove the rule it exists to prove.
GOOD = """# ledger

| id | what | evidence | state |
|---|---|---|---|
| W1-01 | the thing works | bytes at 0x100 | fixed |
| W1-02 | the other thing works | a log line | open |
"""

# The real shape: cut mid-word, no terminator. Provenance is W29-08.
TRUNCATED = """# ledger

| id | what | evidence | state |
|---|---|---|---|
| W29-08 | **`GetDesc` takes a hidden buffer** | `sizeof(D3D12_RESOURCE_DESC)` = 56, and a s
"""

# Closes properly, but two interior cells are gone.
SHORT_ROW = """# ledger

| id | what | evidence | state |
|---|---|---|---|
| W2-01 | the thing works | fixed |
"""

# Anti-false-positive: literal C++ conditionals inside evidence cells. Must pass.
ESCAPED_PIPES = """# ledger

| id | what | evidence | state |
|---|---|---|---|
| W3-01 | a conditional | under `#if defined(_MSC_VER) \\|\\| !defined(_WIN32)` it returns | fixed |
| W3-02 | another | `a \\| b \\| c` | open |
| W3-03 | quoted assembly | `mov rcx, rdi` / `lea rdx, [rsp+0x98]` / `call *0x50(%rax)` | open |
| W3-04 | a shell pipeline | run `foo \\|\\| bar` here | fixed |
| W3-05 | bare pipes in code | the stage reads `a | b | c` and stops | open |
"""

# Anti-false-positive: no table at all. Must pass.
NO_TABLE = """# ledger

Some prose.

- a bullet
- another bullet

Nothing tabular here.
"""

# Over-count: the real W16-01 shape. The row supplies 5 cells and the header
# declares 4, so the HEADER is short. It must still be rejected - silently
# accepting it would leave a table that renders shifted - but the diagnostic has
# to name the header as the thing to fix.
OVER_COUNT = """# ledger

| id | what | evidence | state |
|---|---|---|---|
| W4-01 | a thing works | bytes at 0x100 | observed | fixed; 5 checks pin it |
"""

CONTROLS = (
    ("GOOD", GOOD, True),
    ("TRUNCATED", TRUNCATED, False),
    ("SHORT_ROW", SHORT_ROW, False),
    ("OVER_COUNT", OVER_COUNT, False),
    ("ESCAPED_PIPES", ESCAPED_PIPES, True),
    ("NO_TABLE", NO_TABLE, True),
)


def selftest():
    ok = True
    for name, text, should_pass in CONTROLS:
        errors, stats = scan(text)
        passed = not errors
        mark = "ok " if passed == should_pass else "BAD"
        if passed != should_pass:
            ok = False
        print(
            "  [%s] %-14s expected=%-6s got=%-6s rows=%d tables=%d"
            % (mark, name, "pass" if should_pass else "fail",
               "pass" if passed else "fail", stats["rows"], stats["tables"])
        )
        for e in errors:
            print("         %s" % e)

    # Anti-vacuity. A checker that matches nothing at all passes every rejection
    # control trivially, so the control table alone cannot tell a working gate
    # from a dead one. This is not hypothetical: the first version of this tool
    # scored 5/5 here while scanning ZERO rows, because it tested a separator row
    # with strip("|") - which removes pipes from the two ends only - so no header
    # was ever detected. It then reported FINDINGS-ROWS-OK on a ledger that still
    # carried W29-08. It passed because it saw nothing, not because it was right.
    #
    # GOOD must therefore be REJECTED-NOTHING *and* must yield rows. Asserting only
    # the first is what let the vacuous version through.
    good_errors, good_stats = scan(GOOD)
    if good_errors:
        ok = False
        print("  [BAD] a well-formed table produced errors: %r" % good_errors)
    else:
        print("  [ok ] GOOD accepted cleanly (%d rows, %d tables)"
              % (good_stats["rows"], good_stats["tables"]))
    if good_stats["rows"] < 2:
        ok = False
        print("  [BAD] GOOD yielded %d rows - the checker is matching nothing, so "
              "every rejection above is vacuous" % good_stats["rows"])
    return 0 if ok else 1


def digest_of(row_id, path=None):
    """Print the sha256[:16] of one rostered row's line, for a deliberate update.

    Refreshing a digest is an edit to an enforcement file, so it is a separate
    command rather than a flag the normal run takes: the ordinary run must never
    be able to make itself pass.
    """
    path = path or LEDGER
    # newline="" so the file's OWN terminators survive into the hash. Default text
    # mode applies universal-newline translation, which turns a CRLF terminator
    # into "\n" and a DOUBLED CR into "\n\n" before any code here runs - so the
    # normalisation below would have nothing left to normalise and terminator
    # damage would be invisible to the digest. Proved by planting `|\r\r` on a
    # rostered row: under text mode the tool never even saw the extra CR.
    with open(path, "r", encoding="utf-8", newline="") as fh:
        for line in fh.read().split("\n"):
            m = re.match(r"^\|\s*([A-Za-z0-9\-]+?)\s*\|", line)
            if m and m.group(1) == row_id:
                return hashlib.sha256(strip_terminator(line).encode("utf-8")).hexdigest()[:16]
    raise SystemExit("no row %r in %s" % (row_id, path))


def update_digest(row_id, path=None, source=None):
    """Recompute one row's digest from the live ledger and write it into THIS file.

    WHY THIS EXISTS. Refreshing a digest by hand means hand-editing the
    CONTENT_DIGESTS literal, which is the exact operation that corrupted a comment
    instead of a dict entry on 2026-10-04 and that has since cost three failed
    attempts this session. Friction like that is how a guard gets deleted: every
    painful refresh is an argument for removing the thing that hurts.

    It rewrites ONE line and leaves every other byte of this file alone. The entry
    is located by a line whose STRIPPED form starts with `"<id>":`, so a comment
    elsewhere that merely mentions the id can never be the line rewritten - that
    ambiguity is what did the damage.

    Separate from the ordinary run, like --digest. The normal check must never be
    able to make itself pass.
    """
    if row_id not in REQUIRED_IDS:
        print("NOT ROSTERED: %s is not in REQUIRED_IDS, so it has no digest to "
              "update. Roster it first if the row is meant to be guarded."
              % row_id)
        return 1
    if row_id not in CONTENT_DIGESTS:
        print("NO DIGEST ENTRY: %s is rostered but absent from CONTENT_DIGESTS, "
              "which is a coverage gap rather than a stale digest. Add the entry "
              "by hand." % row_id)
        return 1

    path = path or LEDGER
    try:
        new = digest_of(row_id, path)
    except SystemExit:
        print("NO SUCH ROW: %s is not present in %s, so there is nothing to "
              "digest. Restore the row first." % (row_id, path))
        return 1

    source = source or os.path.abspath(__file__)
    with open(source, "r", encoding="utf-8", newline="") as fh:
        text = fh.read()
    # Keep the terminators: splitting on "\n" leaves "\r" on each CRLF line, and
    # rejoining with "\n" puts them straight back, so the file round-trips.
    lines = text.split("\n")
    prefix = '"%s":' % row_id
    hits = [i for i, ln in enumerate(lines)
            if ln.strip().startswith(prefix)]
    if len(hits) != 1:
        print("REFUSING: %d line(s) in %s have a stripped form starting %s, so "
              "the entry is ambiguous. Fix that by hand." % (len(hits), source, prefix))
        return 1

    old = CONTENT_DIGESTS[row_id]
    i = hits[0]
    m = re.match(r'^(\s*"%s"\s*:\s*")([0-9a-f]{16})(".*)$'
                 % re.escape(row_id), lines[i])
    if not m:
        print("REFUSING: the line for %s is not a simple digest entry: %r"
              % (row_id, lines[i]))
        return 1
    lines[i] = m.group(1) + new + m.group(3)
    with open(source, "w", encoding="utf-8", newline="") as fh:
        fh.write("\n".join(lines))

    print("%s  %s -> %s" % (row_id, old, new))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    ap.add_argument("paths", nargs="*", default=None,
                    help="markdown files to check (default: %s)" % LEDGER)
    ap.add_argument("--selftest", action="store_true",
                    help="render good and defective tables and assert on them")
    ap.add_argument("--digest", metavar="ID", default=None,
                    help="print a rostered row's current sha256[:16] so a "
                         "DELIBERATE text change can be recorded. Never "
                         "taken by the normal run.")
    ap.add_argument("--update-digest", metavar="ID", default=None,
                    help="recompute one row's sha256[:16] from the live ledger "
                         "and rewrite that single entry of CONTENT_DIGESTS in "
                         "this file. Separate from the normal run for the same "
                         "reason as --digest: the ordinary check must never be "
                         "able to make itself pass.")
    args = ap.parse_args()

    if args.digest:
        print("%s  %s" % (args.digest, digest_of(args.digest)))
        return 0
    if args.update_digest:
        return update_digest(args.update_digest)


    if args.selftest:
        return selftest()

    paths = args.paths or [LEDGER]
    failed = False
    for path in paths:
        if not os.path.isfile(path):
            print("MISSING: %s" % path)
            failed = True
            continue
        # newline="" for the same reason as digest_of(): the run must hash the
        # bytes the file actually holds, terminator included, or a doubled CR is
        # translated away before scan() ever sees it and the digest cannot catch
        # the damage this ledger actually took.
        with open(path, "r", encoding="utf-8", newline="") as fh:
            # The required-id floor applies to THIS document and not to whatever
            # else is passed on the command line. Any other findings file is
            # free to carry its own rows; only this ledger has a roster that an
            # accidental deletion must not be able to shorten unnoticed.
            _this = _is_this_ledger(path)
            errors, stats = scan(fh.read(),
                                 required=REQUIRED_IDS if _this else None,
                                 floor=MIN_ROWS if _this else None,
                                 digests=CONTENT_DIGESTS if _this else None)
        print("%s: %d table(s), %d row(s)" % (path, stats["tables"], stats["rows"]))
        for e in errors:
            print("  %s" % e)
        if errors:
            failed = True

    if failed:
        print("FINDINGS-ROWS-FAILED")
        return 1
    print("FINDINGS-ROWS-OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())