#include "dat_reader.hpp"
#include <fstream>
#include <iterator>
#include <stdexcept>

static uint16_t be16(const std::vector<uint8_t>& d, size_t p) {
    if (p + 2 > d.size()) throw std::runtime_error(".DAT truncated while reading u16BE");
    return uint16_t((uint16_t(d[p]) << 8) | d[p + 1]);
}

// Inverse of the encoding of one record payload byte (see tl_dat.py):
// XOR with the key, ROR-2, NOT, or identity for plain. The transform is
// 1:1 per byte, so decoding in place preserves the file layout.
static uint8_t decodeByte(uint8_t b, const std::string& mode, uint8_t key) {
    if (mode == "xor") return uint8_t(b ^ key);
    if (mode == "ror2") return uint8_t((b >> 2) | (b << 6));
    if (mode == "not") return uint8_t(~b);
    return b;
}

// Translation of a raw offset (absolute in the file) to the logical buffer.
// Walks the record table: each record contributes magic (+ XOR
// key), payload and terminator, all at the same positions in both buffers —
// decoding only changes the value of the payload/terminator bytes. Offsets
// outside the records (header) pass through untouched.
static size_t rawToLogicalOffset(const DatScript& s, size_t rawOff) {
    for (const auto& rec : s.records) {
        const size_t headerLen = rec.mode == "xor" ? 3 : 2;
        const size_t recordEnd = rec.fileOffset + headerLen + rec.bytes.size() + 1;
        if (rawOff >= rec.fileOffset && rawOff < recordEnd) return rawOff;
    }
    return rawOff;
}

static void buildLogicalBuffer(DatScript& out) {
    out.logical = out.raw;
    out.logicalBase = out.bytecodeBase;
    for (const auto& rec : out.records) {
        const size_t headerLen = rec.mode == "xor" ? 3 : 2;
        const size_t payloadStart = rec.fileOffset + headerLen;
        const uint8_t key = rec.mode == "xor" ? out.raw[rec.fileOffset + 2] : 0;
        for (size_t i = 0; i < rec.bytes.size(); ++i)
            out.logical[payloadStart + i] = decodeByte(out.raw[payloadStart + i], rec.mode, key);
        // The terminator is also decoded in place: in the logical buffer it
        // is the literal 0x1A, as in plain members. The last record may
        // end at EOF with no terminator.
        const size_t term = payloadStart + rec.bytes.size();
        if (term < out.raw.size())
            out.logical[term] = decodeByte(out.raw[term], rec.mode, key);
    }
    out.logicalAnchors.reserve(out.anchors.size());
    for (uint16_t a : out.anchors) {
        const size_t abs = size_t(out.bytecodeBase) + a;
        out.logicalAnchors.push_back(uint16_t(rawToLogicalOffset(out, abs) - out.logicalBase));
    }
}

static DatScript parseDat(std::vector<uint8_t> d) {
    if (d.size() >= 2 && be16(d, 0) == 0x9597) {
        DatScript table; table.raw=d; table.isNameTable=true;
        std::string label;
        for (size_t i=2; i<d.size(); ++i) {
            if (d[i]==0) {
                if (!label.empty()) { table.labels.push_back(label); label.clear(); }
            } else {
                uint8_t c = d[i]==0x80 ? 0x20 : uint8_t((d[i]>>2)|(d[i]<<6));
                label.push_back(char(c));
            }
        }
        if (!label.empty()) table.labels.push_back(label);
        return table;
    }
    if (d.size() >= 2 && (be16(d, 0) == 0x89ce || be16(d, 0) == 0x97d1))
        throw std::runtime_error("member uses scramble magic in the header; it is not a script header");
    if (d.size() < 12) throw std::runtime_error(".DAT too small");
    DatScript out; out.raw = d; size_t p = 0;
    out.bytecodeBase = be16(d, p); p += 2;
    bool terminator = false;
    while (p + 2 <= d.size()) {
        uint16_t a = be16(d, p); p += 2;
        if (a == 0x000a) { terminator = true; break; }
        out.anchors.push_back(a);
    }
    if (!terminator || p + 8 > d.size()) throw std::runtime_error("invalid .DAT header");
    // The text version takes 8 bytes (e.g. 'ver 1.17').
    out.version.assign(d.begin() + p, d.begin() + p + 8); p += 8;
    while (p < d.size()) {
        const size_t recordAt = p;
        if (p + 2 > d.size()) throw std::runtime_error("truncated record header");
        const uint16_t magic = be16(d, p); p += 2;
        uint8_t key = 0;
        if (magic == 0x89ce) {
            if (p == d.size()) throw std::runtime_error("XOR record without a key");
            key = d[p++];
        }
        DatRecord rec; rec.fileOffset = recordAt;
        rec.mode = magic == 0x89ce ? "xor" : magic == 0x9597 ? "ror2" : magic == 0x97d1 ? "not" : "plain";
        bool ended = false;
        while (p < d.size()) {
            uint8_t b = decodeByte(d[p++], rec.mode, key);
            if (b == 0x1a) { ended = true; break; }
            rec.bytes.push_back(b);
        }
        // The final plain record may end at EOF; earlier records use 0x1a.
        if (!ended && p != d.size()) throw std::runtime_error(".DAT record without a 0x1a terminator");
        out.records.push_back(std::move(rec));
    }
    buildLogicalBuffer(out);
    return out;
}

