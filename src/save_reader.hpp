#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct SaveGameSlot {
    std::array<uint8_t, 256> sysvar1{};
    std::array<uint8_t, 256> sysvar2{};
    std::array<uint8_t, 256> stats{};
    std::array<uint16_t, 256> vars{};
    std::array<uint8_t, 16> flags{};
    uint16_t pcA{};
    std::string nameA;
    uint16_t selector{};
    uint16_t pcB{};
    std::string nameB;
    uint16_t pcC{};
};

constexpr size_t kSaveSlotSize = 1324;
constexpr size_t kSaveSlotCount = 9;

SaveGameSlot parseSaveGameSlot(const std::vector<uint8_t>& bytes, size_t slot);
