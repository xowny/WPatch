"""Negative tests for the deploy gate. A guard nobody re-proves is a guard that
quietly stops guarding, which is the same failure this gate was rewritten to fix,
one layer up. Same purpose as tools/negtest_doc_artifacts.py for G18b.

This test runs a FULL deploy, so it writes files. Every case must therefore be
confined to a temp-dir fixture, and that confinement is enforced rather than
assumed: sh() takes the game directory as a required argument and refuses any
path outside the temp dir. The failure it prevents is a test line silently
backing up and rewriting the real Steam install - no crash, no red, just a
modified installation.

deploy.sh now takes WPATCH_GAME_DIR, so the whole deploy path can be exercised
against a fixture instead of only ever against the real installation. That is what
makes the carry-forward testable at all: the old script hardcoded GAME, so any
"test" of it was really testing the real deployed INI.
"""
import os
import hashlib
import re
import shutil
import subprocess
import sys
import tempfile

# The accept leg's own line, matched instead of counted. The key it names is the
# key the checker decided to accept, which is what lets the 1b case compare WHICH
# key was accepted at each step rather than how many lines were printed.
ACCEPT_RE = re.compile(r"divergence accepted - ([A-Za-z][A-Za-z0-9]*)=")

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASH = r"C:/Program Files/Git/bin/bash.exe"
REAL_GAME = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23"

# The declared divergences, imported rather than restated. Wave 22 removed the
# pinned value this table used to carry, and the claim under test is now that
# the value is nobody's to declare - so a copy of the key list here would be
# exactly the second declaration that has to be kept in sync by hand.
sys.path.insert(0, os.path.join(REPO, "tools"))
import check_deploy_state  # noqa: E402


def sh(args, game):
    # `game` is required and must be a fixture under the temp dir. Both halves
    # matter: required means an omitted argument is a TypeError at the call site
    # instead of a silent fallback to the real Steam install, and the assertion
    # means an explicitly passed real path is caught too. Without these, one
    # forgotten argument lets a full deploy rewrite the user's live WPatch.ini
    # from inside a test, with nothing failing.
    assert game and os.path.abspath(game).startswith(os.path.abspath(tempfile.gettempdir())), (
        "refusing to run: game dir %r is not a temp fixture - this test must "
        "never write to a real installation" % (game,)
    )
    env = dict(os.environ)
    env["MSYS_NO_PATHCONV"] = "1"
    env["WPATCH_GAME_DIR"] = game
    return subprocess.run([BASH] + args, capture_output=True, text=True, env=env, cwd=REPO)


def live(path):
    out = {}
    if not os.path.exists(path):
        return out
    for raw in open(path, encoding="utf-8", errors="replace"):
        line = raw.strip()
        if not line or line.startswith((";", "#", "[")):
            continue
        if "=" in line:
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def set_key(path, key, value):
    """Rewrite one live assignment in an INI, leaving every other line alone."""
    with open(path, encoding="utf-8", newline="") as fh:
        lines = fh.read().split("\n")
    hits = 0
    for i, line in enumerate(lines):
        s = line.strip()
        if s and not s.startswith((";", "#", "[")) and "=" in s and s.split("=", 1)[0].strip() == key:
            lines[i] = "%s=%s" % (key, value)
            hits += 1
    assert hits == 1, "expected exactly one live %r line in %s, found %d" % (key, path, hits)
    with open(path, "w", encoding="utf-8", newline="") as fh:
        fh.write("\n".join(lines))


def fixture():
    d = tempfile.mkdtemp()
    os.makedirs(os.path.join(d, "game"))
    shutil.copy2("build/WPatch.asi", os.path.join(d, "game", "WPatch.asi"))
    # Start from the real deployed INI: template plus the two declared preferences.
    shutil.copy2(os.path.join(REAL_GAME, "WPatch.ini"), os.path.join(d, "game", "WPatch.ini"))
    return d


