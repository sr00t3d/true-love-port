#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "dat_reader.hpp"

// Serviço de recursos da Fase F: catálogo e carregadores isolados de
// MRS/sprites, MIDI, WAV/EFF e páginas (NAME_L), sem renderização nem
// áudio. A VM nunca abre arquivos: ela emite pedidos tipados
// (PageLoadRequest etc.) e o runtime/CLI resolve pelo ResourceService.
//
// Container (DATE/DATG/MRS/MIDI/EFF): u16LE tocBytes + entradas de 16 B
// [nome 12 B][u32LE start absoluto]; membro k = [start_k, start_{k+1}),
// com sentinela final sem nome em EOF (ver dat_reader.hpp, relatorio §18).
//
// Ownership: cada recurso carregado é um shared_ptr<const T> imutável;
// o cache guarda uma cópia e quem pede recebe outra referência ao mesmo
// objeto. invalidate() derruba a entrada do cache sem afetar quem já
// segura o recurso. Erros são tipados (nunca exceção atravessando a API,
// nunca crash em recurso truncado/corrompido).

enum class ResourceKind { Mrs, Midi, Wav, Page };
enum class ResourceErrorKind { NotFound, Corrupt, Truncated, Unsupported, Io };

struct ResourceError {
    ResourceErrorKind kind = ResourceErrorKind::Io;
    std::string message;
};

template <typename T>
struct ResourceResult {
    std::optional<T> value;
    std::optional<ResourceError> error;
    bool ok() const { return value.has_value(); }
};

// Registro FX do footer MRS (docs/mrs_footer.md §4a): 128 B por registro,
// count no último byte do membro. Descritor de 20 B com campos u16BE em
// +0x0c..+0x12 (X, Y, W em unidades de 8 px, H em px) e LUT de 16
// entradas a partir de +0x14: u16BE v = índice de célula de 8 px
// da fatia (loader FUN_00402960: off=(v/(W/2))*W+(v%(W/2))*8) e
// u8 seguinte = delay em ticks do passo (tick 0x402850).
struct MrsFxRecord {
    uint8_t enabled = 0;   // desc[0]
    uint8_t stepLimit = 0; // desc[1]: limite de passos da LUT (0x0c dominante)
    uint8_t stepIndex = 0; // desc[2]: índice LUT runtime (tick 0x402850)
    uint8_t stepDelay = 0; // desc[3]: countdown runtime do tick FX
    uint8_t desc4 = 0;     // desc[4]: runtime, sem uso observado
    uint8_t intersect = 0; // desc[5]: gate do tick/render (IntersectRect)
    uint16_t x = 0, y = 0, wUnits = 0, h = 0;
    std::array<uint16_t, 16> lut{};     // célula de 8 px da fatia
    std::array<uint8_t, 16> lutByte{};  // delay do passo em ticks
};

struct MrsImage {
    std::string name;              // ex.: "AG020M.MRS"
    uint16_t width = 0, height = 0;
    uint16_t originX = 0, originY = 0; // f1/f2 do header (0 em disco)
    // Paleta resolvida no mapeamento fechado B+gbr (relatorio §8):
    // pixel 0 = cor especial/transparente, pixel v>=1 = triples[v-1],
    // RGB de exibição = (t[1], t[2], t[0]). Alfa 0 só no índice 0.
    std::array<std::array<uint8_t, 4>, 256> palette{};
    std::array<uint8_t, 3> special{};
    std::vector<uint8_t> pixels;       // índices crus, width*height
    size_t transparentPixels = 0;      // pixels com índice 0
    size_t colorsUsed = 0;             // índices distintos presentes
    size_t consumedBytes = 0;          // header+paleta+tokens
    size_t memberBytes = 0;
    std::vector<MrsFxRecord> fx;       // footer, vazio quando count=0
};

