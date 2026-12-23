// TrueLove — playable application (Phase J).
//
// A single binary: real script VM + UiService (real mouse/keyboard)
// + RenderService (640x400 scene) + AudioService (MIDI/WAV, continuous
// BGM loop via SDL2_mixer when present) + SaveService.
//
// Player state: NEVER writes to the original SAVE/END. On first
// run it copies SAVE/END from the game directory to the state
// directory (default ~/.local/share/truelove) and only writes there, with .bak and
// SaveService's atomic write. Existing state files are never
// overwritten by startup.
//
// Usage:
//   truelove [--game-dir DIR] [--state-dir DIR] [--script DATE|DATG]
//            [--load-slot N] [--no-audio]
//            [--events file] [--capture-prefix PREFIX]
//            [--max-frames N]
// Without --events: interactive. Mouse clicks, Enter/Space confirms, Esc
// cancels (engine semantics), Ctrl+Q or closing the window quits.
// With --events: injects events (window coordinates) through SDL's real
// queue and exits when they run out — headless proof with SDL_VIDEODRIVER=dummy.
#include "audio_service.hpp"
#include "music_player.hpp"
#include "dat_reader.hpp"
#include "render_service.hpp"
#include "resource_service.hpp"
#include "save_service.hpp"
#include "script_vm.hpp"
#include "ui_service.hpp"
#include <SDL.h>
#define TRUELOVE_WINDOW_SHAKE_SDL
#include "window_shake.hpp"
#ifdef HAVE_SDL_MIXER
#include <SDL_mixer.h>
#endif
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static constexpr const char* kVersion = "0.1.38";

static void usage() {
    std::cout <<
        "TrueLove (port Linux) " << kVersion << " — usage:\n"
        "  truelove [--game-dir DIR] [--state-dir DIR]\n"
        "           [--script DATE|DATG] [--language en|de|pt-br]\n"
        "           [--translation-dir DIR] [--selector|--no-selector]\n"
        "           [--load-slot N] [--no-audio]\n"
        "           [--events file] [--capture-prefix PREFIX]\n"
        "           [--max-frames N] [--fullscreen] [--integer-scale]\n"
        "           [--volume 0-100] [--mute] [--soundfont PATH|none]\n"
        "           [--timbre auto|soundfont|modelo|fm-opl]\n"
        "  --game-dir   folder with DATE/DATG/MRS/MIDI/EFF/SAVE/END\n"
        "               (default: current folder)\n"
        "  --state-dir  folder for the player's SAVE/END\n"
        "               (default: ~/.local/share/truelove)\n"
        "  --script     DATE (English) or DATG (German); default DATE\n"
        "  --language   en, de (DATG) or pt-br (custom translation\n"
        "               included in the distribution; the original DATE\n"
        "               is never touched). Without --language,\n"
        "               an interactive launch shows the language selector\n"
        "  --selector   force the selector (even with --events)\n"
        "  --no-selector  skip the selector (automation); use the last\n"
        "               saved choice or English\n"
        "  --translation-dir  PT-BR translation folder: look for\n"
        "               Datebr/datebr/Date/DATE in it (in that order).\n"
        "               Without it, look in lang/pt-br-propria/ in the game\n"
        "               folder, the custom translation embedded in the\n"
        "               distribution (relative to the executable),\n"
        "               lang/pt-br/, TRUELOVE_TRANSLATION_DIR and\n"
        "               a loose Datebr/datebr.\n"
        "               Back to the previous translation: --translation-dir\n"
        "               lang/pt-br\n"
        "  --load-slot  go straight into a slot of the player's SAVE (0-8)\n"
        "  --soundfont  GM .sf2 for the MIDI timbre (default: automatic\n"
        "               detection of the system FluidR3; none forces\n"
        "               the model synthesizer; an invalid path falls back\n"
        "               to the model)\n"
        "  --timbre     auto (default), soundfont, modelo or fm-opl\n"
        "               (OPL3-style 2-op FM, a class approximation of\n"
        "               the FM sound of a 1995 card; not the exact\n"
        "               driver nor a GS wavetable)\n"
        "Controls: mouse clicks, Enter/Space confirms, Esc cancels,\n"
        "Ctrl+Q quits, F11 fullscreen, M mute. The original SAVE/END are never\n"
        "written.\n";
}

static std::string defaultStateDir() {
#ifdef _WIN32
    // Windows: player state in %APPDATA%\TrueLove (SAVE/END
    // are born there; they never ship with the package nor write to the
    // game's original files).
    if (const char* appdata = std::getenv("APPDATA");
        appdata && *appdata)
        return std::string(appdata) + "\\TrueLove";
    if (const char* local = std::getenv("LOCALAPPDATA");
        local && *local)
        return std::string(local) + "\\TrueLove";
    if (const char* profile = std::getenv("USERPROFILE");
        profile && *profile)
        return std::string(profile) + "\\AppData\\Roaming\\TrueLove";
    return ".truelove-state";
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg)
        return std::string(xdg) + "/truelove";
    if (const char* home = std::getenv("HOME"); home && *home)
        return std::string(home) + "/.local/share/truelove";
    return ".truelove-state";
#endif
}

// Executable folder (with trailing slash), portable via SDL.
// Empty if SDL doesn't know; on Linux falls back to /proc/self/exe.
static std::string exeBaseDir() {
    if (char* base = SDL_GetBasePath()) {
        std::string dir(base);
        SDL_free(base);
        if (!dir.empty()) return dir;
    }
#ifndef _WIN32
    std::error_code ec;
    const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) return exe.parent_path().string() + "/";
#endif
    return {};
}