# The archive of the built artifact, and its hashes. This test deploys into
# fixtures, and a bug once made deploy.sh archive the DEPLOYED file, so the
# fixture's deliberately-tampered ASI overwrote the real archive and the suite's
# own negative test corrupted the tree it inspects - the same defect the doc-facts
# negtest guards against for documents. Hashing it here is what makes that loud
# rather than silent.
ARTIFACT_ARCHIVE = os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    "analysis", "artifacts")


def archive_hashes():
    out = {}
    if not os.path.isdir(ARTIFACT_ARCHIVE):
        return out
    for name in sorted(os.listdir(ARTIFACT_ARCHIVE)):
        p = os.path.join(ARTIFACT_ARCHIVE, name)
        if os.path.isfile(p):
            with open(p, "rb") as fh:
                out[name] = hashlib.sha256(fh.read()).hexdigest()
    return out


RESULTS = []


def report(name, ok, detail):
    RESULTS.append((name, ok))
    print("  %-46s %s  %s" % (name, "PASS" if ok else "*** FAIL ***", detail))


ARCHIVE_BEFORE = archive_hashes()
print("=== 1. a FULL deploy into a fixture preserves every declared preference ===")
d = fixture()
gp = os.path.join(d, "game", "WPatch.ini")
before = live(gp)
r = sh(["tools/deploy.sh"], game=os.path.join(d, "game"))
after = live(gp)
# The claim is that EVERY declared divergence came through the deploy with the
# value it already had, so the expectation is the declared key set itself. It is
# derived rather than written down: a key list or a count here would be a second
# declaration of USER_DIVERGENCES that has to be kept in sync by hand, and a
# hand-typed count has already cost this project a boot (see the WHY NO COUNT IS
# HAND-TYPED paragraph in tools/ini_contract_check.sh). The carried keys are
# therefore built FROM the declaration, which makes the two lists comparable
# without either being written twice.
declared = sorted(check_deploy_state.USER_DIVERGENCES)
carried = [k for k in declared
           if before.get(k) == after.get(k) and after.get(k) is not None]
report("every declared preference survives a full deploy", carried == declared,
       "carried forward unchanged: %s (template ships %s)"
       % (", ".join("%s=%s" % (k, after.get(k)) for k in carried),
          ", ".join("%s=%s" % (k, live(os.path.join(REPO, "WPatch.ini")).get(k))
                    for k in carried) or "nothing"))
report("full deploy succeeded", r.returncode == 0, r.stdout.strip().splitlines()[-1] if r.stdout else "")
r2 = sh(["tools/deploy.sh", "--verify-only"], game=os.path.join(d, "game"))
report("verify green after that deploy", r2.returncode == 0,
       "DEPLOY-MATCHES-BUILD" if "DEPLOY-MATCHES-BUILD" in r2.stdout else "NO TOKEN")
shutil.rmtree(d, ignore_errors=True)

print()
print("=== 1b. the value is the file's, not a number this file remembers ===")
# Walk each declared key over EVERY value its domain allows, with the template
# left alone, and require the gate green at every step. This is the case the
# pinned literal could not survive: it named one number, so the step where the
# user's file held the other one went red with a message calling their own
# preference a review.
#
# The first draft of this case drove the key to the value the template does NOT
# ship instead, and that is worth recording: it is green under the pinned
# literal too, because for a two-valued key "the value the template does not
# ship" and "the value somebody pinned" are the same value. The shape that
# discriminates is the one that varies the FILE and holds the template still.
#
# It runs the checker directly rather than through deploy.sh, and the reason is
# in the test, not convenience: this case is about what the accept leg does with
# a value, and deploy.sh has no way to present a different one - its whole job is
# to make the deployed file equal the template plus a carry-forward. The cases
# that do need the deploy path are 1, 1c, 2 and 3.
d = fixture()
gp = os.path.join(d, "game", "WPatch.ini")
tpl = live(os.path.join(REPO, "WPatch.ini"))
# The state the fixture started from: what the previous deployed file held. Read,
# not typed, because the expectation is a function of it - a deployed file that
# already diverges on a key this step does not touch still has to be accepted,
# and the old count-of-accepting-keys formulation was blind to that.
base = live(os.path.join(REAL_GAME, "WPatch.ini"))
checker = os.path.join(REPO, "tools", "check_deploy_state.py")
env = dict(os.environ)
env["MSYS_NO_PATHCONV"] = "1"