struct MidiInfo {
    std::string name;
    uint16_t format = 0, tracks = 0, division = 0;
    // Quirk do corpus: header diz 18 tracks, há 19 chunks MTrk em todos
    // os 16 MIDI. Os dois números ficam expostos; não é corrupção.
    uint16_t chunkTracks = 0;
    size_t memberBytes = 0;
    std::vector<uint8_t> bytes; // SMF cru, para o backend de áudio (Fase I)
};

struct WavInfo {
    std::string name;
    uint16_t audioFormat = 0, channels = 0, bitsPerSample = 0;
    uint32_t sampleRate = 0, byteRate = 0;
    size_t dataBytes = 0;
    double durationSeconds = 0;
    std::vector<uint8_t> bytes; // RIFF cru, para o backend de áudio (Fase I)
};

// Página de texto/nomes pedida por LOAD_PAGE_EN/DE (0x18/0x19). O caso
// confirmado é NAME_L: nametable ROR-2 (magic 0x9597), rótulos separados
// por NUL com 0x80 = espaço. Páginas sem esse magic voltam com os bytes
// crus e labels vazio (sem inventar semântica).
struct PageInfo {
    std::string name;
    bool isNameTable = false;
    std::vector<std::string> labels;
    std::vector<uint8_t> bytes;
};

struct ResourceCatalogEntry {
    ResourceKind kind;
    std::string name;
    std::string archive; // caminho do archive de origem
    size_t offset = 0, size = 0;
};

// Decodificadores puros (bytes -> recurso), testáveis sem arquivo.
ResourceResult<MrsImage> decodeMrs(const std::string& name,
                                   const std::vector<uint8_t>& bytes);
ResourceResult<MidiInfo> decodeMidi(const std::string& name,
                                    const std::vector<uint8_t>& bytes);
ResourceResult<WavInfo> decodeWav(const std::string& name,
                                  const std::vector<uint8_t>& bytes);
ResourceResult<PageInfo> decodePage(const std::string& name,
                                    const std::vector<uint8_t>& bytes);

class ResourceService {
public:
    // Caminhos dos archives por tipo; vazio = tipo não configurado
    // (pedidos voltam NotFound com mensagem explícita).
    struct Archives {
        std::string mrs, midi, eff, page; // page = DATE ou DATG
    };
    explicit ResourceService(Archives archives);

    // Catálogo: todos os membros de todos os archives configurados,
    // na ordem da TOC. Archive ilegível/corrompido gera erro tipado.
    ResourceResult<std::vector<ResourceCatalogEntry>> catalog() const;

    // Nome com ou sem extensão ("AG020M" ou "AG020M.MRS"), caixa
    // insensível como no scanner do original.
    ResourceResult<std::shared_ptr<const MrsImage>> loadMrs(const std::string& name);
    ResourceResult<std::shared_ptr<const MidiInfo>> loadMidi(const std::string& name);
    ResourceResult<std::shared_ptr<const WavInfo>> loadWav(const std::string& name);
    ResourceResult<std::shared_ptr<const PageInfo>> loadPage(const std::string& name);

    void invalidate(ResourceKind kind, const std::string& name);
    void invalidateAll();
    size_t cacheSize() const { return cache_.size(); }
    size_t cacheHits() const { return hits_; }
    size_t cacheMisses() const { return misses_; }

private:
    Archives archives_;
    std::unordered_map<std::string, std::shared_ptr<const void>> cache_;
    // Archive+TOC em memória por caminho: carregar 299 MRS não relê o
    // arquivo 299 vezes. invalidateAll() derruba também este cache.
    mutable std::unordered_map<std::string,
                               std::shared_ptr<const ArchiveData>> archiveCache_;
    size_t hits_ = 0, misses_ = 0;

    std::string archiveFor(ResourceKind kind) const;
    std::shared_ptr<const ArchiveData> archiveData(const std::string& path) const;
    ResourceResult<std::vector<uint8_t>> readMember(ResourceKind kind,
                                                   const std::string& name,
                                                   std::string& resolvedName);
    template <typename T, typename Decode>
    ResourceResult<std::shared_ptr<const T>> loadCached(
            ResourceKind kind, const std::string& name, Decode decode);
};
