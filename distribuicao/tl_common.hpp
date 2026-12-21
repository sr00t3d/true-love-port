// TrueLove distribuicao — codigo comum dos executaveis Windows.
// Sem arquivo do jogo embutido: os arquivos originais sao do usuario,
// conferidos por tamanho e SHA-256 antes de qualquer copia.
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <filesystem>
namespace fs = std::filesystem;

static const char* kVersao = "0.1.37";

struct ArquivoJogo { const char* nome; uint64_t tamanho; const char* sha256; };
static const ArquivoJogo kArquivosJogo[] = {
    {"DATE", 703776,  "a3527280c80273bebad60efd521ee5992809365f976d6cfc732ec79286ee64fa"},
    {"DATG", 743963,  "a0fd5588b73d74f6a7a737180d35b0bce43edf410ee74ca4af2be32848798c0f"},
    {"MRS",  5320677, "3484c6e3a6b117278e3d69890685a87af29e667f8034505a5adf01261d2f2aa6"},
    {"MIDI", 1475466, "88f2c0d990de44fe33e7a62eee4b63de732e386bfd24a30227308762e48a8928"},
    {"EFF",  681696,  "a4a9c14a511501a9fd120fc058806f80fe606688b7fd29af2a1ef7a756ea1400"},
};

static std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

static bool lerArquivo(const fs::path& p, std::vector<uint8_t>& out) {
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long tam = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (tam < 0) { fclose(f); return false; }
    out.resize((size_t)tam);
    bool ok = tam == 0 || fread(out.data(), 1, (size_t)tam, f) == (size_t)tam;
    fclose(f);
    return ok;
}
static bool gravarArquivo(const fs::path& p, const void* dados, size_t tam) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    FILE* f = _wfopen(p.c_str(), L"wb");
    if (!f) return false;
    bool ok = tam == 0 || fwrite(dados, 1, tam, f) == tam;
    fclose(f);
    return ok;
}

static std::string sha256Hex(const std::vector<uint8_t>& dados) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)))
        return {};
    BCRYPT_HASH_HANDLE h = nullptr;
    DWORD objTam = 0, got = 0;
    BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objTam, sizeof(objTam), &got, 0);
    std::vector<uint8_t> obj(objTam);
    std::string resultado;
    if (BCRYPT_SUCCESS(BCryptCreateHash(alg, &h, obj.data(), objTam, nullptr, 0, 0))) {
        BCryptHashData(h, (PUCHAR)dados.data(), (ULONG)dados.size(), 0);
        uint8_t digest[32];
        if (BCRYPT_SUCCESS(BCryptFinishHash(h, digest, sizeof(digest), 0))) {
            char buf[65];
            for (int i = 0; i < 32; i++) snprintf(buf + i * 2, 3, "%02x", digest[i]);
            resultado = buf;
        }
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return resultado;
}

// Confere os 5 arquivos originais na pasta. Devolve "" se ok, ou o
// erro em portugues claro. Nunca baixa nada, nunca altera os originais.
static std::string conferirJogo(const fs::path& pasta) {
    for (const auto& a : kArquivosJogo) {
        fs::path p = pasta / a.nome;
        std::vector<uint8_t> dados;
        if (!lerArquivo(p, dados))
            return std::string("Nao achei o arquivo ") + a.nome +
                   " na pasta escolhida.\nEscolha a pasta da sua copia original do True Love, "
                   "onde ficam DATE, DATG, MRS, MIDI e EFF.";
        if (dados.size() != a.tamanho)
            return std::string("O arquivo ") + a.nome + " tem tamanho diferente do esperado (" +
                   std::to_string(dados.size()) + " em vez de " + std::to_string(a.tamanho) +
                   ").\nConfira se e a sua copia original do jogo, sem modificacao.";
        if (sha256Hex(dados) != a.sha256)
            return std::string("O arquivo ") + a.nome +
                   " nao confere com o original esperado.\nConfira se e a sua copia original "
                   "do jogo, sem modificacao.";
        printf("  ok: %s\n", a.nome);
    }
    return {};
}

