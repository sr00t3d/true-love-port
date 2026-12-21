#!/usr/bin/env python3
"""Gera src/ptbr_full_text.hpp: camada de texto completo pt-br (§66).

Fonte: lang/pt-br-propria/encurtados.tsv (229 corpos encurtados por
capacidade na tradução própria, §55). A versão completa é a
pt_submitted (tradução antes do encurtamento), revisada linha a
linha contra o inglês e o glossário; FIXES abaixo
corrige os casos em que a submetida tinha erro de gramática/
pontuação ou em que a forma encurtada tinha redação melhor (aí a
completa combina a redação melhor com o que o encurtamento cortou,
inclusive aspas de fala). Placeholders {CHAR141..148}/{VARn} são
preservados exatamente; a geração aborta se divergirem do corpo.

Uso: gen_ptbr_full_text.py [encurtados.tsv] [saida.hpp]
"""
import re
import sys

PH = re.compile(r"\{(CHAR|VAR|STAT)(\d+)\}")

# id -> texto completo curado (substitui pt_submitted)
FIXES = {
    "2932": '"Minha vida?"',
    "3394": '"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}'
            '{CHAR146}{CHAR147}{CHAR148}, isso é a escada do corredor!"',
    "3955": '"Por quê?"',
    "4170": "Deslizei minha língua pra dentro da boca dela",
    "4282": "movi devagar pra frente e pra trás",
    "4413": "rosto da Miyuki ficou todo vermelho",
    "4792": "Acariciei eles enquanto beijava a ponta",
    "4798": "Deslizei a mão direita pra dentro da calcinha dela",
    "4841": "para cima e para baixo com a língua, sem parar",
    "4936": "(...ele tá em todo lugar...quem é ele?)",
    "5045": "...embora tenha dito isso, os olhos tavam fixos na "
            "minha virilha",
    "5056": '"Eu ....não sou boa o bastante?"',
    "5060": "a respiração dela faz cócegas na minha coxa",
    "5178": "os dedos brancos dela se moviam pra cima e pra baixo, "
            "friccionando e me provocando",
    "5179": "meu coração se estendeu a ela enquanto ela se esforçava "
            "em algo que não tava acostumada a fazer",
    "5264": '"Estou com sua calcinha...não se preocupe, não contei '
            'a ninguém."',
    "10137": '"Pague 1000 ienes."',
}


def cstr(text):
    out = []
    raw = text.encode("latin1")
    for i, b in enumerate(raw):
        c = chr(b)
        if c == '"':
            out.append('\\"')
        elif c == "\\":
            out.append("\\\\")
        elif 32 <= b < 127:
            out.append(c)
        else:
            out.append("\\x%02x" % b)
            # Escape hex seguido de digito hex seria lido como um
            # escape so pelo compilador: fecha e reabre a string.
            if i + 1 < len(raw) and chr(raw[i + 1]) in \
                    "0123456789abcdefABCDEF":
                out.append('" "')
    return '"' + "".join(out) + '"'


def main():
    tsv = sys.argv[1] if len(sys.argv) > 1 else \
        "../lang/pt-br-propria/encurtados.tsv"
    out_path = sys.argv[2] if len(sys.argv) > 2 else \
        "src/ptbr_full_text.hpp"
    lines = open(tsv, encoding="utf-8").read().splitlines()[1:]
    rows = []
    seen = set()
    for ln in lines:
        f = ln.split("\t")
        assert len(f) == 10, f
        rid, member, pc, op = f[0], f[1], int(f[2], 16), f[3]
        submitted, final = f[8], f[9]
        full = FIXES.get(rid, submitted)
        assert PH.findall(full) == PH.findall(final), (rid, full, final)
        assert full != final, rid
        full.encode("latin1")  # aborta fora do Latin-1
        key = (member, pc)
        assert key not in seen, key
        seen.add(key)
        rows.append((member, pc, op, final, full))
    assert len(rows) == 229, len(rows)
    rows.sort(key=lambda r: (r[0], r[1]))
    with open(out_path, "w", encoding="utf-8") as fh:
        fh.write(
            "// Gerado por tools/gen_ptbr_full_text.py a partir de\n"
            "// lang/pt-br-propria/encurtados.tsv (secao 66). Nao editar\n"
            "// a mao: corrija a fonte/FIXES e regenere.\n"
            "//\n"
            "// Camada de texto completo da traducao PT-BR propria: os\n"
            "// 229 corpos encurtados por capacidade (secao 55) sao\n"
            "// substituidos SO na exibicao, chaveados por membro+pc e\n"
            "// conferidos contra o texto encurtado esperado. Script,\n"
            "// SAVE, placeholders, falante e coordenadas nao mudam;\n"
            "// ingles/alemao/SekaiVN nunca casam o texto esperado.\n"
            "#pragma once\n\n"
            "#include <cstddef>\n\n"
            "struct PtbrFullText {\n"
            "    const char* member;    // sem .DAT, como no VmStep\n"
            "    unsigned pc;           // pc da instrucao 0x70/0x71\n"
            "    const char* expected;  // texto encurtado no Datebr\n"
            "    const char* full;      // versao completa (Latin-1)\n"
            "};\n\n"
            "inline constexpr PtbrFullText kPtbrFullText[] = {\n")
        for member, pc, op, final, full in rows:
            name = member[:-4] if member.endswith(".DAT") else member
            fh.write("    {%s, 0x%x, %s, %s},  // %s\n" % (
                cstr(name), pc, cstr(final), cstr(full), op))
        fh.write(
            "};\n\n"
            "inline constexpr std::size_t kPtbrFullTextCount =\n"
            "    sizeof(kPtbrFullText) / sizeof(kPtbrFullText[0]);\n")
    print("geradas", len(rows), "entradas em", out_path)


if __name__ == "__main__":
    main()
