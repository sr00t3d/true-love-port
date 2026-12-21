// Selftest da VM (Fase K): snapshot de pausa, teto de
// profundidade, operando aleatório 0xc000 e evento inválido, com
// scripts sintéticos em memória. Sem SDL, sem arquivos do jogo.
// Blocos 11-24 (frente fixtures): fixture dedicada por
// opcode que estava em "nada"/"fluxo real sem fixture"/"só sweep" na
// matriz docs/coverage.csv, assertando efeito observável (store, PC,
// RenderRequest/AudioRequest emitido, estado WINCTX/janela). Onde o
// pseudo diverge do port (TurnEnd ausente, operandos do 0x9b, modo 0
// do 0x90, opcodes sem modelo), a fixture documenta o comportamento
// ATUAL e o comentário registra o achado — sem inventar semântica.
#include "script_vm.hpp"
#include "ui_service.hpp"
#include "render_service.hpp"
#include "window_shake.hpp"
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

static int failures = 0;
static void check(bool ok, const std::string& name) {
    std::cout << (ok ? "ok " : "FALHA ") << name << "\n";
    if (!ok) ++failures;
}

// Membro sintético: cabeçalho mínimo + bytecode a partir de base.
static DatScript makeScript(const std::vector<uint8_t>& code,
                            const std::vector<uint16_t>& anchors) {
    DatScript s;
    s.bytecodeBase = 16;
    s.logicalBase = 16;
    s.anchors = anchors;
    s.logicalAnchors = anchors;
    s.raw.assign(16, 0);
    s.raw.insert(s.raw.end(), code.begin(), code.end());
    s.logical = s.raw;
    return s;
}

