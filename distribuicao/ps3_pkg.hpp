// Escritor de pkg PS3 (debug + finalizado) do conversor TrueLove.
// Implementacao propria a partir do formato documentado do pacote
// NPDRM (cabecalho, metadados, tabela de itens) e da prova contra o
// pacote gerado pela ferramenta do PSL1GHT no lab: mesma estrutura,
// mesmos campos, mesma criptografia (XOR-SHA1 no debug, AES-128-CTR
// com a chave NPDRM conhecida no finalizado).
#pragma once
#include "tl_common.hpp"
#include <algorithm>

static void be32(uint8_t* p, uint32_t v) {
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}
static void be64(uint8_t* p, uint64_t v) { be32(p, (uint32_t)(v >> 32)); be32(p + 4, (uint32_t)v); }
static size_t alinhar16(size_t v) { return (v + 15) & ~(size_t)15; }

static std::vector<uint8_t> sha1(const uint8_t* dados, size_t tam) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    std::vector<uint8_t> digest(20, 0);
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, nullptr, 0)))
        return digest;
    BCRYPT_HASH_HANDLE h = nullptr;
    DWORD objTam = 0, got = 0;
    BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objTam, sizeof(objTam), &got, 0);
    std::vector<uint8_t> obj(objTam);
    if (BCRYPT_SUCCESS(BCryptCreateHash(alg, &h, obj.data(), objTam, nullptr, 0, 0))) {
        BCryptHashData(h, (PUCHAR)dados, (ULONG)tam, 0);
        BCryptFinishHash(h, digest.data(), 20, 0);
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return digest;
}

// AES-128-CTR com a chave NPDRM conhecida do formato pkg.
static void aesCtrNpdrm(const uint8_t riv[16], uint8_t* dados, size_t tam) {
    static const uint8_t kChave[16] = {0x2e,0x7b,0x71,0xd7,0xc9,0xc9,0xa1,0x4e,
                                       0xa3,0x22,0x1f,0x18,0x88,0x28,0xb8,0xf8};
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0)))
        return;
    BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB,
                      sizeof(BCRYPT_CHAIN_MODE_ECB), 0);
    BCRYPT_KEY_HANDLE chave = nullptr;
    DWORD objTam = 0, got = 0;
    BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objTam, sizeof(objTam), &got, 0);
    std::vector<uint8_t> obj(objTam);
    if (!BCRYPT_SUCCESS(BCryptGenerateSymmetricKey(alg, &chave, obj.data(), objTam,
                                                   (PUCHAR)kChave, 16, 0))) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return;
    }
    uint8_t contador[16];
    memcpy(contador, riv, 16);
    for (size_t pos = 0; pos < tam; pos += 16) {
        uint8_t fluxo[16];
        ULONG feito = 0;
        BCryptEncrypt(chave, contador, 16, nullptr, nullptr, 0, fluxo, 16, &feito, 0);
        size_t n = tam - pos < 16 ? tam - pos : 16;
        for (size_t i = 0; i < n; i++) dados[pos + i] ^= fluxo[i];
        for (int i = 15; i >= 0; i--) if (++contador[i]) break;
    }
    BCryptDestroyKey(chave);
    BCryptCloseAlgorithmProvider(alg, 0);
}

struct ItemPkg {
    std::string caminho;              // ex.: USRDIR/gamefiles/DATE
    std::vector<uint8_t> dados;       // vazio para pasta
    bool pasta = false;
};

