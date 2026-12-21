// TrueLove — Atualizar engine (Windows)
// Monta a pasta da engine nova do TrueLove com os arquivos originais
// do usuario, pronta para duplo clique. Nenhum arquivo do jogo vem
// dentro deste executavel; o save do jogador (%APPDATA%\TrueLove)
// nunca e apagado nem alterado.
#include "tl_common.hpp"

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Opcoes o = lerOpcoes(argc, argv);
    gSemPerguntas = o.sim;

    printf("TrueLove %s - atualizar a engine para a versao nova\n\n", kVersao);
    printf("Este programa monta a pasta do TrueLove novo usando os\n"
           "arquivos originais do SEU jogo. Nada e baixado.\n\n");

    if (o.jogo.empty() &&
        !escolherPasta(L"Escolha a pasta da sua copia original do True Love "
                       L"(onde ficam DATE, DATG, MRS, MIDI e EFF)", o.jogo)) {
        avisar("Cancelado. Nenhum arquivo foi alterado.", true);
        return 1;
    }
    printf("Conferindo os arquivos originais em: %s\n", utf8(o.jogo.wstring()).c_str());
    std::string erro = conferirJogo(o.jogo);
    if (!erro.empty()) { avisar(erro, true); return 1; }

    if (o.destino.empty()) {
        wchar_t perfil[MAX_PATH];
        GetEnvironmentVariableW(L"USERPROFILE", perfil, MAX_PATH);
        fs::path padrao = fs::path(perfil) / L"TrueLove-Nova";
        if (!o.sim && !escolherPasta(
                L"Escolha onde montar a pasta do TrueLove novo", o.destino))
            o.destino = padrao;
        if (o.destino.empty()) o.destino = padrao;
    }
    // Destino pode ser a pasta pai escolhida; monta TrueLove-Nova dentro
    // dela, a menos que ja termine com esse nome ou venha de --out-dir.
    fs::path destino = o.destino;
    if (!o.sim && destino.filename() != L"TrueLove-Nova")
        destino /= L"TrueLove-Nova";

    std::error_code ec;
    bool jaExiste = fs::exists(destino / L"TrueLove.exe", ec);
    if (jaExiste && !o.sim) {
        int r = MessageBoxW(nullptr,
            L"Ja existe uma pasta do TrueLove novo neste lugar.\n"
            L"Atualizar a engine por cima? O seu save fica em "
            L"%APPDATA%\\TrueLove e nao sera apagado.",
            L"TrueLove", MB_YESNO | MB_ICONQUESTION);
        if (r != IDYES) { avisar("Cancelado. Nada foi alterado."); return 1; }
    }

    std::vector<ItemPayload> itens;
    if (!lerPayload(itens)) {
        avisar("Este executavel esta incompleto (payload nao encontrado). "
               "Baixe de novo a versao oficial.", true);
        return 1;
    }
    printf("Montando a engine nova em: %s\n", utf8(destino.wstring()).c_str());
    if (extrairPayload(itens, "engine/", destino) < 0) {
        avisar("Nao consegui gravar a engine nova na pasta de destino. "
               "Confira o espaco em disco e as permissoes.", true);
        return 1;
    }
    // Arquivos do usuario para gamefiles/ (copias; originais intactos).
    fs::path gamefiles = destino / L"gamefiles";
    fs::create_directories(gamefiles, ec);
    for (const auto& a : kArquivosJogo) {
        std::vector<uint8_t> dados;
        if (!lerArquivo(o.jogo / a.nome, dados) ||
            !gravarArquivo(gamefiles / a.nome, dados.data(), dados.size())) {
            avisar(std::string("Nao consegui copiar o arquivo ") + a.nome + ".", true);
            return 1;
        }
    }
    const char* leiame =
        "TrueLove - engine nova montada com os arquivos do seu jogo.\n\n"
        "Para jogar: duplo clique em TrueLove.exe nesta pasta.\n"
        "Na abertura voce escolhe English, Portugues (BR) ou Deutsch.\n"
        "O portugues usa a traducao propria incluida.\n\n"
        "Seu save fica em %APPDATA%\\TrueLove e nunca acompanha\n"
        "pacote nenhum. Os arquivos originais em gamefiles\\ nunca\n"
        "sao alterados pela engine.\n";
    gravarArquivo(destino / L"LEIA-ME.txt", leiame, strlen(leiame));

    printf("\nPronto! Pasta montada: %s\n", utf8(destino.wstring()).c_str());
    if (!o.sim) {
        int r = MessageBoxW(nullptr,
            (L"TrueLove novo montado em:\n" + destino.wstring() +
             L"\n\nAbrir o jogo agora?").c_str(),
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
