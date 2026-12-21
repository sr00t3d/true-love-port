// SDL2 adapter for the UI + rendering layer (Phases G/H).
//
// Real window + real mouse/keyboard events feeding the
// UiService, which delivers to the VM through the same points as the scripted queue.
// The RenderService composes the 640x400 scene (MRS sprites, window, text) and
// this adapter presents the framebuffer as a texture through the Phase G
// letterbox. Without --mrs-archive, it draws only the background + rectangles for the
// collected options (Phase G mode).
//
// Usage:
//   truelove_ui DATE --member MENU.DAT [--load-slot N]
//               [--save-file SAVE] [--save-end END]
//               [--mrs-archive MRS] [--render-capture PREFIX]
//               [--events file] [--max-frames N]
// Without --events: interactive (close with Esc while waiting? no — Esc cancels
// in the poll; close with the window X). With --events: injects the events from the
// file via SDL_PushEvent (window coordinates) and exits when exhausted,
// for headless testing with SDL_VIDEODRIVER=dummy.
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
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

static std::vector<UiEvent> readEvents(const std::string& path, int& w, int& h) {
    std::ifstream f(path);
    if(!f) throw std::runtime_error("could not open --events "+path);
    std::vector<UiEvent> out;
    std::string line;
    while(std::getline(f,line)) {
        const size_t hash=line.find('#');
        if(hash!=std::string::npos) line=line.substr(0,hash);
        std::istringstream iss(line);
        std::string kind; if(!(iss>>kind)) continue;
        UiEvent ev;
        if(kind=="window") { iss>>w>>h; continue; }
        else if(kind=="move"||kind=="click"||kind=="rclick") {
            iss>>ev.windowX>>ev.windowY;
            ev.type=kind=="move"?UiEventType::MouseMove:
                    kind=="click"?UiEventType::MouseDownLeft:UiEventType::MouseDownRight;
        } else if(kind=="key") {
            std::string k; iss>>k;
            ev.type=k=="enter"?UiEventType::KeyEnter:k=="space"?UiEventType::KeySpace:
                    (k=="escape"||k=="esc")?UiEventType::KeyEscape:UiEventType::KeyOther;
        } else if(kind=="resize") { iss>>ev.windowW>>ev.windowH; ev.type=UiEventType::Resize; }
        else if(kind=="focus") { std::string k; iss>>k;
            ev.type=k=="lost"?UiEventType::FocusLost:UiEventType::FocusGained; }
        else if(kind=="quit") ev.type=UiEventType::Quit;
        else if(kind=="tick") { ev.type=UiEventType::Tick; }
        else throw std::runtime_error("unknown event: "+line);
        out.push_back(ev);
    }
    return out;
}

static void pushSdlEvent(const UiEvent& ev, SDL_Window* win) {
    SDL_Event e{};
    switch(ev.type) {
    case UiEventType::MouseMove:
        e.type=SDL_MOUSEMOTION; e.motion.x=ev.windowX; e.motion.y=ev.windowY;
        e.motion.windowID=SDL_GetWindowID(win); break;
    case UiEventType::MouseDownLeft:
    case UiEventType::MouseDownRight:
        e.type=SDL_MOUSEBUTTONDOWN;
        e.button.button=ev.type==UiEventType::MouseDownLeft?SDL_BUTTON_LEFT:SDL_BUTTON_RIGHT;
        e.button.x=ev.windowX; e.button.y=ev.windowY;
        e.button.windowID=SDL_GetWindowID(win); break;
    case UiEventType::KeyEnter: case UiEventType::KeySpace:
    case UiEventType::KeyEscape: case UiEventType::KeyOther:
        e.type=SDL_KEYDOWN;
        e.key.keysym.sym=ev.type==UiEventType::KeyEnter?SDLK_RETURN:
                         ev.type==UiEventType::KeySpace?SDLK_SPACE:
                         ev.type==UiEventType::KeyEscape?SDLK_ESCAPE:SDLK_a;
        e.key.windowID=SDL_GetWindowID(win); break;
    case UiEventType::Resize:
        e.type=SDL_WINDOWEVENT; e.window.event=SDL_WINDOWEVENT_RESIZED;
        e.window.data1=ev.windowW; e.window.data2=ev.windowH;
        e.window.windowID=SDL_GetWindowID(win);
        SDL_SetWindowSize(win, ev.windowW, ev.windowH); break;
    case UiEventType::FocusLost:
        e.type=SDL_WINDOWEVENT; e.window.event=SDL_WINDOWEVENT_FOCUS_LOST;
        e.window.windowID=SDL_GetWindowID(win); break;
    case UiEventType::FocusGained:
        e.type=SDL_WINDOWEVENT; e.window.event=SDL_WINDOWEVENT_FOCUS_GAINED;
        e.window.windowID=SDL_GetWindowID(win); break;
    case UiEventType::Quit:
        e.type=SDL_QUIT; break;
    default:
        return;
    }
    SDL_PushEvent(&e);
}


