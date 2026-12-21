# Manutenção, compatibilidade e suporte

## Matriz de compatibilidade

| Ambiente | Estado |
|---|---|
| Arch Linux / CachyOS, SDL2 2.32 (sdl2-compat), SDL2_mixer 2.8.2 | Testado: build limpo, suíte completa, jogo percorrido |
| Outras distribuições Linux com SDL2/SDL2_mixer | Esperado funcionar; não testado |
| Sem SDL2 | Compila só inspetor e selftest headless |
| Sem SDL2_mixer | Jogo roda silencioso (fallback explícito) |
| Com libfluidsynth + FluidR3 GM do sistema | Timbre MIDI via soundfont (detecção automática ou `--soundfont`); testado no notebook |
| Sem libfluidsynth/soundfont | Timbre MIDI modelo (fallback explícito, `backend=modelo` no log) |
| BGM (0.1.32) | Streaming em pedacos de thread produtora nos dois backends: primeiro som em poucos ms (antes 4,1-5,1 s na faixa mais longa), loop por wrap sem emenda, troca/stop/quit cancelam por geracao; regressao tools/test_bgm_stream.py 15/15 |
| Windows/macOS | Não testado; sem suporte prometido |
| Scripts DATE (inglês) e DATG (alemão) | Ambos selecionáveis e testados até o título/cenas |

Os arquivos do jogo vêm sempre da cópia legítima do usuário
(`--game-dir`); o pacote não os contém nem os baixa.

## Política de suporte

Projeto de preservação, sem garantia e sem canal oficial de
suporte. Relatos úteis trazem: versão (`truelove --version`),
distribuição e versões de SDL2/SDL2_mixer, comando exato, e o
trecho de log em volta da falha — **sem** anexar arquivos do jogo,
capturas ou saves.

## Atualização da ISA (quando surgir evidência nova)

1. Registrar a evidência (pseudo/desmontagem do executável ou trace
   do original) antes de mudar semântica; sem evidência, o
   comportamento fica marcado como modelo.
2. Implementar o handler em `src/script_vm.cpp` e nomear o opcode
   em `src/opcode_names.hpp`.
3. Adicionar fixture sintética e caso de teste em `tools/` cobrindo
   o handler; casos com cenas reais pulam sem os arquivos do jogo.
4. Rodar o portão completo: `python3 tools/run_all_tests.py --fuzz`.
   A varredura de regressão sobre os scripts reais deve continuar
   byte-idêntica à referência; se mudar, a mudança precisa de
   justificativa registrada e nova referência.
5. Atualizar limitações conhecidas no README e o CHANGELOG.

## Atualização e desinstalação

Atualizar é substituir o binário (ou recompilar); o estado do
jogador em `~/.local/share/truelove` nunca é tocado pela
instalação, atualização ou remoção do binário. Para apagar também
o progresso, remova esse diretório manualmente.

## Fixtures

As fixtures em `tests/` são sintéticas. Os geradores em
`tools/make_*_fixtures.py` as regeneram; a fixture de SAVE é
distribuída pronta porque o gerador original também extraía membros
reais para um teste opcional que não faz parte deste pacote.
