# Changelog

## 0.1.37

- Scene signs in perspective are now translated in Portuguese:
  five legible signs are redrawn warped by homography over the
  presented frame (Portuguese only, English byte-identical,
  0 px changed outside the signs) — the hotel front MG100
  (DESCANSO/PERNOITE, PRESENTES, LOJA DA MANIA; the HOTEL arch
  and logos stay as brand marks), the diagonal CG050 banner
  (PROMOÇÃO, masked so the character's hair is untouched) and
  the BG060 card (CARTÃO). Detection is scene tracking plus
  measured pixel probes, and a sign-colour mask guarantees only
  sign pixels are painted. Illegible lettering (MG091), cut
  hiragana (EG040) and licence plates (IG030/BG050) stay as
  drawn, with the reason recorded.
- The back-streets blackjack table (SHOP member, reached by the
  legitimate SHOPPING → back streets → play a game route) is
  translated: WIN POINT becomes PONTOS and the TRUMP2 balloons
  WIN!/LOSE/DRAW become VENCEU!/PERDEU/EMPATE, detected by the
  table/box geometry and each label's ink colour. Win and loss
  are proven by captures and by a new end-to-end regression
  (case v3); the draw label is proven by script, atlas and ink
  colour but no drawn game was captured. Cards and numbers are
  untouched.
- MIDI timbre: there is no single exact 1995 timbre to
  reproduce — proven in the original binary, whose only MIDI
  imports are `mciSendCommandA` and `midiOutGetDevCapsA`. The
  game handed the MIDI file to the Windows MCI sequencer, so
  the sound belonged to the player's mapper/driver/hardware
  (OPL2/OPL3 FM on most 1995 cards, GM/GS/XG wavetable with a
  daughterboard/module, Microsoft GS Wavetable from Windows 98
  — a licensed asset that is not included). The closest
  legitimate option without protected assets is a class
  approximation, now available as `--timbre fm-opl`
  (also `TRUELOVE_TIMBRE`): 2-operator FM in OPL3 style with
  original parameters, no third-party patch bank, no samples.
  It is not the Windows 95 FM driver bank nor register-level
  YMF262 emulation. `--timbre auto|soundfont|modelo|fm-opl`
  works in the app, the inspector and `truelove_ui`; the
  default (`auto`: system GM soundfont or the built-in model
  synth) is unchanged. New `tools/test_timbre_fm.py` (5/5) is
  part of the quality gate.

## 0.1.36

- The 229 Portuguese lines that had to be shortened to fit the
  original script bodies (same-size translation, so saves stay
  compatible across languages) are now shown in full. A
  display-only layer in the renderer substitutes the complete
  text, keyed by member+pc and verified byte for byte against
  the shortened text in the bundled translation; the script,
  saves, name/number placeholders, speaker and choice
  coordinates are untouched, and English, German and other
  translations never trigger it. The full texts are the
  pre-shortening translation reviewed line by line against the
  English and the glossary (17 curated fixes), generated into
  `src/ptbr_full_text.hpp` by `tools/gen_ptbr_full_text.py`.
  Proven by new selftest cases (quotes/speaker, interpolated
  name and VAR, choice coordinates, long-line reflow/paging)
  and a real-route regression (`tools/test_ptbr_full_text.py`):
  Portuguese fires, English/German/SekaiVN do not, saves are
  byte-identical across languages and cross-load at the same
  point.
- MIDI timbre limit recorded: the exact 1995 MCI synth is not
  reproducible in this port. The options remain a system GM
  soundfont via libfluidsynth or the built-in model synth
  (`--soundfont PATH|none`); no fidelity to the original timbre
  is promised.

## 0.1.35

- The schedule calendar is now translated in Portuguese. A full
  inventory of all 299 MRS sprites (labelled contact sheets)
  plus headless scene captures found no flat, legible, stable
  sign inside the MG* scene backgrounds: the bedroom wall
  calendar is a bare grid, the school gate plaque has no text,
  notice boards are blank and in perspective, and the hotel
  front (MG100) lettering is diagonal script and Japanese
  signs. CG lettering is likewise diagonal, cut by the
  character, or a perspective licence plate; title/logo art is
  a brand mark. The blackjack lettering (BJ_BG/TRUMP2, SHOP
  member) is flat but its scene was not reached with proof in
  this round and the atlas copy destinations are unproven, so
  it stays unpainted and is recorded as the next candidate.
- The one flat, stable, in-scene-proven sign still in English
  was the schedule calendar (CARENDA sprite): a 192x288 panel
  copied to (200,8) for July/August/September, proven by
  clicking through all three months. In Portuguese it now
  reads AGO./SET. in the header (JUL. is already Portuguese;
  current month white, neighbours on the salmon buttons),
  DOM./SEG./TER./QUA./QUI./SEX./SÁB. for the weekdays with
  Sunday in red as in the original, and the school events of
  all three months translated. Same presented-frame overlay
  as the other panel labels: Portuguese only, English and
  German byte-identical, detection by measured pixel probes
  with negative checks on agenda/room/title/menu/music/CG
  screens. Before/after captures for the three months measure
  0 px changed outside the panel and day/event numbers
  untouched; a new regression (case v2 in
  `tools/test_app_playable.py`) runs the real
  title-to-calendar flow in Portuguese and English.
- Full gate green in both soundfont scenarios (automatic
  detection and `--soundfont /nonexistent` fallback),
  app_playable 38/38, 236-member sweep byte-identical.

## 0.1.34

- Scene-transition effects (script opcode 0x36 steppers) are now
  animated phase by phase instead of applying the final frame
  instantly: one phase is copied per display tick (the original
  OnIdle gate of >17 ms, with the script's s3*17 ms delay between
  phases; the game's own transitions use 5 phases), so wipes and
  interlace reveals show their intermediate pixels. The VM stays
  frozen during the effect as in the original, and input queued
  during a transition only acts at the next wait. The final frame
  is byte-identical to before (verified on a real playthrough
  flow: identical log, 72/72 captures and final frame hash), and
  scripted/headless runs stay deterministic by finishing the
  effect at the next step. Phase captures of the two transitions
  the game actually uses (edges-to-centre and centre-to-edges)
  measure the copied fraction growing 0.35 -> 0.48 -> 0.61 ->
  0.74 -> 0.87 -> 1.0 of the final frame; a new regression
  (`tools/test_fx_anim.py`) covers phase fractions, delay pacing,
  scripted flushing and the real flow.

## 0.1.33

- The window shake (script opcode 0x3b) now moves the real SDL
  window. Parameters come from the script itself, as in the
  original executable (handler 0x40bca0 reads count/dx/dy; the
  display tick 0x40f719 oscillates the window between base-d
  and base+d, one step per >17 ms tick, for 2*count+2 ticks).
  The port clamps the shake inside the display's usable area,
  restores the exact previous position at the end (the original
  re-centered the window instead), never steals focus, follows
  a user drag mid-shake, and is a safe no-op in fullscreen,
  minimized/hidden, and headless/dummy-driver runs. Measured
  with a real SDL window on a virtual display (Xvfb): exact
  -d/+d steps and exact restore, corner clamp, and fullscreen
  and dummy no-ops, now part of the test gate
  (`tools/test_window_shake.py`).

## 0.1.32

- Background music now starts almost immediately instead of
  after the whole track renders: both backends (system GM
  soundfont via libfluidsynth and the built-in model synth)
  stream the track in chunks from a producer thread into a
  growing buffer consumed directly by the SDL2_mixer music
  hook. Measured on the longest track (9,068,521 frames):
  first chunk in 3.5–4.4 ms (soundfont) / 1.9 ms (model),
  down from 4.1 s / 5.1 s; the streamed audio is bit-identical
  to the previous whole-track render, looping wraps in the
  same output buffer with no new seam, and track switches,
  stop and quit cancel cleanly. Replay cache (4 tracks) kept.
- Fixed soundfont voices in release from a cancelled track
  leaking into the start of the next one: the synth is now
  flushed to exact silence before each render.

## 0.1.31

- Global indexed palette implemented: sprite palette banks per
  layer, saved bank, palette entry writes, apply/restore/copy,
  asynchronous palette fades with interpolation, fade to a solid
  colour, and the 0x32 black-then-fade-in transition. The
  presented frame now resolves palette indices 1..247 through
  the active palette, as the original AnimatePalette did.
- End-of-day room tone fixed: the bedroom (MG012 indices
  12..14) turns blue at "switch the light off", fades to black
  over 1.6 s while going to sleep, and returns to the warm
  morning palette at dawn. Regression measures the room colour
  at night, asleep and at dawn.

## 0.1.30

- Portuguese graphics overlay: status labels pushed inside the
  panel box with the same left gap as the English original
  (ink from x536, English from x537). The panel separator is
  redrawn at x584, using the empty black space before the
  number, so APARENCIA ends at x577 without touching the
  separator or the number. Date overlay unchanged.

- The port's own Brazilian Portuguese translation now ships with
  the distribution: included in
  the tarball, the clean AppImage
  (usr/share/truelove/lang/pt-br-propria/Datebr) and the
  repository (lang/pt-br-propria/Datebr), and found by the
  language selector relative to the executable, so Portuguese
  works without an external file. The old SekaiVN translation
  and all game assets remain excluded. The translation is a
  derivative work of the original text and is not under the
  MIT license — see NOTICE.
## 0.1.29

- Portuguese graphics overlay: status labels now fit entirely
  inside the black panel box (10 px font, no spill over the
  frame, separator or number).
- Date overlay completed from the MOJI atlas with source X+Y
  tracking: JUL/AGO/SET, DOM..SAB/FER and all day periods
  (MANHA CEDO/MANHA/DIA/TARDE/NOITE/MEIA-NOITE). August,
  Thursday-Saturday and midnight were previously wrong or
  untranslated.

## 0.1.28

- Fix Portuguese graphics overlay quality: label rectangles now
  cover the full original label extent (title rows step 16, not
  18), the original ink is erased by inpainting that preserves
  the panel pattern, and Portuguese text is drawn 1:1 with a
  dedicated small alpha font instead of OR-downscaling the
  dialogue glyphs, which deformed letters, accents and cedillas
  and left English residue between rows. Month mapping in the
  date box corrected (JUL/AGO/SET). Regression asserts zero
  residue pixels between title rows and left of the status bar.

## 0.1.27

- Portuguese graphics overlay: sprite-drawn panel labels (status,
  date/period, agenda, menu, title, name, system, load/save,
  sound, display, quit, CG/music rooms) are redrawn in Portuguese
  by the port when the language is pt-br. No game sprite or file
  is modified; English and German frames are unchanged.
  Background signs in scene art stay as drawn.

## 0.1.26

- Portuguese (BR) now prefers a user-supplied translation in
  `lang/pt-br-propria/` when present, falling back to
  `lang/pt-br/`, then `TRUELOVE_TRANSLATION_DIR`, then a loose
  Datebr next to the game. `--translation-dir lang/pt-br`
  explicitly selects the previous translation folder. No
  translation file is bundled; the original DATE is never
  touched. Help and README document the priority order.
- Regression: synthetic selector fixtures cover the new priority
  and the explicit fallback; the PT-BR day-1 test now points
  explicitly at the previous translation folder it asserts on.

## 0.1.25

- Fix day-action freeze (SD studying scene): a synchronous input
  poll with zero items is an animation loop; a click now confirms
  it even when a display op runs between the synthetic hover
  fallthrough and the return to the same poll. Regression covers
  the full first day in PT-BR (morning/afternoon classes to end
  of day) plus a synthetic poll fixture.
- PT-BR display normalization, only when Portuguese is selected:
  apostrophe-as-acute-accent in audited closed forms
  (e' -> é, so' -> só, pe'para -> pé para) and audited glued
  words (querosó -> quero só, oque -> o que). English/German
  apostrophes and names/quotes (Sonoko', Final VII') untouched.
  Script and translation files are never modified.

## 0.1.24

- Text fixes (scene 701 report): space advance 8px -> 4px,
  display-time normalization of spacing around punctuation
  (e.g. "Mentiroso!Você" -> "Mentiroso! Você", "Bem,Bem" ->
  "Bem, Bem"), padding spaces in choices collapsed so brackets
  close right after the text, choice lines compacted to the
  script's 16px pitch, dialogue clipped to the text box.
- Speech bodies no longer lose their first line to the initial
  newline op: two lines per page, no tiny remainder pages.
- Protagonist lines in warm yellow, NPC/narration white, from
  the speaker id in the script window stream (id 0 =
  protagonist; continuations inherit). No script or translation
  file is modified; normalization is display-only. Missing-space
  translation typos without punctuation (e.g. "vocêconhece")
  remain as written.

## 0.1.23

- AppImage de arquivo único (packaging/appimage/): AppRun acha a
  pasta do jogo ao lado do AppImage ou via --game-dir, ícone
  original, sem asset/tradução/soundfont embutidos.

- Crédito discreto no rodapé do seletor de idiomas: "Linux port
  by Percio Castelo" e a URL do repositório, sem tela de
  introdução separada. Regressão de pixels na faixa do crédito.
- Repositório preparado para publicação: README técnico,
  .gitignore cobrindo arquivos do jogo, tradução do usuário,
  estado e capturas. Nenhum asset ou tradução incluídos.

## 0.1.22

- Opcode 0x95 (MULTI_TARGET_WRITE): seletores 0/1 escrevem nos
  bancos reais SYSVAR1/SYSVAR2 (antes bancos mortos sem getter).
  Escolhas cujo item depende de bit ligado por 0x95 — ex. cena
  701, bits SYSVAR2 200..203 — eram
  inclicáveis; agora selecionam como no original. Limite de
  2048 bits para seletores 0/1. Achado no teste do jogo inteiro
  em background (rota PT-BR completa até o ENDING, save/load nos
  6 slots, CG/MUSIC ROOM completas).

## 0.1.21

- Seletor de idiomas na abertura (English/Português (BR)/
  Deutsch conforme disponibilidade, mouse ou setas+Enter,
  última escolha lembrada); `--language`/`--no-selector` pulam,
  `--selector` força.
## 0.1.20

- Idioma PT-BR: `--language en|de|pt-br` e
  `--translation-dir DIR` referenciam o DATE traduzido do
  usuário (Datebr/datebr/Date/DATE, nos dois estados do
  instalador da tradução) sem renomear nem sobrescrever o
  original; nenhum arquivo traduzido vem no pacote. Erro
  legível exit 2 se a tradução faltar ou for idêntica ao DATE
  original. Fonte embutida ganha glifos Latin-1 160..255 na
  mesma rasterização da fonte D, com acento de maiúscula acima
  da caixa-alta sem deslocar a baseline.
- Caixa de diálogo: fundo do clear WINCTX 0x03 volta a preto
  (preencher com a cor configurada, 15 no diálogo, deixava a
  primeira página branca sobre branco desde a 0.1.17).
  Regressões novas r/r2/r3 e medida de pixels no caso j.

## 0.1.19

- CG ROOM: olho da Mikae sem contorno corrigido. O blit da
  fatia FX pulava o índice 0 (contorno preto), deixando a
  pálpebra da piscada sobre o olho ao reabrir (132 px em
  AG020A); agora escreve a fatia verbatim, como o blit
  original. Caixa inferior vazia durante o AUTO provada
  original: o script só emite rótulos de local nas cenas
  compostas, nenhum texto phone no slideshow. Regressão q
  apertada com medida de pixels pretos do contorno.

## 0.1.18

- CG ROOM: rosto "dançando" corrigido. A LUT FX é índice de
  célula de 8 px (loader FUN_00402960:
  off=(v/(W/2))*W+(v%(W/2))*8) e o delay é o byte seguinte
  da entrada; o port usava v como pixel e delay, deslocando
  a fatia do rosto 10/20 px em loop. Agora AG020A pisca
  (frames em x=0/80/160) com pausas de 60/120 ticks e base
  estável. Regressão nova no app jogável (caso q) e selftest.

## 0.1.17

- CG ROOM AUTO/MANUAL corrigida: a mini-ISA WINCTX 0x03 limpa
  a caixa de texto antes de desenhar (sem linhas sobrepostas),
  o render pass FX 0x39 desliga os registros de efeito (sem
  retrato duplicado/deslocado sobre a lista após o slideshow),
  a VM congela enquanto o opcode assíncrono de display está
  pendente (AUTO mostra cada CG por ~3 s, como o original) e
  a cauda da página de modo não vaza para o slideshow MANUAL.
  Regressões novas no app jogável (casos n/o/p/p2) e selftest.

## 0.1.16

- MUSIC ROOM corrigida: superfícies indexadas 0..4 reais e
  opcode 0x36 respeitando b3=origem/b4=destino. O atlas de
  botões CDPLAY2 não vaza mais como retângulo branco sobre o
  CD player; play, troca de faixa e eject conferidos, CG ROOM
  também (cadeia de superfícies 0->1->2->3->4->0).

## 0.1.15

- Agenda sem opções ao voltar do menu/BELONGINGS corrigida:
  o bit SYSVAR1 251 ("opções já desenhadas") é limpo ao sair
  da agenda para o painel, e o script redesenha
  COLLEGE/ART LEARNING/PLEASURE no retorno por
  TODAY'S ACTION. Regressão no app jogável (caso k).
- Cursor: provado que o original usa a seta do sistema
  (LoadCursor IDC_ARROW; os opcodes de cursor customizado
  0xa8/0xa9 nunca aparecem nos scripts DATE/DATG). Nenhuma
  mudança visual; o cursor do sistema do port é fiel.

## 0.1.14

- Tela de nome: tinta de cada letra centrada na célula fixa
  de 8 px do script; some o vão antes do O em PERCIO com a
  fonte maior (vão máximo 6 -> 3 px).
- Agenda: opções vazadas sobre o quarto provadas fiéis ao
  original (sem painel; marcadores pretos são do script);
  regressão registrada, sem mudança visual.

## 0.1.14

- Correção de bug reportado jogando: o nome do jogador não
  aparecia no diálogo (abertura parava em "my name is"). O
  render parava no terminador do segmento de texto e apagava
  a interpolação do nome e o resto da frase; agora o fim de
  segmento volta à mini-ISA e valores interpolados passam
  pelo laço de texto do pseudo. Página de diálogo que estoura
  com a fonte maior fica pendente e o clique de avanço mostra
  a continuação antes de avançar o jogo.

## 0.1.12

- Fonte do diálogo: Open Sans Condensed SemiBold 19 px
  (variante D) em teste. Letra maior e mais
  legível; o diálogo reflui (abertura 25 palavras/página
  contra 29), textos fixos (opções, agenda, nome) cabem
  medidos. Reversão para a SemiBold 16 documentada no
  relatório §37. Licença OFL 1.1 em
  THIRD_PARTY/OpenSans-LICENSE.txt.

## 0.1.11

- Fonte do diálogo: Open Sans Condensed SemiBold 16 px como
  padrão, escolhida entre quatro amostras renderizadas
  na mesma tela (A Regular 17, B SemiBold 16, C Fira Sans
  Condensed 16, D SemiBold 19). Legibilidade sem mudar a
  paginação: abertura segue 29 palavras/página, linhas dentro
  da caixa, tinta do 'i'/'l' dobrada. Licença OFL 1.1 em
  THIRD_PARTY/OpenSans-LICENSE.txt (cobre o peso SemiBold).

## 0.1.10

- Correção de bug reportado jogando: texto de história/diálogo
  ilegível, letras apertadas e fundidas (tela "Choose the main
  character's type."). A escala horizontal 13/20 sobre a
  Liberation Sans espremia os glifos; a fonte embutida agora é
  Open Sans Condensed 17 px, de métricas naturais próximas das
  medidas do original no Wine (CreateFontA face=NULL, mapper
  estreito, "TODAY'S ACTION" 96 px, caixa-alta 12 px), desenhada
  1:1 sem escala. Regressão de medidas no render.

## 0.1.9

- Correções de bugs reportados jogando na tela DECIDE YOUR NAME:
  apagar com GO BACK pintava fundo verde sobre o campo (rect
  cor=5 resolvia numa rampa sem paleta global; agora resolve na
  paleta do último sprite MRS, onde o índice 5 é o fundo do
  painel); clique após perda de foco despausa em vez de deixar
  o input morto; 'i' minúsculo (e 'l'/apóstrofo) desenhava zero
  pixels pela amostragem do glifo e agora aparece. Regressões
  no app jogável, no render e na UI.

## 0.1.8

- Correção de bug reportado jogando: na tela DECIDE YOUR NAME,
  clicar nas letras não mostrava o nome. O redesenho guarda a
  letra como word 0x2050 em VAR[247] e o render exigia a word
  imprimível; o original usa o byte baixo (FUN_00407bc0 case
  0x0c). E no poll estado 5 o hover sintético + clique
  selecionava a letra duas vezes; estado 5 agora recebe o
  clique direto (uma seleção), poll síncrono mantém
  hover+confirmação (agenda). Regressão no app jogável: nome
  PERCIO por cliques, FINISH avança, GO BACK volta.


## 0.1.7

- Correção de bug reportado jogando: movimentos reais do mouse
  entravam na fila de input como hover e, acumulados, navegavam
  sozinhos pelos menus após um clique — no título, passar sobre
  QUIT e depois sobre a confirmação fechava o jogo sem clique
  novo. Movimento agora só atualiza a posição; clique/Enter
  injeta hover sintético na posição atual e a confirmação só é
  entregue se a VM voltar ao mesmo poll (agenda), nunca agindo
  na tela seguinte. Teste de regressão no app jogável.

## 0.1.6

- Licença do código do port: **MIT**,
  Copyright (c) 2026 Percio Castelo.
  Escopo explícito em `LICENSE`/`NOTICE`/README: a MIT cobre só o
  código do port neste pacote; nenhum direito sobre o jogo
  original ou seus arquivos é concedido, nenhum arquivo do jogo
  acompanha o pacote, e dependências de terceiros mantêm suas
  licenças (SDL2/SDL2_mixer zlib, Liberation OFL 1.1,
  libfluidsynth opcional LGPL-2.1-or-later, soundfont do sistema
  não incluída). Sem mudança de comportamento do jogo.

## 0.1.5

- BGM sem congelar: o render da faixa inteira para o loop vai
  para thread de fundo nos dois backends (soundfont GM e
  sintetizador modelo); troca de faixa, stop e quit cancelam por
  geração sem travar o host, efeitos seguem sobre a música e o
  PCM final é idêntico ao render síncrono anterior (prova
  headless `tools/test_bgm_async.py` + inspetor `--bgm-async`).
  O primeiro som de uma faixa nova ainda espera o render
  (segundos em faixas longas); repetições vêm do cache da sessão.
- Steppers de efeito 0x36 com geometria lida do binário e fixture
  por subop; 7 opcodes restantes (0x1a/0x85/0x86/0xa7/0xa8/0xa9/
  0xaa) com handler fiel e fixture (selftest 95 checks).
- Frame completo via boot/agenda: moldura/HUD do sprite MAIN e
  retângulo 0x3a por superfície — parque 98,97% e quarto 99,54%
  idênticos ao original na comparação pixel a pixel; tick de
  animação FX/0x3b modelado no host com relógio virtual.

## 0.1.4

- Timbre MIDI via soundfont GM do sistema: com a libfluidsynth
  (opcional no build) e uma FluidR3_GM.sf2 detectada, a música é
  renderizada pela soundfont (offline, sem dispositivo); sem ela,
  o sintetizador modelo anterior continua sendo o fallback exato.
  Detecção automática (Arch/Debian/alternativas/usuário),
  `--soundfont CAMINHO|none` no app/inspetor/ui e
  `TRUELOVE_SOUNDFONT`. A soundfont NÃO acompanha o pacote:
  Arch/CachyOS `pacman -S soundfont-fluid`, Debian/Ubuntu
  `apt install fluid-soundfont-gm`. Log `backend=soundfont|modelo`,
  inspetor `--midi-render` para prova offline, portão de testes
  com `--soundfont` para os dois cenários.

## 0.1.3

- TurnEnd sistemático corrigido: auditoria dos 99 opcodes contra os pseudos (76 incondicionais, 16 condicionais, 7 nunca põem op=-1); `VmStep.turnEnd` e kind TurnEnd nos handlers incondicionais; ramos 0x76 FLAG[4], 0x90 modo0/sub8 e 0xad síncrono fechados. Desfecho e traces idênticos, contagem de turnos fiel.


## 0.1.2

Resto dos parciais: efeitos, pixel a pixel e fixtures.

- Geometria dos steppers de efeito 0x16/0x17 provada do binário
  (fases, direção bordas/centro, bug de altura ímpar); dissolve
  0x1d e fades com duração; efeito assíncrono não encerra turno.
- Tela de título 100,00% idêntica ao original na comparação pixel
  a pixel; skin de janela 9-slice provada e corrigida.
- Fixture dedicada para todos os opcodes da matriz (selftest
  70 checks); VAR_BLOCK_COPY corrigido (operandos e fim de turno).

## 0.1.1

Parciais atacados com evidência nova do binário e comparação visual.

- 9 opcodes restantes implementados (âncora salva/restaurar página,
  escrita no datafile, NOPs reservados, abrir container WAV,
  superfícies extras do display).
- Conclusão do estado 5 fiel: clique/Enter sem item é fallthrough,
  não confirma; produtor da pilha parental provado.
- Contornos pretos do personagem corrigidos (cena 99,96% idêntica ao
  original na comparação pixel a pixel); largura de fonte ajustada à
  métrica medida do original.

## 0.1.0

Primeiro pacote de código-fonte do port.

- VM de scripts própria com fim de turno fiel ao engine original,
  SAVE/LOAD compatíveis, escrita só no estado do jogador.
- UI com mouse/teclado reais, renderização 2D 640x400 com sprites e
  texto, áudio MIDI/WAV com loop de BGM.
- Aplicação jogável de ponta a ponta: boot, título, novo jogo,
  continuar, agenda, diálogo, escolhas, salvar e recarregar;
  scripts DATE e DATG selecionáveis.
- Qualidade: suíte de testes com fixtures sintéticas, fuzzing de
  robustez, opções de tela cheia/escala inteira/volume/mudo.
- Distribuição sem nenhum arquivo ou dado do jogo original;
  licença do código ainda pendente.
