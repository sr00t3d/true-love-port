// TrueLove — Convert to PS3/PS4 pkg (Windows)
// Generates, on the user's computer, the TrueLove .pkg package for
// PS3 or PS4 with their original game files inside the package.
// No game files are included in this executable and nothing is
// sent over the internet.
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
    // The port template (without the game) comes in the ps3/ payload;
    // the user's files go into USRDIR/gamefiles/.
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
            avisar(std::string("Could not read the file ") + a.nome + ".", true);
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
    printf("PS3 pkg generated:\n  %s (RPCS3 / debug)\n  %s (HEN/CFW)\n",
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
        avisar("Could not prepare the temporary files for the converter.", true);
        return 1;
    }
    if (!copiarJogoPara(jogo, trabalho / L"gamefiles")) {
        avisar("Could not copy your game files into the package.", true);
        return 1;
    }
    // Same steps as the proven PS4 port build (OpenOrbis):
    // create-gp4 builds the project, PkgTool.Core generates the .pkg.
    const char* arquivos =
        "eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo "
        "sce_sys/icon0.png sce_sys/pic0.png sce_sys/pic1.png "
        "assets/misc/Datebr sce_module/libc.prx sce_module/libSceFios2.prx "
        "gamefiles/DATE gamefiles/DATG gamefiles/MRS gamefiles/MIDI "
        "gamefiles/EFF";
    SetEnvironmentVariableW(L"DOTNET_ROLL_FORWARD", L"LatestMajor");
    SetEnvironmentVariableW(L"DOTNET_SYSTEM_GLOBALIZATION_INVARIANT", L"1");
    // Embedded .NET runtime (PkgTool.Core needs it and not every
    // Windows install has it): extracted from the payload into the
    // temporary folder, with DOTNET_ROOT pointing there, without
    // installing anything on the system.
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
        avisar("The create-gp4 tool failed (code " + std::to_string(codigo) +
               "). The PS4 pkg was not generated.", true);
        return 1;
    }
    // create-gp4 does not declare the gamefiles folder in the project's
    // rootdir and PkgTool breaks looking for it; declare it here.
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
        avisar("The PkgTool.Core tool failed (code " + std::to_string(codigo) +
               "). It needs the Microsoft .NET runtime installed on "
               "Windows. The PS4 pkg was not generated.", true);
        return 1;
    }
    fs::path saida = destino / gerado.filename();
    fs::copy_file(gerado, saida, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        avisar("The pkg was generated but could not be copied to: " +
               utf8(saida.wstring()), true);
        return 1;
    }
    fs::remove_all(trabalho, ec);
    printf("PS4 pkg generated:\n  %s\n", utf8(saida.wstring()).c_str());
    return 0;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Opcoes o = lerOpcoes(argc, argv);
    gSemPerguntas = o.sim;

    printf("TrueLove %s - convert to PS3 or PS4 pkg\n\n", kVersao);
    printf("This program generates the TrueLove .pkg package with the\n"
           "original files from YOUR copy of the game inside it, right here\n"
           "on your computer. Nothing is downloaded or sent anywhere.\n\n");

    if (!o.ps3 && !o.ps4) {
        printf("Which console?\n  1 - PlayStation 3\n  2 - PlayStation 4\n"
               "Type 1 or 2 and press Enter: ");
        std::string linha;
        char buf[64];
        if (fgets(buf, sizeof(buf), stdin)) linha = buf;
        if (linha.find('1') != std::string::npos) o.ps3 = true;
        else if (linha.find('2') != std::string::npos) o.ps4 = true;
        else { avisar("Unrecognized option. Run it again and type 1 or 2.", true); return 1; }
    }
    if (o.jogo.empty() &&
        !escolherPasta(L"Choose the folder of your original copy of True Love "
                       L"(where DATE, DATG, MRS, MIDI and EFF are)", o.jogo)) {
        avisar("Cancelled. No files were changed.", true);
        return 1;
    }
    printf("Checking the original files in: %s\n", utf8(o.jogo.wstring()).c_str());
    std::string erro = conferirJogo(o.jogo);
    if (!erro.empty()) { avisar(erro, true); return 1; }

    if (o.destino.empty() && !o.sim &&
        !escolherPasta(L"Choose the folder where the generated .pkg file will be saved",
                       o.destino)) {
        avisar("Cancelled. No files were changed.", true);
        return 1;
    }
    if (o.destino.empty()) o.destino = fs::current_path();
    std::error_code ec;
    fs::create_directories(o.destino, ec);

    std::vector<ItemPayload> itens;
    if (!lerPayload(itens)) {
        avisar("This executable is incomplete (payload not found). "
               "Download the official version again.", true);
        return 1;
    }
    int resultado = o.ps3 ? gerarPs3(itens, o.jogo, o.destino)
                          : gerarPs4(itens, o.jogo, o.destino);
    if (resultado == 0 && !o.sim)
        avisar(std::string("Done! The ") +
               (o.ps3 ? "PS3" : "PS4") + " .pkg package was generated in:\n" +
               utf8(o.destino.wstring()) +
               "\n\nIt already contains your game files; just install it "
               "on the console (or in the emulator).");
    return resultado;
}