#ifdef HAVE_SDL_MIXER
// 16-bit mono PCM -> Mix_Chunk via in-memory WAV (as in app_main).
static Mix_Chunk* chunkFromPcm(const std::vector<int16_t>& pcm) {
    if(pcm.empty()) return nullptr;
    std::vector<uint8_t> wav;
    auto put=[&](const void* d,size_t n){
        const auto* c=static_cast<const uint8_t*>(d);
        wav.insert(wav.end(),c,c+n); };
    auto put32=[&](uint32_t v){ uint8_t b[4]={uint8_t(v),
        uint8_t(v>>8),uint8_t(v>>16),uint8_t(v>>24)}; put(b,4); };
    auto put16=[&](uint16_t v){ uint8_t b[2]={uint8_t(v),
        uint8_t(v>>8)}; put(b,2); };
    put("RIFF",4); put32(36+uint32_t(pcm.size()*2));
    put("WAVEfmt ",8); put32(16); put16(1); put16(1);
    put32(kAudioRate); put32(kAudioRate*2); put16(2);
    put16(16); put("data",4);
    put32(uint32_t(pcm.size()*2));
    put(pcm.data(),pcm.size()*2);
    SDL_RWops* rw=SDL_RWFromMem(wav.data(),int(wav.size()));
    return Mix_LoadWAV_RW(rw,1);
}
#endif