// Initializes player state without touching the originals and without
// overwriting existing state. Returns {savePath, endPath}.
static std::pair<std::string, std::string> initState(
        const std::string& gameDir, const std::string& stateDir) {
    std::error_code ec;
    fs::create_directories(stateDir, ec);
    if (ec)
        throw std::runtime_error("could not create the state directory " +
                                 stateDir + ": " + ec.message());
    const std::string savePath = (fs::path(stateDir) / "SAVE").string();
    const std::string endPath = (fs::path(stateDir) / "END").string();
    auto seed = [&](const std::string& name, const std::string& dst,
                    const std::vector<uint8_t>& fresh) {
        if (fs::exists(dst)) {
            std::cout << "state: " << dst << " already exists, kept\n";
            return;
        }
        const std::string src = (fs::path(gameDir) / name).string();
        if (fs::exists(src)) {
            fs::copy_file(src, dst, ec);
            if (ec)
                throw std::runtime_error("failed to copy " + src +
                                         " to " + dst + ": " + ec.message());
            std::cout << "state: " << name << " copied from " << src
                      << " to " << dst << " (original untouched)\n";
        } else {
            writeFileAtomic(dst, fresh);
            std::cout << "state: " << name << " not found in "
                      << gameDir << "; created a new one in " << dst << "\n";
        }
    };
    seed("SAVE", savePath, freshSaveFile());
    seed("END", endPath, std::vector<uint8_t>(256, 0));
    return {savePath, endPath};
}

static std::vector<UiEvent> readEvents(const std::string& path, int& w, int& h) {
    std::ifstream f(path);
    if (!f) throw std::runtime_error("could not open --events " + path);
    std::vector<UiEvent> out;
    std::string line;
    while (std::getline(f, line)) {
        const size_t hash = line.find('#');
        if (hash != std::string::npos) line = line.substr(0, hash);
        std::istringstream iss(line);
        std::string kind;
        if (!(iss >> kind)) continue;
        UiEvent ev;
        if (kind == "window") { iss >> w >> h; continue; }
        else if (kind == "move" || kind == "click" || kind == "rclick") {
            iss >> ev.windowX >> ev.windowY;
            ev.type = kind == "move" ? UiEventType::MouseMove
                    : kind == "click" ? UiEventType::MouseDownLeft
                                      : UiEventType::MouseDownRight;
        } else if (kind == "key") {
            std::string k; iss >> k;
            ev.type = k == "enter" ? UiEventType::KeyEnter
                    : k == "space" ? UiEventType::KeySpace
                    : (k == "escape" || k == "esc") ? UiEventType::KeyEscape
                    : k == "up" ? UiEventType::KeyUp
                    : k == "down" ? UiEventType::KeyDown
                                  : UiEventType::KeyOther;
        } else if (kind == "resize") {
            iss >> ev.windowW >> ev.windowH; ev.type = UiEventType::Resize;
        } else if (kind == "focus") {
            std::string k; iss >> k;
            ev.type = k == "lost" ? UiEventType::FocusLost
                                  : UiEventType::FocusGained;
        } else if (kind == "quit") ev.type = UiEventType::Quit;
        else if (kind == "tick") ev.type = UiEventType::Tick;
        else if (kind == "wait") {
            // Wall-clock wait of the headless script (ms in windowW):
            // lets slideshow/async effects finish before
            // the next injected event.
            iss >> ev.windowW; ev.type = UiEventType::Tick;
        }
        else throw std::runtime_error("unknown event: " + line);
        out.push_back(ev);
    }
    return out;
}

static void pushSdlEvent(const UiEvent& ev, SDL_Window* win) {
    SDL_Event e{};
    switch (ev.type) {
    case UiEventType::MouseMove:
        e.type = SDL_MOUSEMOTION; e.motion.x = ev.windowX;
        e.motion.y = ev.windowY; e.motion.windowID = SDL_GetWindowID(win);
        break;
    case UiEventType::MouseDownLeft:
    case UiEventType::MouseDownRight:
        e.type = SDL_MOUSEBUTTONDOWN;
        e.button.button = ev.type == UiEventType::MouseDownLeft
                              ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
        e.button.x = ev.windowX; e.button.y = ev.windowY;
        e.button.windowID = SDL_GetWindowID(win);
        break;
    case UiEventType::KeyEnter: case UiEventType::KeySpace:
    case UiEventType::KeyEscape: case UiEventType::KeyOther:
    case UiEventType::KeyUp: case UiEventType::KeyDown:
        e.type = SDL_KEYDOWN;
        e.key.keysym.sym = ev.type == UiEventType::KeyEnter ? SDLK_RETURN
                         : ev.type == UiEventType::KeySpace ? SDLK_SPACE
                         : ev.type == UiEventType::KeyEscape ? SDLK_ESCAPE
                         : ev.type == UiEventType::KeyUp ? SDLK_UP
                         : ev.type == UiEventType::KeyDown ? SDLK_DOWN
                                                           : SDLK_a;
        e.key.windowID = SDL_GetWindowID(win);
        break;
    case UiEventType::Resize:
        e.type = SDL_WINDOWEVENT; e.window.event = SDL_WINDOWEVENT_RESIZED;
        e.window.data1 = ev.windowW; e.window.data2 = ev.windowH;
        e.window.windowID = SDL_GetWindowID(win);
        SDL_SetWindowSize(win, ev.windowW, ev.windowH);
        break;
    case UiEventType::FocusLost:
        e.type = SDL_WINDOWEVENT; e.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
        e.window.windowID = SDL_GetWindowID(win);
        break;
    case UiEventType::FocusGained:
        e.type = SDL_WINDOWEVENT;
        e.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
        e.window.windowID = SDL_GetWindowID(win);
        break;
    case UiEventType::Quit:
        e.type = SDL_QUIT;
        break;
    default:
        return;
    }
    SDL_PushEvent(&e);
}

#ifdef HAVE_SDL_MIXER
// Mono 16-bit PCM -> Mix_Chunk via in-memory WAV.
static Mix_Chunk* chunkFromPcm(const std::vector<int16_t>& pcm) {
    if (pcm.empty()) return nullptr;
    std::vector<uint8_t> wav;
    auto put = [&](const void* d, size_t n) {
        const auto* c = static_cast<const uint8_t*>(d);
        wav.insert(wav.end(), c, c + n);
    };
    auto put32 = [&](uint32_t v) {
        uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16),
                        uint8_t(v >> 24)};
        put(b, 4);
    };
    auto put16 = [&](uint16_t v) {
        uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)};
        put(b, 2);
    };
    put("RIFF", 4); put32(36 + uint32_t(pcm.size() * 2));
    put("WAVEfmt ", 8); put32(16); put16(1); put16(1);
    put32(kAudioRate); put32(kAudioRate * 2); put16(2); put16(16);
    put("data", 4); put32(uint32_t(pcm.size() * 2));
    put(pcm.data(), pcm.size() * 2);
    SDL_RWops* rw = SDL_RWFromMem(wav.data(), int(wav.size()));
    return Mix_LoadWAV_RW(rw, 1);
}
#endif