// Gera o pkg (debug ou finalizado) com os itens dados. O content ID
// e o mesmo do port PS3. Devolve false com erro em portugues.
static bool gerarPkgPs3(std::vector<ItemPkg> itens, bool finalizado,
                        const fs::path& saida, std::string& erro) {
    std::sort(itens.begin(), itens.end(),
              [](const ItemPkg& a, const ItemPkg& b) { return a.caminho < b.caminho; });
    // Area de dados em claro: tabela, nomes alinhados, conteudos alinhados.
    size_t tabelaTam = itens.size() * 32;
    size_t nomesTam = 0;
    for (auto& it : itens) nomesTam += alinhar16(it.caminho.size());
    size_t dadosOff = tabelaTam + nomesTam;
    std::vector<size_t> nomeOff(itens.size()), dadoOff(itens.size());
    size_t pos = tabelaTam;
    for (size_t i = 0; i < itens.size(); i++) {
        nomeOff[i] = pos;
        pos += alinhar16(itens[i].caminho.size());
    }
    pos = dadosOff;
    for (size_t i = 0; i < itens.size(); i++) {
        dadoOff[i] = pos;
        if (!itens[i].pasta) pos += alinhar16(itens[i].dados.size());
    }
    size_t dadosTam = pos;
    std::vector<uint8_t> claro(dadosTam, 0);
    for (size_t i = 0; i < itens.size(); i++) {
        uint8_t* e = claro.data() + i * 32;
        be32(e, (uint32_t)nomeOff[i]);
        be32(e + 4, (uint32_t)itens[i].caminho.size());
        be64(e + 8, dadoOff[i]);
        be64(e + 16, itens[i].pasta ? 0 : itens[i].dados.size());
        uint32_t flags = itens[i].pasta ? 0x80000004u
                         : itens[i].caminho == "USRDIR/EBOOT.BIN" ? 0x80000001u
                                                                  : 0x80000003u;
        be32(e + 24, flags);
        memcpy(claro.data() + nomeOff[i], itens[i].caminho.data(), itens[i].caminho.size());
        if (!itens[i].pasta && !itens[i].dados.empty())
            memcpy(claro.data() + dadoOff[i], itens[i].dados.data(), itens[i].dados.size());
    }

    // QA digest: dele deriva a chave XOR do pacote debug, entao ele
    // precisa ser consistente com a area de dados gerada aqui.
    std::vector<uint8_t> qaHash = sha1(claro.data(), claro.size());
    uint8_t qa[16];
    memcpy(qa, qaHash.data() + 4, 16);
    uint8_t riv[16];
    BCryptGenRandom(nullptr, riv, sizeof(riv), BCRYPT_USE_SYSTEM_PREFERRED_RNG);

    const size_t kCabTam = 0xc0, kMetaTam = 0x80, kDadosOff = 0x140;
    std::vector<uint8_t> pkg(kDadosOff + dadosTam, 0);
    uint8_t* h = pkg.data();
    memcpy(h, "\x7f" "PKG", 4);
    // revisao 0x0000 (debug) ou 0x8000 (finalizado), tipo 1 (PS3)
    if (finalizado) h[4] = 0x80;
    h[7] = 1;
    be32(h + 0x08, (uint32_t)kCabTam);          // offset dos metadados
    be32(h + 0x0c, 5);                          // quantidade de metadados
    be32(h + 0x10, (uint32_t)kMetaTam);         // tamanho dos metadados
    be32(h + 0x14, (uint32_t)itens.size());     // itens
    be64(h + 0x18, pkg.size());                 // tamanho total
    be64(h + 0x20, kDadosOff);                  // offset dos dados
    be64(h + 0x28, dadosTam);                   // tamanho dos dados
    const char* contentId = "UP0001-TRUL00001_00-0000000000000000";
    memcpy(h + 0x30, contentId, strlen(contentId));
    memcpy(h + 0x60, qa, 16);
    memcpy(h + 0x70, riv, 16);

    // Metadados (mesmos valores do pacote provado do port).
    uint8_t* m = pkg.data() + kCabTam;
    auto meta32 = [&](size_t off, uint32_t id, uint32_t valor) {
        be32(m + off, id); be32(m + off + 4, 4); be32(m + off + 8, valor);
    };
    meta32(0x00, 1, 3);
    meta32(0x0c, 2, 5);
    meta32(0x18, 3, 4);
    be32(m + 0x24, 0x0e); be32(m + 0x28, 8); be64(m + 0x2c, dadosTam);
    meta32(0x34, 5, 0x10610000u);

    // Blocos de digest: primeiros 16 bytes = sha1(dados)[4:20],
    // como no pacote gerado pela ferramenta do lab.
    auto blocoDigest = [&](uint8_t* destino, const uint8_t* dados, size_t tam) {
        std::vector<uint8_t> s = sha1(dados, tam);
        memcpy(destino, s.data() + 4, 16);
    };
    // Cabecalho assinado sobre os primeiros 0x80 bytes com revisao
    // debug (o finalize da ferramenta so vira o byte de revisao).
    uint8_t revisao = h[4];
    h[4] = 0;
    blocoDigest(h + 0x80, h, 0x80);
    h[4] = revisao;
    blocoDigest(m + 0x40, m, 0x40);

    // Criptografia da area de dados.
    uint8_t* area = pkg.data() + kDadosOff;
    memcpy(area, claro.data(), dadosTam);
    if (finalizado) {
        aesCtrNpdrm(riv, area, dadosTam);
    } else {
        uint8_t chave[64] = {0};
        memcpy(chave, qa, 8);
        memcpy(chave + 8, qa, 8);
        memcpy(chave + 16, qa + 8, 8);
        memcpy(chave + 24, qa + 8, 8);
        for (size_t i = 0; i < dadosTam; i += 16) {
            if (i > 0) be64(chave + 0x38, i / 16);
            std::vector<uint8_t> fluxo = sha1(chave, sizeof(chave));
            size_t n = dadosTam - i < 16 ? dadosTam - i : 16;
            for (size_t j = 0; j < n; j++) area[i + j] ^= fluxo[j];
        }
    }
    if (!gravarArquivo(saida, pkg.data(), pkg.size())) {
        erro = "Nao consegui gravar o pkg em: " + utf8(saida.wstring());
        return false;
    }
    return true;
}
