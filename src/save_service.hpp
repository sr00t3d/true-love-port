#pragma once
#include "save_reader.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Phase E SAVE service (FUN_0040a6b0 / FUN_0040a980).
//
// The VM never opens files: it receives the hooks (loader/writer) and the
// runtime/CLI binds a SaveService to a file path. The service
// preserves every byte outside the written slot and never touches the user's
// original SAVE without a prior backup.
//
// Slot layout (1324 B), pinned down in docs/save_end_layout.md:
//   [0..255] SYSVAR1, [256..511] SYSVAR2, [512..767] STAT,
//   [768..1279] VAR u16 LE, [1280..1295] FLAG,
//   [1296..1297] pcA u16 LE, [1298..1299] pad 0,
//   [1300..1307] name-A ROR-2 (8 B), [1308..1309] selector u16 LE,
//   [1310..1311] pcB u16 LE, [1312..1313] pad 0,
//   [1314..1321] name-B ROR-2 (8 B), [1322..1323] pcC u16 LE.

// Serialize a SAVE slot (1324 B). Exact inverse of parseSaveGameSlot;
// validated against scripts/save_edit.py --verify (reencode byte-identical).
std::vector<uint8_t> serializeSaveGameSlot(const SaveGameSlot& slot);

// Read the whole SAVE file; requires at least 9 slots (11916 B).
// Bytes beyond the 9 slots are preserved on write.
std::vector<uint8_t> readSaveFile(const std::string& path);
// New SAVE file: 9 zeroed slots (11916 B).
std::vector<uint8_t> freshSaveFile();
// Replace one slot in the file buffer (the other bytes stay intact).
void replaceSaveSlot(std::vector<uint8_t>& bytes, size_t slot,
                     const SaveGameSlot& snap);

// Atomic write: writes path+".tmp" in the same directory and renames it over
// the original. On failure, the original file stays intact.
// backupFile copies the existing file to path+".bak" (a single backup,
// overwritten on each write).
void writeFileAtomic(const std::string& path, const std::vector<uint8_t>& bytes);
void backupFile(const std::string& path);

class SaveService {
public:
    // empty endPath = no END persistence (savebuf lives only in memory).
    // empty savePath = no SAVE service (END only, which in the original is a
    // separate file, read/written by FUN_00409e00/FUN_00409f70).
    SaveService(std::string savePath, std::string endPath = "");
    // Read a slot; nullopt when there is no file, the slot is invalid, or parsing failed.
    std::optional<SaveGameSlot> loadSlot(uint8_t slot) const;
    // Write the slot: creates the zeroed file if it does not exist; backup of the
    // existing one + atomic replacement. It does NOT write the END: the
    // 0x23 handler (FUN_0040a6b0) never calls FUN_00409f70 on any path
    // (C==0 only shows the " Finished saving." window; C!=0 ends the
    // turn) — a scan of E8 callers in the binary confirms that the
    // only caller of FUN_00409f70 is 0x40c75e, inside the
    // 0x53 handler (FUN_0040c6d0). The port's old rule (C==0 + dirty savebuf)
    // was wrong and was removed.
    bool storeSlot(uint8_t slot, const SaveGameSlot& snap);
    // savebuf refresh (FUN_00409e00): reads up to 256 bytes from the END into the
    // buffer (a shorter file preserves the buffer tail, like the
    // original's ReadFile, whose bytes-read return value is ignored).
    // false = file missing/does not open (the original shows a MessageBox and
    // returns 0; the caller decides what to do: the ctor ignores it,
    // 0x53 aborts, 0x54 mode 0 ignores it and compares the in-memory buffer).
    // Callers in the binary (E8): VM ctor (0x409166, in FUN_00408ed0),
    // 0x53 (0x40c711) and 0x54 (0x40c7bf). LOAD_GAME (FUN_0040a980) does NOT
    // refresh the savebuf.
    bool loadEnd(std::array<uint8_t, 256>& buf) const;
    // END write (FUN_00409f70): writes the 256 savebuf bytes.
    // The original opens with OPEN_EXISTING: if the END does not exist, opening
    // fails and nothing is created (false, silent). Bytes beyond the 256 are
    // preserved. Backup + atomic replacement, as with the SAVE.
    bool storeEnd(const std::array<uint8_t, 256>& buf);
    const std::string& savePath() const { return savePath_; }
    const std::string& endPath() const { return endPath_; }
private:
    std::string savePath_, endPath_;
};
