#!/usr/bin/env python3
"""Varredura de regressão: --flow 0 --skip-ui em todos os membros de DATE e
DATG, com a mesma classificação do sweep.log anterior.

Classificação da última linha de cada execução:
  limite-5000: "limite de 5000 passos atingido"
  fim-de-script: "fim de script" no detalhe final
  erro: reservado (VM_RETURN pilha vazia virou fim de turno fiel, §19)
  outro: qualquer outro desfecho (o detalhe final vai para a contagem)

Uso: python3 tools/sweep_regression.py [sweep_new.log]
Saída: contagem por (archive, desfecho) + lista de membros com erro,
no mesmo formato do sweep.log. Exit 0 sempre (a comparação é feita por diff
contra o log anterior, não por este script).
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


# Linhas do dump de estado final (traceControlFlow imprime o estado após o
# detalhe de término); não são o desfecho e devem ser ignoradas na
# classificação, senão todo desfecho que não é limite-5000 colapsa em
# "outro: loopA=0x0 loopB=0x0".
_DUMP_PREFIXES = ("estado final:", "  var=", "  stat=", "  flag=",
                  "  sysvar1=", "  sysvar2=", "  savebuf=", "  salvo:",
                  "  loopA=")


def classify(out):
    lines = [l for l in out.splitlines() if l.strip()
             and not l.startswith(_DUMP_PREFIXES)]
    if "limite de 5000 passos atingido" in out:
        return "limite-5000", None
    if not lines:
        return "outro: (sem saída)", None
    last = lines[-1]
    if "fim de script" in last:
        return "fim-de-script", None
    if "VM_RETURN com pilha vazia" in last:
        detail = last.split(" em 0x")[0].strip()
        return "erro", detail
    if "membro vazio" in out:
        return "outro: membro vazio (entrada de índice do archive)", None
    return "outro: " + last, None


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
            if outcome == "erro":
                pc = out.split(" em 0x")[-1].strip().split()[0] if " em 0x" in out else "?"
                errors.append((archive, member, detail + " em 0x" + pc))
    with open(out_path, "w") as f:
        f.write("== contagem por desfecho (archive, desfecho) ==\n")
        for key in sorted(counts):
            f.write("%r %d\n" % (key, counts[key]))
        f.write("== membros com erro/timeout (%d) ==\n" % len(errors))
        for archive, member, detail in sorted(errors):
            f.write("%r\n" % ((archive, member, detail),))
    print("varredura escrita em", out_path,
          "-", sum(counts.values()), "membros,",
          len(errors), "com erro")
    return 0


if __name__ == "__main__":
    sys.exit(main())