def expected_accepts(deployed, template):
    """The keys the gate must accept for these two files: the ones whose deployed
    value differs from the template's AND which the user is entitled to move.

    Both halves are needed and the second one is not decoration. A key that
    differs and is NOT declared is the opposite case - it must be REJECTED as an
    undeclared divergence, which is a review rather than a preference, and that
    is the "green at every value" report below going red. Folding it in here
    would make this assertion demand the one answer the gate must not give, and
    the failure message would name the right key for the wrong reason.

    Derived from the two files and the declaration, so it is a function of what
    is deployed and what ships rather than a number this file remembers."""
    return sorted(k for k in set(template) | set(deployed)
                  if template.get(k) != deployed.get(k)
                  and k in check_deploy_state.USER_DIVERGENCES)


red = []
expected = {}
observed = {}
for key, (domain, _why) in sorted(check_deploy_state.USER_DIVERGENCES.items()):
    assert key in tpl, "%s is declared as the user's but the template does not ship it" % key
    for value in domain:
        # Re-seed the fixture before every step. set_key rewrites one line IN
        # PLACE and nothing restores the file, so without this the third
        # declared key inherits the first two's values from earlier steps and
        # the step stops testing the key it names. That is what happened once a
        # THIRD key was declared: at (Diagnostics, 0) the file still held
        # ClampBodyPartIndex=1 left over from the previous step, so the gate
        # correctly declined to accept it while the model - seeded from `base` -
        # still expected it. The gate was right and the model was stale. The
        # same test passing with two keys and failing with three is the
        # signature of exactly this.
        #
        # Each step is now `base` plus the key under test, which is the
        # isolation the case claims. Still not read back off disk: a broken
        # set_key would then define its own success.
        shutil.copy2(os.path.join(REAL_GAME, "WPatch.ini"), gp)
        set_key(gp, key, value)
        deployed = dict(base)
        deployed[key] = value
        expected[(key, value)] = expected_accepts(deployed, tpl)
        r = subprocess.run([sys.executable, checker, "--game-dir", os.path.join(d, "game"),
                            "--repo-root", REPO], capture_output=True, text=True, env=env)
        # A step is expected to be green ONLY IF the step's value is one the
        # armed-keys table allows for this key. `Diagnostics` is both a declared
        # divergence AND in REQUIRED_ARMED, which is not a contradiction: the
        # divergence says which values are the user's to choose between, and the
        # armed table says which of them the capture boot actually requires.
        # Without this the model expected green at Diagnostics=0 and the case
        # went red on a guard that is working exactly as intended.
        #
        # The condition is DERIVED from the table rather than typed, so adding a
        # key there cannot leave this case pinning a stale idea of which values
        # are legal - the failure mode this file exists to catch, applied to
        # itself.
        armed = check_deploy_state.REQUIRED_ARMED.get(key)
        must_be_green = armed is None or value == armed
        if must_be_green and r.returncode != 0:
            red.append((key, value, [l for l in r.stdout.splitlines()
                                     if l.startswith("DEPLOY-FAILED:")][:1]))
        observed[(key, value)] = sorted(set(ACCEPT_RE.findall(r.stdout)))
