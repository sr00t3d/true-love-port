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
    // Logical buffer: decoded copy of the bytecode region, with the same
    // layout as raw. Decoding is 1:1 per byte and applied in place to the
    // record payloads (and the 0x1A terminators); header, magics and
    // XOR keys are copied verbatim. The VM executes from here, so
    // members with encoded records run without touching the original format.
    // For members with plain records only, logical == raw byte for byte.
    std::vector<uint8_t> logical;
    // Anchors translated to offsets in the logical buffer, relative to
    // logicalBase (same convention as the anchors relative to bytecodeBase).
    std::vector<uint16_t> logicalAnchors;
    uint16_t logicalBase{};
    std::vector<std::string> labels;
    bool isNameTable{};
    bool isEmpty{};
};

DatScript readDatScript(const std::string& path);
DatScript readDatScript(const std::string& path, const std::string& memberName);
// DATE/DATG/MRS/MIDI/EFF container: u16LE tocBytes + 16 B entries
// [name 12 B NUL-padded][u32LE absolute start]. Member k occupies
// [start_k, start_{k+1}); the last entry is an unnamed sentinel with
// start == file size. (Correction: the old reading
// treated the u32 as the end of the named member, shifting every name by
// one member — NAME_L is the nametable, MAYUMI/MENU/YUMI match the text and
// SLIDE_2.MRS is 640x400 under the start_abs reading; see relatorio §18.)
std::vector<DatArchiveMember> listDatArchiveMembers(const std::string& path);
// Raw bytes of a container member, with no script parsing.
std::vector<uint8_t> readArchiveMemberBytes(const std::string& path,
                                            const std::string& memberName);
// Whole archive in memory + parsed TOC, for callers loading many
// members (ResourceService): avoids re-reading the file for each member.
struct ArchiveData {
    std::vector<uint8_t> bytes;
    std::vector<DatArchiveMember> members;
};
ArchiveData loadArchive(const std::string& path);