int main(int argc, char** argv) {
    try {
        if(argc<4) {
            std::cerr<<"usage: truelove_ui ARCHIVE --member NAME.DAT [--load-slot N] "
                       "[--save-file SAVE] [--save-end END] [--events file] "
                       "[--max-frames N]\n";
            return 2;
        }
        const std::string archive=argv[1];
        std::string member, savePath, endPath, eventsPath, mrsPath, capturePrefix, midiPath, effPath, soundfontPath, timbreName;
        int loadSlot=-1;
        size_t maxFrames=0;
        for(int i=2;i<argc;++i) {
            const std::string a=argv[i];
            if(a=="--member"&&i+1<argc) member=argv[++i];
            else if(a=="--load-slot"&&i+1<argc) loadSlot=std::stoi(argv[++i]);
            else if(a=="--save-file"&&i+1<argc) savePath=argv[++i];
            else if(a=="--save-end"&&i+1<argc) endPath=argv[++i];
            else if(a=="--events"&&i+1<argc) eventsPath=argv[++i];
            else if(a=="--mrs-archive"&&i+1<argc) mrsPath=argv[++i];
            else if(a=="--render-capture"&&i+1<argc) capturePrefix=argv[++i];
            else if(a=="--midi-archive"&&i+1<argc) midiPath=argv[++i];
            else if(a=="--eff-archive"&&i+1<argc) effPath=argv[++i];
            else if(a=="--soundfont"&&i+1<argc) soundfontPath=argv[++i];
            else if(a=="--timbre"&&i+1<argc) timbreName=argv[++i];
            else if(a=="--max-frames"&&i+1<argc) maxFrames=std::stoul(argv[++i]);
            else throw std::runtime_error("unknown option: "+a);
        }
        DatScript script=readDatScript(archive, member);
        ScriptVM vm(script);
        std::string initial=member;
        if(initial.size()>4 && initial.substr(initial.size()-4)==".DAT")
            initial=initial.substr(0,initial.size()-4);
        vm.setCurrentMemberName(initial);
        vm.setMemberLoader([archive](const std::string& name)
                               -> std::optional<DatScript> {
            for(const std::string& c : {name+".DAT", name}) {
                try { return readDatScript(archive,c); }
                catch(const std::exception&) {}
            }
            return std::nullopt;
        });
        std::optional<SaveService> service;
        if(!savePath.empty() || !endPath.empty()) {
            service.emplace(savePath,endPath);
            if(!savePath.empty()) {
                vm.setSaveSlotLoader([&](uint8_t s){ return service->loadSlot(s); });
                vm.setSaveSlotWriter([&](uint8_t s,const SaveGameSlot& snap){
                    return service->storeSlot(s,snap); });
            }
            if(!endPath.empty()) {
                vm.setEndLoader([&](std::array<uint8_t,256>& b){
                    return service->loadEnd(b); });
                vm.setEndWriter([&](const std::array<uint8_t,256>& b){
                    return service->storeEnd(b); });
            }
        }
        if(loadSlot>=0) {
            if(!service) throw std::runtime_error("--load-slot requires --save-file");
            auto loaded=service->loadSlot(uint8_t(loadSlot));
            if(!loaded) throw std::runtime_error("empty or invalid slot");
            VmStep r=vm.loadSavedSlot(*loaded,uint8_t(loadSlot));
            std::cout<<r.detail<<"\n";
            if(r.kind==VmStepKind::Error) return 1;
        }
        int winW=1280, winH=800;
        std::vector<UiEvent> scripted;
        if(!eventsPath.empty()) scripted=readEvents(eventsPath,winW,winH);
        if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO)!=0)
            throw std::runtime_error(std::string("SDL_Init: ")+SDL_GetError());
        SDL_Window* win=SDL_CreateWindow("TrueLove Lab — UI+render (Phases G/H)",
            SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, winW, winH,
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
        if(!win) throw std::runtime_error(std::string("SDL_CreateWindow: ")+SDL_GetError());
        SDL_Renderer* ren=SDL_CreateRenderer(win,-1,SDL_RENDERER_SOFTWARE);
        if(!ren) throw std::runtime_error(std::string("SDL_CreateRenderer: ")+SDL_GetError());
        UiService ui(vm);
        ui.setLogger([](const std::string& l){ std::cout<<l<<"\n"; });
        std::optional<RenderService> renderer;
        std::optional<AudioService> audio;
        SDL_Texture* frameTex=nullptr;
#ifdef HAVE_SDL_MIXER
        Mix_Chunk* effectChunk=nullptr;
        MusicPlayer musicPlayer; // Streaming BGM (§62)
        bool musicPending=false; // until the first chunk (§62)
        uint64_t musicRenderStartMs=0;
        bool mixerOpen=false;
#endif
        if(!midiPath.empty() || !effPath.empty()) {
            auto resources=std::make_shared<ResourceService>(
                ResourceService::Archives{"",midiPath,effPath,""});
            audio.emplace(resources);
            if(!soundfontPath.empty())
                audio->setSoundfontOverride(soundfontPath);
            if(!timbreName.empty() && !audio->setTimbre(timbreName))
                throw std::runtime_error("invalid --timbre: "+timbreName);
            vm.setAudioEnable(true,true);
#ifdef HAVE_SDL_MIXER
            // Real backend: SDL2_mixer presents the AudioService PCM
            // (model timbre; see audio_service.hpp).
            // With SDL_AUDIODRIVER=dummy it is a headless proof with no sound.
            mixerOpen=Mix_OpenAudio(kAudioRate,AUDIO_S16SYS,1,1024)==0;
            if(mixerOpen) {
                Mix_AllocateChannels(2);
                musicPlayer.attach(&*audio,1.0,false);
            }
            std::cout<<"audio on: MIDI="<<(midiPath.empty()?"(none)":midiPath)
                     <<" EFF="<<(effPath.empty()?"(none)":effPath)
                     <<" backend=SDL2_mixer open="<<(mixerOpen?1:0)
                     <<" timbre="<<audio->soundfontStatus()<<"\n";
#else
            std::cout<<"audio on: backend=offline (no SDL2_mixer in the build)"
                     <<" timbre="<<audio->soundfontStatus()<<"\n";
#endif
        }
        if(!mrsPath.empty() || !capturePrefix.empty()) {
            auto resources=std::make_shared<ResourceService>(
                ResourceService::Archives{mrsPath,"","",""});
            renderer.emplace(resources);
            frameTex=SDL_CreateTexture(ren,SDL_PIXELFORMAT_RGBA32,
                SDL_TEXTUREACCESS_STREAMING,kGameW,kGameH);
            if(!frameTex)
                throw std::runtime_error(std::string("SDL_CreateTexture: ")+SDL_GetError());
            std::cout<<"rendering on: MRS="<<(mrsPath.empty()?"(none)":mrsPath)<<"\n";
        }
        ui.setStepObserver([&](const VmStep& step, const ScriptVM& vmRef){
            if(renderer)
                for(const auto& line : renderer->observeStep(step,vmRef))
                    std::cout<<line<<"\n";
            if(audio) {
                for(const auto& line : audio->observeStep(step))
                    std::cout<<line<<"\n";
#ifdef HAVE_SDL_MIXER
                if(mixerOpen && step.audio && step.audio->enabled) {
                    const AudioKind k=step.audio->kind;
                    if(k==AudioKind::MidiStop ||
                       (k==AudioKind::MidiLoad && !step.audio->playNow)) {
                        musicPlayer.stop();
                        audio->cancelMusicStream();
                        musicPending=false;
                    } else if(k==AudioKind::MidiSetVolume) {
                        musicPlayer.setVolumeGain(
                            audio->volume()/1000.0);
                    } else if(k==AudioKind::MidiPlay ||
                              (k==AudioKind::MidiLoad &&
                               step.audio->playNow)) {
                        // Streaming BGM (§62): the hook plays the
                        // first chunk without waiting for the track.
                        musicPlayer.stop();
                        audio->startMusicStream();
                        musicPlayer.play(audio->volume()/1000.0);
                        musicPending=true;
                        musicRenderStartMs=SDL_GetTicks64();
                        std::cout<<"AUDIO_BACKEND music_render_start name="
                                 <<audio->musicName()
                                 <<" backend="<<audio->backendName()
                                 <<" async=1 stream=1\n";
                    } else if(k==AudioKind::SeStart ||
                              k==AudioKind::WavPlay ||
                              (k==AudioKind::WavLoad &&
                               step.audio->playNow)) {
                        bool loop=false;
                        auto pcm=audio->activeEffectPcm(loop);
                        Mix_HaltChannel(1);
                        if(effectChunk) Mix_FreeChunk(effectChunk);
                        effectChunk=chunkFromPcm(pcm);
                        if(effectChunk)
                            Mix_PlayChannel(1,effectChunk,loop?-1:0);
                    }
                }
#endif
            }
        });
        int drawW=winW, drawH=winH;
        SDL_GetRendererOutputSize(ren,&drawW,&drawH);
        ui.setViewport(winW,winH,winW?double(drawW)/winW:1.0);
        ui.setWaitOnClickTargets(true);
        window_shake::State shakeState;
        size_t scriptedIdx=0, frames=0;
        bool done=false;
        while(!done) {
            ++frames;
            if(maxFrames && frames>maxFrames) break;
            // Injects the next file event through the real SDL queue.
            if(scriptedIdx<scripted.size())
                pushSdlEvent(scripted[scriptedIdx++], win);
            SDL_Event e;
            bool gotEvent=false;
            while(SDL_PollEvent(&e)) {
                gotEvent=true;
                UiEvent ev;
                ev.nowMs=int64_t(SDL_GetTicks64());
                bool forward=true;
                switch(e.type) {
                case SDL_QUIT: ev.type=UiEventType::Quit; break;
                case SDL_MOUSEMOTION:
                    ev.type=UiEventType::MouseMove;
                    ev.windowX=e.motion.x; ev.windowY=e.motion.y; break;
                case SDL_MOUSEBUTTONDOWN:
                    ev.type=e.button.button==SDL_BUTTON_RIGHT
                        ? UiEventType::MouseDownRight : UiEventType::MouseDownLeft;
                    ev.windowX=e.button.x; ev.windowY=e.button.y; break;
                case SDL_MOUSEBUTTONUP:
                    ev.type=e.button.button==SDL_BUTTON_RIGHT
                        ? UiEventType::MouseUpRight : UiEventType::MouseUpLeft;
                    ev.windowX=e.button.x; ev.windowY=e.button.y; break;
                case SDL_KEYDOWN:
                    ev.type=e.key.keysym.sym==SDLK_RETURN||e.key.keysym.sym==SDLK_KP_ENTER
                        ? UiEventType::KeyEnter
                        : e.key.keysym.sym==SDLK_SPACE ? UiEventType::KeySpace
                        : e.key.keysym.sym==SDLK_ESCAPE ? UiEventType::KeyEscape
                        : UiEventType::KeyOther;
                    break;
                case SDL_WINDOWEVENT:
                    if(e.window.event==SDL_WINDOWEVENT_RESIZED ||
                       e.window.event==SDL_WINDOWEVENT_SIZE_CHANGED) {
                        ev.type=UiEventType::Resize;
                        ev.windowW=e.window.data1; ev.windowH=e.window.data2;
                        SDL_GetRendererOutputSize(ren,&drawW,&drawH);
                    } else if(e.window.event==SDL_WINDOWEVENT_FOCUS_LOST)
                        ev.type=UiEventType::FocusLost;
                    else if(e.window.event==SDL_WINDOWEVENT_FOCUS_GAINED)
                        ev.type=UiEventType::FocusGained;
                    else forward=false;
                    break;
                default: forward=false; break;
                }
                if(forward) ui.handleEvent(ev);
                if(ui.quitRequested()) done=true;
            }
            VmStep r=ui.runUntilWait();
            if(renderer) {
                for(const auto& line : renderer->tick(int64_t(SDL_GetTicks64())))
                    std::cout<<line<<"\n";
                // 0x3b shake on the SDL window (section 63).
                window_shake::applyToWindow(shakeState, win,
                                            renderer->shakeOffset());
            }
            if(audio) {
                for(const auto& line : audio->advance(0.016))
                    std::cout<<line<<"\n";
                vm.setPcmBusy(audio->pcmBusy());
#ifdef HAVE_SDL_MIXER
                if(mixerOpen && musicPending) {
                    if(audio->musicStreamAvailableFrames()>0) {
                        std::cout<<"AUDIO_BACKEND music_loop name="
                                 <<audio->musicName()
                                 <<" backend="<<audio->backendName()
                                 <<" async=1 stream=1 wait_ms="
                                 <<(SDL_GetTicks64()-musicRenderStartMs)
                                 <<" first_frames="
                                 <<audio->musicStreamAvailableFrames()
                                 <<"\n";
                        musicPending=false;
                    } else if(!audio->musicStreamActive()) {
                        musicPending=false;
                    }
                }
#endif
            }
            if(!r.uiTrace.empty()) std::cout<<"UI_TRACE "<<r.uiTrace<<"\n";
            // Presentation: RenderService framebuffer as a texture
            // in the letterbox rectangle; without a renderer, background + options.
            SDL_SetRenderDrawColor(ren,0,0,0,255);
            SDL_RenderClear(ren);
            if(renderer && frameTex) {
                SDL_UpdateTexture(frameTex,nullptr,renderer->frame().px.data(),
                                  kGameW*int(sizeof(Rgba)));
                const auto tl=ui.viewport().gameToDrawable(0,0);
                const auto br=ui.viewport().gameToDrawable(kGameW,kGameH);
                SDL_Rect dst{tl.first,tl.second,br.first-tl.first,br.second-tl.second};
                SDL_RenderCopy(ren,frameTex,nullptr,&dst);
            } else {
                SDL_SetRenderDrawColor(ren,24,24,32,255);
                SDL_RenderClear(ren);
                SDL_SetRenderDrawColor(ren,120,200,255,255);
                for(const auto& o : ui.choiceOptions()) {
                    const auto tl=ui.viewport().gameToDrawable(o.x,o.y);
                    const auto br=ui.viewport().gameToDrawable(o.x+128,o.y+24);
                    SDL_Rect rect{tl.first,tl.second,br.first-tl.first,br.second-tl.second};
                    SDL_RenderDrawRect(ren,&rect);
                }
            }
            SDL_RenderPresent(ren);
            const std::string title="TrueLove Lab — "+vm.currentMemberName()+
                " pc="+std::to_string(vm.pc())+" "+uiStateName(ui.state())+
                (vm.winctxText().empty()?"":" | "+vm.winctxText());
            SDL_SetWindowTitle(win,title.c_str());
            if(r.kind==VmStepKind::Halted || r.kind==VmStepKind::Error) {
                std::cout<<r.detail<<"\n";
                done=true;
            }
            bool bgmPending=false;
#ifdef HAVE_SDL_MIXER
            bgmPending=mixerOpen && musicPending;
#endif
            if(!eventsPath.empty() && scriptedIdx>=scripted.size() && !gotEvent && !bgmPending) {
                std::cout<<"UI_EVENTS_EXHAUSTED state="<<uiStateName(ui.state())
                         <<" member="<<vm.currentMemberName()
                         <<" pc=0x"<<std::hex<<vm.pc()<<std::dec<<"\n";
                done=true;
            }
            if(eventsPath.empty() || bgmPending) SDL_Delay(16);
        }
        if(renderer) renderer->finishPendingFx();
        if(renderer && !capturePrefix.empty()) {
            const std::string path=capturePrefix+"_final_"+vm.currentMemberName()+".png";
            const bool ok=renderer->writePng(path);
            std::cout<<"RENDER_CAPTURE path="<<path<<" ok="<<(ok?1:0)
                     <<" hash="<<std::hex<<renderer->frameHash()<<std::dec
                     <<" member="<<vm.currentMemberName()<<"\n";
        }
        if(renderer) {
            const auto& st=renderer->stats();
            std::cout<<"RENDER_SUMMARY requests="<<st.requests
                     <<" sprites="<<st.spriteLoads
                     <<" sprite_failures="<<st.spriteFailures
                     <<" group_copies="<<st.groupCopies
                     <<" rectangles="<<st.rectangles
                     <<" texts="<<st.textsDrawn
                     <<" hash="<<std::hex<<renderer->frameHash()<<std::dec<<"\n";
        }
        if(audio) {
            const auto& st=audio->stats();
            std::cout<<"AUDIO_SUMMARY requests="<<st.requests
                     <<" midi_loads="<<st.midiLoads
                     <<" midi_plays="<<st.midiPlays
                     <<" midi_stops="<<st.midiStops
                     <<" wav_plays="<<st.wavPlays
                     <<" se_starts="<<st.seStarts
                     <<" failures="<<st.failures
                     <<" music="<<(audio->musicName().empty()?"-":audio->musicName())
                     <<" playing="<<(audio->musicPlaying()?1:0)<<"\n";
        }
        std::cout<<"UI_SUMMARY events="<<ui.eventsHandled()
                 <<" ignored="<<ui.eventsIgnored()
                 <<" parent_pushes="<<ui.parentPushes()
                 <<" member="<<vm.currentMemberName()
                 <<" state="<<uiStateName(ui.state())<<"\n";
#ifdef HAVE_SDL_MIXER
        if(mixerOpen) musicPlayer.detach();
        if(audio) audio->cancelMusicStream();
        if(effectChunk) Mix_FreeChunk(effectChunk);
        if(mixerOpen) Mix_CloseAudio();
#endif
        if(frameTex) SDL_DestroyTexture(frameTex);
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<"\n";
        return 1;
    }
}
