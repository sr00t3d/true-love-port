# TrueLove PS4: VM de script inteira

**Regra: o PlayStation 4 físico manda,
o emulador é só bancada.** Nada que só funcione no shadPS4 pode ser
o caminho principal; o que for só de bancada fica marcado como
teste neste documento e no código. Alteração que não reflete o
console real não entra como padrão.

## Jeito fácil: gerar o pkg com os seus arquivos

No Windows, rode `TrueLove-Converter-Pkg-PS3-PS4.exe`, escolha `2`
(PS4) e aponte a pasta da sua cópia do jogo: ele gera
`IV0000-TRUL00001_00-TRUELOVEPS400000.pkg` já com os seus arquivos
dentro do pacote criado no seu computador, com as ferramentas do
OpenOrbis embutidas, nada para instalar e nada é baixado. Passo a
passo em [`../distribuicao/README.md`](../distribuicao/README.md).
O pacote gerado pelo `make` abaixo é o outro caminho: ele **não**
leva os arquivos do jogo, que ficam externos em `/data` ou USB
(ver "Arquivos do jogo").

Homebrew PS4 (OpenOrbis 0.5.4) com o jogo rodando de verdade: a
mesma VM de script, render 640×400, áudio e save do port Linux,
compilados do mesmo `src/` do repo, sem duplicar lógica. O host
(`ps4/main.cpp`) usa só APIs do console, `sceVideoOut`, `scePad`,
`sceAudioOut`, `sceUserService`, libkernel. **Sem SDL** desde a
0.04: o SDL do toolchain era camada de bancada (áudio por callback,
relógio, delay, eventos) e saiu inteiro; relógio é o contador de
processo do kernel, espera é `sceKernelUsleep`, áudio é thread
própria na porta principal do `sceAudioOut`.

## O que é do console (caminho principal)

- apresentação `sceVideoOut` direto (double buffer linear na
  resolução que o console reporta, frame 640×400 escalado com
  letterbox, overlay do controle e sacudida 0x3b deslocando o
  frame);
- **controle como padrão** via `scePad`: D-pad e analógico esquerdo
  navegam entre os itens clicáveis da espera corrente com destaque
  visível sobre o item focado, seletor de idioma, título, agenda,
  escolhas, grade de letras do nome, SYSTEM, CG ROOM e blackjack, 
  **X** confirma, **O** volta/cancela, **triângulo** é menu/clique
  direito, **quadrado** é Enter, **Options** abre a ajuda na tela.
  Diálogo avança com X e mostra só um selo de X. Tela sensível à
  posição sem itens enumeráveis (MUSIC ROOM) usa grade de foco
  16×16 aberta pelo D-pad. Quem joga de controle não vê cursor;
- **mouse só como suporte do próprio console**: o cursor aparece
  apenas se a pessoa mexer no touchpad do DualShock 4 ou ativar o
  modo mouse com **R3** (analógico move, X clica, D-pad volta ao
  foco). Mouse USB **não** é prometido: o `Mouse.h` do OpenOrbis
  0.5.4 é stub sem assinatura utilizável;
- seletor de idioma English / Português (BR) / Deutsch, lembrando a
  última escolha no estado;
- arquivos do jogo externos, fora do pacote (ver abaixo);
- tradução PT-BR própria acompanhando o pacote em
  `assets/misc/Datebr` (igual à distribuição Linux), com overlay de gráficos PT-BR do núcleo;
- **som do console**: thread própria na porta principal do
  `sceAudioOut`, 48 kHz S16 estéreo, granularidade de 256 frames
  (padrão do sample `audio-wav` do OpenOrbis), mixando o stream de
  BGM do `AudioService` e o PCM de efeito ativo. Timbre **FM/OPL**
  do núcleo, parâmetros próprios, sem fluidsynth, sem soundfont e
  sem asset de terceiro. Não é igual ao FluidR3 GM do Linux, o
  banco de instrumentos não existe no console e não pode ir no
  pacote, é a aproximação medida mais perto dele (ver medição
  abaixo), declarada como aproximação;