DatScript readDatScript(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("could not open: " + path);
    return parseDat(std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {}));
}

static std::vector<uint8_t> readWholeFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("could not open: " + path);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

// Container TOC: u16LE tocBytes + entries [name12][u32LE start_abs].
// Member k = [start_k, start_{k+1}); the final unnamed sentinel has
// start == file size and is not a member. Synthetic archives without a
// sentinel are also accepted (last member runs to EOF).
static std::vector<DatArchiveMember> parseArchiveToc(
        const std::vector<uint8_t>& a) {
    if (a.size() < 2) throw std::runtime_error("truncated archive file");
    const uint16_t tocBytes = uint16_t(a[0] | (uint16_t(a[1]) << 8));
    const size_t count = tocBytes / 16, dataStart = 2 + tocBytes;
    if (tocBytes % 16 || dataStart > a.size())
        throw std::runtime_error("invalid archive TOC");
    struct Entry { std::string name; size_t start; };
    std::vector<Entry> entries;
    for (size_t i = 0; i < count; ++i) {
        const size_t entry = 2 + 16 * i;
        std::string name;
        for (size_t j = 0; j < 12 && a[entry + j]; ++j)
            name.push_back(char(a[entry + j]));
        const size_t start = uint32_t(a[entry + 12]) |
            (uint32_t(a[entry + 13]) << 8) |
            (uint32_t(a[entry + 14]) << 16) |
            (uint32_t(a[entry + 15]) << 24);
        if (start < dataStart || start > a.size())
            throw std::runtime_error("invalid member offset in the TOC");
        if (!entries.empty() && start < entries.back().start)
            throw std::runtime_error("archive TOC is not monotonic");
        entries.push_back({name, start});
    }
    std::vector<DatArchiveMember> members;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].name.empty()) {
            // Sentinel: only valid as the last entry, at EOF.
            if (i + 1 != entries.size() || entries[i].start != a.size())
                throw std::runtime_error("invalid TOC sentinel");
            break;
        }
        const size_t end = (i + 1 < entries.size()) ? entries[i + 1].start
                                                    : a.size();
        members.push_back({entries[i].name, entries[i].start, end});
    }
    return members;
}

DatScript readDatScript(const std::string& path, const std::string& memberName) {
    const std::vector<uint8_t> archive = readWholeFile(path);
    for (const auto& m : parseArchiveToc(archive)) {
        if (m.name == memberName) {
            if (m.end == m.begin) { DatScript empty; empty.isEmpty = true; return empty; }
            return parseDat(std::vector<uint8_t>(archive.begin() + m.begin,
                                                 archive.begin() + m.end));
        }
    }
    throw std::runtime_error("member not found in archive: " + memberName);
}

std::vector<DatArchiveMember> listDatArchiveMembers(const std::string& path) {
    return parseArchiveToc(readWholeFile(path));
}

std::vector<uint8_t> readArchiveMemberBytes(const std::string& path,
                                            const std::string& memberName) {
    const std::vector<uint8_t> archive = readWholeFile(path);
    for (const auto& m : parseArchiveToc(archive)) {
        if (m.name == memberName)
            return std::vector<uint8_t>(archive.begin() + m.begin,
                                        archive.begin() + m.end);
    }
    throw std::runtime_error("member not found in archive: " + memberName);
}

ArchiveData loadArchive(const std::string& path) {
    ArchiveData out;
    out.bytes = readWholeFile(path);
    out.members = parseArchiveToc(out.bytes);
    return out;
}
