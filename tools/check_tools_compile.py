#!/usr/bin/env python3
"""check_tools_compile.py - every tools/*.py must at least PARSE.

WHY THIS EXISTS
---------------
On 2026-09-26 an edit left tools/validate_w18_boot.py syntactically invalid on
disk - a closing parenthesis added to a parenthesised ternary on the wrong line.
It was caught by an ast.parse in the same command, which was luck of habit
rather than design, and nothing in the repository would have caught it.

The static gate suite runs check_ledger.py, so a break in THAT file fails G16.
It does not parse any other tool: a syntax error in validate_w18_boot.py - the
file the user double-clicks a wrapper to run - or in analyze_boot.py, or in any
of the ~48 tools, is invisible to every gate. A tool that cannot start cannot
report anything, including the fact that it cannot start.

Compilation is in memory via compile(), not py_compile, so this leaves no
__pycache__ behind in the tools directory and has no side effects at all.

Prints TOOLS-COMPILE-OK with the count, or TOOLS-COMPILE-FAILED naming each
file that does not parse, with its line and message.

usage: bash tools/py.sh tools/check_tools_compile.py
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools")


def main():
    if not os.path.isdir(TOOLS):
        print("TOOLS-COMPILE-FAILED: no tools directory at %s" % TOOLS)
        return 1
    names = sorted(n for n in os.listdir(TOOLS) if n.endswith(".py"))
    if not names:
        print("TOOLS-COMPILE-FAILED: no .py files in %s - is the path right?" % TOOLS)
        return 1
    bad = []
    for name in names:
        path = os.path.join(TOOLS, name)
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            source = fh.read()
        try:
            compile(source, path, "exec")
        except SyntaxError as exc:
            bad.append("%s line %s: %s" % (name, exc.lineno, exc.msg))
    if bad:
        print("TOOLS-COMPILE-FAILED: %d of %d tool(s) do not parse" % (len(bad), len(names)))
        for b in bad:
            print("  - " + b)
        print("  A tool that cannot parse cannot run, so it cannot report that it")
        print("  cannot run. Everything downstream of it is silently unverified.")
        return 1
    print("TOOLS-COMPILE-OK: all %d tool(s) parse" % len(names))
    return 0


if __name__ == "__main__":
    sys.exit(main())