// Payload anexado ao fim do .exe pelo build (formato TLPL1):
// itens [u32 nome_len][nome][u64 tamanho][dados], rodape
// [u64 offset][magic "TLPL1END"]. So traz engine/ferramentas nossas,
// nunca arquivo do jogo.
struct ItemPayload { std::string nome; std::vector<uint8_t> dados; };
static bool lerPayload(std::vector<ItemPayload>& itens) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::vector<uint8_t> tudo;
    if (!lerArquivo(exe, tudo) || tudo.size() < 16) return false;
    if (memcmp(tudo.data() + tudo.size() - 8, "TLPL1END", 8) != 0) return false;
    uint64_t off;
    memcpy(&off, tudo.data() + tudo.size() - 16, 8);
    size_t pos = (size_t)off;
    size_t fim = tudo.size() - 16;
    while (pos < fim) {
        uint32_t nomeLen;
        if (pos + 4 > fim) return false;
        memcpy(&nomeLen, tudo.data() + pos, 4); pos += 4;
        if (pos + nomeLen + 8 > fim) return false;
        ItemPayload item;
        item.nome.assign((const char*)tudo.data() + pos, nomeLen); pos += nomeLen;
        uint64_t tam;
        memcpy(&tam, tudo.data() + pos, 8); pos += 8;
        if (pos + tam > fim) return false;
        item.dados.assign(tudo.begin() + pos, tudo.begin() + pos + (size_t)tam);
        pos += (size_t)tam;
        itens.push_back(std::move(item));
    }
    return !itens.empty();
}
// Extrai os itens cujo nome comeca com prefixo para destino, tirando
// o prefixo do caminho. Devolve quantos extraiu, ou -1 em erro.
static int extrairPayload(const std::vector<ItemPayload>& itens,
                          const std::string& prefixo, const fs::path& destino) {
    int n = 0;
    for (const auto& item : itens) {
        if (item.nome.rfind(prefixo, 0) != 0) continue;
        std::string rel = item.nome.substr(prefixo.size());
        if (rel.empty()) continue;
        fs::path alvo = destino / wide(rel);
        if (!gravarArquivo(alvo, item.dados.data(), item.dados.size())) return -1;
        n++;
    }
    return n;
}

static bool escolherPasta(const wchar_t* titulo, fs::path& saida) {
    BROWSEINFOW bi{};
    bi.lpszTitle = titulo;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t caminho[MAX_PATH];
    bool ok = SHGetPathFromIDListW(pidl, caminho) != FALSE;
    CoTaskMemFree(pidl);
    if (ok) saida = caminho;
    return ok;
}

static bool gSemPerguntas = false;  // --yes: so console, sem caixa
static void avisar(const std::string& texto, bool erro = false) {
    printf("%s\n", texto.c_str());
    if (!gSemPerguntas)
        MessageBoxW(nullptr, wide(texto).c_str(), L"TrueLove",
                    MB_OK | (erro ? MB_ICONERROR : MB_ICONINFORMATION));
}

// Roda um programa esperando terminar; devolve o codigo de saida.
static int rodar(const fs::path& exe, const std::wstring& args,
                 const fs::path& pastaTrabalho) {
    std::wstring cmd = L"\"" + exe.wstring() + L"\" " + args;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(0);
    if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, 0,
                        nullptr, pastaTrabalho.c_str(), &si, &pi))
        return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD codigo = 1;
    GetExitCodeProcess(pi.hProcess, &codigo);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)codigo;
}

struct Opcoes {
    fs::path jogo, destino;
    bool sim = false;       // --yes: sem perguntas (automacao/teste)
    bool ps3 = false, ps4 = false;
};
static Opcoes lerOpcoes(int argc, char** argv) {
    Opcoes o;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto valor = [&]() { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--game-dir") o.jogo = wide(valor());
        else if (a == "--out-dir") o.destino = wide(valor());
        else if (a == "--yes") o.sim = true;
        else if (a == "--ps3") o.ps3 = true;
        else if (a == "--ps4") o.ps4 = true;
    }
    return o;
}
