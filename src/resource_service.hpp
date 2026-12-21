#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "dat_reader.hpp"

// Phase F resource service: catalog and isolated loaders for
// MRS/sprites, MIDI, WAV/EFF and pages (NAME_L), with no rendering or
// audio. The VM never opens files: it emits typed requests
// (PageLoadRequest etc.) and the runtime/CLI resolves them via ResourceService.
//
// Container (DATE/DATG/MRS/MIDI/EFF): u16LE tocBytes + 16 B entries
// [name 12 B][u32LE absolute start]; member k = [start_k, start_{k+1}),
// with a final unnamed sentinel at EOF (see dat_reader.hpp, report §18).
//
// Ownership: each loaded resource is an immutable shared_ptr<const T>;
// the cache keeps one copy and the requester gets another reference to the same
// object. invalidate() drops the cache entry without affecting anyone already
// holding the resource. Errors are typed (never an exception crossing the API,
// never a crash on a truncated/corrupted resource).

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

// MRS footer FX record (docs/mrs_footer.md §4a): 128 B per record,
// count in the member's last byte. 20 B descriptor with u16BE fields at
// +0x0c..+0x12 (X, Y, W in 8 px units, H in px) and a 16-entry LUT
// starting at +0x14: u16BE v = index of the 8 px cell
// in the slice (loader FUN_00402960: off=(v/(W/2))*W+(v%(W/2))*8) and
// the following u8 = step delay in ticks (tick 0x402850).
struct MrsFxRecord {
    uint8_t enabled = 0;   // desc[0]
    uint8_t stepLimit = 0; // desc[1]: LUT step limit (0x0c is dominant)
    uint8_t stepIndex = 0; // desc[2]: runtime LUT index (tick 0x402850)
    uint8_t stepDelay = 0; // desc[3]: runtime FX tick countdown
    uint8_t desc4 = 0;     // desc[4]: runtime, no observed use
    uint8_t intersect = 0; // desc[5]: tick/render gate (IntersectRect)
    uint16_t x = 0, y = 0, wUnits = 0, h = 0;
    std::array<uint16_t, 16> lut{};     // 8 px cell in the slice
    std::array<uint8_t, 16> lutByte{};  // step delay in ticks
};

struct MrsImage {
    std::string name;              // e.g.: "AG020M.MRS"
    uint16_t width = 0, height = 0;
    uint16_t originX = 0, originY = 0; // header f1/f2 (0 on disk)
    // Palette resolved with the pinned-down B+gbr mapping (report §8):
    // pixel 0 = special/transparent color, pixel v>=1 = triples[v-1],
    // display RGB = (t[1], t[2], t[0]). Alpha 0 only at index 0.
    std::array<std::array<uint8_t, 4>, 256> palette{};
    std::array<uint8_t, 3> special{};
    std::vector<uint8_t> pixels;       // raw indices, width*height
    size_t transparentPixels = 0;      // pixels with index 0
    size_t colorsUsed = 0;             // distinct indices present
    size_t consumedBytes = 0;          // header+palette+tokens
    size_t memberBytes = 0;
    std::vector<MrsFxRecord> fx;       // footer, empty when count=0
};

struct MidiInfo {
    std::string name;
    uint16_t format = 0, tracks = 0, division = 0;
    // Corpus quirk: the header says 18 tracks, there are 19 MTrk chunks in all
    // 16 MIDI files. Both numbers are exposed; it is not corruption.
    uint16_t chunkTracks = 0;
    size_t memberBytes = 0;
    std::vector<uint8_t> bytes; // Raw SMF, for the audio backend (Phase I)
};

struct WavInfo {
    std::string name;
    uint16_t audioFormat = 0, channels = 0, bitsPerSample = 0;
    uint32_t sampleRate = 0, byteRate = 0;
    size_t dataBytes = 0;
    double durationSeconds = 0;
    std::vector<uint8_t> bytes; // Raw RIFF, for the audio backend (Phase I)
};

// Text/name page requested by LOAD_PAGE_EN/DE (0x18/0x19). The confirmed
// case is NAME_L: ROR-2 nametable (magic 0x9597), labels separated
// by NUL with 0x80 = space. Pages without that magic come back with the raw
// bytes and empty labels (without inventing semantics).
struct PageInfo {
    std::string name;
    bool isNameTable = false;
    std::vector<std::string> labels;
    std::vector<uint8_t> bytes;
};

struct ResourceCatalogEntry {
    ResourceKind kind;
    std::string name;
    std::string archive; // source archive path
    size_t offset = 0, size = 0;
};

// Pure decoders (bytes -> resource), testable without a file.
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
    // Archive paths by type; empty = type not configured
    // (requests come back NotFound with an explicit message).
    struct Archives {
        std::string mrs, midi, eff, page; // page = DATE or DATG
    };
    explicit ResourceService(Archives archives);

    // Catalog: every member of every configured archive,
    // in TOC order. An unreadable/corrupted archive yields a typed error.
    ResourceResult<std::vector<ResourceCatalogEntry>> catalog() const;

    // Name with or without extension ("AG020M" or "AG020M.MRS"), case-
    // insensitive as in the original's scanner.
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
    // Archive+TOC in memory per path: loading 299 MRS files does not re-read the
    // file 299 times. invalidateAll() drops this cache too.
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
