#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct DatRecord { std::vector<uint8_t> bytes; std::string mode; size_t fileOffset; };
struct DatArchiveMember { std::string name; size_t begin; size_t end; };
struct DatScript {
    uint16_t bytecodeBase{};
    std::string version;
    std::vector<uint16_t> anchors;
    std::vector<DatRecord> records;
    std::vector<uint8_t> raw;
    // Buffer lógico: cópia decodificada da região de bytecode, com o mesmo
    // layout do raw. A decodificação é 1:1 por byte e aplicada in place nos
    // payloads dos registros (e nos terminadores 0x1A); cabeçalho, magics e
    // chaves XOR são copiados verbatim. A VM executa a partir daqui, então
    // membros com registros codificados rodam sem tocar no formato original.
    // Para membros só com registros plain, logical == raw byte a byte.
    std::vector<uint8_t> logical;
    // Âncoras traduzidas para offsets no buffer lógico, relativas a
    // logicalBase (mesma convenção das âncoras relativas a bytecodeBase).
    std::vector<uint16_t> logicalAnchors;
    uint16_t logicalBase{};
    std::vector<std::string> labels;
    bool isNameTable{};
    bool isEmpty{};
};

DatScript readDatScript(const std::string& path);
DatScript readDatScript(const std::string& path, const std::string& memberName);
// Container DATE/DATG/MRS/MIDI/EFF: u16LE tocBytes + entradas de 16 B
// [nome 12 B NUL-padded][u32LE start absoluto]. O membro k ocupa
// [start_k, start_{k+1}); a última entrada é uma sentinela sem nome com
// start == tamanho do arquivo. (Correção: a leitura antiga
// tratava o u32 como fim do membro nomeado, deslocando todos os nomes de
// um membro — NAME_L é a nametable, MAYUMI/MENU/YUMI batem com o texto e
// SLIDE_2.MRS é 640x400 na leitura start_abs; ver relatorio §18.)
std::vector<DatArchiveMember> listDatArchiveMembers(const std::string& path);
// Bytes crus de um membro do container, sem parse de script.
std::vector<uint8_t> readArchiveMemberBytes(const std::string& path,
                                            const std::string& memberName);
// Archive inteiro em memória + TOC parseada, para quem carrega muitos
// membros (ResourceService): evita reler o arquivo a cada membro.
struct ArchiveData {
    std::vector<uint8_t> bytes;
    std::vector<DatArchiveMember> members;
};
ArchiveData loadArchive(const std::string& path);
