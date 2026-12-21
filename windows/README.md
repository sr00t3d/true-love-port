# TrueLove Windows: mesmo núcleo, executável nativo x86_64

Versão Windows do port: o mesmo
núcleo C++17 de `../src` (VM de script, render 640×400, áudio,
save) compilado para Windows x86_64, sem duplicar lógica. O host
é o mesmo `src/app_main.cpp` do Linux, com três adaptações
guardadas por `#ifdef _WIN32`: estado do jogador em
`%APPDATA%\TrueLove`, pasta do executável via `SDL_GetBasePath`
(portável, substituiu o `/proc/self/exe` só-Linux) e timbre
padrão FM/OPL. Sem `--game-dir`, o jogo procura os arquivos na
pasta atual, em `gamefiles/` ao lado do executável e na pasta do
executável, duplo clique funciona com os arquivos em
`gamefiles/`.

## Jeito fácil: atualizador de engine

Rode `TrueLove-Atualizar-Engine-Windows.exe`, aponte a pasta da sua
cópia do jogo e ele monta a pasta `TrueLove-Nova` com a engine
nova, as DLLs, a tradução PT-BR própria e os seus arquivos em
`gamefiles\`, pronta para duplo clique em `TrueLove.exe`. Se a
pasta já existir, ele pergunta antes de atualizar por cima; o save
em `%APPDATA%\TrueLove` nunca é apagado. Passo a passo em
[`../distribuicao/README.md`](../distribuicao/README.md). O zip
gerado pelo build abaixo é o caminho manual equivalente.

**Nenhum arquivo do jogo acompanha o pacote.** O jogador coloca
os próprios arquivos legítimos (`DATE`, `DATG`, `MRS`, `MIDI`,
`EFF`) em `gamefiles/`. `SAVE`/`END` nunca acompanham nem semeiam
o estado: nascem em
`%APPDATA%\TrueLove` na primeira execução e só são escritos lá;
os originais nunca são alterados. A tradução PT-BR própria
acompanha em `lang/pt-br-propria/Datebr`, igual à distribuição
Linux; a antiga SekaiVN não acompanha.

## Som: decisão

Sem libfluidsynth e sem soundfont no pacote Windows (a soundfont
GM é asset de terceiro e não pode ir no zip; fluidsynth para
MinGW exigiria empacotar a pilha inteira). O timbre padrão é o
**FM/OPL ajustado do núcleo**, a mesma decisão dos consoles
PS4/PS3, com os parâmetros medidos contra o FluidR3 GM do Linux
(ver `../ps4/README.md`, seção "Som: decisão e medição"). Não é
igual ao soundfont nem ao driver FM exato de 1995: o original só
chamava o sequenciador MCI do Windows, então o timbre era do
mapper/driver de cada jogador. `--timbre modelo|auto` e
`TRUELOVE_TIMBRE` continuam disponíveis. Efeitos WAV originais
via SDL2_mixer.

## Ícone

Arte do jogo mesmo: tela de título original do TrueLove (logo
rosa "True Love", katakana e floreio), a partir de captura real
do jogo (`../ps4/art/title_splash.png`, rodapé de
`../ps4/art/title_menu.png`), gerada por `gerar_icone.py` como
`.ico` multi-tamanho (16-256) embutido no executável via
`truelove.rc`, a mesma arte dos consoles PS4/PS3. A arte original é dos detentores de direitos do jogo; o
uso aqui é no pacote/repo privado, com risco de direito autoral
declarado; nada disso vai a público.

## Build (cross, sem pacote de sistema)

Toolchain em pasta do usuário: **llvm-mingw 20261215**
(ucrt, ubuntu-22.04-x86_64; clang) + **SDL2 2.32.10** e
**SDL2_mixer 2.8.2** oficiais para MinGW (libsdl.org/GitHub).
Nada de `pacman`: baixar os três tarballs, extrair numa pasta e:

```bash
LLVM_MINGW=/caminho/llvm-mingw-20261215-ucrt-ubuntu-22.04-x86_64 \
SDL2_DIR=/caminho/SDL2-2.32.10 \
SDL2_MIXER_DIR=/caminho/SDL2_mixer-2.8.2 \
windows/build-windows.sh
```

O script gera o ícone, configura o CMake com
`toolchain-llvm-mingw.cmake` (Release, `-O2`, runtime C++
estático, subsistema Windows sem console) e monta o zip limpo
`TrueLove-Windows-<versão>-x86_64.zip` em `dist/` (ou
`$DIST_DIR`): `TrueLove.exe`, `SDL2.dll`, `SDL2_mixer.dll`,
`lang/pt-br-propria/Datebr`, `gamefiles/` com instrução,
`README.txt` (EN com resumo PT) e licenças das DLLs. O zip não
vai ao repo.

## Limites e prova

Testado no lab Windows 11 em QEMU/KVM (cópia descartável
dos arquivos do jogo dentro da VM, nunca os originais): seletor
de idioma, título, nome, abertura, agenda em inglês e português,
save/load pelo SYSTEM, áudio pelo caminho do Windows na VM com
timbre FM/OPL, estado nascendo em `%APPDATA%\TrueLove`.

O que a VM não prova e só Windows real prova: driver de
áudio/vídeo real e latência, SmartScreen/antivírus diante de
executável não assinado baixado da internet, desempenho em
hardware real e comportamento em caminho com acentos/espaços do
usuário final. O executável não é assinado. O zip limpo é
testado na VM (seletor, agenda EN/PT, save/load, Defender ativo
sem alerta) e o `TrueLove-Atualizar-Engine-Windows.exe` monta a
pasta e o jogo
abriu dela; como os arquivos entraram por pasta compartilhada e
não por download, o SmartScreen segue sem prova.
