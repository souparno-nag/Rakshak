#!/usr/bin/env python3
"""Assemble the codelab: expand the @@ directives of codelab/fail-safe-voter-qnx.md.in into fenced code blocks taken from the tested
sources (codelab/src) and from what the steps printed on the target (codelab/test/out), and write codelab/markdown/<id>/<id>.md with the
sources copied next to it. Nothing the reader sees in a code block is typed by hand.

  @@ file LANG PATH                       the whole file
  @@ func LANG PATH NAME                  one C function (from its first line to the closing "}" at column 0)
  @@ from LANG PATH "START" "END" [N]     from the first line containing START to the first following line containing END (+ N more lines)
  @@ output NAME [SECTION [head N]]       what a step printed on the target: out/NAME.txt, or the part after a line "== SECTION"
usage: build_codelab.py [--check]     --check fails if the committed codelab is not what this would write
"""
import os
import re
import shlex
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
ID = "fail-safe-voter-qnx"
SRC = os.path.join(ROOT, "src")
OUT = os.path.join(ROOT, "test", "out")
DEST = os.path.join(ROOT, "markdown", ID)


def read(path):
    with open(path) as f:
        return f.read().rstrip("\n").split("\n")


def fence(lang, lines):
    return "```%s\n%s\n```" % (lang, "\n".join(lines))


def func(lines, name):
    pat = re.compile(r"^(static\s+)?[A-Za-z_][\w\s\*]*[\s\*]%s\(" % re.escape(name))
    for i, l in enumerate(lines):
        if pat.match(l):
            for j in range(i, len(lines)):
                if lines[j] == "}":
                    # keep a comment block that sits directly above the function
                    k = i
                    while k > 0 and (lines[k - 1].startswith("/*") or lines[k - 1].startswith(" *") or lines[k - 1].endswith("*/")):
                        k -= 1
                    return lines[k:j + 1]
    raise SystemExit("function %s not found" % name)


def span(lines, start, end, extra=0):
    for i, l in enumerate(lines):
        if start in l:
            for j in range(i, len(lines)):
                if end in lines[j]:
                    return lines[i:j + 1 + extra]
            raise SystemExit("end %r not found after %r" % (end, start))
    raise SystemExit("start %r not found" % start)


def output(name, section=None, head=None):
    lines = read(os.path.join(OUT, name + ".txt"))
    lines = [l.replace("\x00", "") for l in lines]
    if section:
        sec, on = [], False
        for l in lines:
            if l.startswith("== "):
                on = l.startswith("== " + section)
                continue
            if on:
                sec.append(l)
        if not sec:
            raise SystemExit("section %s not found in %s" % (section, name))
        lines = sec
    if head:
        lines = lines[:head]
    return lines


def expand(line):
    if not line.startswith("@@ "):
        return line
    a = shlex.split(line[3:])
    kind = a[0]
    if kind == "file":
        return fence(a[1], read(os.path.join(SRC, a[2])))
    if kind == "func":
        return fence(a[1], func(read(os.path.join(SRC, a[2])), a[3]))
    if kind == "from":
        return fence(a[1], span(read(os.path.join(SRC, a[2])), a[3], a[4], int(a[5]) if len(a) > 5 else 0))
    if kind == "output":
        head = int(a[4]) if len(a) > 4 and a[3] == "head" else None
        return fence("text", output(a[1], a[2] if len(a) > 2 else None, head))
    raise SystemExit("unknown directive: " + line)


def build():
    text = open(os.path.join(ROOT, ID + ".md.in")).read()
    return "\n".join(expand(l) for l in text.rstrip("\n").split("\n")) + "\n"


def main():
    md = build()
    if "--check" in sys.argv:
        have = open(os.path.join(DEST, ID + ".md")).read() if os.path.exists(os.path.join(DEST, ID + ".md")) else ""
        if have != md:
            print("codelab/markdown/%s/%s.md is not what build_codelab.py writes" % (ID, ID), file=sys.stderr)
            return 1
        print("codelab markdown matches its template and the recorded outputs")
        return 0
    os.makedirs(DEST, exist_ok=True)
    with open(os.path.join(DEST, ID + ".md"), "w") as f:
        f.write(md)
    dst_src = os.path.join(DEST, "src")
    shutil.rmtree(dst_src, ignore_errors=True)
    shutil.copytree(SRC, dst_src)
    print("wrote %s (%d lines) and src/" % (os.path.join(DEST, ID + ".md"), md.count("\n")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