report("green at every value a declared key may freely take", not red,
       "%d step(s) over %r; rejected: %s. Values REQUIRED_ARMED forbids are "
       "excluded here and covered by the next case - a name that still said "
       "'every value' would claim Diagnostics=0 deploys cleanly, which is the "
       "exact opposite of the guard it sits beside."
       % (len(expected), {k: v[0] for k, v in sorted(check_deploy_state.USER_DIVERGENCES.items())}, red))
# The complement, and it is the half that matters for this key: a value the armed
# table forbids must NOT be green. Asserting only the first half would let the
# guard be deleted and the case stay green - a guard removed is indistinguishable
# from a guard that was never added.
enforced = []
for key, armed in sorted(check_deploy_state.REQUIRED_ARMED.items()):
    if key not in check_deploy_state.USER_DIVERGENCES:
        continue
    for value in check_deploy_state.USER_DIVERGENCES[key][0]:
        if value == armed:
            continue
        shutil.copy2(os.path.join(REAL_GAME, "WPatch.ini"), gp)
        set_key(gp, key, value)
        r = subprocess.run([sys.executable, checker, "--game-dir", os.path.join(d, "game"),
                            "--repo-root", REPO], capture_output=True, text=True, env=env)
        if r.returncode == 0:
            enforced.append((key, value))
report("a value an armed key forbids is rejected", not enforced,
       "accepted anyway: %s" % (enforced or "none"))
# The claim worth making is not "the path was reached" - it is that the path fires
# on every DECLARED key whose deployed value differs from the template, and on no
# other key. Compared as a SET per step, not as a count of lines: a step that
# accepted too little and a step that accepted too much can cancel out in a count,
# and a count cannot say which step broke or which key it broke on. The message
# names the step, the keys it should have accepted, and the keys it did.
misbehaved = []
for step in sorted(expected):
    want, got = expected[step], observed[step]
    if want != got:
        misbehaved.append("%s=%s: declared divergence(s) against the template: %s; "
                          "the gate accepted %s"
                          % (step[0], step[1], ", ".join(want) or "none",
                             ", ".join(got) or "none"))
report("it fired on exactly the diverging steps, and on no others", not misbehaved,
       "%d of %d step(s) matched; %s"
       % (sum(1 for s in expected if expected[s] == observed[s]), len(expected),
          "; ".join(misbehaved) or "no step departed from the expectation"))
# The set comparison is only meaningful if a step can produce a divergence at all.
# If a key's domain could never reach a value other than the template's, this case
# would report PASS having proved nothing for that key - so the condition is
# checked from the domain and the template rather than assumed.
unreachable = sorted(k for k, (dom, _w) in check_deploy_state.USER_DIVERGENCES.items()
                     if not any(v != tpl[k] for v in dom))
report("every declared key can be walked off the template", not unreachable,
       "a domain that never leaves the template's value: %s"
       % (", ".join(unreachable) or "none"))
shutil.rmtree(d, ignore_errors=True)

print()
print("=== 1c. a value the key cannot take is still a failure ===")
# The other half. Reading the user's value is only correct if something still
# reads it as a VALUE. Without this the gate would accept a digit the key does
# not have as "some user setting", and a typo in a hand-edited INI would deploy
# silently.
d = fixture()
gp = os.path.join(d, "game", "WPatch.ini")
typo_key = sorted(check_deploy_state.USER_DIVERGENCES)[0]
# The value the key cannot take: the next integer past its own domain, so the
# shape of the mistake (a digit the key does not have) comes from the domain
# instead of from a literal that has to be kept in sync with it. The assertion
# below is what stops the case from decaying into proving nothing - if the domain
# ever grows to include this value, the case fails here rather than passing green.
domain = check_deploy_state.USER_DIVERGENCES[typo_key][0]
typo_value = str(int(max(domain)) + 1)
assert typo_value not in domain, \
    "%s=%s is inside the domain, so the rejection case would prove nothing" % (typo_key, typo_value)
