// TrueLove distribution — code shared by the Windows executables.
// No game files embedded: the original files belong to the user and
// are checked by size and SHA-256 before anything is copied.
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

static const char* kVersao = "0.1.38";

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

// Checks the 5 original files in the folder. Returns "" if OK, or a
// clear error message in English. Never downloads anything, never
// modifies the originals.
static std::string conferirJogo(const fs::path& pasta) {
    for (const auto& a : kArquivosJogo) {
        fs::path p = pasta / a.nome;
        std::vector<uint8_t> dados;
        if (!lerArquivo(p, dados))
            return std::string("Could not find the file ") + a.nome +
                   " in the chosen folder.\nChoose the folder of your original copy of True Love, "
                   "where DATE, DATG, MRS, MIDI and EFF are.";
        if (dados.size() != a.tamanho)
            return std::string("The file ") + a.nome + " has a different size than expected (" +
                   std::to_string(dados.size()) + " instead of " + std::to_string(a.tamanho) +
                   ").\nMake sure it is your original, unmodified copy of the game.";
        if (sha256Hex(dados) != a.sha256)
            return std::string("The file ") + a.nome +
                   " does not match the expected original.\nMake sure it is your original, "
                   "unmodified copy of the game.";
        printf("  ok: %s\n", a.nome);
    }
    return {};
}

// Payload appended to the end of the .exe by the build (TLPL1 format):
// items [u32 name_len][name][u64 size][data], footer
// [u64 offset][magic "TLPL1END"]. Only carries our engine/tools,
// never game files.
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
// Extracts the items whose name starts with the prefix into the
// destination, stripping the prefix from the path. Returns how many
// were extracted, or -1 on error.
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

static bool gSemPerguntas = false;  // --yes: console only, no dialog box
static void avisar(const std::string& texto, bool erro = false) {
    printf("%s\n", texto.c_str());
    if (!gSemPerguntas)
        MessageBoxW(nullptr, wide(texto).c_str(), L"TrueLove",
                    MB_OK | (erro ? MB_ICONERROR : MB_ICONINFORMATION));
}

// Runs a program and waits for it to finish; returns the exit code.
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
    bool sim = false;       // --yes: no prompts (automation/testing)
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