int main() {
    // 1) VAR_ALU_CHAIN com 0xc000|10: primeiro rand() MSVC da seed 1 é
    //    41, 41 % 10 = 1 -> VAR[5] = 1. Corpo: destino u16BE=5,
    //    op 0, operando 0xc00a, terminador 4.
    {
        auto script = makeScript(
            {0x98, 0x06, 0x00, 0x05, 0x00, 0xc0, 0x0a, 0x04, 0xff}, {0});
        ScriptVM vm(script);
        VmStep r = vm.step();
        check(r.kind != VmStepKind::Error && vm.vars()[5] == 1,
              "alu_chain_random_0xc000");
    }
    // 2) WHILE_CMP_JUMP com lhs aleatório 0xc001 (rand()%1=0) == 0,
    //    ação store VAR[7]=9. Cláusula: lhs u16, modo 0, rhs u16,
    //    ação 1, destino 7, valor u16=9.
    {
        auto script = makeScript(
            {0x99, 0x09, 0xc0, 0x01, 0x00, 0x00, 0x00, 0x01, 0x07,
             0x00, 0x09, 0xff},
            {0});
        ScriptVM vm(script);
        VmStep r = vm.step();
        check(r.kind != VmStepKind::Error && vm.vars()[7] == 9,
              "while_cmp_random_0xc000");
    }
    // 3) Módulo zero vira erro explícito, não crash (divisão por zero
    //    no original).
    {
        auto script = makeScript(
            {0x98, 0x06, 0x00, 0x05, 0x00, 0xc0, 0x00, 0x04, 0xff}, {0});
        ScriptVM vm(script);
        VmStep r = vm.step();
        check(r.kind == VmStepKind::Error, "random_modulo_zero_erro");
    }
    // 4) CALL_EVENT recursivo bate no teto de profundidade com erro,
    //    sem crescer sem limite. Âncora 0 aponta para o próprio CALL.
    {
        auto script = makeScript({0x2b, 0x02, 0x00, 0x00, 0xff}, {0});
        ScriptVM vm(script);
        VmStep r;
        size_t steps = 0;
        do {
            r = vm.step();
            ++steps;
        } while (r.kind != VmStepKind::Error &&
                 steps <= ScriptVM::kMaxStackDepth + 2);
        check(r.kind == VmStepKind::Error &&
                  vm.stackDepth() == ScriptVM::kMaxStackDepth,
              "profundidade_maxima_call");
    }
    // 5) Snapshot de pausa: roda 1 instrução, snapshot, roda mais,
    //    restaura e confere PC/stores/rand voltaram; retomar reproduz
    //    o mesmo resultado.
    {
        // VAR[5]=rand chain (acima) depois VAR[6]=rand chain.
        auto script = makeScript(
            {0x98, 0x06, 0x00, 0x05, 0x00, 0xc0, 0x64, 0x04,
             0x98, 0x06, 0x00, 0x06, 0x00, 0xc0, 0x64, 0x04, 0xff},
            {0});
        ScriptVM vm(script);
        vm.step();
        const uint16_t first = vm.vars()[5];
        auto snap = vm.snapshot();
        const size_t pcAtSnap = vm.pc();
        vm.step();
        const uint16_t second = vm.vars()[6];
        vm.restoreSnapshot(snap);
        bool restored = vm.pc() == pcAtSnap && vm.vars()[5] == first &&
                        vm.vars()[6] == 0;
        vm.step();
        check(restored && vm.vars()[6] == second,
              "snapshot_pausa_retomada");
    }
    // 6) Evento inválido na camada de UI: tecla sem semântica e clique
    //    na barra do letterbox são ignorados, VM não avança nem quebra.
    {
        auto script = makeScript({0xff}, {0});
        ScriptVM vm(script);
        UiService ui(vm);
        UiEvent key; key.type = UiEventType::KeyOther;
        UiEvent bar; bar.type = UiEventType::MouseDownLeft;
        // Janela 1600x800: letterbox ocupa 1280 de largura, barra à
        // esquerda; clique em x=10 cai na barra e é ignorado.
        ui.setViewport(1600, 800, 1.0);
        bar.windowX = 10; bar.windowY = 400;
        ui.handleEvent(key);
        ui.handleEvent(bar);
        check(vm.pc() == 16, "evento_invalido_ignorado");
    }
    // 7) Opcodes extraídos do binário: 0x20/0x21/0x22
    //    NOP TurnEnd (handler comum 0x40a6a0).
    {
        auto script = makeScript(
            {0x20, 0x02, 0xaa, 0xbb, 0x21, 0x00, 0x22, 0x01, 0xcc, 0xff},
            {0});
        ScriptVM vm(script);
        bool ok = vm.step().kind == VmStepKind::TurnEnd &&
                  vm.step().kind == VmStepKind::TurnEnd &&
                  vm.step().kind == VmStepKind::TurnEnd;
        check(ok, "nop_reservados_20_21_22");
    }
    // 8) 0x1b WRITE_DATAFILE_STRING: VAR[10]='A', VAR[11]='B' via
    //    ALU chain, depois grava slot 3 count 2 start 10 -> "AB".
    {
        auto script = makeScript(
            {0x98, 0x06, 0x00, 0x0a, 0x00, 0x00, 0x41, 0x04,
             0x98, 0x06, 0x00, 0x0b, 0x00, 0x00, 0x42, 0x04,
             0x1b, 0x03, 0x03, 0x02, 0x0a, 0xff},
            {0});
        ScriptVM vm(script);
        vm.step(); vm.step();
        VmStep r = vm.step();
        check(r.kind == VmStepKind::TurnEnd &&
              vm.datafileRecord(3) == "AB",
              "write_datafile_string_1b");
    }
    // 9) 0x10 arma âncora texto e 0x15 reinstala a lista (UiWait);
    //    0x15 sem âncora é NOP TurnEnd.
    {
        auto script = makeScript(
            {0x10, 0x04, 0x00, 0x01, 0x00, 0x02, 0x15, 0x00, 0xff},
            {0, 0});
        ScriptVM vm(script);
        bool ok = vm.step().kind == VmStepKind::TurnEnd;
        VmStep r = vm.step();
        ok = ok && r.kind == VmStepKind::UiWait &&
             r.detail.find("count=2") != std::string::npos;
        auto script2 = makeScript({0x15, 0x00, 0xff}, {0});
        ScriptVM vm2(script2);
        ok = ok && vm2.step().kind == VmStepKind::TurnEnd;
        check(ok, "anchor_10_restore_15");
    }
    // 10) 0x97 WAV_ARCHIVE_OPEN e 0x9d DISPLAY_SURFACES_ALLOC.
    {
        auto script = makeScript(
            {0x97, 0x03, 'S', 'E', 0x00,
             0x9d, 0x02, 0x04, 0x01,
             0x9d, 0x02, 0x00, 0x00, 0xff},
            {0});
        ScriptVM vm(script);
        bool ok = vm.step().kind == VmStepKind::TurnEnd &&
                  vm.wavArchiveName() == "SE";
        ok = ok && vm.step().kind == VmStepKind::TurnEnd &&
             vm.extraSurfaces() == 4;
        ok = ok && vm.step().kind == VmStepKind::TurnEnd &&
             vm.extraSurfaces() == 0;
        check(ok, "wav_archive_97_surfaces_9d");
    }
    // 11) Render simples: 0x30/0x31/0x34/0x39 TurnEnd; 0x32/0x35/0x3b
    //     Executed (pseudos sem op=-1); 0x3c modo 4 não encerra e
    //     v=0 fica 0, modo 0 encerra e v=0 vira 0xf7.
    {
        auto script = makeScript(
            {0x30,0x00, 0x31,0x00, 0x34,0x00, 0x32,0x00, 0x35,0x00,
             0x39,0x00, 0x3b,0x03,0x05,0xfe,0x03,
             0x3c,0x05,0x04,0x00,0x01,0x02,0x03,
             0x3c,0x05,0x00,0x00,0x0f,0x0f,0x0f, 0xff}, {0});
        ScriptVM vm(script);
        VmStep r = vm.step();
        bool ok = r.kind==VmStepKind::TurnEnd && r.render &&
                  r.render->kind==RenderKind::ClearScreens;
        check(ok, "clear_screens_30");
        r = vm.step();
        ok = r.kind==VmStepKind::TurnEnd && r.render &&
             r.render->kind==RenderKind::ShowBg && r.render->mode==1;
        r = vm.step();
        ok = ok && r.kind==VmStepKind::TurnEnd && r.render &&
             r.render->kind==RenderKind::ShowBg && r.render->mode==0;
        check(ok, "show_bg_31_34");
        r = vm.step();
        ok = r.kind==VmStepKind::Executed && r.render &&
             r.render->kind==RenderKind::PaletteFadeBlack;
        check(ok, "palette_fade_black_32");
        r = vm.step();
        ok = r.kind==VmStepKind::Executed && r.render &&
             r.render->kind==RenderKind::RefreshDisplay;
        check(ok, "refresh_display_35");
        r = vm.step();
        ok = r.kind==VmStepKind::TurnEnd && r.render &&
             r.render->kind==RenderKind::FxRenderPass;
        check(ok, "fx_render_pass_39");
        r = vm.step();
        ok = r.kind==VmStepKind::Executed && r.render &&
             r.render->kind==RenderKind::AnimStart &&
             r.render->mode==5 && r.render->x==-2 && r.render->y==3;
        check(ok, "anim_start_3b");
        r = vm.step();
        ok = r.kind==VmStepKind::Executed && r.render &&
             r.render->kind==RenderKind::FadeCtrl &&
             r.render->mode==4 && r.render->color==0 &&
             r.render->ops[0]==1 && r.render->ops[1]==2 &&
             r.render->ops[2]==3;
        VmStep r2 = vm.step();
        ok = ok && r2.kind==VmStepKind::TurnEnd && r2.render &&
             r2.render->mode==0 && r2.render->color==0xf7;
        check(ok, "fade_ctrl_3c_modos_4_e_0");
    }
    // 12) Sprite e nomes de membro: 0x33 flags&2 traz x/y e camada
    //     flags&1; flags=0 é origem. 0x38/0x16/0xa3/0x84/0x87 emitem
    //     o nome com o RenderKind próprio (0x84/0x87 têm handler de
    //     render; o bloco ui_opcode_unmodeled p/ eles é inalcancável).
    {
        auto script = makeScript(
            {0x33,0x09,'S','P','R',0x00,0x03,0x00,0x0a,0x00,0x14,
             0x33,0x05,'S','P','R',0x00,0x00,
             0x38,0x03,'F','X',0x00, 0x16,0x03,'P','G',0x00,
             0xa3,0x03,'O','V',0x00, 0x84,0x03,'G','P',0x00,
             0x87,0x03,'C','I',0x00, 0xff}, {0});
        ScriptVM vm(script);
        VmStep r = vm.step();
        bool ok = r.kind==VmStepKind::TurnEnd && r.render &&
                  r.render->kind==RenderKind::SpriteLoad &&
                  r.render->name=="SPR" && r.render->flags==3 &&
                  r.render->x==10 && r.render->y==20;
        r = vm.step();
        ok = ok && r.render && r.render->flags==0 &&
             r.render->x==0 && r.render->y==0 &&
             r.detail.find("xy=origem")!=std::string::npos;
        check(ok, "sprite_load_cgr_33");
        const RenderKind kinds[5] = {RenderKind::FxTableLoad,
            RenderKind::ShowPageMember, RenderKind::OverlayMember,
            RenderKind::GroupPageName, RenderKind::ChoiceItemNames};
        const char* names[5] = {"FX","PG","OV","GP","CI"};
        const char* labels[5] = {"fx_table_load_38",
            "show_page_member_16","show_overlay_member_a3",
            "group_page_name_84","choice_item_names_87"};
        for (int i=0;i<5;++i) {
            r = vm.step();
            check(r.kind==VmStepKind::TurnEnd && r.render &&
                  r.render->kind==kinds[i] &&
                  r.render->name==names[i], labels[i]);
        }
    }
    // 13) 0x36 DISPLAY_GROUP_CMD: frame 22 B dereferencia VAR, alinha
    //     op#1/op#5 &~7 e traz extra s1/s2/s3; frame 16 B sem extra.
    {
        auto script = makeScript(
            {0x4c,0x03,0x05,0x00,0x4d,
             0x36,0x16,0x0e,0x0e,0x63,0x01,0x03,0x80,0x05,0x00,0x1e,
             0x00,0x28,0x07,0x00,0xff,0x00,0x3c,
             0x00,0x01,0x00,0x02,0x00,0x03,
             0x36,0x10,0x01,0x02,0x00,0x00,0x08,0x00,0x01,0x00,0x02,
             0x00,0x03,0x04,0x00,0x10,0x00,0x05, 0xff}, {0});
        ScriptVM vm(script);
        vm.step();  // VAR[5]=77
        VmStep r = vm.step();
        bool ok = r.kind==VmStepKind::TurnEnd && r.render &&
                  r.render->kind==RenderKind::DisplayGroup &&
                  r.render->mode==0x0e && r.render->b2==14 &&
                  r.render->b4==7 &&
                  r.render->ops[0]==256 && r.render->ops[1]==77 &&
                  r.render->ops[2]==30 && r.render->ops[3]==40 &&
                  r.render->ops[4]==248 && r.render->ops[5]==60 &&
                  r.render->extra[0]==1 && r.render->extra[1]==2 &&
                  r.render->extra[2]==3;
        r = vm.step();  // sub 1 assíncrono: Executed (bloco 26)
        ok = ok && r.kind==VmStepKind::Executed && r.render &&
             r.render->mode==1 && r.render->ops[0]==8 &&
             r.render->ops[4]==16 && r.render->extra[0]==0;
        check(ok, "display_group_cmd_36_frames_22_e_16");
    }
    // 14) Retângulos e overlay: 0x3a modo 2 cai no secundário e
    //     encerra, modo 3 não encerra; 0x12 h=0x3c fixo com deref;
    //     0xa2 h alinhado >>4<<4; 0xa4 normaliza p/ 0/1; 0xa5 6 u16
    //     + nome; 0x90 modo 1 frame, modo 2 e modo 0 só registram
    //     (ACHADO: no pseudo 0x40d630 modo 0 chama FUN_0040d710 —
    //     geometria/efeitos não modelados no port; fixture documenta
    //     o registro atual).
    {
        auto script = makeScript(
            {0x4c,0x03,0x05,0x00,0x0b,
             0x3a,0x0a,0x09,0x06,0x80,0x05,0x00,0x14,0x00,0x32,0x00,0x28,
             0x3a,0x0a,0x07,0x03,0x00,0x01,0x00,0x02,0x00,0x03,0x00,0x04,
             0x12,0x06,0x80,0x05,0x00,0x14,0x00,0x1e,
             0xa2,0x08,0x00,0x0a,0x00,0x14,0x00,0x1e,0x00,0x35,
             0xa4,0x01,0x02, 0xa4,0x01,0x00,
             0xa5,0x0f,0x00,0x01,0x00,0x02,0x00,0x03,0x00,0x04,0x00,0x05,
             0x00,0x06,'O','V',0x00,
             0x90,0x09,0x01,0x00,0x0a,0x00,0x14,0x00,0x64,0x00,0x50,
             0x90,0x01,0x02, 0x90,0x01,0x00, 0xff}, {0});
        ScriptVM vm(script);
        vm.step();  // VAR[5]=11
        VmStep r = vm.step();
        bool ok = r.kind==VmStepKind::TurnEnd && r.render &&
                  r.render->kind==RenderKind::Rectangle &&
                  r.render->mode==2 && r.render->color==9 &&
                  r.render->flags==1 && r.render->x==11 &&
                  r.render->y==20 && r.render->w==50 &&
                  r.render->h==40 &&
                  vm.rectangleRequestCount()==1 &&
                  vm.rectangleSecondaryCount()==1 &&
                  vm.lastRectangle()[0]==11;
        r = vm.step();
        ok = ok && r.kind==VmStepKind::Executed && r.render &&
             r.render->mode==3 && vm.rectangleRequestCount()==2 &&
             vm.rectangleSecondaryCount()==2;
        check(ok, "page_draw_rectangle_3a_modos_2_e_3");
        r = vm.step();
        ok = r.kind==VmStepKind::TurnEnd && r.render &&
             r.render->kind==RenderKind::CaptureTextBg &&
             r.render->x==11 && r.render->y==20 &&
             r.render->w==30 && r.render->h==0x3c;
        check(ok, "capture_text_bg_12");
        r = vm.step();
        ok = r.kind==VmStepKind::TurnEnd && r.render &&
             r.render->kind==RenderKind::CaptureOverlayBg &&
             r.render->x==10 && r.render->h==48;
        check(ok, "capture_overlay_bg_a2");
        r = vm.step();
        ok = r.kind==VmStepKind::TurnEnd && r.render &&
             r.render->kind==RenderKind::OverlayEnable &&
             r.render->mode==1;
        r = vm.step();
        ok = ok && r.render && r.render->mode==0;
        check(ok, "overlay_enable_a4");
        r = vm.step();
        ok = r.kind==VmStepKind::TurnEnd && r.render &&
             r.render->kind==RenderKind::OverlaySubConfig &&
             r.render->name=="OV" && r.render->ops[0]==1 &&
             r.render->ops[5]==6;
        check(ok, "overlay_sub_config_a5");
        r = vm.step();
        ok = r.kind==VmStepKind::TurnEnd && r.render &&
             r.render->kind==RenderKind::BgFrameCtrl &&
             r.render->mode==1 && r.render->x==10 &&
             r.render->y==20 && r.render->w==100 &&
             r.render->h==80;
        r = vm.step();
        ok = ok && r.kind==VmStepKind::Executed && r.render &&
             r.render->mode==2;
        r = vm.step();
        ok = ok && r.kind==VmStepKind::Executed && r.render &&
             r.render->mode==0;  // achado: 40d710 não modelado
        check(ok, "bg_frame_ctrl_90");
    }
    // 15) 0x18/0x19 LOAD_PAGE: índice + nome, TurnEnd. 0xa6 instala
    //     alvos de clique (modo 4) e selectClickTarget salta.
    {
        auto script = makeScript(
            {0x18,0x05,0x02,'P','G','1',0x00,
             0x19,0x05,0x03,'P','G','2',0x00, 0xff}, {0});
        ScriptVM vm(script);
        VmStep r = vm.step();
        bool ok = r.kind==VmStepKind::TurnEnd && r.pageIndex==2 &&
                  r.contextMember=="PG1";
        check(ok, "load_page_en_18");
        r = vm.step();
        ok = r.kind==VmStepKind::TurnEnd && r.pageIndex==3 &&
             r.contextMember=="PG2";
        check(ok, "load_page_de_19");
        auto script2 = makeScript(
            {0xa6,0x04,0x00,0x00,0x00,0x01,0xff}, {0,6});
        ScriptVM vm2(script2);
        r = vm2.step();
        ok = r.kind==VmStepKind::Executed &&
             vm2.clickJumpTargets()[0]==0 &&
             vm2.clickJumpTargets()[1]==1 &&
             vm2.clickInteractionMode()==4;
        VmStep sel = vm2.selectClickTarget(true);
        ok = ok && sel.kind!=VmStepKind::Error &&
             vm2.pc()==22 && vm2.clickInteractionMode()==0;
        check(ok, "click_jump_targets_a6");
    }
    // 16) Janela/estado: 0x72 fase, 0x73 estilos, 0x76 phone/flush
    //     por FLAG[4], 0x75 cor/timers, 0x80/0x81 flush/redraw por
    //     slot, 0x82 rect com h truncado p/ múltiplo de 0x14,
    //     0x83/0x89 campo 202C, 0x88 bool invertido (pseudo
    //     0x40d590: byte==0 -> 1), 0x8a NOP.
    //     TurnEnd: pseudos de 0x72/0x73/0x75/0x80/0x81/0x82/0x88/0x89
    //     põem op=-1; 0x83 nunca põe (relatorio §28).
    {
        auto script = makeScript(
            {0x72,0x01,0x03, 0x73,0x01,0x09,
             0x76,0x02,'H','I',
             0x4d,0x02,0x04,0x01, 0x76,0x02,'H','I',
             0x75,0x03,0x00,0x05,0x07,
             0x80,0x01,0x02, 0x81,0x01,0x03,
             0x82,0x09,0x00,0x0a,0x00,0x14,0x00,0x64,0x00,0x2d,0x01,
             0x83,0x02,0x12,0x34, 0x89,0x02,0x00,0xff,
             0x88,0x01,0x00, 0x88,0x01,0x01, 0x8a,0x00, 0xff}, {0});
        ScriptVM vm(script);
        vm.enableInputQueueMode();
        VmStep r = vm.step();
        check(r.kind==VmStepKind::TurnEnd && r.turnEnd && vm.windowPhase()==3,
              "window_set_phase_72");
        r = vm.step();
        bool ok = vm.textStyles()[0]==9 && vm.textStyles()[4]==9;
        check(ok, "set_textstyle_all_73");
        r = vm.step();
        ok = vm.winctxActive() && vm.winctxPhoneMode() &&
             vm.winctxText()=="HI" && vm.windowPhase()==0;
        vm.step();  // FLAG[4]=1
        r = vm.step();
        ok = ok && !vm.winctxActive() && vm.textStyles()[0]==0 &&
             vm.textStyles()[4]==0;
        check(ok, "phone_window_soft_76");
        r = vm.step();
        ok = vm.windowColorTimers()[0]==0xf7 &&
             vm.windowColorTimers()[3]==0xf7 &&
             vm.displayTimer()==5 && vm.windowTimers()[2]==7;
        check(ok, "window_colortimer_75");
        r = vm.step();
        ok = r.render && r.render->kind==RenderKind::WindowFlush &&
             r.render->mode==2 && vm.windowFlushCount()==1 &&
             vm.lastWindowFlush()==2;
        check(ok, "winctx_flush_80");
        r = vm.step();
        ok = r.render && r.render->kind==RenderKind::WindowRedraw &&
             r.render->mode==3 && vm.windowRedrawCount()==1 &&
             vm.lastWindowRedraw()==3;
        check(ok, "window_redraw_81");
        r = vm.step();
        ok = r.render && r.render->kind==RenderKind::WindowResize &&
             r.render->x==10 && r.render->y==20 &&
             r.render->w==100 && r.render->h==40 &&
             vm.activeWindow()==1 && vm.windowRects()[1][3]==40;
        check(ok, "window_resize_activate_82");
        r = vm.step();
        ok = r.kind==VmStepKind::Executed &&
             vm.displayField202C()==0x1234;
        check(ok, "set_display_field_202c_83");
        r = vm.step();
        ok = r.kind==VmStepKind::TurnEnd && r.turnEnd &&
             vm.displayField202C()==0xff;
        check(ok, "set_display_field_202c_89");
        r = vm.step();
        ok = vm.groupFlagD0();
        r = vm.step();
        ok = ok && !vm.groupFlagD0();
        check(ok, "group_flag_d0_88");
        const size_t before = vm.pc();
        r = vm.step();
        ok = r.kind==VmStepKind::Executed && vm.pc()==before+2 &&
             !r.render && !r.audio;
        check(ok, "nop_sync_8a");
    }
    // 17) Condicionais e SYSVAR1: 0x40 (SYSVAR2), 0x41 (SYSVAR1),
    //     0x49 liga/desliga bit, 0x43 STAT com sinal, 0x45 FLAG.
    //     TurnEnd nos dois caminhos (relatorio §28).
    {
        // 0x40 branch e fallthrough.
        auto s1 = makeScript(
            {0x48,0x02,0x02,0x10, 0x40,0x04,0x02,0x10,0x00,0x01,0xff},
            {0,10});
        ScriptVM v1(s1); v1.step();
        VmStep r = v1.step();
        bool ok = r.kind==VmStepKind::TurnEnd && r.turnEnd && v1.pc()==26;
        auto s2 = makeScript(
            {0x48,0x02,0x02,0x10, 0x40,0x04,0x02,0x20,0x00,0x01,0xff},
            {0,10});
        ScriptVM v2(s2); v2.step(); r = v2.step();
        ok = ok && v2.pc()==26 && r.detail=="condição falsa";
        // branch pc=16+10=26 e fall pc=16+4+6=26 coincidem; o
        // detail distingue. Refaz branch com âncora distinta:
        auto s3 = makeScript(
            {0x48,0x02,0x02,0x10, 0x40,0x04,0x02,0x10,0x00,0x01,
             0xff,0xff,0xff}, {0,12});
        ScriptVM v3(s3); v3.step(); r = v3.step();
        ok = ok && v3.pc()==28 &&
             r.detail.find("branch")!=std::string::npos;
        check(ok, "if_sysvar2_40");
        // 0x49 + 0x41.
        auto s4 = makeScript(
            {0x49,0x03,0x02,0x10,0x01, 0x49,0x03,0x02,0x10,0x00,
             0x49,0x03,0x02,0x10,0x01, 0x41,0x04,0x02,0x10,0x00,0x01,
             0xff,0xff}, {0,23});
        ScriptVM v4(s4);
        v4.step(); ok = v4.sysvar1()[2]==0x10;
        v4.step(); ok = ok && v4.sysvar1()[2]==0;
        v4.step(); ok = ok && v4.sysvar1()[2]==0x10;
        check(ok, "set_sysvar1_49_liga_desliga");
        r = v4.step();
        ok = v4.pc()==39 &&
             r.detail.find("branch")!=std::string::npos;
        check(ok, "if_sysvar1_41");
        // 0x43 modos e sinal.
        auto s5 = makeScript(
            {0x4b,0x02,0x03,0x0a, 0x43,0x05,0x03,0x00,0x0a,0x00,0x01,
             0xff,0xff}, {0,13});
        ScriptVM v5(s5); v5.step(); r = v5.step();
        ok = v5.pc()==29;  // 10<=10 branch
        auto s6 = makeScript(
            {0x4b,0x02,0x03,0x0a, 0x43,0x05,0x03,0x01,0x09,0x00,0x01,
             0xff}, {0,11});
        ScriptVM v6(s6); v6.step(); r = v6.step();
        ok = ok && v6.pc()==27 && r.detail=="condição falsa";
        auto s7 = makeScript(
            {0x4b,0x02,0x03,0xff, 0x43,0x05,0x03,0x00,0x00,0x00,0x01,
             0xff,0xff}, {0,13});
        ScriptVM v7(s7); v7.step(); r = v7.step();
        ok = ok && v7.stats()[3]==0xff && v7.pc()==29;  // -1<=0
        check(ok, "if_stat_cmp_43");
        // 0x45.
        auto s8 = makeScript(
            {0x4d,0x02,0x02,0x07, 0x45,0x04,0x02,0x07,0x00,0x01,
             0xff,0xff}, {0,12});
        ScriptVM v8(s8); v8.step(); r = v8.step();
        ok = v8.pc()==28;
        auto s9 = makeScript(
            {0x4d,0x02,0x02,0x07, 0x45,0x04,0x02,0x08,0x00,0x01,0xff},
            {0,10});
        ScriptVM v9(s9); v9.step(); r = v9.step();
        ok = ok && v9.pc()==26 && r.detail=="condição falsa";
        check(ok, "if_flag_eq_45");
    }
    // 18) Cadeias: 0x4a define slot 1 (tag 2, 2 bytes requeridos),
    //     0x42 falha sem os bits em SYSVAR2 e salta com eles.
    //     TurnEnd (pseudos 0x40c370/0x40bff0, relatorio §28).
    {
        auto script = makeScript(
            {0x4a,0x06,0x01,0x02,0x02,0x10,0x01,0xff,
             0x42,0x03,0x01,0x00,0x01,
             0x48,0x02,0x02,0x10, 0x48,0x02,0x03,0x01,
             0x42,0x03,0x01,0x00,0x01, 0xff,0xff}, {0,28});
        ScriptVM vm(script);
        VmStep r = vm.step();
        bool ok = r.kind==VmStepKind::TurnEnd && r.turnEnd &&
                  r.detail.find("slot=1")!=std::string::npos;
        check(ok, "define_chain_4a");
        r = vm.step();
        ok = vm.pc()==29 && r.detail.find("falhou")!=std::string::npos;
        vm.step(); vm.step();
        r = vm.step();
        ok = ok && vm.pc()==44 &&
             r.detail.find("branch")!=std::string::npos;
        check(ok, "test_chain_42");
    }
    // 19) Stores variados: 0x94 rand determinístico (41%11=8) em
    //     VAR e STAT; 0x95 seletores VAR/STAT/bitset e erros;
    //     0x9a clip-min com deref; 0x9b cópia de bloco + overlap.
    //     TurnEnd: pseudos de 0x94/0x95/0x9a põem op=-1 (§28). 0x9b foi
    //     corrigido na integração: corpo de 4 bytes, body[0]
    //     ignorado, src/dst/count em body[1..3], TurnEnd. 0x95
    //     seletores 0/1 escrevem SYSVAR1/SYSVAR2 (bits de evento
    //     dos itens de escolha, ex. 701 SYSVAR2 200..203).
    {
        auto s1 = makeScript({0x94,0x03,0x01,0x09,0x0a,0xff}, {0});
        ScriptVM v1(s1); VmStep r = v1.step();
        bool ok = r.kind==VmStepKind::TurnEnd && r.turnEnd && v1.vars()[9]==8;
        auto s2 = makeScript({0x94,0x03,0x00,0x09,0x0a,0xff}, {0});
        ScriptVM v2(s2); v2.step();
        ok = ok && v2.stats()[9]==8;
        check(ok, "var_set_random_94");
        auto s3 = makeScript(
            {0x95,0x06,0x03,0x00,0x0a,0x00,0x03,0x07,
             0x95,0x06,0x02,0x00,0x04,0x00,0x02,0x09,
             0x95,0x06,0x00,0x00,0x08,0x00,0x04,0x01,
             0x95,0x06,0x04,0x00,0x00,0x00,0x01,0x01,
             0x95,0x06,0x03,0x00,0xfe,0x00,0x03,0x01, 0xff}, {0});
        ScriptVM v3(s3);
        v3.step();
        ok = v3.vars()[10]==7 && v3.vars()[11]==7 &&
             v3.vars()[12]==7;
        v3.step();
        ok = ok && v3.stats()[4]==9 && v3.stats()[5]==9;
        r = v3.step();
        ok = ok && r.detail.find("SYSVAR1")!=std::string::npos &&
             v3.sysvar1()[1]==0x0f;
        auto s3c = makeScript(
            {0x95,0x06,0x01,0x00,0xc8,0x00,0x04,0x01,0xff}, {0});
        ScriptVM v3c(s3c); v3c.step();
        ok = ok && v3c.sysvar2()[25]==0x0f;
        r = v3.step();
        ok = ok && r.kind==VmStepKind::Error;
        auto s3b = makeScript(
            {0x95,0x06,0x03,0x00,0xfe,0x00,0x03,0x01,0xff}, {0});
        ScriptVM v3b(s3b); r = v3b.step();
        ok = ok && r.kind==VmStepKind::Error;
        check(ok, "multi_target_write_95");
        auto s4 = makeScript(
            {0x4c,0x03,0x05,0x00,0x6f, 0x9a,0x04,0x80,0x05,0x00,0xde,
             0xff}, {0});
        ScriptVM v4(s4); v4.step(); r = v4.step();
        ok = r.kind==VmStepKind::TurnEnd && r.turnEnd &&
             v4.clipMinX()==111 && v4.clipMinY()==222;
        check(ok, "set_clip_rect_min_9a");
        auto s5 = makeScript(
            {0x4c,0x03,0x01,0x00,0x0b, 0x4c,0x03,0x02,0x00,0x16,
             0x4c,0x03,0x03,0x00,0x21,
             0x9b,0x04,0x00,0x01,0x05,0x03,
             0x9b,0x04,0x00,0x05,0x06,0x02, 0xff}, {0});
        ScriptVM v5(s5);
        v5.step(); v5.step(); v5.step();
        r = v5.step();
        ok = r.kind==VmStepKind::TurnEnd && v5.vars()[5]==11 &&
             v5.vars()[6]==22 && v5.vars()[7]==33;
        r = v5.step();  // overlap p/ frente: VAR[7] relê VAR[6] novo
        ok = ok && v5.vars()[6]==11 && v5.vars()[7]==11;
        check(ok, "var_block_copy_9b");
    }
    // 20) 0x29 LOOP_JUMP volta ao endereço do 0x14 e limpa a pilha
    //     parental; sem endereço só encerra o turno. 0x2a rand
    //     41%100: modos 0/1 saltam, modo 2 não.
    {
        auto s1 = makeScript({0x14,0x00,0x29,0x00,0xff}, {0});
        ScriptVM v1(s1);
        v1.step();
        bool ok = v1.loopPcA()==16;
        v1.pushParentContextReturn(20);
        VmStep r = v1.step();
        ok = ok && r.kind==VmStepKind::TurnEnd && v1.pc()==16 &&
             v1.parentDepth()==0;
        auto s2 = makeScript({0x29,0x00,0xff}, {0});
        ScriptVM v2(s2); r = v2.step();
        ok = ok && r.kind==VmStepKind::TurnEnd && v2.pc()==18;
        check(ok, "loop_jump_29");
        auto mk = [](uint8_t mode, uint8_t thr) {
            return makeScript(
                {0x2a,0x05,0x64,mode,thr,0x00,0x01,0xff,0xff,0xff},
                {0,10});
        };
        ScriptVM va(mk(0,50)); r = va.step();
        ok = va.pc()==26;  // 41<50 branch p/ âncora 1 (16+10)
        ScriptVM vb(mk(1,41)); r = vb.step();
        ok = ok && vb.pc()==26;  // 41==41
        ScriptVM vc(mk(2,50)); r = vc.step();
        ok = ok && vc.pc()==23 &&
             r.detail.find("falso")!=std::string::npos;  // 41>50 não
        check(ok, "if_random_cmp_jump_2a");
    }
    // 21) 0x62 PLAY_MIDI: gate FLAG[7]/FLAG[10] no AudioRequest.
    {
        auto script = makeScript(
            {0x62,0x00, 0x62,0x00, 0x4d,0x02,0x0a,0x01, 0x62,0x00,
             0xff}, {0});
        ScriptVM vm(script);
        VmStep r = vm.step();
        bool ok = r.kind==VmStepKind::TurnEnd && r.audio &&
                  r.audio->kind==AudioKind::MidiPlay &&
                  !r.audio->enabled;
        vm.setAudioEnable(true,false);
        r = vm.step();
        ok = ok && r.audio && r.audio->enabled;
        vm.step();  // FLAG[10]=1 suprime
        r = vm.step();
        ok = ok && r.audio && !r.audio->enabled;
        check(ok, "play_midi_62_gate");
    }
    // 22) Caminhos não-0xc000 do 0x98/0x99: ALU com produto/soma/
    //     divisão/deref/op8 e WHILE com jump, cláusula falsa e
    //     encadeamento de cláusulas.
    {
        auto s1 = makeScript(
            {0x98,0x0c,0x00,0x05,0x00,0x00,0x0a,0x02,0x00,0x03,
             0x01,0x00,0x04,0x04,
             0x4c,0x03,0x06,0x00,0x14,
             0x98,0x09,0x00,0x07,0x00,0x80,0x06,0x03,0x00,0x04,0x04,
             0x98,0x06,0x00,0x08,0x08,0x00,0x09,0x04, 0xff}, {0});
        ScriptVM v1(s1);
        v1.step();
        bool ok = v1.vars()[5]==26;  // 10*3-4
        v1.step(); v1.step();
        ok = ok && v1.vars()[7]==5;  // VAR[6]=20, 20/4
        v1.step();
        ok = ok && v1.vars()[8]==9;  // op8 = op0
        check(ok, "alu_chain_98_sem_c000");
        auto s2 = makeScript(
            {0x4c,0x03,0x05,0x00,0x05,
             0x99,0x08,0x80,0x05,0x01,0x00,0x0a,0x00,0x00,0x01,
             0xff,0xff}, {0,15});
        ScriptVM v2(s2); v2.step(); VmStep r = v2.step();
        ok = v2.pc()==31;  // VAR[5]=5<10 jump âncora 1 (16+15)
        auto s3 = makeScript(
            {0x99,0x08,0x00,0x05,0x00,0x00,0x06,0x00,0x00,0x01,0xff},
            {0,10});
        ScriptVM v3(s3); r = v3.step();
        ok = ok && v3.pc()==26 &&
             r.detail.find("falsa")!=std::string::npos;
        auto s4 = makeScript(
            {0x99,0x0f,0x00,0x05,0x00,0x00,0x05,0x02,
             0x00,0x06,0x05,0x00,0x07,0x01,0x08,0x00,0x63,0xff}, {0});
        ScriptVM v4(s4); r = v4.step();
        ok = ok && v4.vars()[8]==99;
        check(ok, "while_cmp_99_sem_c000");
    }
    // 23) 0xa0 arma âncora overlay e 0x15 reinstala com count de
    //     1 byte (camada overlay), completando os 9 opcodes da
    //     rodada anterior (0x10 já estava no bloco 9).
    {
        auto script = makeScript(
            {0xa0,0x04,0x00,0x01,0x03,0x00, 0x15,0x00, 0xff},
            {0,0});
        ScriptVM vm(script);
        bool ok = vm.step().kind==VmStepKind::TurnEnd;
        VmStep r = vm.step();
        ok = ok && r.kind==VmStepKind::UiWait &&
             r.detail.find("count=3")!=std::string::npos &&
             r.detail.find("camada=overlay")!=std::string::npos;
        check(ok, "anchor_a0_restore_15_overlay");
    }
    // 24) Fase 1: os 7 opcodes antes sem modelo, agora com
    //     semântica do binário (pseudos_parciais.md §8) e efeito
    //     observável por opcode.
    {
        // 0x1a triplet no WINCTX-texto.
        ScriptVM v1(makeScript({0x1a,0x03,0x05,0x07,0x09,0xff},{0}));
        v1.enableInputQueueMode();
        VmStep r=v1.step();
        check(r.kind==VmStepKind::TurnEnd && v1.pc()==21 &&
              v1.textTriplet()==std::array<uint8_t,3>{5,7,9} &&
              r.uiTrace.find("window_click_result")!=std::string::npos,
              "window_click_result_1a");
        // 0x85 enable + flush do desenhado (0x80 marca +0x2c).
        ScriptVM v2(makeScript({0x80,0x01,0x02, 0x85,0x02,0x00,0x02,
                                0x85,0x02,0x01,0x02, 0xff},{0}));
        bool ok=v2.step().kind==VmStepKind::TurnEnd && v2.windowDrawn(2);
        r=v2.step();
        ok=ok && v2.windowEnable(2) && !v2.windowDrawn(2) &&
           r.detail.find("flush=1")!=std::string::npos;
        v2.step();
        check(ok && !v2.windowEnable(2), "window_enable_85_flush");
        // 0x86 layout x/y/modo por slot, operandos crus.
        ScriptVM v3(makeScript({0x86,0x06,0x01,0x00,0x00,0xc8,0x03,0x02,
                                0xff},{0}));
        v3.enableInputQueueMode(); r=v3.step();
        check(v3.choiceLayout(2)==std::array<int,3>{256,200,3} &&
              r.uiTrace.find("choice_layout")!=std::string::npos,
              "choice_layout_86");
        // 0xa7 dentro salta p/ âncora, fora avança; origem do 0xac
        // desloca o lo (x0=10, origem 4 -> lo=6; mouse 7 dentro).
        auto codeA7=std::vector<uint8_t>{0xac,0x02,0x04,0x00,
            0xa7,0x0a,0x00,0x0a,0x00,0x0a,0x00,0x64,0x00,0x64,0x00,0x01,
            0xff,0xff};
        ScriptVM v4(makeScript(codeA7,{0,14}));
        v4.setMousePos(7,50); v4.step(); r=v4.step();
        ok=r.kind==VmStepKind::TurnEnd && r.uiMatch && v4.pc()==30;
        ScriptVM v5(makeScript(codeA7,{0,14}));
        v5.setMousePos(6,50); v5.step(); r=v5.step();
        check(ok && !r.uiMatch && v5.pc()==32, "mouse_in_rect_a7");
        // 0xa8 pedido de carga de cursores.
        ScriptVM v6(makeScript({0xa8,0x07,0x02,0x04,'C','M','K',0x00,
                                0xff},{0}));
        r=v6.step();
        check(r.kind==VmStepKind::TurnEnd && v6.cursorLoadName()=="CMK" &&
              v6.cursorLoadBase()==2 && v6.cursorLoadCount()==4,
              "cursor_load_a8");
        // 0xa9 animado (período p*17) e estático (modo 0).
        ScriptVM v7(makeScript({0xa9,0x05,0x03,0x01,0x04,0x00,0x02,
                                0xa9,0x05,0x05,0x00,0x00,0x00,0x00,
                                0xff},{0}));
        v7.step();
        ok=v7.cursorBase()==3 && v7.cursorCount()==4 &&
           v7.cursorPeriodMs()==34 && v7.cursorFrame()==0;
        v7.step();
        check(ok && v7.cursorBase()==5 && v7.cursorPeriodMs()==-1,
              "cursor_config_a9");
        // 0xaa dead store com deref VAR: VAR[3]=77 via 0x4c.
        ScriptVM v8(makeScript({0x4c,0x03,0x03,0x00,0x4d,
                                0xaa,0x08,0x80,0x03,0x00,0x14,0x01,0x00,
                                0x00,0xc8,0xff},{0}));
        v8.step(); r=v8.step();
        check(r.kind==VmStepKind::TurnEnd &&
              v8.regionBounds2()==std::array<uint16_t,4>{77,20,256,200},
              "region_bounds2_aa");
    }
    // 25) Geometria dos steppers 0x36 (0x4113c0/0x411670): p=5,q=1,
    //     h=288 -> 5 fases; 0x16 bordas->centro, 0x17 centro->bordas;
    //     união das fases cobre todas as linhas (h par).
    {
        bool ok = fxPhaseCount(5, 1) == 5 && fxPhaseCount(4, 1) == 4;
        std::vector<int> seen16(288, 0), seen17(288, 0);
        for (int ph = 0; ph < 5; ++ph) {
            for (int r : fxPhaseRows(0x16, 288, 5, 1, ph)) seen16[r]++;
            for (int r : fxPhaseRows(0x17, 288, 5, 1, ph)) seen17[r]++;
        }
        for (int i = 0; i < 288; ++i)
            ok = ok && seen16[i] == 1 && seen17[i] == 1;
        auto first16 = fxPhaseRows(0x16, 288, 5, 1, 0);
        auto first17 = fxPhaseRows(0x17, 288, 5, 1, 0);
        ok = ok && first16.size() == 58 && first16[0] == 0 &&
             first16[1] == 287 && first17[0] == 144 && first17[1] == 143;
        ok = ok && !fxPhaseRows(0x14, 288, 5, 1, 0).empty();
        check(ok, "fx36_geometria_16_17");
    }
    // 26) 0x36 assíncrono (sub 0x17) não é TurnEnd; síncrono (sub 2)
    //     e dissolve 0x1d são TurnEnd. Frame 22 B / 16 B.
    {
        auto frame = [](uint8_t sub, bool extra) {
            std::vector<uint8_t> c = {0x36, uint8_t(extra ? 22 : 16), sub,
                0, 1, 0,0, 0,0, 2,0, 1,32, 0, 0,8, 0,8};
            if (extra) c.insert(c.end(), {0,4, 0,1, 0,0});
            c.push_back(0xff);
            return c;
        };
        ScriptVM vmA(makeScript(frame(0x17, true), {0}));
        VmStep ra = vmA.step();
        ScriptVM vmB(makeScript(frame(0x02, false), {0}));
        VmStep rb = vmB.step();
        ScriptVM vmC(makeScript(frame(0x1d, true), {0}));
        VmStep rc = vmC.step();
        check(ra.kind == VmStepKind::Executed &&
              rb.kind == VmStepKind::TurnEnd &&
              rc.kind == VmStepKind::TurnEnd &&
              ra.detail.find("b3=1") != std::string::npos,
              "op36_async_vs_sync");
    }
    // 27) Auditoria TurnEnd (§28): ramos condicionais e nunca.
    //     0x90 modo0 submodo8 encerra, submodo0 não; 0x83/0x8a
    //     nunca; 0x76 FLAG[4]!=0 encerra direto.
    {
        auto s1 = makeScript({0x90,0x07,0x00,0x00,0x08,0x00,0x00,0x00,0x00,0xff},{0});
        ScriptVM v1(s1); VmStep r = v1.step();
        bool ok = r.kind==VmStepKind::TurnEnd && r.turnEnd;
        auto s2 = makeScript({0x90,0x07,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xff},{0});
        ScriptVM v2(s2); r = v2.step();
        ok = ok && r.kind==VmStepKind::Executed && !r.turnEnd;
        check(ok, "bg_frame_ctrl_90_modo0_sub8_turnend");
        auto s3 = makeScript({0x83,0x02,0x12,0x34, 0x8a,0x00, 0xff},{0});
        ScriptVM v3(s3); r = v3.step();
        ok = r.kind==VmStepKind::Executed && !r.turnEnd;
        r = v3.step();
        ok = ok && r.kind==VmStepKind::Executed && !r.turnEnd;
        check(ok, "turnend_nunca_83_8a");
        auto s4 = makeScript({0x4d,0x02,0x04,0x01, 0x76,0x02,'H','I',0xff},{0});
        ScriptVM v4(s4); v4.enableInputQueueMode(); v4.step(); r = v4.step();
        check(r.kind==VmStepKind::TurnEnd && r.turnEnd,
              "phone_soft_76_flag4_turnend");
    }
    // 28) Fase 1: geometria exata dos steppers não exercitados
    //     (pseudos_parciais.md §8). p=5,q=1 salvo indicação.
    {
        auto eq=[](std::vector<int> a, std::vector<int> b){ return a==b; };
        bool ok=fxPhaseTotal(1,64,16,0,0,0,0)==9 &&
            eq(fxPhaseRows(1,16,0,0,3),{3,11}) &&
            fxPhaseRows(1,16,0,0,8).empty();
        check(ok,"fx36_sub1_interlace8");
        // 0x14 fase0: blocos k*5, intervalos [k5,k5+1] inclusivos.
        ok=eq(fxPhaseRows(0x14,12,5,1,0),{0,1,5,6,10,11}) &&
           eq(fxPhaseRows(0x14,12,5,1,1),{1,2,6,7,11}) &&
           fxPhaseTotal(0x14,64,12,5,1,0,0)==5;
        check(ok,"fx36_14_linhas_cima_baixo");
        // 0x15 espelho srcY+h-1-idx; srcY=8,h=12: 19,18,14,13,9,8.
        ok=eq(fxPhaseRows(0x15,12,5,1,0,8),{19,18,14,13,9,8}) &&
           eq(fxPhaseRows(0x15,12,5,1,0,0),{11,10,6,5,1,0});
        check(ok,"fx36_15_linhas_baixo_cima");
        ok=eq(fxPhaseCols(0x18,12,5,1,0),{0,1,5,6,10,11}) &&
           eq(fxPhaseCols(0x19,12,5,1,0,8),{19,18,14,13,9,8});
        check(ok,"fx36_18_19_colunas");
        // 0x1a bound w/2=6, blocos 0 e 5: idx 0,1,5 (5<6) e
        // espelhos 11,10,6. 0x1b centro: 6,5 / 7,4 / 11,0.
        ok=eq(fxPhaseCols(0x1a,12,5,1,0),{0,11,1,10,5,6}) &&
           eq(fxPhaseCols(0x1b,12,5,1,0),{6,5,7,4,11,0});
        check(ok,"fx36_1a_1b_colunas_bordas_centro");
        // 0x1c progressivo: total=5/1+(0+12)/5-1=6; fase2 blocos
        // [2,3),[7,8),[12,13) filtrado idx<12.
        ok=fxPhaseTotal(0x1c,64,12,5,1,0,0)==6 &&
           eq(fxPhaseRows(0x1c,12,5,1,0),{0}) &&
           eq(fxPhaseRows(0x1c,12,5,1,2),{2,7});
        check(ok,"fx36_1c_progressivo");
        // 0x1e/0x1f síncronos q=2: fase0 idx 0,1 + espelhos;
        // fase1 idx 4,5 (banda 2,3 fica p/ espelho de outra fase
        // ou nunca, q>1). Total h/2 resp. w/2.
        ok=fxPhaseTotal(0x1e,64,12,5,2,0,0)==6 &&
           eq(fxPhaseRows(0x1e,12,5,2,0),{0,11,1,10}) &&
           eq(fxPhaseRows(0x1e,12,5,2,1),{4,7,5,6}) &&
           eq(fxPhaseCols(0x1f,12,5,2,0),{0,11,1,10});
        check(ok,"fx36_1e_1f_sincronos");
        // 0x20 nunca copia/conclui; p/q zero é div0 no original,
        // vazio no port.
        ok=fxPhaseTotal(0x20,64,12,5,1,0,0)==-1 &&
           fxPhaseRows(0x20,12,5,1,0).empty() &&
           fxPhaseCols(0x20,12,5,1,0).empty() &&
           fxPhaseRows(0x14,12,0,1,0).empty() &&
           fxPhaseRows(0x14,12,5,0,0).empty();
        check(ok,"fx36_20_nunca_conclui");
    }
    // 29) Fase 1: estado final observável no frame por subop
    //     (staging vazia: pixel copiado vira preto alfa 255,
    //     não copiado fica alfa 0). Região/hash assertados.
    {
        auto applySub=[](int sub,int w,int h,int s1,int s2){
            RenderService rs;
            RenderRequest req; req.kind=RenderKind::DisplayGroup;
            req.mode=sub; req.b2=0; req.b3=1; req.b4=0;
            req.ops={0,0,w,h,16,16}; req.extra={s1,s2,0};
            rs.apply(req);
            // Secao 64: fases copiam no tick; finalizar aqui mede o
            // mesmo estado final de antes (assercoes inalteradas).
            rs.finishPendingFx();
            return rs;
        };
        // União completa: 1, 0x14, 0x15, 0x18, 0x19, 0x1a, 0x1b,
        // 0x1c cobrem todo o retângulo 12x12 em (16,16).
        bool ok=true;
        for(int sub:{1,0x14,0x15,0x18,0x19,0x1a,0x1b}){
            RenderService rs=applySub(sub,12,12,4,1);
            for(int y=16;y<28;++y) for(int x=16;x<28;++x)
                ok=ok && rs.frame().at(x,y).a==255;
            ok=ok && rs.frame().at(15,16).a==0 &&
                 rs.frame().at(28,16).a==0;
        }
        check(ok,"fx36_uniao_completa_frame");
        // 0x1c h=12 p=5 q=1: total 6 fases e a última linha
        // nunca copia (bug fiel do total p/q+bound/p-1); com
        // h=64 a união fecha.
        RenderService rsC=applySub(0x1c,12,12,4,1);
        ok=rsC.frame().at(16,26).a==255 && rsC.frame().at(16,27).a==0;
        RenderService rsC2=applySub(0x1c,12,64,4,1);
        ok=ok && rsC2.frame().at(16,79).a==255;
        check(ok,"fx36_1c_ultima_linha_frame");
        // 0x1e/0x1f q=2: as bandas idx e os espelhos fecham a
        // união (a geometria por fase está no bloco 28).
        RenderService rsE=applySub(0x1e,12,12,4,2);
        ok=true;
        for(int y=16;y<28;++y) ok=ok && rsE.frame().at(16,y).a==255;
        RenderService rsF=applySub(0x1f,12,12,4,2);
        for(int x=16;x<28;++x) ok=ok && rsF.frame().at(x,16).a==255;
        check(ok,"fx36_1e_1f_uniao_frame");
        // 0x20: nada copiado, hash = frame vazio.
        RenderService rs20=applySub(0x20,12,12,4,1);
        RenderService rsVazio;
        check(rs20.frameHash()==rsVazio.frameHash() &&
              rs20.frame().at(16,16).a==0,"fx36_20_sem_copia_frame");
    }
    // 30) Fase 2: tick de display/efeito com relógio virtual
    //     (OnIdle 0x401a30 gate >17 ms; 0x406ba0/0x40f4a0).
    {
        // Gate: relógio virtual ancorado em 0 — tick aos 18 ms,
        // +17 não, +18 sim.
        RenderService rs;
        rs.tick(17);
        bool ok = rs.stats().ticks == 0;
        rs.tick(18); rs.tick(35);
        ok = ok && rs.stats().ticks == 1;
        rs.tick(36);
        ok = ok && rs.stats().ticks == 2 && rs.virtualNowMs() == 36;
        check(ok, "tick_gate_17ms");
    }
    {
        // Shake 0x3b count=2 dx=3 dy=-2: offsets -d,+d,-d(c1),+d,
        // -d(c2), restaura e conclui no 6º tick; +0x202c=2/tick.
        RenderService rs;
        RenderRequest req; req.kind = RenderKind::AnimStart;
        req.mode = 2; req.x = 3; req.y = -2;
        rs.apply(req);
        std::vector<std::pair<int,int>> seq;
        for (int i = 0; i < 6; ++i) {
            rs.advanceVirtual(18);
            seq.push_back(rs.shakeOffset());
        }
        bool ok = seq == std::vector<std::pair<int,int>>{
                      {-3,2},{3,-2},{-3,2},{3,-2},{-3,2},{0,0}} &&
                  rs.pendingOp() == -1 && rs.stats().tickConcludes == 1;
        check(ok, "tick_shake_0x3b");
        // count=0 conclui no primeiro tick, sem offset.
        RenderService rs0;
        req.mode = 0; rs0.apply(req); rs0.advanceVirtual(18);
        check(rs0.pendingOp() == -1 &&
              rs0.shakeOffset() == std::pair<int,int>{0,0},
              "tick_shake_count0");
    }
    {
        // Sacudida de janela SDL (secao 63): maquina pura do
        // window_shake alimentada pelos offsets reais do tick
        // 0x3b (count=2, dx=3, dy=-2), janela 640x400 em (100,80),
        // area util 0,0,1280,800. Inicio captura a base, passos
        // -d/+d/-d/+d/-d, restaura a posicao exata no offset 0.
        using window_shake::Bounds;
        using window_shake::State;
        const std::optional<Bounds> bounds = Bounds{0, 0, 1280, 800};
        RenderService rs;
        RenderRequest req; req.kind = RenderKind::AnimStart;
        req.mode = 2; req.x = 3; req.y = -2;
        rs.apply(req);
        State st;
        std::pair<int,int> pos{100, 80};
        std::vector<std::pair<int,int>> seq;
        for (int i = 0; i < 6; ++i) {
            rs.advanceVirtual(18);
            auto t = st.update(rs.shakeOffset(), pos.first, pos.second,
                               640, 400, bounds, true);
            if (t) pos = *t;
            seq.push_back(pos);
        }
        bool ok = seq == std::vector<std::pair<int,int>>{
                      {97,82},{103,78},{97,82},{103,78},{97,82},
                      {100,80}} && !st.active;
        check(ok, "window_shake_desloca_e_restaura_exato");
        // Clamp na area util: base encostada no canto, offset
        // para fora nao sai da tela; janela maior que a area
        // nao se move no eixo que nao cabe.
        State st2;
        auto t1 = st2.update({-10,-10}, 0, 0, 640, 400, bounds, true);
        ok = !t1 || *t1 == std::pair<int,int>{0,0};
        auto t2 = st2.update({10,10}, 0, 0, 640, 400, bounds, true);
        ok = ok && t2 && *t2 == std::pair<int,int>{10,10};
        auto t3 = st2.update({0,0}, 10, 10, 640, 400, bounds, true);
        ok = ok && t3 && *t3 == std::pair<int,int>{0,0} && !st2.active;
        State st3;
        auto t4 = st3.update({5,5}, 0, 0, 2000, 400, bounds, true);
        ok = ok && t4 && *t4 == std::pair<int,int>{0,5};
        check(ok, "window_shake_clamp_area_util");
        // No-op headless/fullscreen (movable=false): nunca move,
        // e o offset 0 encerra o estado sem restaurar.
        State st4;
        ok = !st4.update({-3,2}, 100, 80, 640, 400, bounds, false) &&
             !st4.active;
        State st5;
        st5.update({-3,2}, 100, 80, 640, 400, bounds, true);
        ok = ok && st5.active &&
             !st5.update({0,0}, 97, 82, 640, 400, bounds, false) &&
             !st5.active;
        // Offset 0 sem sacudida e passo repetido: nada a fazer.
        State st6;
        ok = ok && !st6.update({0,0}, 100, 80, 640, 400, bounds, true);
        st6.update({-3,2}, 100, 80, 640, 400, bounds, true);
        ok = ok && !st6.update({-3,2}, 97, 82, 640, 400, bounds, true);
        check(ok, "window_shake_noop_headless");
        // Arrastar no meio desloca a base: restaura na nova base.
        State st7;
        st7.update({-3,2}, 100, 80, 640, 400, bounds, true);
        auto t5 = st7.update({3,-2}, 120, 90, 640, 400, bounds, true);
        ok = t5 && *t5 == std::pair<int,int>{126,86};
        auto t6 = st7.update({0,0}, 126, 86, 640, 400, bounds, true);
        ok = ok && t6 && *t6 == std::pair<int,int>{123,88};
        check(ok, "window_shake_arrasto_desloca_base");
    }
    {
        // Fade 0x32 (533 ms): pendente aos 522 ms, conclui aos 540.
        RenderService rs;
        RenderRequest req; req.kind = RenderKind::PaletteFadeBlack;
        rs.apply(req);
        rs.advanceVirtual(522);
        bool ok = rs.pendingOp() == 0x32 && rs.paletteBlack();
        rs.advanceVirtual(18);
        ok = ok && rs.pendingOp() == -1;
        check(ok, "tick_fade_0x32_533ms");
        // 0x35: conclusão volta a mostrar o fundo (+0x1824=1).
        RenderService rs2;
        RenderRequest bg; bg.kind = RenderKind::ShowBg; bg.mode = 0;
        rs2.apply(bg);
        RenderRequest rf; rf.kind = RenderKind::RefreshDisplay;
        rs2.apply(rf);
        rs2.advanceVirtual(540);
        check(rs2.pendingOp() == -1 && rs2.bgVisible(),
              "tick_refresh_0x35_mostra_bg");
    }
    {
        // Paleta global (secao 60): quarto MG012 usa indices
        // 12..14; script poe tom de noite no banco 0 e aplica
        // (modo 0+1), salva (2), zera as entradas e faz fade
        // modo 4 ao apagar a luz, restaura (3+1) no save/dawn.
        RenderService rs;
        RenderRequest rect; rect.kind = RenderKind::Rectangle;
        rect.mode = 0; rect.color = 12; rect.flags = 0;
        rect.x = 0; rect.y = 0; rect.w = 10; rect.h = 10;
        rs.apply(rect);
        auto fade = [&](int mode, int v, int b2, int b3, int b4) {
            RenderRequest f; f.kind = RenderKind::FadeCtrl;
            f.mode = mode; f.color = v; f.ops = {b2, b3, b4, 0, 0, 0};
            rs.apply(f);
        };
        auto px = [&]() { return rs.presentedFrame().at(5, 5); };
        bool ok = px().r == 12 && px().g == 12 && px().b == 12;
        fade(0, 12, 5, 2, 3); // RGB=(2,3,5)*17=(34,51,85)
        ok = ok && px().r == 12; // banco sem aplicar nao muda tela
        fade(1, 247, 0, 0, 0);
        ok = ok && px().r == 34 && px().g == 51 && px().b == 85;
        fade(2, 247, 0, 0, 0);
        fade(0, 12, 0, 0, 0);
        ok = ok && px().b == 85; // ainda noite ate o fade
        fade(4, 3, 0, 0, 0); // 1600 ms para o banco zerado
        rs.advanceVirtual(800);
        const Rgba mid = px();
        ok = ok && rs.pendingOp() == 0x3c && mid.b > mid.r &&
             mid.b < 85 && mid.b > 0;
        rs.advanceVirtual(900);
        ok = ok && rs.pendingOp() == -1 && px().r == 0 &&
             px().g == 0 && px().b == 0;
        fade(3, 247, 0, 0, 0);
        fade(1, 247, 0, 0, 0);
        ok = ok && px().r == 34 && px().g == 51 && px().b == 85;
        check(ok, "paleta_bancos_noite_fade_restaura");
        // Modo 6: cor crua ff ff ff, duracao v*1600/3 (nao 533).
        fade(6, 3, 255, 255, 255);
        rs.advanceVirtual(800);
        ok = rs.pendingOp() == 0x3c && px().r > 34 && px().r < 255;
        rs.advanceVirtual(900);
        ok = ok && rs.pendingOp() == -1 && px().r == 255 &&
             px().g == 255 && px().b == 255;
        // 0x32: preto imediato e fade-in para o banco 0
        // (entrada 12 branca do modo 6); 255 nao e animada.
        RenderRequest rect255; rect255.kind = RenderKind::Rectangle;
        rect255.mode = 0; rect255.color = 255; rect255.flags = 0;
        rect255.x = 20; rect255.y = 0; rect255.w = 10; rect255.h = 10;
        rs.apply(rect255);
        const Rgba before255 = rs.presentedFrame().at(25, 5);
        RenderRequest black; black.kind = RenderKind::PaletteFadeBlack;
        rs.apply(black);
        rs.advanceVirtual(600);
        const Rgba after255 = rs.presentedFrame().at(25, 5);
        ok = ok && px().r == 255 && px().b == 255 &&
             !rs.paletteBlack() &&
             after255.r == before255.r && after255.g == before255.g &&
             after255.b == before255.b;
        check(ok, "paleta_modo6_branco_e_fade_black_255_intacto");
    }
    {
        // Stepper 0x36 sub0x17 (5 fases, delay s3=1): fase a cada
        // 2 ticks, conclui no 9º tick.
        RenderService rs;
        RenderRequest req; req.kind = RenderKind::DisplayGroup;
        req.mode = 0x17; req.b2 = 0; req.b3 = 1; req.b4 = 0;
        req.ops = {0,0,64,288,8,8}; req.extra = {4,1,1};
        rs.apply(req);
        bool ok = rs.pendingOp() == 0x36;
        rs.advanceVirtual(18 * 8);
        ok = ok && rs.pendingOp() == 0x36;
        rs.advanceVirtual(18);
        ok = ok && rs.pendingOp() == -1;
        check(ok, "tick_stepper_0x36_fases_delay");
        // Dissolve 0x3a modo 3: 64 células, conclui no 64º tick.
        RenderService rs3;
        RenderRequest rc; rc.kind = RenderKind::Rectangle;
        rc.mode = 3; rc.color = 0; rc.flags = 0;
        rc.x = 0; rc.y = 0; rc.w = 512; rc.h = 288;
        rs3.apply(rc);
        rs3.advanceVirtual(18 * 63);
        ok = rs3.pendingOp() == 0x3a;
        rs3.advanceVirtual(18);
        check(ok && rs3.pendingOp() == -1, "tick_dissolve_0x3a_64");
    }
    {
        // Secao 64: pixels intermediarios por fase (0x16/0x17 do
        // corpus, p=5 q=1 r=0) e final byte-identico ao instantaneo.
        // Tela pre-preenchida (alfa 255, cor do indice 15); staging
        // vazia (indice 0): fase copia preto alfa 255 nas linhas da
        // geometria; completude b2=0 apaga o retangulo (alfa 0),
        // como a copia reta historica.
        auto setup = [](RenderService& rs) {
            RenderRequest fill; fill.kind = RenderKind::Rectangle;
            fill.mode = 0; fill.color = 15; fill.flags = 0;
            fill.x = 16; fill.y = 16; fill.w = 64; fill.h = 64;
            rs.apply(fill);
        };
        auto fxReq = [](int sub) {
            RenderRequest req; req.kind = RenderKind::DisplayGroup;
            req.mode = sub; req.b2 = 0; req.b3 = 1; req.b4 = 0;
            req.ops = {0,0,64,64,16,16}; req.extra = {4,1,0};
            return req;
        };
        auto blackFrac = [](const RenderService& rs) {
            int n = 0;
            for (int y = 16; y < 80; ++y)
                for (int x = 16; x < 80; ++x) {
                    const Rgba c = rs.frame().at(x, y);
                    if (c.r == 0 && c.g == 0 && c.b == 0 && c.a == 255)
                        ++n;
                }
            return double(n) / (64 * 64);
        };
        for (int sub : {0x16, 0x17}) {
            RenderService ref; setup(ref);
            ref.apply(fxReq(sub)); ref.finishPendingFx();
            RenderService rs; setup(rs);
            rs.apply(fxReq(sub));
            bool ok = rs.pendingOp() == 0x36 && blackFrac(rs) == 0.0;
            double prev = 0.0;
            for (int ph = 0; ph < 5; ++ph) {
                rs.advanceVirtual(18);
                const double f = blackFrac(rs);
                if (ph < 4) ok = ok && f > prev && f < 1.0;
                prev = f;
            }
            ok = ok && rs.pendingOp() == -1 &&
                 rs.frameHash() == ref.frameHash() &&
                 rs.frame().at(16, 16).a == 0;
            check(ok, sub == 0x16 ? "fx36_anim_16_fases_final"
                                  : "fx36_anim_17_fases_final");
        }
        // Sub 1 interlace mod 8: 9 ticks, fase 8 vazia conclui;
        // final = uniao (tudo preto), parcial apos o 1o tick.
        {
            RenderService ref; setup(ref);
            ref.apply(fxReq(1)); ref.finishPendingFx();
            RenderService rs; setup(rs);
            rs.apply(fxReq(1));
            rs.advanceVirtual(18);
            const double f1 = blackFrac(rs);
            bool ok = f1 > 0.0 && f1 < 1.0 && rs.pendingOp() == 0x36;
            rs.advanceVirtual(18 * 8);
            ok = ok && rs.pendingOp() == -1 &&
                 blackFrac(rs) == 1.0 &&
                 rs.frameHash() == ref.frameHash();
            check(ok, "fx36_anim_sub1_interlace_final");
        }
        // Scripted: pedido seguinte finaliza o efeito (sem tick),
        // mesmo resultado final; 0x20 nao copia nem trava o flush.
        {
            RenderService ref; setup(ref);
            ref.apply(fxReq(0x17)); ref.finishPendingFx();
            RenderService rs; setup(rs);
            rs.apply(fxReq(0x17));
            RenderRequest fill; fill.kind = RenderKind::Rectangle;
            fill.mode = 0; fill.color = 15; fill.flags = 0;
            fill.x = 200; fill.y = 200; fill.w = 8; fill.h = 8;
            rs.apply(fill);
            bool ok = rs.pendingOp() == -1 &&
                      rs.frame().at(16, 16).a == 0 &&
                      rs.frame().at(200, 200).a == 255;
            RenderService rs20; setup(rs20);
            const uint64_t before = rs20.frameHash();
            rs20.apply(fxReq(0x20));
            rs20.advanceVirtual(18 * 20);
            ok = ok && rs20.frameHash() == before;
            rs20.finishPendingFx();
            ok = ok && rs20.pendingOp() == -1 &&
                 rs20.frameHash() == before;
            check(ok, "fx36_anim_flush_scripted_20");
        }
    }
    {
        // Cursor 0xa9: período 34 ms, count 3 — frame avança no
        // deadline (um passo por tick, deadline += período).
        RenderService rs;
        rs.setCursorAnim(5, 3, 34);
        rs.advanceVirtual(36);
        bool ok = rs.cursorFrame() == 1 && rs.cursorSlot() == 6;
        rs.advanceVirtual(36);
        ok = ok && rs.cursorFrame() == 2;
        rs.advanceVirtual(36);
        ok = ok && rs.cursorFrame() == 0;
        rs.setCursorAnim(5, 3, -1); // estático
        rs.advanceVirtual(200);
        ok = ok && rs.cursorFrame() == 0;
        check(ok, "tick_cursor_animado");
    }
    {
        // Registro FX 0x402850: step++ com wrap em stepLimit;
        // LUT[step] é célula de 8 px da fatia e o delay é o byte
        // seguinte da entrada (AG020A: v=0/10/20, delays 60/4/4;
        // usar v como pixel/delay fazia o rosto dançar).
        auto img = std::make_shared<MrsImage>();
        MrsFxRecord rec;
        rec.enabled = 1; rec.stepLimit = 3;
        rec.stepIndex = 0; rec.stepDelay = 0; rec.intersect = 0;
        rec.lut = {0, 10, 20};
        rec.lutByte = {60, 4, 120};
        img->fx.push_back(rec);
        MrsFxRecord off = rec; off.enabled = 0;
        img->fx.push_back(off);
        RenderService rs;
        rs.installFxTable("FXTEST", img);
        rs.advanceVirtual(18);          // step 0->1, delay lutByte=4
        bool ok = rs.fxRecordStep(0) == 1 && rs.fxRecordStep(1) == 0;
        rs.advanceVirtual(18 * 4);      // delay esgota, ainda step1
        ok = ok && rs.fxRecordStep(0) == 1;
        rs.advanceVirtual(18);          // step 1->2, delay lutByte=120
        ok = ok && rs.fxRecordStep(0) == 2;
        check(ok, "tick_fx_record_step_delay");
        // Render pass 0x39 desliga os registros (FUN_00402d00 ->
        // FUN_00402c10(i,0)): tick seguinte não avança nem pinta.
        // Sem isto a fatia FX vazava sobre a lista da CG ROOM.
        RenderRequest pass; pass.kind = RenderKind::FxRenderPass;
        rs.apply(pass);
        bool fxOff = !rs.fxRecordEnabled(0) && !rs.fxRecordEnabled(1);
        rs.advanceVirtual(18 * 40);
        fxOff = fxOff && rs.fxRecordStep(0) == 2;
        // Mini-ISA 0x07 religa: step=limit-1, delay=0; próximo tick
        // embrulha para a fatia 0. 0x08 desliga de novo.
        rs.drawWinctx(std::vector<uint8_t>{0x07, 0x00, 0x00}, 0, 0,
                      false, nullptr);
        fxOff = fxOff && rs.fxRecordEnabled(0) && rs.fxRecordStep(0) == 2;
        rs.advanceVirtual(18);
        fxOff = fxOff && rs.fxRecordStep(0) == 0;
        rs.drawWinctx(std::vector<uint8_t>{0x08, 0x00, 0x00}, 0, 0,
                      false, nullptr);
        fxOff = fxOff && !rs.fxRecordEnabled(0);
        check(fxOff, "fx_render_pass_desliga_registro");
    }
    {
        // Mini-ISA 0x03 limpa o retângulo interno da janela phone
        // (FUN_00408730) antes do texto: fundo velho some.
        RenderService rs;
        RenderRequest fill; fill.kind = RenderKind::Rectangle;
        fill.mode = 0; fill.color = 15; fill.flags = 0;
        fill.x = 24; fill.y = 330; fill.w = 480; fill.h = 60;
        rs.apply(fill);
        const bool before = rs.frame().at(500, 385).r != 0 ||
                            rs.frame().at(500, 385).g != 0 ||
                            rs.frame().at(500, 385).b != 0;
        auto lines = rs.drawWinctx(
            std::vector<uint8_t>{0x03, 0xff, 'H', 'I', 0x00, 0x00},
            24, 336, true, nullptr);
        bool logged = false;
        for (const auto& l : lines)
            if (l.find("winctx_clear op=3 rect=24,330,480,60") !=
                std::string::npos)
                logged = true;
        const Rgba corner = rs.frame().at(500, 385);
        check(before && logged && corner.r == 0 && corner.g == 0 &&
              corner.b == 0, "winctx_op3_limpa_caixa_phone");
    }
    {
        // Retângulo por superfície (flags=índice): flags=1 não
        // toca a tela (moldura), flags=0 desenha nela.
        RenderService rs;
        RenderService vazio;
        RenderRequest req; req.kind = RenderKind::Rectangle;
        req.mode = 0; req.color = 15; req.flags = 1;
        req.x = 0; req.y = 0; req.w = 640; req.h = 400;
        rs.apply(req);
        bool ok = rs.frameHash() == vazio.frameHash() &&
                  rs.staging().at(0, 0).a == 255;
        req.flags = 0; req.w = 16; req.h = 16;
        rs.apply(req);
        ok = ok && rs.frame().at(0, 0).a == 255 &&
             rs.frameHash() != vazio.frameHash();
        check(ok, "rect_superficie_flags");
    }

    {
        // Texto (capturas cena 701 PT-BR): espaco de
        // exibicao, pontuacao colada, padding, pagina de fala com
        // duas linhas, recorte da caixa, escolha alinhada e cor
        // do protagonista pelo id 0 do mini-op 0x04.
        auto body = [](const std::string& text, int speaker = -1) {
            std::vector<uint8_t> b{0x03};
            if (speaker >= 0) {
                b.push_back(0x04); b.push_back(uint8_t(speaker));
                b.push_back(0x06);
            }
            b.push_back(0x0d); b.push_back(0xff);
            for (unsigned char c : text) b.push_back(c);
            b.push_back(0x00); b.push_back(0x00);
            return b;
        };
        auto countColor = [](const RenderService& rs, Rgba c,
                             int x0, int y0, int x1, int y1) {
            int n = 0;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) {
                    const Rgba p = rs.frame().at(x, y);
                    if (p.r == c.r && p.g == c.g && p.b == c.b) ++n;
                }
            return n;
        };
        const Rgba white{255, 255, 255, 255};
        const Rgba yellow{255, 214, 120, 255};
        bool ok = true;
        {
            RenderService rs;
            auto lines = rs.drawWinctx(
                body("\"Mentiroso!Voc\xea est\xe1 rindo.   \"", 1),
                24, 336, true, nullptr);
            ok = ok && lines.size() == 2 &&
                 lines[1].find("speaker=1 protagonista=0") != std::string::npos &&
                 lines[1].find("Mentiroso!_Voc") != std::string::npos &&
                 lines[1].find("rindo.\"") != std::string::npos &&
                 countColor(rs, white, 20, 330, 508, 390) > 100 &&
                 countColor(rs, yellow, 20, 330, 508, 390) == 0;
        }
        {
            RenderService rs;
            auto lines = rs.drawWinctx(
                body("\"Ah!Tenho visto ela,acho que sim\"", 0),
                24, 336, true, nullptr);
            ok = ok && lines.size() == 2 &&
                 lines[1].find("speaker=0 protagonista=1") != std::string::npos &&
                 lines[1].find("Ah!_Tenho") != std::string::npos &&
                 lines[1].find("ela,_acho") != std::string::npos &&
                 countColor(rs, yellow, 20, 330, 508, 390) > 100 &&
                 countColor(rs, white, 20, 330, 508, 390) == 0;
            // Continuacao sem 0x04 herda o protagonista; narracao
            // sem aspas volta ao branco.
            lines = rs.drawWinctx(body("e continuo falando\""),
                                  24, 336, true, nullptr);
            ok = ok && lines.back().find("protagonista=1") != std::string::npos;
            lines = rs.drawWinctx(body("Ela saiu da sala."),
                                  24, 336, true, nullptr);
            ok = ok && lines.back().find("speaker=-1 protagonista=0") !=
                           std::string::npos;
        }
        {
            // "Bem ,Bem  , Bem ," nao abre buraco antes da virgula.
            RenderService rs;
            auto lines = rs.drawWinctx(
                body("\"Bem ,Bem  , Bem , esta ficando comum\"", 10),
                24, 336, true, nullptr);
            ok = ok && lines.back().find("Bem,_Bem,_Bem,_esta") !=
                           std::string::npos;
        }
        {
            // Fala longa: duas linhas na mesma pagina, sem vazar
            // abaixo de y=390 e sem resto minusculo pendente quando
            // o texto cabe nas duas linhas.
            RenderService rs;
            rs.drawWinctx(body("\"O que eu sei e como me sinto agora!Bem,nos "
                               "realmente devemos ir porque esta tarde,vamos?\"", 0),
                          24, 336, true, nullptr);
            const int line1 = countColor(rs, yellow, 20, 336, 508, 356);
            const int line2 = countColor(rs, yellow, 20, 356, 508, 380);
            const int leak = countColor(rs, white, 20, 390, 508, 400);
            ok = ok && line1 > 100 && line2 > 20 && leak == 0 &&
                 !rs.hasPendingWinctxPage();
        }
        {
            // Escolha: padding some, colchete fecha colado.
            RenderService rs;
            auto lines = rs.drawWinctx(
                body("[emprestar     ]"), 24, 342, false, nullptr);
            ok = ok && lines.back().find("text=[emprestar]") !=
                           std::string::npos;
            lines = rs.drawWinctx(
                body("[n\xe3o emprestar       ]"), 24, 358, false, nullptr);
            ok = ok && lines.back().find("emprestar]") != std::string::npos &&
                 lines.back().find("emprestar_") == std::string::npos;
        }
        check(ok, "texto_espaco_pontuacao_pagina_escolha_protagonista");
    }

    {
        // Traducao PT-BR: apostrofo-acento e palavras
        // coladas auditadas so no pt-br; ingles intacto.
        auto body = [](const std::string& text) {
            std::vector<uint8_t> b{0x03, 0x0d, 0xff};
            for (unsigned char c : text) b.push_back(c);
            b.push_back(0x00); b.push_back(0x00);
            return b;
        };
        RenderService rs;
        rs.setPortuguese(true);
        auto lines = rs.drawWinctx(
            body("vou a pe'para o colegio, e' so' isso, Oque foi?"),
            24, 336, true, nullptr);
        bool ok = lines.back().find("p\\xe9_para") != std::string::npos &&
                  lines.back().find("\\xe9_s\\xf3_isso") != std::string::npos &&
                  lines.back().find("O_que_foi") != std::string::npos;
        lines = rs.drawWinctx(body("[queros\xf3 ter sexo]"), 24, 374,
                              false, nullptr);
        ok = ok && lines.back().find("[quero_s\\xf3_ter_sexo]") !=
                       std::string::npos;
        lines = rs.drawWinctx(body("\"Sonoko' e Final VII'\""), 24, 336,
                              true, nullptr);
        ok = ok && lines.back().find("Sonoko'") != std::string::npos &&
             lines.back().find("VII'") != std::string::npos;
        RenderService en;
        lines = en.drawWinctx(body("\"don't go, it's late\""), 24, 336,
                              true, nullptr);
        ok = ok && lines.back().find("don't") != std::string::npos &&
             lines.back().find("it's") != std::string::npos;
        check(ok, "ptbr_apostrofo_acento_coladas_ingles_intacto");
    }
    {
        // SD estudando: poll sincrono items=0 em loop de
        // animacao; clique confirma p1 mesmo com display 0x8a entre
        // o hover fallthrough e a volta ao mesmo poll.
        auto script = makeScript(
            {0xad, 0x07, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00,
             0x8a, 0x00,
             0x28, 0x02, 0x00, 0x00,
             0xff},
            {0, 15});
        ScriptVM vm(script);
        UiService ui(vm);
        bool gateOnce = true;
        ui.setStepGate([&](const VmStep& st) {
            if (st.opcode == 0x8a && gateOnce) {
                gateOnce = false;
                return true;
            }
            return false;
        });
        VmStep r = ui.runUntilWait();
        bool ok = r.kind == VmStepKind::UiWait;
        UiEvent ev;
        ev.type = UiEventType::MouseDownLeft;
        ev.windowX = 640; ev.windowY = 700;
        ok = ok && ui.handleEvent(ev);
        r = ui.runUntilWait();  // hover fallthrough + display gate
        ok = ok && ui.state() == UiState::DisplayWait;
        r = ui.runUntilWait();  // volta ao poll, confirmacao entregue
        ok = ok && r.kind == VmStepKind::Halted;
        check(ok, "poll_sd_sem_itens_clique_confirma");
    }

    // 25) Camada de texto completo pt-br (secao 66): substituicao
    //     so na exibicao, chave membro+pc + texto encurtado
    //     esperado. VM/corpo/SAVE intocados; ingles e texto
    //     divergente (SekaiVN) nunca substituem.
    {
        auto scriptAt = [](size_t targetPc,
                           std::vector<uint8_t> prefix,
                           const std::vector<uint8_t>& instr) {
            std::vector<uint8_t> code = prefix;
            size_t pc = 16 + code.size();
            while (pc < targetPc) {
                if (targetPc - pc == 3) {
                    code.insert(code.end(), {0x8a, 0x01, 0x00});
                    pc += 3;
                } else {
                    code.insert(code.end(), {0x8a, 0x00});
                    pc += 2;
                }
            }
            code.insert(code.end(), instr.begin(), instr.end());
            code.push_back(0xff);
            return makeScript(code, {0});
        };
        auto runTo = [](ScriptVM& vm, size_t targetPc) {
            VmStep r;
            for (int guard = 0; guard < 100000; ++guard) {
                r = vm.step();
                if (r.pc == targetPc) break;
            }
            return r;
        };
        auto joined = [](const std::vector<std::string>& lines) {
            std::string out;
            for (const auto& l : lines) out += l + "\n";
            return out;
        };
        auto seg = [](const std::string& text) {
            std::vector<uint8_t> b{0xff};
            b.insert(b.end(), text.begin(), text.end());
            b.push_back(0x00);
            return b;
        };
        auto instr70 = [](const std::vector<uint8_t>& body) {
            std::vector<uint8_t> in{0x70, uint8_t(body.size())};
            in.insert(in.end(), body.begin(), body.end());
            return in;
        };
        // a) Aspas de fala restauradas (710 pc=0x578), falante
        //    protagonista preservado, corpo da VM intocado.
        {
            std::vector<uint8_t> body{0x03, 0x04, 0x00, 0x06, 0x0d};
            auto sg = seg("Por qu\xea?");
            body.insert(body.end(), sg.begin(), sg.end());
            ScriptVM vm(scriptAt(0x578, {}, instr70(body)));
            vm.setCurrentMemberName("710");
            vm.enableInputQueueMode();
            VmStep r = runTo(vm, 0x578);
            RenderService render;
            render.setPortuguese(true);
            const std::string log = joined(render.observeStep(r, vm));
            bool ok = r.pc == 0x578 &&
                      log.find("RENDER ptbr_full member=710 pc=1400") !=
                          std::string::npos &&
                      log.find("text=\"Por_qu\\xea?\"") !=
                          std::string::npos &&
                      log.find("speaker=0 protagonista=1") !=
                          std::string::npos &&
                      vm.winctxBody() == body &&
                      render.stats().ptbrFullTexts == 1;
            check(ok, "ptbr_full_aspas_falante_vm_intacta");
            // Ingles: mesma chave, sem camada.
            ScriptVM vmEn(scriptAt(0x578, {}, instr70(body)));
            vmEn.setCurrentMemberName("710");
            vmEn.enableInputQueueMode();
            VmStep rEn = runTo(vmEn, 0x578);
            RenderService renderEn;
            const std::string logEn =
                joined(renderEn.observeStep(rEn, vmEn));
            check(logEn.find("ptbr_full") == std::string::npos &&
                      logEn.find("text=Por_qu\\xea?") !=
                          std::string::npos,
                  "ptbr_full_ingles_sem_camada");
            // Texto divergente na mesma chave (outra traducao):
            // a conferencia do esperado desliga a camada.
            std::vector<uint8_t> other{0x03, 0x04, 0x00, 0x06, 0x0d};
            auto sg2 = seg("Por que?");
            other.insert(other.end(), sg2.begin(), sg2.end());
            ScriptVM vmAlt(scriptAt(0x578, {}, instr70(other)));
            vmAlt.setCurrentMemberName("710");
            vmAlt.enableInputQueueMode();
            VmStep rAlt = runTo(vmAlt, 0x578);
            RenderService renderAlt;
            renderAlt.setPortuguese(true);
            const std::string logAlt =
                joined(renderAlt.observeStep(rAlt, vmAlt));
            check(logAlt.find("ptbr_full") == std::string::npos,
                  "ptbr_full_texto_divergente_sem_camada");
        }
        // b) Nome interpolado {CHAR141..148} (MAIN pc=0x91b6):
        //    placeholders na mesma ordem, nome desenhado, reflow
        //    sem pagina pendente perdida.
        {
            std::vector<uint8_t> prefix;
            const char* name = "PERCIO  ";
            for (int k = 0; k < 8; ++k)
                prefix.insert(prefix.end(),
                              {0x4c, 0x03, uint8_t(141 + k), 0x00,
                               uint8_t(name[k])});
            std::vector<uint8_t> body{0x03, 0x04, 0x03, 0x06, 0x0d};
            auto s1 = seg("\"Ei ");
            body.insert(body.end(), s1.begin(), s1.end());
            for (int k = 0; k < 8; ++k) {
                body.push_back(0x0c);
                body.push_back(uint8_t(141 + k));
            }
            auto s2 = seg(", o que t\xe1 fazendo?\"");
            body.insert(body.end(), s2.begin(), s2.end());
            ScriptVM vm(scriptAt(0x91b6, prefix, instr70(body)));
            vm.setCurrentMemberName("MAIN");
            vm.enableInputQueueMode();
            VmStep r = runTo(vm, 0x91b6);
            RenderService render;
            render.setPortuguese(true);
            std::string log = joined(render.observeStep(r, vm));
            if (render.hasPendingWinctxPage())
                log += joined(render.advancePendingWinctxPage(&vm));
            check(log.find("ptbr_full member=MAIN") !=
                          std::string::npos &&
                      log.find("PERCIO") != std::string::npos &&
                      log.find("voc\\xea_est\\xe1_fazendo?") !=
                          std::string::npos &&
                      vm.winctxBody() == body,
                  "ptbr_full_nome_interpolado");
        }
        // c) Placeholder {VAR6} (927 pc=0x3113): valor formatado
        //    no meio da fala completa.
        {
            std::vector<uint8_t> prefix{0x4c, 0x03, 0x06, 0x00, 0x05};
            std::vector<uint8_t> body{0x03, 0x04, 0x05, 0x06, 0x0d};
            auto s1 = seg("\"Isso mesmo! Toda minha fortuna... ");
            body.insert(body.end(), s1.begin(), s1.end());
            body.insert(body.end(), {0x0a, 0x06, 0x00, 0x00});
            auto s2 = seg("00 ienes.\"");
            body.insert(body.end(), s2.begin(), s2.end());
            ScriptVM vm(scriptAt(0x3113, prefix, instr70(body)));
            vm.setCurrentMemberName("927");
            vm.enableInputQueueMode();
            VmStep r = runTo(vm, 0x3113);
            RenderService render;
            render.setPortuguese(true);
            const std::string log = joined(render.observeStep(r, vm));
            check(log.find("ptbr_full member=927") !=
                          std::string::npos &&
                      log.find("Toda_a_minha_fortuna..._500_ienes.") !=
                          std::string::npos,
                  "ptbr_full_var_interpolado");
        }
        // d) Escolha 0x71 (MENU pc=0x58a): ESTUDO -> ESTUDAR nas
        //    mesmas coordenadas; ingles mantem o corpo.
        {
            std::vector<uint8_t> body{0x00, 0x64, 0x01, 0x54};
            auto sg = seg("ESTUDO");
            body.insert(body.end(), sg.begin(), sg.end());
            std::vector<uint8_t> instr{0x71, uint8_t(body.size())};
            instr.insert(instr.end(), body.begin(), body.end());
            ScriptVM vm(scriptAt(0x58a, {}, instr));
            vm.setCurrentMemberName("MENU");
            vm.enableInputQueueMode();
            VmStep r = runTo(vm, 0x58a);
            RenderService render;
            render.setPortuguese(true);
            const std::string log = joined(render.observeStep(r, vm));
            check(log.find("ptbr_full member=MENU") !=
                          std::string::npos &&
                      log.find("text=ESTUDAR") != std::string::npos &&
                      log.find("xy=100,338") != std::string::npos,
                  "ptbr_full_escolha_coordenadas");
        }
        // e) Fala longa completa (831 pc=0x5176): reflow/pagina
        //    pendente entrega a cauda, tinta dentro da caixa.
        {
            std::vector<uint8_t> body{0x03, 0x04, 0x02, 0x06, 0x0d};
            auto sg = seg("\"Pr\xf3ximo domingo...7 de setembro, "
                          "\xe0 noite parece bom...parques de "
                          "divers\xf5" "es s\xe3o bonitos iluminados.\"");
            body.insert(body.end(), sg.begin(), sg.end());
            ScriptVM vm(scriptAt(0x5176, {}, instr70(body)));
            vm.setCurrentMemberName("831");
            vm.enableInputQueueMode();
            VmStep r = runTo(vm, 0x5176);
            RenderService render;
            render.setPortuguese(true);
            std::string log = joined(render.observeStep(r, vm));
            int pages = 0;
            while (render.hasPendingWinctxPage() && pages < 4) {
                log += joined(render.advancePendingWinctxPage(&vm));
                ++pages;
            }
            int ink = 0;
            for (int y = 330; y < 390; ++y)
                for (int x = 20; x < 508; ++x) {
                    const auto px = render.frame().at(x, y);
                    if (px.r > 200 && px.g > 200 && px.b > 200) ++ink;
                }
            check(log.find("ptbr_full member=831") !=
                          std::string::npos &&
                      log.find("todos_iluminados") !=
                          std::string::npos &&
                      ink > 100,
                  "ptbr_full_longa_reflow_pagina");
        }
    }
    std::cout << (failures ? "selftest FALHOU\n" : "selftest ok\n");
    return failures ? 1 : 0;
}
