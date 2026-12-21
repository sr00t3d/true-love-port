# TrueLove PS3

Port para PlayStation 3 (HEN/CFW) do mesmo núcleo do port Linux:
VM de script, render 640x400, recursos, tradução PT-BR própria e
timbre FM/OPL ajustado. A camada PS3 (`main.cpp`, PSL1GHT) é fina:
vídeo RSX/gcm com letterbox, áudio pelo caminho do console
(cellAudio 48 kHz), DualShock 3 como controle padrão com foco
visível, mouse USB só como suporte.

O alvo é o console físico. O RPCS3 é só bancada de prova; nada
que só funcione no emulador é caminho principal.

## Jeito fácil: gerar o pkg com os seus arquivos

No Windows, rode `TrueLove-Converter-Pkg-PS3-PS4.exe`, escolha `1`
(PS3) e aponte a pasta da sua cópia do jogo: ele gera
`truelove-ps3.pkg` (RPCS3/debug) e `truelove-ps3.gnpdrm.pkg`
(HEN/CFW) já com os seus arquivos dentro do pacote criado no seu
computador, nada para instalar e nada é baixado. Passo a passo em
[`../distribuicao/README.md`](../distribuicao/README.md). O pacote
gerado pelo `make` abaixo é o outro caminho: ele **não** leva os
arquivos do jogo, que ficam externos (ver "Arquivos do jogo").

## Pacote

`make` gera dois pacotes a partir do mesmo código:

- `truelove-ps3.pkg`, instalação no RPCS3 (bancada).
- `truelove-ps3.gnpdrm.pkg`, HEN/CFW no console físico.

Nenhum asset do jogo entra no pacote: sem DATE/DATG/MRS/MIDI/EFF,
sem SAVE/END, sem tradução de terceiros, sem soundfont. A tradução
PT-BR própria do autor acompanha em `USRDIR/Datebr`, igual à
distribuição Linux.

## Arquivos do jogo (externos, cópia legítima sua)

Coloque `DATE`, `MRS`, `MIDI` e `EFF` (e `DATG` para alemão) em
um destes lugares, nesta ordem de procura:

1. `/dev_hdd0/game/TRUL00001/USRDIR/gamefiles/`
2. `/dev_usb000/truelove/`
3. `/dev_usb000/`
4. `/dev_hdd0/game/TRUL00001/USRDIR/`

O save nasce no console em `USRDIR/save/` (ou
`/dev_usb000/truelove/save`); nenhum SAVE/END acompanha o pacote.

## Controle

- D-pad / analógico esquerdo: move o foco visível.
- X: confirma. O: volta/cancela. Triângulo: menu.
- Quadrado: Enter. Start/Select: ajuda.
- R3: alterna o modo mouse (suporte). Mouse USB também funciona:
  mover mostra o cursor, botão esquerdo confirma, direito abre o
  menu. O padrão ao abrir é sempre o controle.

## Build

Toolchain PSL1GHT + ps3toolchain só em pasta do usuário:

```sh
export PS3DEV=~/ps3dev PSL1GHT=~/ps3dev
export PATH=$PS3DEV/bin:$PS3DEV/ppu/bin:$PATH
make -C ps3
```

Testado com o pacote nightly do ps3dev (ppu-gcc 13.2.0,
PSL1GHT `280ed5d`) em `~/ps3dev`, sem pacote de sistema e sem
sudo.

Notas de portabilidade que o PPU (big-endian) exigiu:

- O núcleo lê/escreve bytes com ordem explícita (LE/BE) em
  contêineres e SAVE/END; o SAVE gerado no PS3 é lido de volta
  pelo núcleo Linux.
- A libstdc++ do PPU não tem `std::mutex`/`std::thread`:
  `src/thread_compat.hpp` mapeia `tl::mutex/thread` para pthread
  no PS3 e para `std::` no Linux/PS4.
- `std_thread_shim.hpp` supre `std::snprintf/lround/llround/stoi`
  e stubs POSIX que o `std::filesystem` referencia e o lv2 não tem.
- O `printf` do newlib do PPU não conhece `%zu`: o host usa `%lu`.

## Limites / sem prova sem console físico

Testado na bancada RPCS3 0.0.44 (firmware 4.92 instalado na
bancada): seletor, título, MUSIC ROOM, nome, abertura, agenda,
SYSTEM save/load, blackjack e CG ROOM, em inglês e português,
com capturas do framebuffer do próprio port.

Sem prova até rodar num PS3 de verdade: instalação HEN/CFW do
`.gnpdrm.pkg`, DualShock 3 e mouse USB físicos, saída de vídeo e
áudio na TV, desempenho no Cell/RSX reais e leitura dos arquivos
externos via USB/HDD do console.

## Ícone e background

Arte do jogo mesmo: tela de título original do TrueLove (logo rosa
"True Love", katakana e floreio), a partir de captura real do jogo
(`ps4/art/title_splash.png`, rodapé de `ps4/art/title_menu.png`),
gerada por `ps4/art/gerar_arte_jogo.py`. A arte original é dos
detentores de direitos do jogo; o uso aqui é no pacote/repo privado, com risco
de direito autoral declarado; nada disso vai a público. Crédito discreto do port no rodapé do background.
 Fonte em `art/`; o build copia para o pacote.

- `ICON0.PNG`, ícone do XMB, 320×176.
- `PIC1.PNG`, background do XMB, 1920×1080.
- `PIC0.PNG`, overlay de título do XMB, 1000×560.

![Background PS3](art/PIC1.PNG)
