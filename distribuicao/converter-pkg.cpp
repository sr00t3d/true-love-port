// TrueLove — Converter para pkg PS3/PS4 (Windows)
// Gera, no computador do usuario, o pacote .pkg do TrueLove para
// PS3 ou PS4 com os arquivos originais dele dentro do pacote.
// Nenhum arquivo do jogo vem dentro deste executavel e nada e
// enviado para a internet.
#include "tl_common.hpp"
#include "ps3_pkg.hpp"

static bool copiarJogoPara(const fs::path& jogo, const fs::path& destino) {
    std::error_code ec;
    fs::create_directories(destino, ec);
    for (const auto& a : kArquivosJogo) {
        std::vector<uint8_t> dados;
        if (!lerArquivo(jogo / a.nome, dados) ||
            !gravarArquivo(destino / a.nome, dados.data(), dados.size()))
            return false;
    }
    return true;
}

static int gerarPs3(const std::vector<ItemPayload>& itens,
                    const fs::path& jogo, const fs::path& destino) {
    // Template do port (sem jogo) vem no payload ps3/; os arquivos
    // do usuario entram em USRDIR/gamefiles/.
    std::vector<ItemPkg> pkgItens;
    for (const auto& item : itens) {
        if (item.nome.rfind("ps3/", 0) != 0) continue;
        ItemPkg pi;
        pi.caminho = item.nome.substr(4);
        pi.dados = item.dados;
        pkgItens.push_back(std::move(pi));
    }
    pkgItens.push_back({"USRDIR", {}, true});
    pkgItens.push_back({"USRDIR/gamefiles", {}, true});
    for (const auto& a : kArquivosJogo) {
        ItemPkg pi;
        pi.caminho = std::string("USRDIR/gamefiles/") + a.nome;
        if (!lerArquivo(jogo / a.nome, pi.dados)) {
            avisar(std::string("Nao consegui ler o arquivo ") + a.nome + ".", true);
            return 1;
        }
        pkgItens.push_back(std::move(pi));
    }
    std::string erro;
    fs::path debug = destino / L"truelove-ps3.pkg";
    fs::path finalizado = destino / L"truelove-ps3.gnpdrm.pkg";
    if (!gerarPkgPs3(pkgItens, false, debug, erro) ||
        !gerarPkgPs3(pkgItens, true, finalizado, erro)) {
        avisar(erro, true);
        return 1;
    }
    printf("Pkg PS3 gerado:\n  %s (RPCS3 / debug)\n  %s (HEN/CFW)\n",
           utf8(debug.wstring()).c_str(), utf8(finalizado.wstring()).c_str());
    return 0;
}