- estado do jogador (SAVE/END/language.txt) criado pelo jogo em
  pasta gravável do console. **SAVE/END nunca acompanham o jogo
  nem semeiam o estado**; save de debug fica fora de qualquer
  pacote.

## Auditoria emulador × físico

| Item | Antes (bancada mandando) | Agora (físico manda) |
|---|---|---|
| Áudio | callback SDL do toolchain, timbre modelo | `sceAudioOut` direto, thread própria, timbre FM/OPL |
| Relógio/espera/eventos | `SDL_GetTicks`/`SDL_Delay`/`SDL_PollEvent` | contador do kernel, `sceKernelUsleep`, sem eventos SDL |
| Piloto automático | entrava também com 30 s sem controle no seletor, no físico o jogo jogaria sozinho | só com `autopilot.txt` em `/app0/gamefiles/` (pasta da bancada); em `/data`/USB é ignorado; nunca por ociosidade |
| SAVE/END externos | semeavam o estado na primeira vez | nunca acompanham nem semeiam; estado nasce no console |
| Estado gravável | caía para `/app0/save` em silêncio (`/app0` é somente leitura no físico) | `/data` → USB; `/app0/save` só como último recurso de bancada, com aviso no log |
| Arquivos do jogo | `/data` → USB → `gamefiles/` → `/app0` | mesma ordem, com `gamefiles/` marcado só bancada |
| Mouse | mouse do emulador via mouse-to-touchpad | touchpad/R3 do DualShock 4; mouse USB não prometido (header stub) |
| Vídeo | VideoOut na resolução reportada | igual, já era caminho de console |
| Instalação | `.pkg` OpenOrbis, param/icon sintéticos | igual; instalação real via GoldHEN segue sem prova |
| Atalho no notebook | script KDE/KWin + câmeras escondidas | continua, marcado só bancada |

## Som: decisão e medição

O jogo só manda notas MIDI; quem faz o timbre é o aparelho. No
Linux, o FluidR3 GM do sistema. No console não há banco GM, então
o timbre é do próprio port: FM/OPL próprio, sem asset de terceiro
e sem promessa de igualdade com o soundfont.

Ajuste fino medido contra o FluidR3 GM do Linux
(render offline mono 22050 Hz, volume 500, pelo inspetor do
núcleo; espectro STFT Hann 4096/hop 2048, potência média, mesmo
método da medição anterior). Sondas por programa (frase com
alturas/velocidade/CC medianos do corpus) nos 33 programas GM das
16 MIDIs mais a percussão do canal 10, e as faixas M011/M001/M013
nos primeiros 30 s. Distância agregada
`D = sqrt(dRMS² + (6·log2(centroide FM/SF))² + (0,5·LSD)² +
(0,5·envelope)²)`, com LSD em bandas de 1/3 de oitava e envelope
RMS em janelas de 50 ms. Resultado: **34/34 programas melhoraram
em D** (média simples 12,20 → 6,25; ponderada por notas do corpus
12,88 → 5,39; nenhum programa revertido). Piores restantes naquela rodada:
órgão de igreja (D 10,86), violoncelo (9,23), synth bass (8,86) e
órgão drawbar (8,72), o FM de 2 operadores não reproduz o corpo
desses samples, só aproxima nível e brilho.

Rodada focada nesses piores + decay de piano/celesta (mesmo
método): órgão de igreja D 10,86 → 7,77 (centroide
542 → 450/785 Hz, LSD 20,49 → 11,91), violoncelo 9,23 → 5,83
(211 → 261/290), contrabaixo 8,46 → 5,87, synth bass 8,86 → 6,18,
órgão drawbar 8,72 → 6,92; envelope do piano 6,74 → 3,54 e da
celesta 5,90 → 4,39 (decay em dois estágios, dependente da
altura). Nenhum dos 34 programas piorou (D médio 6,25 → 5,69;
ponderado 5,39 → 5,18) e as faixas ficaram estáveis (M011
2,32 → 2,30; M001 2,80 → 2,80; M013 2,20 → 2,20). Parâmetros
novos próprios, neutros por padrão: 3º/4º aditivos (drawbars,
harmônicos de arco), ruído sustentado em banda média
(arco/sopro), passa-alta de 1 polo e decay de sample em dois
estágios. CPU igual ou melhor (mediana de 3, 30 s: M011 2,43 s,
M001 1,85 s, M013 2,54 s). Limite: órgão de igreja segue o mais
distante (mixture do sample em 1-4 kHz); não iguala o soundfont.

