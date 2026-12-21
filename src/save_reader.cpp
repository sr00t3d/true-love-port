#include "save_reader.hpp"
#include <stdexcept>

namespace {
uint16_t readLe16(const std::vector<uint8_t>& b, size_t p) {
    return uint16_t(b[p] | (uint16_t(b[p+1]) << 8));
}

std::string decodeName(const std::vector<uint8_t>& b, size_t p) {
    std::string name;
    for(size_t i=0;i<8;++i) {
        const uint8_t decoded=uint8_t((b[p+i]<<2)|(b[p+i]>>6)); // ROL-2
        if(decoded==0) break;
        name.push_back(static_cast<char>(decoded));
    }
    return name;
}
}

SaveGameSlot parseSaveGameSlot(const std::vector<uint8_t>& bytes, size_t slot) {
    if(slot>=kSaveSlotCount) throw std::runtime_error("slot SAVE fora do intervalo 0..8");
    if(bytes.size()<kSaveSlotCount*kSaveSlotSize) throw std::runtime_error("arquivo SAVE truncado (esperados 9 slots de 1324 bytes)");
    const size_t p=slot*kSaveSlotSize;
    SaveGameSlot out;
    for(size_t i=0;i<256;++i) {
        out.sysvar1[i]=bytes[p+i];
        out.sysvar2[i]=bytes[p+256+i];
        out.stats[i]=bytes[p+512+i];
        out.vars[i]=readLe16(bytes,p+768+2*i);
    }
    for(size_t i=0;i<16;++i) out.flags[i]=bytes[p+1280+i];
    out.pcA=readLe16(bytes,p+1296);
    out.nameA=decodeName(bytes,p+1300);
    out.selector=readLe16(bytes,p+1308);
    out.pcB=readLe16(bytes,p+1310);
    out.nameB=decodeName(bytes,p+1314);
    out.pcC=readLe16(bytes,p+1322);
    if(out.selector>1) throw std::runtime_error("selector de contexto SAVE inválido");
    return out;
}
