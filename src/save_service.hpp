#pragma once
#include "save_reader.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Serviço de SAVE da Fase E (FUN_0040a6b0 / FUN_0040a980).
//
// A VM nunca abre arquivos: ela recebe os hooks (loader/writer) e o
// runtime/CLI liga um SaveService a um caminho de arquivo. O serviço
// preserva todos os bytes fora do slot escrito e nunca toca no SAVE
// original do usuário sem backup prévio.
//
// Layout do slot (1324 B), cravado em docs/save_end_layout.md:
//   [0..255] SYSVAR1, [256..511] SYSVAR2, [512..767] STAT,
//   [768..1279] VAR u16 LE, [1280..1295] FLAG,
//   [1296..1297] pcA u16 LE, [1298..1299] pad 0,
//   [1300..1307] nome-A ROR-2 (8 B), [1308..1309] selector u16 LE,
//   [1310..1311] pcB u16 LE, [1312..1313] pad 0,
//   [1314..1321] nome-B ROR-2 (8 B), [1322..1323] pcC u16 LE.

// Serializa um slot SAVE (1324 B). Inverso exato de parseSaveGameSlot;
// validado contra scripts/save_edit.py --verify (reencode byte-identical).
std::vector<uint8_t> serializeSaveGameSlot(const SaveGameSlot& slot);

// Lê o arquivo SAVE inteiro; exige ao menos 9 slots (11916 B).
// Bytes além dos 9 slots são preservados na escrita.
std::vector<uint8_t> readSaveFile(const std::string& path);
// Arquivo SAVE novo: 9 slots zerados (11916 B).
std::vector<uint8_t> freshSaveFile();
// Substitui um slot no buffer do arquivo (os demais bytes intactos).
void replaceSaveSlot(std::vector<uint8_t>& bytes, size_t slot,
                     const SaveGameSlot& snap);

// Gravação atômica: escreve path+".tmp" no mesmo diretório e renomeia por
// cima do original. Em falha, o arquivo original fica intacto.
// backupFile copia o arquivo existente para path+".bak" (um único backup,
// sobrescrito a cada gravação).
void writeFileAtomic(const std::string& path, const std::vector<uint8_t>& bytes);
void backupFile(const std::string& path);

class SaveService {
public:
    // endPath vazio = sem persistência do END (savebuf só vive em memória).
    // savePath vazio = sem serviço de SAVE (só END, que no original é um
    // arquivo independente, lido/escrito por FUN_00409e00/FUN_00409f70).
    SaveService(std::string savePath, std::string endPath = "");
    // Lê um slot; nullopt quando não há arquivo, slot inválido ou parse falho.
    std::optional<SaveGameSlot> loadSlot(uint8_t slot) const;
    // Grava o slot: cria o arquivo zerado se não existir; backup do
    // existente + substituição atômica. NÃO escreve o END: o handler do
    // 0x23 (FUN_0040a6b0) não chama FUN_00409f70 em nenhum caminho
    // (C==0 só mostra a janela " Finished saving."; C!=0 encerra o
    // turno) — varredura de chamadores E8 no binário confirma que o
    // único chamador de FUN_00409f70 é 0x40c75e, dentro do handler do
    // 0x53 (FUN_0040c6d0). A regra antiga do port (C==0 + savebuf sujo)
    // estava errada e foi removida.
    bool storeSlot(uint8_t slot, const SaveGameSlot& snap);
    // Refresh do savebuf (FUN_00409e00): lê até 256 bytes do END para o
    // buffer (arquivo mais curto preserva a cauda do buffer, como o
    // ReadFile do original, cujo retorno de bytes lidos é ignorado).
    // false = arquivo ausente/não abre (o original mostra MessageBox e
    // retorna 0; quem decide o que fazer é o chamador: ctor ignora,
    // 0x53 aborta, 0x54 mode 0 ignora e compara o buffer em memória).
    // Chamadores no binário (E8): ctor da VM (0x409166, em FUN_00408ed0),
    // 0x53 (0x40c711) e 0x54 (0x40c7bf). LOAD_GAME (FUN_0040a980) NÃO
    // faz refresh do savebuf.
    bool loadEnd(std::array<uint8_t, 256>& buf) const;
    // Escrita do END (FUN_00409f70): grava os 256 bytes do savebuf.
    // O original abre com OPEN_EXISTING: se o END não existe, a abertura
    // falha e nada é criado (false, silencioso). Bytes além dos 256 são
    // preservados. Backup + substituição atômica, como no SAVE.
    bool storeEnd(const std::array<uint8_t, 256>& buf);
    const std::string& savePath() const { return savePath_; }
    const std::string& endPath() const { return endPath_; }
private:
    std::string savePath_, endPath_;
};