| faixa 30 s | dRMS FM−SF (dB) | centroide FM/SF (Hz) | LSD (dB) | envelope (dB) | D |
|---|---|---|---|---|---|
| M011 antes | −0,18 | 772/801 | 3,69 | 4,90 | 3,09 |
| M011 depois | +0,68 | 696/801 | 3,26 | 1,80 | 2,32 |
| M001 antes | −1,95 | 662/771 | 4,79 | 2,50 | 3,59 |
| M001 depois | +0,83 | 636/771 | 3,85 | 1,63 | 2,80 |
| M013 antes | −1,34 | 714/583 | 4,81 | 2,07 | 3,42 |
| M013 depois | −0,06 | 615/583 | 3,94 | 1,72 | 2,20 |

O que mudou nos parâmetros: ganho por programa, índice/feedback
e aditivos (sub-harmônico, harmônicos, formante) casados por
programa; ondas meio-seno/seno-absoluto centradas (sem o DC que
comia o grave dos metais/leads); cauda de release após o note-off
(percussivo ringa como sample); ruído de ataque/respiração dosado
e percussão com banda média em vez de só passa-alta; e o mapa de
tempo passou a valer o último evento do tick, como o
sequenciador, a M011 tocava 25% mais lenta no FM que no
soundfont. Sem reverb/chorus inventado: não provou ganho medido
e o render de referência também desliga os efeitos. O mesmo
código vale no Linux como `--timbre fm-opl` opt-in; o padrão do
Linux continua soundfont/auto.

Custo de CPU medido no notebook do autor (1 thread, render
offline de 30 s incluindo partida do processo, mediana de 3):
M011 2,43 s, M001 1,85 s, M013 2,54 s, 12-16× tempo real, cerca
de 7-9% de um núcleo desse PC. No console o stream renderiza à
frente do callback; o desempenho no hardware real segue sem
prova, como o resto do áudio audível.

## Prova de bancada (shadPS4) e o que falta no físico

O shadPS4 é bancada: prova que o mesmo binário boota, joga pelo
controle, salva e toca pelo caminho do console. Rotas `en`, `pt`,
`bj` e `cg` do piloto (só bancada, ver acima) foram jogadas
headless com capturas em `<estado>/captures/`.

**Sem prova sem console físico:** pad/touchpad real na mão, áudio
audível no console/TV, desempenho no hardware, `/data` e USB reais
com GoldHEN, instalação do `.pkg` pelo Package Installer e
comportamento em suspensão/retomada. Nada disso é declarado como
provado a partir do emulador.

## Build

Requer clang + ld.lld e o OpenOrbis PS4 Toolchain 0.5.4
(`toolchain-llvm-18.tar.gz` da release oficial) extraído numa pasta
do usuário, nada de pacote de sistema além de clang/lld já presentes:

```sh
export OO_PS4_TOOLCHAIN=$HOME/labs/ps4-toolchain/extract/OpenOrbis/PS4Toolchain
cd ps4
make            # gera IV0000-TRUL00001_00-TRUELOVEPS400000.pkg + eboot.bin
```

O núcleo compila de `../src` e a tradução de
`../lang/pt-br-propria/Datebr`. No lab (fora do repo):
`make SRC_INC=../linux_port/src DATEBR=../lang/pt-br-propria/Datebr`.

O `PkgTool.Core` do toolchain é .NET Core 3.0: em sistema com
OpenSSL novo ele aborta com "No usable version of libssl was found"
e sem ICU pede `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` (já vai no
Makefile). Sem pacote de sistema: extraia um `libssl1.1` antigo numa
pasta do usuário e aponte `LD_LIBRARY_PATH` para ele só no build,
ex.: `LD_LIBRARY_PATH=$HOME/labs/ps4-toolchain/libssl11/extract/usr/lib/x86_64-linux-gnu make`.

