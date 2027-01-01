#!/usr/bin/env python3
# public_notes.py check [files...]: refuses (exit 1) when a file that is to be public names other people's servers,
# carries a network address, or has words that belong in the private notes only (private/VERIFIED-full.md).
# With no files it checks every file git tracks. Standard library only.
import os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Names are held here in pieces so that this file passes its own check.
NAMES = ["moon" + "gamers", "fight" + r"\s?club", "ex" + "avs", r"e\.n\.d\." + "s", "testing" + " patch",
         r"s\.w\.a\." + "t", "team.?sw" + "at", "bf1942" + r"\.org", "bf" + "mods"]
NOTES_ONLY = ["key" + "hash"]  # a field of the server's answers: fine in the format documents, not in the notes
# Allowed: loopback, broadcast, the range kept for examples (192.0.2.x).
ADDRESS = r"\b(?!255\.255\.255\.255|127\.0\.0\.1|192\.0\.2\.)\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}\b"
RULE = re.compile("|".join(NAMES) + "|" + ADDRESS, re.I)
NOTES = re.compile("|".join(NAMES + NOTES_ONLY) + "|" + ADDRESS, re.I)


def check(path):
    bad = 0
    rule = NOTES if os.path.basename(path) in ("VERIFIED.md", "FIDELITY.md") else RULE
    with open(path, encoding="utf-8", errors="replace") as f:
        for n, line in enumerate(f, 1):
            for m in rule.finditer(line):
                bad += 1
                print("%s:%d: %s" % (os.path.relpath(path, ROOT), n, m.group(0)))
    return bad


if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] != "check":
        sys.exit("usage: public_notes.py check [files...]")
    files = sys.argv[2:]
    if not files:
        listed = subprocess.run(["git", "-C", ROOT, "ls-files", "-z"], stdout=subprocess.PIPE, check=True).stdout
        files = [os.path.join(ROOT, n) for n in listed.decode("utf-8").split("\0")
                 if n and not n.lower().endswith((".png", ".jpg", ".jpeg", ".ico", ".bin"))]
    total = sum(check(p) for p in files)
    print("public notes: %d thing(s) to take out" % total if total else "public notes: clean")
    sys.exit(1 if total else 0)