set_key(gp, typo_key, typo_value)
r = sh(["tools/deploy.sh", "--verify-only"], game=os.path.join(d, "game"))
ok = r.returncode == 1 and "DEPLOY-MATCHES-BUILD" not in r.stdout
report("a value outside the declared domain is rejected", ok,
       [l for l in r.stdout.splitlines() if l.startswith("DEPLOY-FAILED:")][:1])
shutil.rmtree(d, ignore_errors=True)

print()
print("=== 2. the vacuous-green guards ===")
cases = []

d = fixture()
open(os.path.join(d, "game", "WPatch.ini"), "w").write("this is not an ini file at all\n")
cases.append(("deployed INI parses to zero keys", d, "tools/check_deploy_state.py",
              ["--game-dir", os.path.join(d, "game")]))

d = fixture()
os.remove(os.path.join(d, "game", "WPatch.ini"))
cases.append(("deployed INI missing entirely", d, "tools/check_deploy_state.py",
              ["--game-dir", os.path.join(d, "game")]))

d = fixture()
os.remove(os.path.join(d, "game", "WPatch.asi"))
cases.append(("deployed ASI missing entirely", d, "tools/check_deploy_state.py",
              ["--game-dir", os.path.join(d, "game")]))

d = fixture()
open(os.path.join(d, "game", "WPatch.ini"), "w",
     encoding="utf-8", newline="").write(
    live.__doc__ or "")
cases.append(("deployed INI is empty", d, "tools/check_deploy_state.py",
              ["--game-dir", os.path.join(d, "game")]))

for name, d, script, args in cases:
    # Route through deploy.sh: bash cannot execute a .py directly, and deploy.sh
    # is the real entry point anyway - a guard proven only against the checker
    # alone would not prove the path the suite actually runs.
    r = sh(["tools/deploy.sh", "--verify-only"], game=os.path.join(d, "game"))
    reasons = [l[16:] for l in r.stdout.splitlines()
               if l.startswith("DEPLOY-FAILED:") and l[16:18] != "  "]
    ok = r.returncode == 1 and "DEPLOY-STATE-OK" not in r.stdout
    report(name, ok, reasons[0][:72] if reasons else "*** NO FAILURE REPORTED ***")
    shutil.rmtree(d, ignore_errors=True)

print()
print("=== 3. the stale binary still fails, through deploy.sh, against a fixture ===")
d = fixture()
with open(os.path.join(d, "game", "WPatch.asi"), "ab") as fh:
    fh.write(b"X")
r = sh(["tools/deploy.sh", "--verify-only"], game=os.path.join(d, "game"))
ok = r.returncode == 1 and "DEPLOY-MATCHES-BUILD" not in r.stdout
report("stale binary via deploy.sh", ok,
       [l for l in r.stdout.splitlines() if l.startswith("DEPLOY-FAILED:")][:1])
shutil.rmtree(d, ignore_errors=True)


after_archive = archive_hashes()
if after_archive != ARCHIVE_BEFORE:
    moved = sorted(set(ARCHIVE_BEFORE) ^ set(after_archive)) or sorted(
        k for k in ARCHIVE_BEFORE if ARCHIVE_BEFORE[k] != after_archive.get(k))
    print("NEGTEST-DEPLOY-FAILED: this test modified %s: %s" % (ARTIFACT_ARCHIVE, moved))
    print("  A test that writes to the state it inspects cannot be trusted to report "
          "on that state.")
    sys.exit(1)
print("  %d archive file(s) verified byte-identical after the run" % len(after_archive))

failures = [n for n, ok in RESULTS if not ok]
if failures:
    for n in failures:
        print("NEGTEST-DEPLOY-FAILED: %s" % n)
    print("NEGTEST-DEPLOY-FAILED")
    sys.exit(1)
print("NEGTEST-DEPLOY-OK: %d deploy-gate failure modes proven; a full deploy carries the declared preferences forward" % len(RESULTS))
sys.exit(0)