Os módulos `sce_module/*.prx` e `sce_sys/about/right.sprx` são
copiados do toolchain na hora do build e não ficam no repo. O ícone
é sintético; nenhum asset do jogo entra no pacote.

## Arquivos do jogo (externos, do usuário)

O `.pkg` leva só código e a tradução própria. Copie `DATE`, `DATG`,
`MRS`, `MIDI` e `EFF` da sua cópia do jogo para um destes lugares;
o app procura nesta ordem:

1. `/data/truelove/`, console desbloqueado, via FTP (padrão);
2. `/mnt/usb0/truelove/` ou `/mnt/usb0/`, USB no console;
3. `/app0/gamefiles/`, só bancada shadPS4;
4. `/app0/`, raiz do pacote (só teste local).

Estado gravável, nesta ordem: `/data/truelove/save/`,
`/mnt/usb0/truelove/save/`. Sem pasta gravável do console, cai para
`/app0/save` com aviso no log (bancada; no físico `/app0` é somente
leitura e o save pode não persistir).

## Instalar no console real

Exige PS4 com jailbreak + GoldHEN ativo. Há método público até o
firmware **14.04**; **14.05** não tem método público conhecido, 
não atualize sem conferir a versão do seu console. Com o GoldHEN ativo, copie o `.pkg` para um USB (FAT32/exFAT)
e instale em **Configurações → Debug Settings → Game → Package
Installer** (ou pela rota de homebrew que você já usa). Depois copie
os arquivos do jogo para `/data/truelove/` via FTP ou deixe no USB.
Esta instalação ainda não foi provada em hardware real.

## Bancada: testar no shadPS4 (só teste)

Monte uma pasta com `eboot.bin`, `sce_sys/param.sfo`,
`sce_sys/icon0.png`, `sce_sys/about/right.sprx`, `sce_module/`,
`assets/misc/Datebr` e `gamefiles/` (DATE/DATG/MRS/MIDI/EFF, sem
SAVE/END), e abra a pasta no shadPS4. Com um
`gamefiles/autopilot.txt` contendo `en`, `pt`, `bj` ou `cg`, o
piloto joga a rota sozinho só pelo controle e grava capturas em
`<estado>/captures/`; sem o arquivo, o jogo espera a pessoa, não
há mais entrada por ociosidade. No headless, esconda os
`/dev/video*` do processo com `bwrap --bind /dev/null /dev/video*`
(a câmera virtual faz o emulador girar antes de montar os dados) e
clique em "Do nothing" no diálogo Save Migration do emulador. No
emulador, o teclado já é equivalente ao controle no mapeamento
padrão (setas = D-pad, WASD = analógico, **N** = X, **B** = O,
**C** = triângulo, **V** = quadrado, Enter = Options) e o mouse
entra pelo mouse-to-touchpad (Delete alterna), isso é do
emulador, não do console.

`open-truelove-ps4.sh` abre a bancada na tela KDE Wayland do PC do
autor (shadps4 do sistema direto, câmeras escondidas, HOME isolado,
janela trazida para a frente pelo KWin). É só bancada; não faz
parte do caminho do console.

## Ícone e background

Arte do jogo mesmo: tela de título original do TrueLove (logo rosa
"True Love", katakana e floreio), a partir de captura real do jogo
(`ps4/art/title_splash.png`, rodapé de `ps4/art/title_menu.png`),
gerada por `ps4/art/gerar_arte_jogo.py`. A arte original é dos
detentores de direitos do jogo; o uso aqui é no pacote/repo privado, com risco
de direito autoral declarado; nada disso vai a público. Crédito discreto do port no rodapé do background.

- `sce_sys/icon0.png`, ícone 512×512, PNG 24-bit.
- `sce_sys/pic0.png`, background 1920×1080, PNG 24-bit.
- `sce_sys/pic1.png`, tela de abertura 1920×1080, PNG 24-bit.

![Background PS4](sce_sys/pic0.png)
