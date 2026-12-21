// TrueLove — Update engine (Windows)
// Builds the folder for the new TrueLove engine using the user's
// original game files, ready to double-click. No game files are
// included in this executable; the player's save (%APPDATA%\TrueLove)
// is never deleted or modified.
#include "tl_common.hpp"

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Opcoes o = lerOpcoes(argc, argv);
    gSemPerguntas = o.sim;

    printf("TrueLove %s - update the engine to the new version\n\n", kVersao);
    printf("This program builds the new TrueLove folder using the\n"
           "original files from YOUR copy of the game. Nothing is downloaded.\n\n");

    if (o.jogo.empty() &&
        !escolherPasta(L"Choose the folder of your original copy of True Love "
                       L"(where DATE, DATG, MRS, MIDI and EFF are)", o.jogo)) {
        avisar("Cancelled. No files were changed.", true);
        return 1;
    }
    printf("Checking the original files in: %s\n", utf8(o.jogo.wstring()).c_str());
    std::string erro = conferirJogo(o.jogo);
    if (!erro.empty()) { avisar(erro, true); return 1; }

    if (o.destino.empty()) {
        wchar_t perfil[MAX_PATH];
        GetEnvironmentVariableW(L"USERPROFILE", perfil, MAX_PATH);
        fs::path padrao = fs::path(perfil) / L"TrueLove-Nova";
        if (!o.sim && !escolherPasta(
                L"Choose where to build the new TrueLove folder", o.destino))
            o.destino = padrao;
        if (o.destino.empty()) o.destino = padrao;
    }
    // The destination may be the chosen parent folder; TrueLove-Nova is
    // built inside it, unless it already ends with that name or came from --out-dir.
    fs::path destino = o.destino;
    if (!o.sim && destino.filename() != L"TrueLove-Nova")
        destino /= L"TrueLove-Nova";

    std::error_code ec;
    bool jaExiste = fs::exists(destino / L"TrueLove.exe", ec);
    if (jaExiste && !o.sim) {
        int r = MessageBoxW(nullptr,
            L"A new TrueLove folder already exists in this location.\n"
            L"Update the engine over it? Your save is in "
            L"%APPDATA%\\TrueLove and will not be deleted.",
            L"TrueLove", MB_YESNO | MB_ICONQUESTION);
        if (r != IDYES) { avisar("Cancelled. Nothing was changed."); return 1; }
    }

    std::vector<ItemPayload> itens;
    if (!lerPayload(itens)) {
        avisar("This executable is incomplete (payload not found). "
               "Download the official version again.", true);
        return 1;
    }
    printf("Building the new engine in: %s\n", utf8(destino.wstring()).c_str());
    if (extrairPayload(itens, "engine/", destino) < 0) {
        avisar("Could not write the new engine to the destination folder. "
               "Check the available disk space and permissions.", true);
        return 1;
    }
    // The user's files go to gamefiles/ (copies; originals untouched).
    fs::path gamefiles = destino / L"gamefiles";
    fs::create_directories(gamefiles, ec);
    for (const auto& a : kArquivosJogo) {
        std::vector<uint8_t> dados;
        if (!lerArquivo(o.jogo / a.nome, dados) ||
            !gravarArquivo(gamefiles / a.nome, dados.data(), dados.size())) {
            avisar(std::string("Could not copy the file ") + a.nome + ".", true);
            return 1;
        }
    }
    const char* leiame =
        "TrueLove - new engine built with the files from your copy of the game.\n\n"
        "To play: double-click TrueLove.exe in this folder.\n"
        "At startup you choose English, Portuguese (BR) or Deutsch.\n"
        "Portuguese uses the included custom translation.\n\n"
        "Your save is in %APPDATA%\\TrueLove and is never included\n"
        "in any package. The original files in gamefiles\\ are never\n"
        "modified by the engine.\n";
    gravarArquivo(destino / L"LEIA-ME.txt", leiame, strlen(leiame));

    printf("\nDone! Folder built: %s\n", utf8(destino.wstring()).c_str());
    if (!o.sim) {
        int r = MessageBoxW(nullptr,
            (L"New TrueLove built in:\n" + destino.wstring() +
             L"\n\nOpen the game now?").c_str(),
            L"TrueLove", MB_YESNO | MB_ICONINFORMATION);
        if (r == IDYES) {
            STARTUPINFOW si{sizeof(si)};
            PROCESS_INFORMATION pi{};
            std::wstring exe = (destino / L"TrueLove.exe").wstring();
            std::vector<wchar_t> buf(exe.begin(), exe.end());
            buf.push_back(0);
            if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0,
                               nullptr, destino.c_str(), &si, &pi)) {
                CloseHandle(pi.hProcess);
                CloseHandle(pi.hThread);
            }
        }
    }
    return 0;
}