static int gerarPs4(const std::vector<ItemPayload>& itens,
                    const fs::path& jogo, const fs::path& destino) {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    fs::path trabalho = fs::path(temp) / L"truelove-conversor-ps4";
    std::error_code ec;
    fs::remove_all(trabalho, ec);
    fs::create_directories(trabalho, ec);
    if (extrairPayload(itens, "ps4/", trabalho) < 0 ||
        extrairPayload(itens, "ferramentas/", trabalho / L"ferramentas") < 0) {
        avisar("Nao consegui preparar os arquivos temporarios do conversor.", true);
        return 1;
    }
    if (!copiarJogoPara(jogo, trabalho / L"gamefiles")) {
        avisar("Nao consegui copiar os arquivos do seu jogo para o pacote.", true);
        return 1;
    }
    // Mesmos passos do build provado do port PS4 (OpenOrbis):
    // create-gp4 monta o projeto, PkgTool.Core gera o .pkg.
    const char* arquivos =
        "eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo "
        "sce_sys/icon0.png sce_sys/pic0.png sce_sys/pic1.png "
        "assets/misc/Datebr sce_module/libc.prx sce_module/libSceFios2.prx "
        "gamefiles/DATE gamefiles/DATG gamefiles/MRS gamefiles/MIDI "
        "gamefiles/EFF";
    SetEnvironmentVariableW(L"DOTNET_ROLL_FORWARD", L"LatestMajor");
    SetEnvironmentVariableW(L"DOTNET_SYSTEM_GLOBALIZATION_INVARIANT", L"1");
    // Runtime .NET embutido (o PkgTool.Core precisa dele e nem todo
    // Windows tem): extrai do payload para a pasta temporaria e
    // aponta o DOTNET_ROOT para la, sem instalar nada no sistema.
    for (const auto& item : itens) {
        if (item.nome != "dotnet/dotnet-runtime-win-x64.zip") continue;
        fs::path zip = trabalho / L"dotnet-runtime.zip";
        fs::path raiz = trabalho / L"dotnet";
        if (!gravarArquivo(zip, item.dados.data(), item.dados.size())) break;
        int cod = rodar(fs::path(L"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"),
                        L"-NoProfile -ExecutionPolicy Bypass -Command "
                        L"\"Expand-Archive -LiteralPath '" + zip.wstring() +
                        L"' -DestinationPath '" + raiz.wstring() + L"' -Force\"",
                        trabalho);
        if (cod == 0 && fs::exists(raiz / L"dotnet.exe", ec))
            SetEnvironmentVariableW(L"DOTNET_ROOT", raiz.c_str());
        break;
    }
    int codigo = rodar(trabalho / L"ferramentas" / L"create-gp4.exe",
                       L"-out pkg.gp4 "
                       L"--content-id=IV0000-TRUL00001_00-TRUELOVEPS400000 "
                       L"--files \"" + wide(arquivos) + L"\"",
                       trabalho);
    if (codigo != 0) {
        avisar("A ferramenta create-gp4 falhou (codigo " + std::to_string(codigo) +
               "). O pkg PS4 nao foi gerado.", true);
        return 1;
    }
    // O create-gp4 nao declara a pasta gamefiles no rootdir do
    // projeto e o PkgTool quebra procurando ela; declara aqui.
    {
        std::vector<uint8_t> gp4;
        if (lerArquivo(trabalho / L"pkg.gp4", gp4)) {
            std::string xml(gp4.begin(), gp4.end());
            const std::string marca = "</rootdir>";
            size_t pos = xml.find(marca);
            if (pos != std::string::npos &&
                xml.find("targ_name=\"gamefiles\"") == std::string::npos) {
                xml.insert(pos, "\t\t<dir targ_name=\"gamefiles\" />\n\t");
                gravarArquivo(trabalho / L"pkg.gp4", xml.data(), xml.size());
            }
        }
    }
    codigo = rodar(trabalho / L"ferramentas" / L"PkgTool.Core.exe",
                   L"pkg_build pkg.gp4 .", trabalho);
    fs::path gerado = trabalho / L"IV0000-TRUL00001_00-TRUELOVEPS400000.pkg";
    if (codigo != 0 || !fs::exists(gerado, ec)) {
        avisar("A ferramenta PkgTool.Core falhou (codigo " + std::to_string(codigo) +
               "). Ela precisa do runtime .NET da Microsoft instalado no "
               "Windows. O pkg PS4 nao foi gerado.", true);
        return 1;
    }
    fs::path saida = destino / gerado.filename();
    fs::copy_file(gerado, saida, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        avisar("O pkg foi gerado mas nao consegui copiar para: " +
               utf8(saida.wstring()), true);
        return 1;
    }
    fs::remove_all(trabalho, ec);
    printf("Pkg PS4 gerado:\n  %s\n", utf8(saida.wstring()).c_str());
    return 0;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Opcoes o = lerOpcoes(argc, argv);
    gSemPerguntas = o.sim;

    printf("TrueLove %s - converter para pkg PS3 ou PS4\n\n", kVersao);
    printf("Este programa gera o pacote .pkg do TrueLove com os\n"
           "arquivos originais do SEU jogo dentro dele, aqui no seu\n"
           "computador. Nada e baixado nem enviado.\n\n");

    if (!o.ps3 && !o.ps4) {
        printf("Para qual console?\n  1 - PlayStation 3\n  2 - PlayStation 4\n"
               "Digite 1 ou 2 e aperte Enter: ");
        std::string linha;
        char buf[64];
        if (fgets(buf, sizeof(buf), stdin)) linha = buf;
        if (linha.find('1') != std::string::npos) o.ps3 = true;
        else if (linha.find('2') != std::string::npos) o.ps4 = true;
        else { avisar("Opcao nao reconhecida. Rode de novo e digite 1 ou 2.", true); return 1; }
    }
    if (o.jogo.empty() &&
        !escolherPasta(L"Escolha a pasta da sua copia original do True Love "
                       L"(onde ficam DATE, DATG, MRS, MIDI e EFF)", o.jogo)) {
        avisar("Cancelado. Nenhum arquivo foi alterado.", true);
        return 1;
    }
    printf("Conferindo os arquivos originais em: %s\n", utf8(o.jogo.wstring()).c_str());
    std::string erro = conferirJogo(o.jogo);
    if (!erro.empty()) { avisar(erro, true); return 1; }

    if (o.destino.empty() && !o.sim &&
        !escolherPasta(L"Escolha a pasta onde guardar o arquivo .pkg gerado",
                       o.destino)) {
        avisar("Cancelado. Nenhum arquivo foi alterado.", true);
        return 1;
    }
    if (o.destino.empty()) o.destino = fs::current_path();
    std::error_code ec;
    fs::create_directories(o.destino, ec);

    std::vector<ItemPayload> itens;
    if (!lerPayload(itens)) {
        avisar("Este executavel esta incompleto (payload nao encontrado). "
               "Baixe de novo a versao oficial.", true);
        return 1;
    }
    int resultado = o.ps3 ? gerarPs3(itens, o.jogo, o.destino)
                          : gerarPs4(itens, o.jogo, o.destino);
    if (resultado == 0 && !o.sim)
        avisar(std::string("Pronto! O pacote .pkg do ") +
               (o.ps3 ? "PS3" : "PS4") + " foi gerado em:\n" +
               utf8(o.destino.wstring()) +
               "\n\nEle ja contem os arquivos do seu jogo; e so instalar "
               "no console (ou no emulador).");
    return resultado;
}
