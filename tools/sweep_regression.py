#!/usr/bin/env python3
"""Regression sweep: --flow 0 --skip-ui over every DATE and DATG
member, with the same classification as the previous sweep.log.

Classification of the last line of each run (quoted strings are
matched against the binary output, kept verbatim):
  limit-5000: "limit of 5000 steps reached"
  end-of-script: "end of script" in the final detail
  error: reserved (VM_RETURN empty stack became a faithful turn end, §19)
  other: any other outcome (the final detail goes into the count)

Usage: python3 tools/sweep_regression.py [sweep_new.log]
Output: count per (archive, outcome) + list of members with errors,
in the same layout as sweep.log. Exit 0 always (the comparison is done by diff
against the previous log, not by this script).
"""
import collections
import subprocess
import sys

BIN = "build/truelove_dat_inspect"


def list_members(archive):
    p = subprocess.run([BIN, archive, "--list"], capture_output=True,
                       text=True, errors="replace", timeout=60)
    members = []
    for line in p.stdout.splitlines():
        name = line.split("\t")[0].strip()
        if name:
            members.append(name)
    return members


def flow(archive, member):
    try:
        p = subprocess.run(
            [BIN, archive, "--member", member, "--flow", "0", "--skip-ui"],
            capture_output=True, text=True, errors="replace", timeout=120)
        return p.stdout + p.stderr
    except subprocess.TimeoutExpired:
        return "TIMEOUT"


# Final-state dump lines (traceControlFlow prints the state after the
# termination detail); they are not the outcome and must be ignored in
# classification, otherwise every outcome that is not limit-5000 collapses
# into "other: loopA=0x0 loopB=0x0".
_DUMP_PREFIXES = ("final state:", "  var=", "  stat=", "  flag=",
                  "  sysvar1=", "  sysvar2=", "  savebuf=", "  saved:",
                  "  loopA=")


def classify(out):
    lines = [l for l in out.splitlines() if l.strip()
             and not l.startswith(_DUMP_PREFIXES)]
    if "limit of 5000 steps reached" in out:
        return "limit-5000", None
    if not lines:
        return "other: (no output)", None
    last = lines[-1]
    if "end of script" in last:
        return "end-of-script", None
    if "VM_RETURN with an empty stack" in last:
        detail = last.split(" at 0x")[0].strip()
        return "error", detail
    if "empty member" in out:
        return "other: empty member (archive index entry)", None
    return "other: " + last, None


def main():
    out_path = sys.argv[1] if len(sys.argv) > 1 else "sweep_new.log"
    counts = collections.Counter()
    errors = []
    for archive in ("DATE", "DATG"):
        path = "../" + archive
        for member in list_members(path):
            out = flow(path, member)
            outcome, detail = classify(out)
            counts[(archive, outcome)] += 1
            if outcome == "error":
                pc = out.split(" at 0x")[-1].strip().split()[0] if " at 0x" in out else "?"
                errors.append((archive, member, detail + " at 0x" + pc))
    with open(out_path, "w") as f:
        f.write("== count by outcome (archive, outcome) ==\n")
        for key in sorted(counts):
            f.write("%r %d\n" % (key, counts[key]))
        f.write("== members with error/timeout (%d) ==\n" % len(errors))
        for archive, member, detail in sorted(errors):
            f.write("%r\n" % ((archive, member, detail),))
    print("sweep written to", out_path,
          "-", sum(counts.values()), "members,",
          len(errors), "with errors")
    return 0


if __name__ == "__main__":
    sys.exit(main())
