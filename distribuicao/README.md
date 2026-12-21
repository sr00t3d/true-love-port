# TrueLove: arquivos de distribuição

Os três arquivos ficam na **raiz do repositório**. São para quem
tem a **cópia original** do True Love jogar com a engine nova (versão 0.1.37: Linux, Windows, PS3 e PS4, mesmo
núcleo). Nenhum deles contém arquivo do jogo
(`DATE`, `DATG`, `MRS`, `MIDI`, `EFF`, `SAVE`, `END`), por direitos
autorais: os três pedem a pasta da sua cópia, conferem os arquivos
por tamanho e SHA-256 e param com erro claro se algo faltar ou não
bater. Nada é baixado e nada é enviado para a internet. Os seus
originais nunca são modificados, e o seu save nunca é apagado ao
instalar ou atualizar.

## O que você precisa ter

- A pasta da sua cópia legítima do jogo, com `DATE`, `DATG`, `MRS`,
  `MIDI` e `EFF`. Sem ela os três param com erro, eles não baixam
  o jogo de lugar nenhum.
- Para o `.pkg`: um PS3 com HEN/CFW ou o RPCS3, ou um PS4 com
  jailbreak + GoldHEN ou o shadPS4. Não atualize o firmware do
  console sem conferir antes se o desbloqueio continua possível.

Qual arquivo usar: Linux → o instalador `.sh`; Windows → o
atualizador de engine; quer jogar no PS3/PS4 → o conversor de pkg
(roda no Windows).

## 1. Linux: `TrueLove-Linux-instalar.sh`

Monta a pasta jogável do port Linux com os seus arquivos.

```sh
chmod +x TrueLove-Linux-instalar.sh
./TrueLove-Linux-instalar.sh
```

Ele pergunta a pasta do jogo e onde montar (padrão `~/TrueLove`),
extrai a engine (AppImage embutido), copia os seus arquivos,
cria `jogar-truelove.sh` e o atalho **TrueLove** no menu de
aplicativos. Sem senha e sem sudo. O save nasce em
`~/.local/share/truelove` e nunca é tocado pelo instalador.
Também aceita argumentos:
`./TrueLove-Linux-instalar.sh [pasta-do-jogo] [pasta-destino]`
(e `--force` para atualizar por cima de uma pasta existente).

## 2. Windows: `TrueLove-Converter-Pkg-PS3-PS4.exe`

Gera o pacote `.pkg` do TrueLove para **PS3** ou **PS4** com os
arquivos do seu jogo dentro do pacote, no seu computador.

Duplo clique, escolha `1` (PS3) ou `2` (PS4), aponte a pasta do
jogo e a pasta onde guardar o `.pkg`.

- PS3: gera `truelove-ps3.pkg` (RPCS3/debug) e
  `truelove-ps3.gnpdrm.pkg` (HEN/CFW).
- PS4: gera `IV0000-TRUL00001_00-TRUELOVEPS400000.pkg` com as
  ferramentas do OpenOrbis embutidas, incluindo o runtime .NET
  que elas precisam, não precisa instalar nada.

Instale o `.pkg` no console destravado (GoldHEN no PS4, HEN/CFW
no PS3) ou no emulador. O save nasce no console.

## 3. Windows: `TrueLove-Atualizar-Engine-Windows.exe`

Atualiza a engine do jogo para a versão nova no Windows: monta a
pasta `TrueLove-Nova` com `TrueLove.exe`, as DLLs, a tradução
PT-BR própria e os arquivos do seu jogo em `gamefiles\`, pronta
para duplo clique. Se a pasta já existir, ele pergunta antes de
atualizar por cima; o seu save em `%APPDATA%\TrueLove` nunca é
apagado.

## Idiomas

Na abertura você escolhe English, Português (BR) ou Deutsch.
O português usa a tradução própria do autor do port, incluída
nos três arquivos; o alemão usa o `DATG` da sua cópia.

## Build

`build-distribuicao.sh` gera os três arquivos a partir do código
desta pasta, do AppImage limpo, do stage Windows limpo, dos
templates PS3/PS4 sem jogo e das ferramentas do OpenOrbis
(variáveis no cabeçalho do script). O montador de payload
(`montar_payload.py`) recusa qualquer arquivo original do jogo.

## Onde fica o save

O save nunca acompanha o jogo e nasce na sua máquina/console:
Linux `~/.local/share/truelove`, Windows `%APPDATA%\TrueLove`,
PS3 `USRDIR/save/`, PS4 `/data/truelove/save/` (ou equivalente no
USB). Instalar ou atualizar por cima não apaga o save.

## Se der erro de arquivo

Se um dos três disser que um arquivo falta ou não bate, confira se
você apontou a pasta certa da sua cópia e se os cinco arquivos
(`DATE`, `DATG`, `MRS`, `MIDI`, `EFF`) estão nela com esses nomes.
Arquivo de outra versão do jogo pode não bater no SHA-256, nesse
caso ele para de propósito, em vez de montar um jogo quebrado.

## Verificação

- Instalador Linux testado com cópias descartáveis: monta a pasta,
  atalho no menu e o jogo abriu no seletor de idioma.
- Atualizador de engine e conversor testados numa VM Windows 11
  limpa: pasta montada e jogo aberto (seletor, título, nome,
  abertura, agenda em inglês e português, save/load pelo SYSTEM).
- Pkg PS3 gerado pelo conversor instalado e iniciado no RPCS3
  (HOME isolado): a VM do jogo iniciou e leu os gamefiles do usuário.
  Na primeira abertura o RPCS3 compila os módulos e demora; a prova
  usou decodificador interpretado só na bancada.
- Pkg PS4 gerado pelo conversor extraído com PkgTool e iniciado no
  shadPS4 (HOME isolado, piloto automático de bancada): seletor,
  título e menu principal renderizados.
- Hardware real PS3/PS4 e SmartScreen em download seguem sem prova:
  emulador e VM são bancada, não o console nem um Windows real.
