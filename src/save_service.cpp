#include "save_service.hpp"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;

namespace {
// u16 LE, as in the SAVE on disk.
void putLe16(std::vector<uint8_t>& b, size_t p, uint16_t v) {
    b[p] = uint8_t(v & 0xff);
    b[p + 1] = uint8_t((v >> 8) & 0xff);
}
// Name on disk: ROR-2 per byte, 8 B with NUL padding
// (inverse of decodeName in save_reader.cpp; mirrors encode_name in
// scripts/save_edit.py).
void putName(std::vector<uint8_t>& b, size_t p, const std::string& name) {
    for (size_t i = 0; i < 8; ++i) {
        const uint8_t c = i < name.size() ? uint8_t(name[i]) : 0;
        b[p + i] = uint8_t((c >> 2) | (c << 6));
    }
}
std::vector<uint8_t> readWholeFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("could not open: " + path);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}
} // namespace

std::vector<uint8_t> serializeSaveGameSlot(const SaveGameSlot& slot) {
    std::vector<uint8_t> b(kSaveSlotSize, 0);
    for (size_t i = 0; i < 256; ++i) {
        b[i] = slot.sysvar1[i];
        b[256 + i] = slot.sysvar2[i];
        b[512 + i] = slot.stats[i];
        putLe16(b, 768 + 2 * i, slot.vars[i]);
    }
    for (size_t i = 0; i < 16; ++i) b[1280 + i] = slot.flags[i];
    putLe16(b, 1296, slot.pcA);
    putLe16(b, 1298, 0);
    putName(b, 1300, slot.nameA);
    putLe16(b, 1308, slot.selector);
    putLe16(b, 1310, slot.pcB);
    putLe16(b, 1312, 0);
    putName(b, 1314, slot.nameB);
    putLe16(b, 1322, slot.pcC);
    return b;
}

std::vector<uint8_t> readSaveFile(const std::string& path) {
    auto bytes = readWholeFile(path);
    if (bytes.size() < kSaveSlotCount * kSaveSlotSize)
        throw std::runtime_error("truncated SAVE file (expected 9 slots of 1324 bytes)");
    return bytes;
}

std::vector<uint8_t> freshSaveFile() {
    return std::vector<uint8_t>(kSaveSlotCount * kSaveSlotSize, 0);
}

void replaceSaveSlot(std::vector<uint8_t>& bytes, size_t slot, const SaveGameSlot& snap) {
    if (slot >= kSaveSlotCount) throw std::runtime_error("SAVE slot outside the range 0..8");
    if (bytes.size() < kSaveSlotCount * kSaveSlotSize)
        throw std::runtime_error("truncated SAVE file (expected 9 slots of 1324 bytes)");
    const auto serialized = serializeSaveGameSlot(snap);
    std::memcpy(bytes.data() + slot * kSaveSlotSize, serialized.data(), kSaveSlotSize);
}

void writeFileAtomic(const std::string& path, const std::vector<uint8_t>& bytes) {
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) throw std::runtime_error("could not write: " + tmp);
        f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        f.flush();
        if (!f) throw std::runtime_error("failed to write: " + tmp);
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        // The PS4 filesystem (and shadPS4) refuses to rename over an
        // existing file on some paths: remove the destination and
        // try again before giving up. On Linux the first
        // rename already succeeds and this path never runs.
        std::error_code ec2;
        fs::remove(path, ec2);
        ec.clear();
        fs::rename(tmp, path, ec);
    }
    if (ec) {
        std::error_code ec2;
        fs::remove(tmp, ec2);
        throw std::runtime_error("could not replace atomically: " + path);
    }
}

void backupFile(const std::string& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) return;
    // copy_file with overwrite_existing fails on the PS4 filesystem
    // when the .bak already exists (proven on shadPS4:
    // first autosave ok, second SAVE_GAME failed). Removing the
    // .bak first keeps the same result on Linux.
    std::error_code ec2;
    fs::remove(path + ".bak", ec2);
    // Manual copy: fs::copy_file queries symlinks (readlink), which the
    // PS3 lv2 does not have; the result is the same on Linux/PS4.
    std::ifstream in(path, std::ios::binary);
    std::ofstream out(path + ".bak", std::ios::binary | std::ios::trunc);
    if (!in || !out)
        throw std::runtime_error("could not create backup: " + path + ".bak");
    out << in.rdbuf();
    out.flush();
    if (!out)
        throw std::runtime_error("could not create backup: " + path + ".bak");
}

SaveService::SaveService(std::string savePath, std::string endPath)
    : savePath_(std::move(savePath)), endPath_(std::move(endPath)) {}

std::optional<SaveGameSlot> SaveService::loadSlot(uint8_t slot) const {
    if (slot >= kSaveSlotCount) return std::nullopt;
    try {
        return parseSaveGameSlot(readSaveFile(savePath_), slot);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

bool SaveService::storeSlot(uint8_t slot, const SaveGameSlot& snap) {
    if (slot >= kSaveSlotCount || savePath_.empty()) return false;
    try {
        std::vector<uint8_t> bytes;
        std::error_code ec;
        if (fs::exists(savePath_, ec)) {
            bytes = readSaveFile(savePath_);
            backupFile(savePath_);
        } else {
            bytes = freshSaveFile();
        }
        replaceSaveSlot(bytes, slot, snap);
        writeFileAtomic(savePath_, bytes);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool SaveService::loadEnd(std::array<uint8_t, 256>& buf) const {
    if (endPath_.empty()) return false;
    try {
        const auto bytes = readWholeFile(endPath_);
        const size_t n = std::min(bytes.size(), buf.size());
        // Empty END: memcpy with a null data() is UB (found by the Phase K
        // UBSan fuzzing); a 0-byte refresh preserves the buffer.
        if (n > 0) std::memcpy(buf.data(), bytes.data(), n);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool SaveService::storeEnd(const std::array<uint8_t, 256>& buf) {
    if (endPath_.empty()) return false;
    try {
        std::error_code ec;
        // The original's OPEN_EXISTING: a missing END is not created.
        if (!fs::exists(endPath_, ec)) return false;
        auto bytes = readWholeFile(endPath_);
        backupFile(endPath_);
        if (bytes.size() < buf.size()) bytes.resize(buf.size(), 0);
        std::memcpy(bytes.data(), buf.data(), buf.size());
        writeFileAtomic(endPath_, bytes);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
