#!/bin/sh
# TrueLove — instalador do port Linux (versao 0.1.37)
#
# Monta a pasta jogavel do TrueLove no seu computador usando os
# arquivos originais do SEU jogo. Nenhum arquivo do jogo vem dentro
# deste script: ele traz so a engine nova (AppImage) e a traducao
# PT-BR propria do autor do port.
#
# Uso:
#   ./instalar-truelove-linux.sh [pasta-do-jogo] [pasta-destino]
#   ./instalar-truelove-linux.sh --force [pasta-do-jogo] [pasta-destino]
#
# Sem argumentos, ele pergunta as pastas (padrao: pasta atual do
# jogo e ~/TrueLove de destino). Nao pede senha, nao usa sudo e nao
# mexe no seu save (o save nasce em ~/.local/share/truelove).
set -eu

VERSAO="0.1.37"
FORCE=0
if [ "${1:-}" = "--force" ]; then FORCE=1; shift; fi

# Arquivos originais esperados: nome tamanho sha256
ESPERADOS="DATE 703776 a3527280c80273bebad60efd521ee5992809365f976d6cfc732ec79286ee64fa
DATG 743963 a0fd5588b73d74f6a7a737180d35b0bce43edf410ee74ca4af2be32848798c0f
MRS 5320677 3484c6e3a6b117278e3d69890685a87af29e667f8034505a5adf01261d2f2aa6
MIDI 1475466 88f2c0d990de44fe33e7a62eee4b63de732e386bfd24a30227308762e48a8928
EFF 681696 a4a9c14a511501a9fd120fc058806f80fe606688b7fd29af2a1ef7a756ea1400"

erro() { echo "ERRO: $*" >&2; exit 1; }

ORIGEM="${1:-}"
DESTINO="${2:-}"
if [ -z "$ORIGEM" ]; then
  printf 'Pasta com os arquivos originais do jogo [pasta atual]: '
  read -r ORIGEM || true
  [ -n "$ORIGEM" ] || ORIGEM="."
fi
if [ -z "$DESTINO" ]; then
  printf 'Pasta onde montar o TrueLove novo [%s/TrueLove]: ' "$HOME"
  read -r DESTINO || true
  [ -n "$DESTINO" ] || DESTINO="$HOME/TrueLove"
fi
[ -d "$ORIGEM" ] || erro "pasta do jogo nao existe: $ORIGEM"

echo "Conferindo os arquivos originais em: $ORIGEM"
FALTA=""
echo "$ESPERADOS" | while read -r nome tam hash; do
  f="$ORIGEM/$nome"
  if [ ! -f "$f" ]; then
    echo "  FALTA: $nome" >&2; echo "$nome" >> /tmp/.truelove-falta.$$
    continue
  fi
  real=$(stat -c %s "$f" 2>/dev/null || wc -c < "$f")
  if [ "$real" != "$tam" ]; then
    echo "  TAMANHO DIFERENTE: $nome (esperado $tam, achado $real)" >&2
    echo "$nome" >> /tmp/.truelove-falta.$$
    continue
  fi
  if command -v sha256sum >/dev/null 2>&1; then
    h=$(sha256sum "$f" | cut -d' ' -f1)
    if [ "$h" != "$hash" ]; then
      echo "  CONTEUDO DIFERENTE: $nome nao e o arquivo esperado" >&2
      echo "$nome" >> /tmp/.truelove-falta.$$
      continue
    fi
  fi
  echo "  ok: $nome"
done
if [ -f /tmp/.truelove-falta.$$ ]; then
  rm -f /tmp/.truelove-falta.$$
  erro "arquivos do jogo incompletos ou diferentes. Nada foi instalado. Confira se a pasta e a da sua copia original do True Love (DATE, DATG, MRS, MIDI, EFF)."
fi

if [ -e "$DESTINO" ] && [ -n "$(ls -A "$DESTINO" 2>/dev/null)" ] && [ "$FORCE" != 1 ]; then
  erro "a pasta de destino ja existe e nao esta vazia: $DESTINO
Use outra pasta ou rode de novo com --force para atualizar a engine
(o seu save em ~/.local/share/truelove nunca e tocado)."
fi
mkdir -p "$DESTINO"

echo "Extraindo a engine nova para: $DESTINO"
APPIMAGE="$DESTINO/TrueLove-$VERSAO-x86_64.AppImage"
# O AppImage vai embutido em base64 depois da marca __PAYLOAD__.
if command -v base64 >/dev/null 2>&1; then
  sed -n '/^__PAYLOAD__$/,$p' "$0" | tail -n +2 | base64 -d > "$APPIMAGE.tmp"
else
  python3 - "$0" "$APPIMAGE.tmp" <<'PYEOF'
import base64, sys
data = open(sys.argv[1], 'rb').read()
payload = data.split(b'\n__PAYLOAD__\n', 1)[1]
open(sys.argv[2], 'wb').write(base64.b64decode(payload))
PYEOF
fi
mv "$APPIMAGE.tmp" "$APPIMAGE"
chmod +x "$APPIMAGE"

echo "Copiando os arquivos do seu jogo (originais nao sao alterados)..."
for nome in DATE DATG MRS MIDI EFF; do
  cp "$ORIGEM/$nome" "$DESTINO/$nome"
done

cat > "$DESTINO/jogar-truelove.sh" <<EOF
#!/bin/sh
# Abre o TrueLove novo. O save fica em ~/.local/share/truelove.
exec "$APPIMAGE" "\$@"
EOF
chmod +x "$DESTINO/jogar-truelove.sh"

# Atalho no menu de aplicativos (sem sudo, so para o seu usuario).
APPS="$HOME/.local/share/applications"
mkdir -p "$APPS"
cat > "$APPS/truelove.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=TrueLove
Comment=True Love com a engine nova (use a sua copia do jogo)
Exec=$APPIMAGE
Terminal=false
Categories=Game;
EOF

cat > "$DESTINO/LEIA-ME.txt" <<EOF
TrueLove $VERSAO — engine nova montada com os arquivos do seu jogo.

Para jogar: abra jogar-truelove.sh, o AppImage nesta pasta ou o
atalho TrueLove no menu de aplicativos.

Idiomas: na abertura voce escolhe English, Portugues (BR) ou
Deutsch. O portugues usa a traducao propria incluida na engine.

Seu save nasce em ~/.local/share/truelove e nunca acompanha
pacote nenhum. Os arquivos originais DATE/DATG/MRS/MIDI/EFF
ficam como voce copiou; a engine nunca escreve neles.
EOF

echo ""
echo "Pronto! TrueLove montado em: $DESTINO"
echo "Para jogar:  $DESTINO/jogar-truelove.sh"
echo "Ou abra o atalho TrueLove no menu de aplicativos."
exit 0
__PAYLOAD__