//---- Language selector (section 47) ----
// The port's own screen, before the VM boots. Files organized
// under lang/<code>/ in the game folder: en/de reference the original
// DATE/DATG (no copy), pt-br holds the user's Datebr and
// pt-br-propria the in-house translation (section 55), which takes priority
// when present; --translation-dir lang/pt-br goes back to the previous one.
// Section 59: the in-house translation
// ships with the distribution (tarball, clean AppImage and repo), so
// the search also looks at paths relative to the executable:
// ../lang/pt-br-propria (tarball), ../share/truelove/lang/
// pt-br-propria (install/AppImage) and ./lang/pt-br-propria.
struct LangOption {
    std::string code, label, path;
};
static std::string readAllFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f),
                       std::istreambuf_iterator<char>());
}
struct PtBrSearch {
    std::string found;
    bool identicalToOriginal{};
    std::vector<std::string> dirs;
};
static PtBrSearch findPtBr(const std::string& gameDir,
                           const std::string& translationDir) {
    PtBrSearch out;
    std::vector<fs::path> dirs;
    if (!translationDir.empty()) dirs.push_back(translationDir);
    else {
        dirs.push_back(fs::path(gameDir) / "lang" / "pt-br-propria");
        const std::string base = exeBaseDir();
        if (!base.empty()) {
            const fs::path exeDir(base);
            dirs.push_back(exeDir / ".." / "lang" / "pt-br-propria");
            dirs.push_back(exeDir / ".." / "share" / "truelove" /
                           "lang" / "pt-br-propria");
            dirs.push_back(exeDir / "lang" / "pt-br-propria");
        }
        dirs.push_back(fs::path(gameDir) / "lang" / "pt-br");
        if (const char* env = std::getenv("TRUELOVE_TRANSLATION_DIR");
            env && *env)
            dirs.push_back(env);
        dirs.push_back(gameDir);
    }
    for (const auto& d : dirs) out.dirs.push_back(d.string());
    for (const auto& dir : dirs) {
        for (const char* name : {"Datebr", "datebr", "Date", "DATE"}) {
            const fs::path cand = dir / name;
            if (fs::exists(cand)) { out.found = cand.string(); break; }
        }
        if (!out.found.empty()) break;
    }
    const std::string orig = (fs::path(gameDir) / "DATE").string();
    if (!out.found.empty() && fs::exists(orig) &&
        readAllFile(out.found) == readAllFile(orig))
        out.identicalToOriginal = true;
    return out;
}
static std::string rememberedLanguage(const std::string& stateDir) {
    std::ifstream f(fs::path(stateDir) / "language.txt");
    std::string code;
    if (f >> code) return code;
    return {};
}
static void rememberLanguage(const std::string& stateDir,
                             const std::string& code) {
    std::error_code ec;
    fs::create_directories(stateDir, ec);
    std::ofstream f(fs::path(stateDir) / "language.txt",
                    std::ios::trunc);
    if (f) f << code << "\n";
}
// Returns the chosen index, or nullopt if the user quit.
// Scripted events (--events + --selector) are consumed here
// first; the rest go on to the game.
static std::optional<int> runLanguageSelector(
        const std::vector<LangOption>& options, int selected,
        int& winW, int& winH, bool fullscreen, bool integerScale,
        const std::string& capturePrefix,
        std::vector<UiEvent>& scripted) {
    if (SDL_Init(SDL_INIT_VIDEO) != 0)
        throw std::runtime_error(std::string("SDL_Init: ") +
                                 SDL_GetError());
    SDL_Window* win = SDL_CreateWindow(
        "TrueLove — idioma", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, winW, winH,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI |
            (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    if (!win)
        throw std::runtime_error(std::string("SDL_CreateWindow: ") +
                                 SDL_GetError());
    SDL_Renderer* ren =
        SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    SDL_Texture* tex = ren ? SDL_CreateTexture(
                                 ren, SDL_PIXELFORMAT_RGBA32,
                                 SDL_TEXTUREACCESS_STREAMING, kGameW,
                                 kGameH)
                           : nullptr;
    if (!ren || !tex)
        throw std::runtime_error(std::string("SDL renderer: ") +
                                 SDL_GetError());
    RenderService renderer;
    std::vector<std::string> labels;
    std::string codes;
    for (size_t i = 0; i < options.size(); ++i) {
        labels.push_back(options[i].label);
        codes += (i ? "," : "") + options[i].code;
    }
    std::cout << "LANGUAGE_SELECTOR options=" << codes
              << " selected=" << options[size_t(selected)].code
              << "\n";
    auto draw = [&]() {
        renderer.drawLanguageSelector(labels, selected);
        int drawW = winW, drawH = winH;
        SDL_GetRendererOutputSize(ren, &drawW, &drawH);
        Viewport vp;
        vp.windowW = winW; vp.windowH = winH;
        vp.density = winW ? double(drawW) / winW : 1.0;
        vp.integerScale = integerScale;
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        SDL_UpdateTexture(tex, nullptr, renderer.frame().px.data(),
                          kGameW * int(sizeof(Rgba)));
        const auto tl = vp.gameToDrawable(0, 0);
        const auto br = vp.gameToDrawable(kGameW, kGameH);
        SDL_Rect dst{tl.first, tl.second, br.first - tl.first,
                     br.second - tl.second};
        SDL_RenderCopy(ren, tex, nullptr, &dst);
        SDL_RenderPresent(ren);
    };
    draw();
    if (!capturePrefix.empty()) {
        const std::string path = capturePrefix + "_selector.png";
        const bool ok = renderer.writePng(path);
        std::cout << "RENDER_CAPTURE path=" << path
                  << " ok=" << (ok ? 1 : 0) << " member=SELECTOR\n";
    }
    auto optionAt = [&](int wx, int wy) -> int {
        Viewport vp;
        vp.windowW = winW; vp.windowH = winH;
        vp.integerScale = integerScale;
        const auto g = vp.windowToGame(wx, wy);
        if (!g || g->first < 170 || g->first >= 470) return -1;
        for (size_t i = 0; i < options.size(); ++i) {
            const int y = 138 + int(i) * 54;
            if (g->second >= y && g->second < y + 40) return int(i);
        }
        return -1;
    };
    std::optional<int> chosen;
    bool quit = false;
    auto handle = [&](UiEventType type, int wx, int wy) {
        if (type == UiEventType::Quit ||
            type == UiEventType::KeyEscape)
            quit = true;
        else if (type == UiEventType::KeyDown)
            selected = (selected + 1) % int(options.size());
        else if (type == UiEventType::KeyUp)
            selected = (selected + int(options.size()) - 1) %
                       int(options.size());
        else if (type == UiEventType::KeyEnter ||
                 type == UiEventType::KeySpace)
            chosen = selected;
        else if (type == UiEventType::MouseMove) {
            const int i = optionAt(wx, wy);
            if (i >= 0) selected = i;
        } else if (type == UiEventType::MouseDownLeft) {
            const int i = optionAt(wx, wy);
            if (i >= 0) { selected = i; chosen = i; }
        }
        draw();
    };
    const bool scriptedMode = !scripted.empty();
    size_t consumed = 0;
    while (!chosen && !quit && consumed < scripted.size()) {
        const UiEvent ev = scripted[consumed++];
        if (ev.type == UiEventType::Resize) {
            winW = ev.windowW; winH = ev.windowH;
            SDL_SetWindowSize(win, winW, winH);
            draw();
        } else
            handle(ev.type, ev.windowX, ev.windowY);
    }
    scripted.erase(scripted.begin(),
                   scripted.begin() + int(consumed));
    if (scriptedMode && !chosen && !quit) quit = true; // without locking up
    while (!chosen && !quit) {
        SDL_Event e;
        if (!SDL_WaitEvent(&e)) break;
        if (e.type == SDL_QUIT) quit = true;
        else if (e.type == SDL_KEYDOWN) {
            if (e.key.keysym.sym == SDLK_q &&
                (e.key.keysym.mod & KMOD_CTRL))
                quit = true;
            else if (e.key.keysym.sym == SDLK_DOWN)
                handle(UiEventType::KeyDown, 0, 0);
            else if (e.key.keysym.sym == SDLK_UP)
                handle(UiEventType::KeyUp, 0, 0);
            else if (e.key.keysym.sym == SDLK_RETURN ||
                     e.key.keysym.sym == SDLK_KP_ENTER)
                handle(UiEventType::KeyEnter, 0, 0);
            else if (e.key.keysym.sym == SDLK_SPACE)
                handle(UiEventType::KeySpace, 0, 0);
            else if (e.key.keysym.sym == SDLK_ESCAPE)
                handle(UiEventType::KeyEscape, 0, 0);
        } else if (e.type == SDL_MOUSEMOTION)
            handle(UiEventType::MouseMove, e.motion.x, e.motion.y);
        else if (e.type == SDL_MOUSEBUTTONDOWN &&
                 e.button.button == SDL_BUTTON_LEFT)
            handle(UiEventType::MouseDownLeft, e.button.x, e.button.y);
        else if (e.type == SDL_WINDOWEVENT &&
                 (e.window.event == SDL_WINDOWEVENT_RESIZED ||
                  e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)) {
            winW = e.window.data1; winH = e.window.data2;
            draw();
        }
    }
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    if (quit) std::cout << "LANGUAGE_SELECTOR quit=1\n";
    return chosen;
}

int main(int argc, char** argv) {
    try {
        std::string gameDir = ".", stateDir, script = "DATE";
        std::string language, translationDir;
        bool scriptGiven = false;
        std::string eventsPath, capturePrefix;
        int loadSlot = -1;
        size_t maxFrames = 0;
        bool noAudio = false;
        std::string soundfontPath; // empty = auto-detection
        std::string timbreName;    // empty = auto
        bool fullscreen = false, integerScale = false, muted = false;
        bool forceSelector = false, noSelector = false;
        int userVolume = 100;
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            auto need = [&](const char* opt) -> std::string {
                if (i + 1 >= argc)
                    throw std::runtime_error(std::string("missing value for ") + opt);
                return argv[++i];
            };
            if (a == "--help" || a == "-h") { usage(); return 0; }
            else if (a == "--version") { std::cout << "truelove " << kVersion << "\n"; return 0; }
            else if (a == "--game-dir") gameDir = need("--game-dir");
            else if (a == "--state-dir") stateDir = need("--state-dir");
            else if (a == "--script") { script = need("--script"); scriptGiven = true; }
            else if (a == "--language") language = need("--language");
            else if (a == "--translation-dir")
                translationDir = need("--translation-dir");
            else if (a == "--load-slot") loadSlot = std::stoi(need("--load-slot"));
            else if (a == "--events") eventsPath = need("--events");
            else if (a == "--capture-prefix") capturePrefix = need("--capture-prefix");
            else if (a == "--max-frames") maxFrames = std::stoul(need("--max-frames"));
            else if (a == "--no-audio") noAudio = true;
            else if (a == "--fullscreen") fullscreen = true;
            else if (a == "--integer-scale") integerScale = true;
            else if (a == "--mute") muted = true;
            else if (a == "--selector") forceSelector = true;
            else if (a == "--no-selector") noSelector = true;
            else if (a == "--volume") userVolume = std::stoi(need("--volume"));
            else if (a == "--soundfont") soundfontPath = need("--soundfont");
            else if (a == "--timbre") timbreName = need("--timbre");
            else throw std::runtime_error("unknown option: " + a +
                                          " (see --help)");
        }
        if (script != "DATE" && script != "DATG")
            throw std::runtime_error("--script must be DATE or DATG, not " + script);
        // Language (section 46): en = original DATE, de = DATG, pt-br =
        // the user's translated DATE, referenced without overwriting
        // the original (the translation installer renames files;
        // here nothing is renamed or copied).
        if (!language.empty() && language != "en" && language != "de" &&
            language != "pt-br")
            throw std::runtime_error(
                "--language must be en, de or pt-br, not " + language);
        if (scriptGiven && !language.empty() &&
            ((language == "de") != (script == "DATG") ||
             language == "pt-br"))
            throw std::runtime_error(
                "--script and --language conflict; use only one");
        if (language == "de") script = "DATG";
        if (forceSelector && noSelector)
            throw std::runtime_error(
                "--selector and --no-selector conflict");
        if (userVolume < 0 || userVolume > 100)
            throw std::runtime_error("--volume must be between 0 and 100");
        if (loadSlot < -1 || loadSlot > 8)
            throw std::runtime_error("--load-slot must be between 0 and 8");
        if (stateDir.empty()) stateDir = defaultStateDir();
        // Double-click (Windows) or extracted zip: without --game-dir,
        // the player's legitimate files may be in the current
        // folder, in gamefiles/ next to the executable, or in the executable's
        // folder. Only replaces the "." default when it has no
        // DATE/DATG and a candidate does.
        if (gameDir == "." && !fs::exists("DATE") &&
            !fs::exists("DATG")) {
            std::vector<fs::path> candidates = {fs::path("gamefiles")};
            const std::string base = exeBaseDir();
            if (!base.empty()) {
                candidates.push_back(fs::path(base) / "gamefiles");
                candidates.push_back(fs::path(base));
            }
            for (const auto& cand : candidates) {
                if (fs::exists(cand / "DATE") ||
                    fs::exists(cand / "DATG")) {
                    gameDir = cand.string();
                    break;
                }
            }
        }

        int winW = 1280, winH = 800;
        std::vector<UiEvent> scripted;
        if (!eventsPath.empty())
            scripted = readEvents(eventsPath, winW, winH);

        // Available languages (section 47): en/de are the originals,
        // pt-br is the Datebr from lang/pt-br-propria/ when present
        // (section 55), otherwise the one from lang/pt-br/ (or the pointed folder).
        // Only what exists enters the selector.
        const PtBrSearch ptbr = findPtBr(gameDir, translationDir);
        std::vector<LangOption> options;
        const std::string enPath =
            (fs::path(gameDir) / "DATE").string();
        const std::string dePath =
            (fs::path(gameDir) / "DATG").string();
        if (fs::exists(enPath))
            options.push_back({"en", "English", enPath});
        if (!ptbr.found.empty() && !ptbr.identicalToOriginal)
            options.push_back(
                {"pt-br", "Portugu\xeas (BR)", ptbr.found});
        if (fs::exists(dePath))
            options.push_back({"de", "Deutsch", dePath});
        auto findOption = [&](const std::string& code) -> int {
            for (size_t i = 0; i < options.size(); ++i)
                if (options[i].code == code) return int(i);
            return -1;
        };

        std::string chosenCode = language;
        if (chosenCode.empty() && scriptGiven)
            chosenCode = script == "DATG" ? "de" : "en";
        const bool showSelector = !noSelector && language.empty() &&
            !scriptGiven && (forceSelector || eventsPath.empty());
        if (showSelector && !options.empty()) {
            std::error_code ec;
            fs::create_directories(stateDir, ec);
            int selected = findOption(rememberedLanguage(stateDir));
            if (selected < 0) selected = 0;
            const auto picked = runLanguageSelector(
                options, selected, winW, winH, fullscreen,
                integerScale, capturePrefix, scripted);
            if (!picked) return 0;
            chosenCode = options[size_t(*picked)].code;
        }
        if (chosenCode.empty()) {
            // Automation without selector: last saved choice, otherwise en.
            chosenCode = rememberedLanguage(stateDir);
            if (findOption(chosenCode) < 0) chosenCode = "en";
        }
        if (chosenCode == "pt-br" && findOption("pt-br") < 0) {
            if (ptbr.identicalToOriginal)
                std::cerr << "the file in " << ptbr.found
                          << " is identical to the original DATE (English), "
                             "it is not the translation.\nCheck "
                             "--translation-dir; if the folder is in the "
                             "\"back to original\" state, the translated file "
                             "is Datebr.\n";
            else {
                std::cerr << "PT-BR translation not found: looked for "
                             "Datebr/datebr/Date/DATE in ";
                for (size_t i = 0; i < ptbr.dirs.size(); ++i)
                    std::cerr << (i ? ", " : "") << ptbr.dirs[i];
                std::cerr << ".\nPut it in lang/pt-br-propria/Datebr "
                             "or lang/pt-br/Datebr in the game folder "
                             "or point --translation-dir at it. English "
                             "remains available without --language.\n";
            }
            return 2;
        }
        std::string scriptPath;
        const int chosenIdx = findOption(chosenCode);
        if (chosenIdx >= 0) scriptPath = options[size_t(chosenIdx)].path;
        else
            scriptPath = (fs::path(gameDir) / script).string();
        rememberLanguage(stateDir, chosenCode);
        std::cout << "LANGUAGE_SELECTED code=" << chosenCode
                  << " path=" << scriptPath << "\n";
        if (chosenCode == "pt-br")
            std::cout << "language: pt-br, translated script in "
                      << scriptPath << " (original untouched)\n";
        const std::string mrsPath = (fs::path(gameDir) / "MRS").string();
        const std::string midiPath = (fs::path(gameDir) / "MIDI").string();
        const std::string effPath = (fs::path(gameDir) / "EFF").string();
        std::vector<std::string> missing;
        for (const std::string& p : {scriptPath, mrsPath, midiPath, effPath})
            if (!fs::exists(p)) missing.push_back(p);
        if (!missing.empty()) {
            std::cerr << "game files not found:\n";
            for (const auto& p : missing) std::cerr << "  " << p << "\n";
            std::cerr << "point --game-dir at the game folder "
                         "(DATE/DATG/MRS/MIDI/EFF/SAVE/END).\n";
            return 2;
        }

        const auto [savePath, endPath] = initState(gameDir, stateDir);
        std::cout << "TrueLove: script=" << scriptPath
                  << " state=" << stateDir << "\n";

        DatScript mainScript = readDatScript(scriptPath, "MAIN.DAT");
        ScriptVM vm(mainScript); // member entry, like the loader
        vm.setCurrentMemberName("MAIN");
        vm.setMemberLoader([scriptPath](const std::string& name)
                               -> std::optional<DatScript> {
            for (const std::string& c : {name + ".DAT", name}) {
                try { return readDatScript(scriptPath, c); }
                catch (const std::exception&) {}
            }
            return std::nullopt;
        });
        SaveService service(savePath, endPath);
        vm.setSaveSlotLoader([&](uint8_t s) { return service.loadSlot(s); });
        vm.setSaveSlotWriter([&](uint8_t s, const SaveGameSlot& snap) {
            return service.storeSlot(s, snap);
        });
        vm.setEndLoader([&](std::array<uint8_t, 256>& b) {
            return service.loadEnd(b);
        });
        vm.setEndWriter([&](const std::array<uint8_t, 256>& b) {
            return service.storeEnd(b);
        });
        if (loadSlot >= 0) {
            auto loaded = service.loadSlot(uint8_t(loadSlot));
            if (!loaded)
                throw std::runtime_error("slot " + std::to_string(loadSlot) +
                                         " empty or invalid in " + savePath);
            VmStep r = vm.loadSavedSlot(*loaded, uint8_t(loadSlot));
            std::cout << r.detail << "\n";
            if (r.kind == VmStepKind::Error) return 1;
        }

        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0)
            throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
        SDL_Window* win = SDL_CreateWindow(
            "TrueLove", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
            winW, winH, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI |
                        (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
        if (!win)
            throw std::runtime_error(std::string("SDL_CreateWindow: ") +
                                     SDL_GetError());
        SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        if (!ren)
            throw std::runtime_error(std::string("SDL_CreateRenderer: ") +
                                     SDL_GetError());

        auto resources = std::make_shared<ResourceService>(
            ResourceService::Archives{mrsPath, midiPath, effPath, scriptPath});
        RenderService renderer(resources);
        renderer.setPortuguese(chosenCode == "pt-br");
        AudioService audio(resources);
#ifdef _WIN32
        // Windows: no libfluidsynth or soundfont in the package; the
        // default timbre is the core's tuned FM/OPL (same
        // decision as the consoles). --timbre and TRUELOVE_TIMBRE
        // can still choose another.
        if (timbreName.empty() &&
            !(std::getenv("TRUELOVE_TIMBRE") &&
              *std::getenv("TRUELOVE_TIMBRE")))
            timbreName = "fm-opl";
#endif
        if (!soundfontPath.empty())
            audio.setSoundfontOverride(soundfontPath);
        if (!timbreName.empty() && !audio.setTimbre(timbreName))
            throw std::runtime_error(
                "--timbre must be auto|soundfont|modelo|fm-opl, not " +
                timbreName);
        SDL_Texture* frameTex = SDL_CreateTexture(
            ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
            kGameW, kGameH);
        if (!frameTex)
            throw std::runtime_error(std::string("SDL_CreateTexture: ") +
                                     SDL_GetError());

        bool mixerOpen = false;
#ifdef HAVE_SDL_MIXER
        Mix_Chunk* effectChunk = nullptr;
        // Streaming BGM (§62): music hook consuming the
        // growing buffer; musicPending only until the first chunk
        // (first-sound log), not until the whole track.
        MusicPlayer musicPlayer;
        bool musicPending = false;
        uint64_t musicRenderStartMs = 0;
        if (!noAudio) {
            mixerOpen = Mix_OpenAudio(kAudioRate, AUDIO_S16SYS, 1, 1024) == 0;
            if (mixerOpen) {
                Mix_AllocateChannels(2);
                musicPlayer.attach(&audio, userVolume / 100.0, muted);
            }
        }
        std::cout << "audio: " << (noAudio ? "off (--no-audio)"
                                   : mixerOpen ? "SDL2_mixer, BGM "
                                                 "streaming + effects"
                                               : "unavailable, silent")
                  << (noAudio ? "" : ("; timbre " +
                                      audio.soundfontStatus()))
                  << "\n";
#else
        std::cout << "audio: silent (build without SDL2_mixer)\n";
        (void)noAudio;
#endif
        if (!noAudio) vm.setAudioEnable(true, true);

        UiService ui(vm);
        ui.setLogger([](const std::string& l) { std::cout << l << "\n"; });
        ui.setWaitOnClickTargets(true);
        ui.setStepGate([&](const VmStep&) {
            return renderer.pendingOp() >= 0;
        });
        ui.setStepObserver([&](const VmStep& step, const ScriptVM& vmRef) {
            for (const auto& line : renderer.observeStep(step, vmRef))
                std::cout << line << "\n";
            for (const auto& line : audio.observeStep(step))
                std::cout << line << "\n";
#ifdef HAVE_SDL_MIXER
            if (mixerOpen && step.audio && step.audio->enabled) {
                const AudioKind k = step.audio->kind;
                if (k == AudioKind::MidiStop ||
                    (k == AudioKind::MidiLoad && !step.audio->playNow)) {
                    musicPlayer.stop();
                    audio.cancelMusicStream();
                    musicPending = false;
                } else if (k == AudioKind::MidiSetVolume) {
                    musicPlayer.setVolumeGain(audio.volume() / 1000.0);
                } else if (k == AudioKind::MidiPlay ||
                           (k == AudioKind::MidiLoad &&
                            step.audio->playNow)) {
                    // Streaming BGM (§62): the chunked render
                    // goes to a background thread and the music hook
                    // plays the first chunk as soon as it exists,
                    // without waiting for the whole track and without queued
                    // chunks (no seam). VM, drawing and
                    // effects (channel 1) continue during the render.
                    musicPlayer.stop();
                    audio.startMusicStream();
                    musicPlayer.play(audio.volume() / 1000.0);
                    musicPending = true;
                    musicRenderStartMs = SDL_GetTicks64();
                    std::cout << "AUDIO_BACKEND music_render_start name="
                              << audio.musicName() << " duration_s="
                              << int(audio.musicDurationSec())
                              << " backend=" << audio.backendName()
                              << " async=1 stream=1\n";
                } else if (k == AudioKind::SeStart ||
                           k == AudioKind::WavPlay ||
                           (k == AudioKind::WavLoad && step.audio->playNow)) {
                    bool loop = false;
                    auto pcm = audio.activeEffectPcm(loop);
                    Mix_HaltChannel(1);
                    if (effectChunk) Mix_FreeChunk(effectChunk);
                    effectChunk = chunkFromPcm(pcm);
                    if (effectChunk)
                        Mix_PlayChannel(1, effectChunk, loop ? -1 : 0);
                }
            }
#endif
        });

        int drawW = winW, drawH = winH;
        SDL_GetRendererOutputSize(ren, &drawW, &drawH);
        ui.setViewport(winW, winH, winW ? double(drawW) / winW : 1.0);
        ui.setIntegerScale(integerScale);

        window_shake::State shakeState;
        bool isFullscreen = fullscreen;
        size_t scriptedIdx = 0, frames = 0, captures = 0;
        std::string lastCaptureKey;
        uint64_t scriptedWaitUntil = 0;
        bool done = false;
        while (!done) {
            ++frames;
            if (maxFrames && frames > maxFrames) break;
            if (scriptedIdx < scripted.size() &&
                SDL_GetTicks64() >= scriptedWaitUntil) {
                const UiEvent& sev = scripted[scriptedIdx];
                // The headless script delivers the next event when the
                // VM is waiting for input (or paused for a focus
                // click), not during fade/effect/display wait:
                // injecting everything at 60 fps queued up clicks and the quit
                // arrived before the CG ROOM opened.
                const bool always = sev.type == UiEventType::Resize ||
                    sev.type == UiEventType::FocusLost ||
                    sev.type == UiEventType::FocusGained;
                const bool ready = always ||
                    (renderer.pendingOp() < 0 &&
                     (ui.state() == UiState::WaitingInput ||
                      ui.state() == UiState::Paused ||
                      ui.state() == UiState::Idle));
                if (ready) {
                    ++scriptedIdx;
                    if (sev.type == UiEventType::Tick && sev.windowW > 0)
                        scriptedWaitUntil = SDL_GetTicks64() +
                                            uint64_t(sev.windowW);
                    else
                        pushSdlEvent(sev, win);
                }
            }
            SDL_Event e;
            bool gotEvent = false;
            while (SDL_PollEvent(&e)) {
                gotEvent = true;
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_F11) {
                    shakeState.cancel(); // fullscreen: no shake
                    isFullscreen = !isFullscreen;
                    SDL_SetWindowFullscreen(
                        win, isFullscreen
                                 ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                    continue;
                }
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_m) {
                    muted = !muted;
#ifdef HAVE_SDL_MIXER
                    if (mixerOpen) {
                        musicPlayer.setMuted(muted);
                        Mix_Volume(-1, muted ? 0 : MIX_MAX_VOLUME * userVolume / 100);
                    }
#endif
                    std::cout << "audio: " << (muted ? "muted" : "on") << "\n";
                    continue;
                }
                if (e.type == SDL_KEYDOWN &&
                    e.key.keysym.sym == SDLK_q &&
                    (e.key.keysym.mod & KMOD_CTRL)) {
                    done = true;
                    continue;
                }
                UiEvent ev;
                ev.nowMs = int64_t(SDL_GetTicks64());
                bool forward = true;
                switch (e.type) {
                case SDL_QUIT: ev.type = UiEventType::Quit; break;
                case SDL_MOUSEMOTION:
                    ev.type = UiEventType::MouseMove;
                    ev.windowX = e.motion.x; ev.windowY = e.motion.y;
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    ev.type = e.button.button == SDL_BUTTON_RIGHT
                                  ? UiEventType::MouseDownRight
                                  : UiEventType::MouseDownLeft;
                    ev.windowX = e.button.x; ev.windowY = e.button.y;
                    break;
                case SDL_MOUSEBUTTONUP:
                    ev.type = e.button.button == SDL_BUTTON_RIGHT
                                  ? UiEventType::MouseUpRight
                                  : UiEventType::MouseUpLeft;
                    ev.windowX = e.button.x; ev.windowY = e.button.y;
                    break;
                case SDL_KEYDOWN:
                    ev.type = e.key.keysym.sym == SDLK_RETURN ||
                                      e.key.keysym.sym == SDLK_KP_ENTER
                                  ? UiEventType::KeyEnter
                              : e.key.keysym.sym == SDLK_SPACE
                                  ? UiEventType::KeySpace
                              : e.key.keysym.sym == SDLK_ESCAPE
                                  ? UiEventType::KeyEscape
                              : e.key.keysym.sym == SDLK_UP
                                  ? UiEventType::KeyUp
                              : e.key.keysym.sym == SDLK_DOWN
                                  ? UiEventType::KeyDown
                                  : UiEventType::KeyOther;
                    break;
                case SDL_WINDOWEVENT:
                    if (e.window.event == SDL_WINDOWEVENT_RESIZED ||
                        e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                        ev.type = UiEventType::Resize;
                        ev.windowW = e.window.data1;
                        ev.windowH = e.window.data2;
                        SDL_GetRendererOutputSize(ren, &drawW, &drawH);
                    } else if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
                        ev.type = UiEventType::FocusLost;
                    else if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
                        ev.type = UiEventType::FocusGained;
                    else
                        forward = false;
                    break;
                default: forward = false; break;
                }
                if (forward && renderer.hasPendingWinctxPage() &&
                    ui.state() == UiState::WaitingInput &&
                    (ev.type == UiEventType::MouseDownLeft ||
                     ev.type == UiEventType::KeyEnter ||
                     ev.type == UiEventType::KeySpace)) {
                    for (const auto& line :
                         renderer.advancePendingWinctxPage(&vm))
                        std::cout << line << "\n";
                    forward = false;
                }
                if (forward) ui.handleEvent(ev);
                if (ui.quitRequested()) done = true;
            }
            VmStep r = ui.runUntilWait();
            // Display/effect tick (OnIdle 0x401a30): >17 ms gate
            // inside RenderService; SDL clock only on the interactive
            // host — inspector/sweep use a virtual clock.
            for (const auto& line : renderer.tick(int64_t(SDL_GetTicks64())))
                std::cout << line << "\n";
            // Real 0x3b shake (section 63): applies the tick's
            // offset to the SDL window, clamped to the usable area,
            // exact restoration and no-op in fullscreen/dummy.
            window_shake::applyToWindow(shakeState, win,
                                        renderer.shakeOffset(),
                                        !isFullscreen);
            for (const auto& line : audio.advance(0.016))
                std::cout << line << "\n";
            vm.setPcmBusy(audio.pcmBusy());
#ifdef HAVE_SDL_MIXER
            if (mixerOpen && musicPending) {
                // First chunk available = first sound already
                // coming out of the hook (§62); rendering the rest continues
                // in the background, far ahead of the playback clock.
                if (audio.musicStreamAvailableFrames() > 0) {
                    std::cout << "AUDIO_BACKEND music_loop name="
                              << audio.musicName() << " duration_s="
                              << int(audio.musicDurationSec())
                              << " backend=" << audio.backendName()
                              << " async=1 stream=1 wait_ms="
                              << (SDL_GetTicks64() -
                                  musicRenderStartMs)
                              << " first_frames="
                              << audio.musicStreamAvailableFrames()
                              << "\n";
                    musicPending = false;
                } else if (!audio.musicStreamActive()) {
                    musicPending = false; // discarded (stop/switch)
                }
            }
#endif
            if (!r.uiTrace.empty())
                std::cout << "UI_TRACE " << r.uiTrace << "\n";

            SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
            SDL_RenderClear(ren);
            // Presented frame: in pt-br includes the chart-label
            // overlay (section 56); internal screen untouched.
            const Surface presented = renderer.presentedFrame();
            SDL_UpdateTexture(frameTex, nullptr, presented.px.data(),
                              kGameW * int(sizeof(Rgba)));
            const auto tl = ui.viewport().gameToDrawable(0, 0);
            const auto br = ui.viewport().gameToDrawable(kGameW, kGameH);
            SDL_Rect dst{tl.first, tl.second, br.first - tl.first,
                         br.second - tl.second};
            SDL_RenderCopy(ren, frameTex, nullptr, &dst);
            SDL_RenderPresent(ren);
            SDL_SetWindowTitle(
                win, ("TrueLove — " + vm.currentMemberName()).c_str());

            if (!capturePrefix.empty() &&
                (ui.state() == UiState::WaitingInput ||
                 (ui.state() == UiState::DisplayWait &&
                  renderer.pendingOp() == 0x83 &&
                  (vm.pc() == 0x3b36 || vm.pc() == 0x3b42 || vm.pc() == 0x56b4 || vm.pc() == 0x56ba)))) {
                const std::string key = vm.currentMemberName() + "@" +
                                        std::to_string(vm.pc()) + "@" +
                                        std::to_string(renderer.pendingOp()) +
                                        "@" + std::to_string(renderer.frameHash());
                if (key != lastCaptureKey) {
                    lastCaptureKey = key;
                    char buf[16];
                    std::snprintf(buf, sizeof(buf), "_%03zu_", ++captures);
                    const std::string path = capturePrefix + buf +
                                             vm.currentMemberName() + ".png";
                    const bool ok = renderer.writePng(path);
                    std::cout << "RENDER_CAPTURE path=" << path
                              << " ok=" << (ok ? 1 : 0) << " hash=" << std::hex
                              << renderer.frameHash() << std::dec
                              << " member=" << vm.currentMemberName()
                              << " pc=0x" << std::hex << vm.pc() << std::dec
                              << "\n";
                }
            }
            if (r.kind == VmStepKind::Halted || r.kind == VmStepKind::Error) {
                std::cout << r.detail << "\n";
                done = true;
            }
            // Exhausted events wait for the first chunk of the
            // streaming BGM (§62); explicit quit exits right away, without
            // waiting for the whole track to render.
            bool bgmPending = false;
#ifdef HAVE_SDL_MIXER
            bgmPending = mixerOpen && musicPending;
#endif
            if (!eventsPath.empty() && scriptedIdx >= scripted.size() &&
                SDL_GetTicks64() >= scriptedWaitUntil &&
                renderer.pendingOp() < 0 &&
                !gotEvent && !bgmPending) {
                std::cout << "UI_EVENTS_EXHAUSTED state="
                          << uiStateName(ui.state())
                          << " member=" << vm.currentMemberName() << " pc=0x"
                          << std::hex << vm.pc() << std::dec << "\n";
                done = true;
            }
            if (eventsPath.empty() || bgmPending ||
                renderer.pendingOp() >= 0 ||
                SDL_GetTicks64() < scriptedWaitUntil)
                SDL_Delay(16);
        }

        const auto& rst = renderer.stats();
        std::cout << "RENDER_SUMMARY requests=" << rst.requests
                  << " sprites=" << rst.spriteLoads
                  << " sprite_failures=" << rst.spriteFailures
                  << " texts=" << rst.textsDrawn << " hash=" << std::hex
                  << renderer.frameHash() << std::dec << "\n";
        const auto& ast = audio.stats();
        std::cout << "AUDIO_SUMMARY requests=" << ast.requests
                  << " midi_plays=" << ast.midiPlays
                  << " midi_stops=" << ast.midiStops
                  << " wav_plays=" << ast.wavPlays
                  << " se_starts=" << ast.seStarts
                  << " failures=" << ast.failures
                  << " music=" << (audio.musicName().empty()
                                        ? "-" : audio.musicName())
                  << " playing=" << (audio.musicPlaying() ? 1 : 0) << "\n";
        std::cout << "UI_SUMMARY events=" << ui.eventsHandled()
                  << " ignored=" << ui.eventsIgnored()
                  << " member=" << vm.currentMemberName()
                  << " state=" << uiStateName(ui.state()) << "\n";
        std::cout << "player state in " << stateDir
                  << " (originals untouched)\n";
#ifdef HAVE_SDL_MIXER
        if (mixerOpen) musicPlayer.detach();
        audio.cancelMusicStream();
        if (effectChunk) Mix_FreeChunk(effectChunk);
        if (mixerOpen) Mix_CloseAudio();
#endif
        SDL_DestroyTexture(frameTex);
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}
