#!/usr/bin/env bash
# check_frames_control.sh: prove tools/check_frames.py can still FAIL.
#
# Why this exists
# ---------------
# check_frames.py guards an invisible failure class: a stack frame over 4096
# bytes needs __chkstk, this image has no __chkstk, and the only symptom is a
# link error naming an intrinsic instead of the function that grew. A guard for
# an invisible class has a second failure mode of its own: it can stop guarding
# and still print OK. That is not hypothetical here: the first version of
# check_frames.py assumed the ELF-style `Relocation { Offset: / Symbol: }` block
# form, while llvm-readobj prints COFF relocations as one line inside a section
# block ("0x6 IMAGE_REL_AMD64_REL32 __chkstk (16)"). It matched nothing, and it
# reported FRAMES-OK on an object that plainly referenced __chkstk.
#
# So the gate is tested against a thing that MUST fail it. The control object is
# built from a function whose array is fully written and fully read through
# volatile stores, so the optimiser cannot fold it away and the frame stays over
# the limit. If check_frames.py ever passes this object again, the build stops.
#
# This mirrors G9a/G9b, which are controls for analyze_boot.py in the same way.
#
# usage: bash tools/check_frames_control.sh   (exit 0 = the control failed the object, as required)
set -u

ROOT="D:/DESKTOP/wwe23-mf/wpatch"
CLANG="C:/Program Files/LLVM/bin/clang++.exe"
PY="C:/Users/Admin/.workbuddy-ai/binaries/python/envs/default/Scripts/python.exe"

TMP="$ROOT/analysis/scratch/w15"
mkdir -p "$TMP" || exit 1

cat > "$TMP/frame_control.cpp" <<'CPP'
// Control for tools/check_frames.py. The array is written and read through
// volatile stores so it cannot be folded away, which keeps the frame over
// 4096 bytes and makes clang emit the stack probe this image does not have.
int wp_frame_control(int x) {
    volatile char b[5000];
    for (int i = 0; i < 5000; ++i) b[i] = (char)(x + i);
    int s = 0;
    for (int i = 0; i < 5000; ++i) s += b[i];
    return s;
}
CPP

if ! "$CLANG" -target x86_64-pc-windows-msvc -c -std=c++17 -O2 \
        -fno-builtin -fno-stack-protector \
        -o "$TMP/frame_control.obj" "$TMP/frame_control.cpp" 2>"$TMP/frame_control.err"; then
  echo "FRAMES-CONTROL-FAILED: could not build the control object"
  cat "$TMP/frame_control.err"
  exit 1
fi

# The control object must really reference the probe, or the control itself is
# vacuous and the checker below would be being praised for failing nothing.
if ! "C:/Program Files/LLVM/bin/llvm-nm.exe" --undefined-only "$TMP/frame_control.obj" \
     | grep -q '__chkstk'; then
  echo "FRAMES-CONTROL-FAILED: the control object does not reference __chkstk,"
  echo "  so it cannot prove the checker detects anything. The compiler changed;"
  echo "  rebuild the control until it emits the probe again."
  exit 1
fi

if "$PY" "$ROOT/tools/check_frames.py" --obj "$TMP/frame_control.obj" >"$TMP/frame_control.out" 2>&1; then
  echo "FRAMES-CONTROL-FAILED: check_frames.py PASSED an object that needs __chkstk"
  echo "  - the gate has stopped guarding. Output was:"
  sed 's/^/    /' "$TMP/frame_control.out"
  exit 1
fi

if ! grep -q 'wp_frame_control' "$TMP/frame_control.out"; then
  echo "FRAMES-CONTROL-FAILED: the checker failed the object but did not name the"
  echo "  function, which is the only thing that makes the failure actionable. Output:"
  sed 's/^/    /' "$TMP/frame_control.out"
  exit 1
fi

echo "FRAMES-CONTROL-OK: the checker fails an over-limit frame and names wp_frame_control"
exit 0
