// VM selftest (Phase K): pause snapshot, depth
// cap, 0xc000 random operand and invalid event, with
// synthetic in-memory scripts. No SDL, no game files.
// Blocks 11-24 (fixtures front): a dedicated fixture per
// opcode that was at "nada"/"fluxo real sem fixture"/"só sweep" in the
// docs/coverage.csv matrix, asserting an observable effect (store, PC,
// emitted RenderRequest/AudioRequest, WINCTX/window state). Where the
// pseudo diverges from the port (missing TurnEnd, 0x9b operands, 0x90
// mode 0, unmodeled opcodes), the fixture documents the CURRENT
// behavior and the comment records the finding — without inventing semantics.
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
    std::cout << (ok ? "ok " : "FAIL ") << name << "\n";
    if (!ok) ++failures;
}

// Synthetic member: minimal header + bytecode starting at base.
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
    // 1) VAR_ALU_CHAIN with 0xc000|10: the first MSVC rand() from seed 1 is
    //    41, 41 % 10 = 1 -> VAR[5] = 1. Body: destination u16BE=5,
    //    op 0, operand 0xc00a, terminator 4.
    {
        auto script = makeScript(
            {0x98, 0x06, 0x00, 0x05, 0x00, 0xc0, 0x0a, 0x04, 0xff}, {0});
        ScriptVM vm(script);
        VmStep r = vm.step();
        check(r.kind != VmStepKind::Error && vm.vars()[5] == 1,
              "alu_chain_random_0xc000");
    }
    // 2) WHILE_CMP_JUMP with random lhs 0xc001 (rand()%1=0) == 0,
    //    store action VAR[7]=9. Clause: lhs u16, mode 0, rhs u16,
    //    action 1, destination 7, value u16=9.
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
    // 3) A zero modulus becomes an explicit error, not a crash (division by zero
    //    in the original).
    {
        auto script = makeScript(
            {0x98, 0x06, 0x00, 0x05, 0x00, 0xc0, 0x00, 0x04, 0xff}, {0});
        ScriptVM vm(script);
        VmStep r = vm.step();
        check(r.kind == VmStepKind::Error, "random_modulo_zero_erro");
    }
    // 4) Recursive CALL_EVENT hits the depth cap with an error,
    //    without growing without limit. Anchor 0 points to the CALL itself.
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
    // 5) Pause snapshot: run 1 instruction, snapshot, run more,
    //    restore and check PC/stores/rand came back; resuming reproduces
    //    the same result.
    {
        // VAR[5]=rand chain (above) then VAR[6]=rand chain.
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
    // 6) Invalid event in the UI layer: a key with no semantics and a click
    //    on the letterbox bar are ignored; the VM neither advances nor breaks.
    {
        auto script = makeScript({0xff}, {0});
        ScriptVM vm(script);
        UiService ui(vm);
        UiEvent key; key.type = UiEventType::KeyOther;
        UiEvent bar; bar.type = UiEventType::MouseDownLeft;
        // 1600x800 window: the letterbox takes 1280 of width, bar on the
        // left; a click at x=10 lands on the bar and is ignored.
        ui.setViewport(1600, 800, 1.0);
        bar.windowX = 10; bar.windowY = 400;
        ui.handleEvent(key);
        ui.handleEvent(bar);
        check(vm.pc() == 16, "evento_invalido_ignorado");
    }
    // 7) Opcodes extracted from the binary: 0x20/0x21/0x22
    //    NOP TurnEnd (common handler 0x40a6a0).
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
    //    ALU chain, then writes slot 3 count 2 start 10 -> "AB".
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
    // 9) 0x10 arms a text anchor and 0x15 reinstalls the list (UiWait);
    //    0x15 with no anchor is a NOP TurnEnd.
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
    // 10) 0x97 WAV_ARCHIVE_OPEN and 0x9d DISPLAY_SURFACES_ALLOC.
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
    // 11) Simple render: 0x30/0x31/0x34/0x39 TurnEnd; 0x32/0x35/0x3b
    //     Executed (pseudos without op=-1); 0x3c mode 4 does not end and
    //     v=0 stays 0, mode 0 ends and v=0 becomes 0xf7.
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
    // 12) Sprite and member names: 0x33 flags&2 brings x/y and layer
    //     flags&1; flags=0 is the origin. 0x38/0x16/0xa3/0x84/0x87 emit
    //     the name with their own RenderKind (0x84/0x87 have a render
    //     handler; the ui_opcode_unmodeled block for them is unreachable).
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
             r.detail.find("xy=origin")!=std::string::npos;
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
    // 13) 0x36 DISPLAY_GROUP_CMD: 22 B frame dereferences VAR, aligns
    //     op#1/op#5 &~7 and brings extra s1/s2/s3; 16 B frame with no extra.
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
        r = vm.step();  // asynchronous sub 1: Executed (block 26)
        ok = ok && r.kind==VmStepKind::Executed && r.render &&
             r.render->mode==1 && r.render->ops[0]==8 &&
             r.render->ops[4]==16 && r.render->extra[0]==0;
        check(ok, "display_group_cmd_36_frames_22_e_16");
    }
    // 14) Rectangles and overlay: 0x3a mode 2 falls into the secondary and
    //     ends, mode 3 does not end; 0x12 fixed h=0x3c with deref;
    //     0xa2 h aligned >>4<<4; 0xa4 normalizes to 0/1; 0xa5 6 u16
    //     + name; 0x90 mode 1 frame, modes 2 and 0 only record
    //     (FINDING: in pseudo 0x40d630 mode 0 calls FUN_0040d710 —
    //     geometry/effects not modeled in the port; the fixture documents
    //     the current record).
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
             r.render->mode==0;  // finding: 40d710 not modeled
        check(ok, "bg_frame_ctrl_90");
    }
    // 15) 0x18/0x19 LOAD_PAGE: index + name, TurnEnd. 0xa6 installs
    //     click targets (mode 4) and selectClickTarget jumps.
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
    // 16) Window/state: 0x72 phase, 0x73 styles, 0x76 phone/flush
    //     via FLAG[4], 0x75 color/timers, 0x80/0x81 flush/redraw per
    //     slot, 0x82 rect with h truncated to a multiple of 0x14,
    //     0x83/0x89 field 202C, 0x88 inverted bool (pseudo
    //     0x40d590: byte==0 -> 1), 0x8a NOP.
    //     TurnEnd: pseudos for 0x72/0x73/0x75/0x80/0x81/0x82/0x88/0x89
    //     set op=-1; 0x83 never does (report §28).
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
    // 17) Conditionals and SYSVAR1: 0x40 (SYSVAR2), 0x41 (SYSVAR1),
    //     0x49 sets/clears a bit, 0x43 signed STAT, 0x45 FLAG.
    //     TurnEnd on both paths (report §28).
    {
        // 0x40 branch and fallthrough.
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
        ok = ok && v2.pc()==26 && r.detail=="false condition";
        // branch pc=16+10=26 and fall pc=16+4+6=26 coincide; the
        // detail distinguishes them. Redo the branch with a distinct anchor:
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
        // 0x43 modes and sign.
        auto s5 = makeScript(
            {0x4b,0x02,0x03,0x0a, 0x43,0x05,0x03,0x00,0x0a,0x00,0x01,
             0xff,0xff}, {0,13});
        ScriptVM v5(s5); v5.step(); r = v5.step();
        ok = v5.pc()==29;  // 10<=10 branch
        auto s6 = makeScript(
            {0x4b,0x02,0x03,0x0a, 0x43,0x05,0x03,0x01,0x09,0x00,0x01,
             0xff}, {0,11});
        ScriptVM v6(s6); v6.step(); r = v6.step();
        ok = ok && v6.pc()==27 && r.detail=="false condition";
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
        ok = ok && v9.pc()==26 && r.detail=="false condition";
        check(ok, "if_flag_eq_45");
    }
    // 18) Chains: 0x4a defines slot 1 (tag 2, 2 bytes required),
    //     0x42 fails without the SYSVAR2 bits and jumps with them.
    //     TurnEnd (pseudos 0x40c370/0x40bff0, report §28).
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
        ok = vm.pc()==29 && r.detail.find("failed")!=std::string::npos;
        vm.step(); vm.step();
        r = vm.step();
        ok = ok && vm.pc()==44 &&
             r.detail.find("branch")!=std::string::npos;
        check(ok, "test_chain_42");
    }
    // 19) Assorted stores: 0x94 deterministic rand (41%11=8) into
    //     VAR and STAT; 0x95 VAR/STAT/bitset selectors and errors;
    //     0x9a clip-min with deref; 0x9b block copy + overlap.
    //     TurnEnd: pseudos for 0x94/0x95/0x9a set op=-1 (§28). 0x9b was
    //     fixed during integration: 4-byte body, body[0]
    //     ignored, src/dst/count in body[1..3], TurnEnd. 0x95
    //     selectors 0/1 write SYSVAR1/SYSVAR2 (choice-item event
    //     bits, e.g. 701 SYSVAR2 200..203).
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
        r = v5.step();  // forward overlap: VAR[7] re-reads the new VAR[6]
        ok = ok && v5.vars()[6]==11 && v5.vars()[7]==11;
        check(ok, "var_block_copy_9b");
    }
    // 20) 0x29 LOOP_JUMP returns to the 0x14 address and clears the parent
    //     stack; with no address it only ends the turn. 0x2a rand
    //     41%100: modes 0/1 jump, mode 2 does not.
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
        ok = va.pc()==26;  // 41<50 branch to anchor 1 (16+10)
        ScriptVM vb(mk(1,41)); r = vb.step();
        ok = ok && vb.pc()==26;  // 41==41
        ScriptVM vc(mk(2,50)); r = vc.step();
        ok = ok && vc.pc()==23 &&
             r.detail.find("false")!=std::string::npos;  // 41>50 no
        check(ok, "if_random_cmp_jump_2a");
    }
    // 21) 0x62 PLAY_MIDI: FLAG[7]/FLAG[10] gate in the AudioRequest.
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
        vm.step();  // FLAG[10]=1 suppresses
        r = vm.step();
        ok = ok && r.audio && !r.audio->enabled;
        check(ok, "play_midi_62_gate");
    }
    // 22) Non-0xc000 paths of 0x98/0x99: ALU with product/sum/
    //     division/deref/op8 and WHILE with jump, false clause and
    //     clause chaining.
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
        ok = v2.pc()==31;  // VAR[5]=5<10 jump anchor 1 (16+15)
        auto s3 = makeScript(
            {0x99,0x08,0x00,0x05,0x00,0x00,0x06,0x00,0x00,0x01,0xff},
            {0,10});
        ScriptVM v3(s3); r = v3.step();
        ok = ok && v3.pc()==26 &&
             r.detail.find("false")!=std::string::npos;
        auto s4 = makeScript(
            {0x99,0x0f,0x00,0x05,0x00,0x00,0x05,0x02,
             0x00,0x06,0x05,0x00,0x07,0x01,0x08,0x00,0x63,0xff}, {0});
        ScriptVM v4(s4); r = v4.step();
        ok = ok && v4.vars()[8]==99;
        check(ok, "while_cmp_99_sem_c000");
    }
    // 23) 0xa0 arms an overlay anchor and 0x15 reinstalls with a 1-byte
    //     count (overlay layer), completing the 9 opcodes from the
    //     previous round (0x10 was already in block 9).
    {
        auto script = makeScript(
            {0xa0,0x04,0x00,0x01,0x03,0x00, 0x15,0x00, 0xff},
            {0,0});
        ScriptVM vm(script);
        bool ok = vm.step().kind==VmStepKind::TurnEnd;
        VmStep r = vm.step();
        ok = ok && r.kind==VmStepKind::UiWait &&
             r.detail.find("count=3")!=std::string::npos &&
             r.detail.find("layer=overlay")!=std::string::npos;
        check(ok, "anchor_a0_restore_15_overlay");
    }
    // 24) Phase 1: the 7 previously unmodeled opcodes, now with
    //     binary semantics (pseudos_parciais.md §8) and an observable
    //     effect per opcode.
    {
        // 0x1a triplet in the text WINCTX.
        ScriptVM v1(makeScript({0x1a,0x03,0x05,0x07,0x09,0xff},{0}));
        v1.enableInputQueueMode();
        VmStep r=v1.step();
        check(r.kind==VmStepKind::TurnEnd && v1.pc()==21 &&
              v1.textTriplet()==std::array<uint8_t,3>{5,7,9} &&
              r.uiTrace.find("window_click_result")!=std::string::npos,
              "window_click_result_1a");
        // 0x85 enable + flush of the drawn content (0x80 sets +0x2c).
        ScriptVM v2(makeScript({0x80,0x01,0x02, 0x85,0x02,0x00,0x02,
                                0x85,0x02,0x01,0x02, 0xff},{0}));
        bool ok=v2.step().kind==VmStepKind::TurnEnd && v2.windowDrawn(2);
        r=v2.step();
        ok=ok && v2.windowEnable(2) && !v2.windowDrawn(2) &&
           r.detail.find("flush=1")!=std::string::npos;
        v2.step();
        check(ok && !v2.windowEnable(2), "window_enable_85_flush");
        // 0x86 x/y/mode layout per slot, raw operands.
        ScriptVM v3(makeScript({0x86,0x06,0x01,0x00,0x00,0xc8,0x03,0x02,
                                0xff},{0}));
        v3.enableInputQueueMode(); r=v3.step();
        check(v3.choiceLayout(2)==std::array<int,3>{256,200,3} &&
              r.uiTrace.find("choice_layout")!=std::string::npos,
              "choice_layout_86");
        // 0xa7 inside jumps to the anchor, outside advances; the 0xac origin
        // shifts lo (x0=10, origin 4 -> lo=6; mouse 7 inside).
        auto codeA7=std::vector<uint8_t>{0xac,0x02,0x04,0x00,
            0xa7,0x0a,0x00,0x0a,0x00,0x0a,0x00,0x64,0x00,0x64,0x00,0x01,
            0xff,0xff};
        ScriptVM v4(makeScript(codeA7,{0,14}));
        v4.setMousePos(7,50); v4.step(); r=v4.step();
        ok=r.kind==VmStepKind::TurnEnd && r.uiMatch && v4.pc()==30;
        ScriptVM v5(makeScript(codeA7,{0,14}));
        v5.setMousePos(6,50); v5.step(); r=v5.step();
        check(ok && !r.uiMatch && v5.pc()==32, "mouse_in_rect_a7");
        // 0xa8 cursor-load request.
        ScriptVM v6(makeScript({0xa8,0x07,0x02,0x04,'C','M','K',0x00,
                                0xff},{0}));
        r=v6.step();
        check(r.kind==VmStepKind::TurnEnd && v6.cursorLoadName()=="CMK" &&
              v6.cursorLoadBase()==2 && v6.cursorLoadCount()==4,
              "cursor_load_a8");
        // 0xa9 animated (period p*17) and static (mode 0).
        ScriptVM v7(makeScript({0xa9,0x05,0x03,0x01,0x04,0x00,0x02,
                                0xa9,0x05,0x05,0x00,0x00,0x00,0x00,
                                0xff},{0}));
        v7.step();
        ok=v7.cursorBase()==3 && v7.cursorCount()==4 &&
           v7.cursorPeriodMs()==34 && v7.cursorFrame()==0;
        v7.step();
        check(ok && v7.cursorBase()==5 && v7.cursorPeriodMs()==-1,
              "cursor_config_a9");
        // 0xaa dead store with VAR deref: VAR[3]=77 via 0x4c.
        ScriptVM v8(makeScript({0x4c,0x03,0x03,0x00,0x4d,
                                0xaa,0x08,0x80,0x03,0x00,0x14,0x01,0x00,
                                0x00,0xc8,0xff},{0}));
        v8.step(); r=v8.step();
        check(r.kind==VmStepKind::TurnEnd &&
              v8.regionBounds2()==std::array<uint16_t,4>{77,20,256,200},
              "region_bounds2_aa");
    }
    // 25) 0x36 stepper geometry (0x4113c0/0x411670): p=5,q=1,
    //     h=288 -> 5 phases; 0x16 edges->center, 0x17 center->edges;
    //     the union of the phases covers every row (even h).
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
    // 26) Asynchronous 0x36 (sub 0x17) is not TurnEnd; synchronous (sub 2)
    //     and dissolve 0x1d are TurnEnd. 22 B / 16 B frame.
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
    // 27) TurnEnd audit (§28): conditional and never branches.
    //     0x90 mode0 submode8 ends, submode0 does not; 0x83/0x8a
    //     never; 0x76 FLAG[4]!=0 ends directly.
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
    // 28) Phase 1: exact geometry of the unexercised steppers
    //     (pseudos_parciais.md §8). p=5,q=1 unless noted.
    {
        auto eq=[](std::vector<int> a, std::vector<int> b){ return a==b; };
        bool ok=fxPhaseTotal(1,64,16,0,0,0,0)==9 &&
            eq(fxPhaseRows(1,16,0,0,3),{3,11}) &&
            fxPhaseRows(1,16,0,0,8).empty();
        check(ok,"fx36_sub1_interlace8");
        // 0x14 phase0: k*5 blocks, inclusive [k5,k5+1] intervals.
        ok=eq(fxPhaseRows(0x14,12,5,1,0),{0,1,5,6,10,11}) &&
           eq(fxPhaseRows(0x14,12,5,1,1),{1,2,6,7,11}) &&
           fxPhaseTotal(0x14,64,12,5,1,0,0)==5;
        check(ok,"fx36_14_linhas_cima_baixo");
        // 0x15 mirror srcY+h-1-idx; srcY=8,h=12: 19,18,14,13,9,8.
        ok=eq(fxPhaseRows(0x15,12,5,1,0,8),{19,18,14,13,9,8}) &&
           eq(fxPhaseRows(0x15,12,5,1,0,0),{11,10,6,5,1,0});
        check(ok,"fx36_15_linhas_baixo_cima");
        ok=eq(fxPhaseCols(0x18,12,5,1,0),{0,1,5,6,10,11}) &&
           eq(fxPhaseCols(0x19,12,5,1,0,8),{19,18,14,13,9,8});
        check(ok,"fx36_18_19_colunas");
        // 0x1a bound w/2=6, blocks 0 and 5: idx 0,1,5 (5<6) and
        // mirrors 11,10,6. 0x1b center: 6,5 / 7,4 / 11,0.
        ok=eq(fxPhaseCols(0x1a,12,5,1,0),{0,11,1,10,5,6}) &&
           eq(fxPhaseCols(0x1b,12,5,1,0),{6,5,7,4,11,0});
        check(ok,"fx36_1a_1b_colunas_bordas_centro");
        // 0x1c progressive: total=5/1+(0+12)/5-1=6; phase2 blocks
        // [2,3),[7,8),[12,13) filtered idx<12.
        ok=fxPhaseTotal(0x1c,64,12,5,1,0,0)==6 &&
           eq(fxPhaseRows(0x1c,12,5,1,0),{0}) &&
           eq(fxPhaseRows(0x1c,12,5,1,2),{2,7});
        check(ok,"fx36_1c_progressivo");
        // 0x1e/0x1f synchronous q=2: phase0 idx 0,1 + mirrors;
        // phase1 idx 4,5 (band 2,3 is left for another phase's mirror
        // or never, q>1). Total h/2 resp. w/2.
        ok=fxPhaseTotal(0x1e,64,12,5,2,0,0)==6 &&
           eq(fxPhaseRows(0x1e,12,5,2,0),{0,11,1,10}) &&
           eq(fxPhaseRows(0x1e,12,5,2,1),{4,7,5,6}) &&
           eq(fxPhaseCols(0x1f,12,5,2,0),{0,11,1,10});
        check(ok,"fx36_1e_1f_sincronos");
        // 0x20 never copies/completes; zero p/q is div0 in the original,
        // empty in the port.
        ok=fxPhaseTotal(0x20,64,12,5,1,0,0)==-1 &&
           fxPhaseRows(0x20,12,5,1,0).empty() &&
           fxPhaseCols(0x20,12,5,1,0).empty() &&
           fxPhaseRows(0x14,12,0,1,0).empty() &&
           fxPhaseRows(0x14,12,5,0,0).empty();
        check(ok,"fx36_20_nunca_conclui");
    }
    // 29) Phase 1: observable final frame state per subop
    //     (empty staging: a copied pixel becomes black alpha 255,
    //     an uncopied one stays alpha 0). Region/hash asserted.
    {
        auto applySub=[](int sub,int w,int h,int s1,int s2){
            RenderService rs;
            RenderRequest req; req.kind=RenderKind::DisplayGroup;
            req.mode=sub; req.b2=0; req.b3=1; req.b4=0;
            req.ops={0,0,w,h,16,16}; req.extra={s1,s2,0};
            rs.apply(req);
            // Section 64: phases copy on the tick; finishing here measures the
            // same final state as before (assertions unchanged).
            rs.finishPendingFx();
            return rs;
        };
        // Complete union: 1, 0x14, 0x15, 0x18, 0x19, 0x1a, 0x1b,
        // 0x1c cover the whole 12x12 rectangle at (16,16).
        bool ok=true;
        for(int sub:{1,0x14,0x15,0x18,0x19,0x1a,0x1b}){
            RenderService rs=applySub(sub,12,12,4,1);
            for(int y=16;y<28;++y) for(int x=16;x<28;++x)
                ok=ok && rs.frame().at(x,y).a==255;
            ok=ok && rs.frame().at(15,16).a==0 &&
                 rs.frame().at(28,16).a==0;
        }
        check(ok,"fx36_uniao_completa_frame");
        // 0x1c h=12 p=5 q=1: total 6 phases and the last row
        // never copies (faithful bug of the p/q+bound/p-1 total); with
        // h=64 the union closes.
        RenderService rsC=applySub(0x1c,12,12,4,1);
        ok=rsC.frame().at(16,26).a==255 && rsC.frame().at(16,27).a==0;
        RenderService rsC2=applySub(0x1c,12,64,4,1);
        ok=ok && rsC2.frame().at(16,79).a==255;
        check(ok,"fx36_1c_ultima_linha_frame");
        // 0x1e/0x1f q=2: the idx bands and the mirrors close the
        // union (the per-phase geometry is in block 28).
        RenderService rsE=applySub(0x1e,12,12,4,2);
        ok=true;
        for(int y=16;y<28;++y) ok=ok && rsE.frame().at(16,y).a==255;
        RenderService rsF=applySub(0x1f,12,12,4,2);
        for(int x=16;x<28;++x) ok=ok && rsF.frame().at(x,16).a==255;
        check(ok,"fx36_1e_1f_uniao_frame");
        // 0x20: nothing copied, hash = empty frame.
        RenderService rs20=applySub(0x20,12,12,4,1);
        RenderService rsVazio;
        check(rs20.frameHash()==rsVazio.frameHash() &&
              rs20.frame().at(16,16).a==0,"fx36_20_sem_copia_frame");
    }
    // 30) Phase 2: display/effect tick with a virtual clock
    //     (OnIdle 0x401a30 gate >17 ms; 0x406ba0/0x40f4a0).
    {
        // Gate: virtual clock anchored at 0 — tick at 18 ms,
        // +17 no, +18 yes.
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
        // -d(c2), restores and completes on the 6th tick; +0x202c=2/tick.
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
        // count=0 completes on the first tick, with no offset.
        RenderService rs0;
        req.mode = 0; rs0.apply(req); rs0.advanceVirtual(18);
        check(rs0.pendingOp() == -1 &&
              rs0.shakeOffset() == std::pair<int,int>{0,0},
              "tick_shake_count0");
    }
    {
        // SDL window shake (section 63): the pure window_shake
        // state machine fed by the real 0x3b tick offsets
        // (count=2, dx=3, dy=-2), 640x400 window at (100,80),
        // usable area 0,0,1280,800. Start captures the base, steps
        // -d/+d/-d/+d/-d, restores the exact position at offset 0.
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
        // Clamp to the usable area: base against the corner, an offset
        // outward does not leave the screen; a window larger than the area
        // does not move on the axis that does not fit.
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
        // Headless/fullscreen no-op (movable=false): never moves,
        // and offset 0 ends the state without restoring.
        State st4;
        ok = !st4.update({-3,2}, 100, 80, 640, 400, bounds, false) &&
             !st4.active;
        State st5;
        st5.update({-3,2}, 100, 80, 640, 400, bounds, true);
        ok = ok && st5.active &&
             !st5.update({0,0}, 97, 82, 640, 400, bounds, false) &&
             !st5.active;
        // Offset 0 with no shake and a repeated step: nothing to do.
        State st6;
        ok = ok && !st6.update({0,0}, 100, 80, 640, 400, bounds, true);
        st6.update({-3,2}, 100, 80, 640, 400, bounds, true);
        ok = ok && !st6.update({-3,2}, 97, 82, 640, 400, bounds, true);
        check(ok, "window_shake_noop_headless");
        // Dragging midway shifts the base: it restores to the new base.
        State st7;
        st7.update({-3,2}, 100, 80, 640, 400, bounds, true);
        auto t5 = st7.update({3,-2}, 120, 90, 640, 400, bounds, true);
        ok = t5 && *t5 == std::pair<int,int>{126,86};
        auto t6 = st7.update({0,0}, 126, 86, 640, 400, bounds, true);
        ok = ok && t6 && *t6 == std::pair<int,int>{123,88};
        check(ok, "window_shake_arrasto_desloca_base");
    }
    {
        // Fade 0x32 (533 ms): pending at 522 ms, completes at 540.
        RenderService rs;
        RenderRequest req; req.kind = RenderKind::PaletteFadeBlack;
        rs.apply(req);
        rs.advanceVirtual(522);
        bool ok = rs.pendingOp() == 0x32 && rs.paletteBlack();
        rs.advanceVirtual(18);
        ok = ok && rs.pendingOp() == -1;
        check(ok, "tick_fade_0x32_533ms");
        // 0x35: completion shows the background again (+0x1824=1).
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
        // Global palette (section 60): the MG012 room uses indices
        // 12..14; the script puts a night tone in bank 0 and applies it
        // (mode 0+1), saves (2), zeroes the entries and fades in
        // mode 4 when turning the light off, restores (3+1) on save/dawn.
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
        ok = ok && px().r == 12; // an unapplied bank does not change the screen
        fade(1, 247, 0, 0, 0);
        ok = ok && px().r == 34 && px().g == 51 && px().b == 85;
        fade(2, 247, 0, 0, 0);
        fade(0, 12, 0, 0, 0);
        ok = ok && px().b == 85; // still night until the fade
        fade(4, 3, 0, 0, 0); // 1600 ms to the zeroed bank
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
        // Mode 6: raw color ff ff ff, duration v*1600/3 (not 533).
        fade(6, 3, 255, 255, 255);
        rs.advanceVirtual(800);
        ok = rs.pendingOp() == 0x3c && px().r > 34 && px().r < 255;
        rs.advanceVirtual(900);
        ok = ok && rs.pendingOp() == -1 && px().r == 255 &&
             px().g == 255 && px().b == 255;
        // 0x32: immediate black and fade-in to bank 0
        // (white entry 12 from mode 6); 255 is not animated.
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
        // Stepper 0x36 sub0x17 (5 phases, delay s3=1): a phase every
        // 2 ticks, completes on the 9th tick.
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
        // Dissolve 0x3a mode 3: 64 cells, completes on the 64th tick.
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
        // Section 64: intermediate pixels per phase (0x16/0x17 from the
        // corpus, p=5 q=1 r=0) and a final byte-identical to the instant one.
        // Pre-filled screen (alpha 255, index-15 color); empty
        // staging (index 0): the phase copies black alpha 255 onto the geometry
        // rows; b2=0 completeness erases the rectangle (alpha 0),
        // like the historical straight copy.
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
        // Sub 1 interlace mod 8: 9 ticks, empty phase 8 completes;
        // final = union (all black), partial after the 1st tick.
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
        // Scripted: the next request finishes the effect (no tick),
        // same final result; 0x20 neither copies nor blocks the flush.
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
        // Cursor 0xa9: 34 ms period, count 3 — the frame advances at the
        // deadline (one step per tick, deadline += period).
        RenderService rs;
        rs.setCursorAnim(5, 3, 34);
        rs.advanceVirtual(36);
        bool ok = rs.cursorFrame() == 1 && rs.cursorSlot() == 6;
        rs.advanceVirtual(36);
        ok = ok && rs.cursorFrame() == 2;
        rs.advanceVirtual(36);
        ok = ok && rs.cursorFrame() == 0;
        rs.setCursorAnim(5, 3, -1); // static
        rs.advanceVirtual(200);
        ok = ok && rs.cursorFrame() == 0;
        check(ok, "tick_cursor_animado");
    }
    {
        // FX record 0x402850: step++ wrapping at stepLimit;
        // LUT[step] is an 8 px slice cell and the delay is the next
        // byte of the entry (AG020A: v=0/10/20, delays 60/4/4;
        // using v as pixel/delay made the face dance).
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
        rs.advanceVirtual(18 * 4);      // delay runs out, still step1
        ok = ok && rs.fxRecordStep(0) == 1;
        rs.advanceVirtual(18);          // step 1->2, delay lutByte=120
        ok = ok && rs.fxRecordStep(0) == 2;
        check(ok, "tick_fx_record_step_delay");
        // Render pass 0x39 turns the records off (FUN_00402d00 ->
        // FUN_00402c10(i,0)): the next tick neither advances nor paints.
        // Without this the FX slice leaked over the CG ROOM list.
        RenderRequest pass; pass.kind = RenderKind::FxRenderPass;
        rs.apply(pass);
        bool fxOff = !rs.fxRecordEnabled(0) && !rs.fxRecordEnabled(1);
        rs.advanceVirtual(18 * 40);
        fxOff = fxOff && rs.fxRecordStep(0) == 2;
        // Mini-ISA 0x07 turns it back on: step=limit-1, delay=0; the next tick
        // wraps to slice 0. 0x08 turns it off again.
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
        // Mini-ISA 0x03 clears the phone window's inner rectangle
        // (FUN_00408730) before the text: the old background disappears.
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
        // Rectangle per surface (flags=index): flags=1 does not
        // touch the screen (frame), flags=0 draws on it.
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
        // Text (scene 701 PT-BR captures): display
        // space, glued punctuation, padding, a speech page with
        // two lines, box clipping, aligned choice and the protagonist
        // color via mini-op 0x04 id 0.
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
                 lines[1].find("speaker=1 protagonist=0") != std::string::npos &&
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
                 lines[1].find("speaker=0 protagonist=1") != std::string::npos &&
                 lines[1].find("Ah!_Tenho") != std::string::npos &&
                 lines[1].find("ela,_acho") != std::string::npos &&
                 countColor(rs, yellow, 20, 330, 508, 390) > 100 &&
                 countColor(rs, white, 20, 330, 508, 390) == 0;
            // A continuation without 0x04 inherits the protagonist; narration
            // without quotes goes back to white.
            lines = rs.drawWinctx(body("e continuo falando\""),
                                  24, 336, true, nullptr);
            ok = ok && lines.back().find("protagonist=1") != std::string::npos;
            lines = rs.drawWinctx(body("Ela saiu da sala."),
                                  24, 336, true, nullptr);
            ok = ok && lines.back().find("speaker=-1 protagonist=0") !=
                           std::string::npos;
        }
        {
            // "Bem ,Bem  , Bem ," does not open a gap before the comma.
            RenderService rs;
            auto lines = rs.drawWinctx(
                body("\"Bem ,Bem  , Bem , esta ficando comum\"", 10),
                24, 336, true, nullptr);
            ok = ok && lines.back().find("Bem,_Bem,_Bem,_esta") !=
                           std::string::npos;
        }
        {
            // Long speech: two lines on the same page, without leaking
            // below y=390 and with no tiny pending remainder when
            // the text fits in the two lines.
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
            // Choice: padding disappears, the bracket closes glued.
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
        // PT-BR translation: apostrophe-accent and glued
        // words audited only in pt-br; English untouched.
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
        // SD studying: synchronous poll items=0 in an animation
        // loop; a click confirms p1 even with display 0x8a between
        // the hover fallthrough and the return to the same poll.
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
        r = ui.runUntilWait();  // back to the poll, confirmation delivered
        ok = ok && r.kind == VmStepKind::Halted;
        check(ok, "poll_sd_sem_itens_clique_confirma");
    }

    // 25) PT-BR full-text layer (section 66): substitution
    //     only on display, member+pc key + expected shortened
    //     text. VM/body/SAVE untouched; English and divergent
    //     text (SekaiVN) never substitute.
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
        // a) Speech quotes restored (710 pc=0x578), protagonist
        //    speaker preserved, VM body untouched.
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
                      log.find("speaker=0 protagonist=1") !=
                          std::string::npos &&
                      vm.winctxBody() == body &&
                      render.stats().ptbrFullTexts == 1;
            check(ok, "ptbr_full_aspas_falante_vm_intacta");
            // English: same key, no layer.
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
            // Divergent text at the same key (another translation):
            // the expected-text check disables the layer.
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
        // b) Interpolated name {CHAR141..148} (MAIN pc=0x91b6):
        //    placeholders in the same order, name drawn, reflow
        //    with no lost pending page.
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
        // c) Placeholder {VAR6} (927 pc=0x3113): formatted value
        //    in the middle of the full speech.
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
        // d) Choice 0x71 (MENU pc=0x58a): ESTUDO -> ESTUDAR at the
        //    same coordinates; English keeps the body.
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
        // e) Complete long speech (831 pc=0x5176): reflow/pending
        //    page delivers the tail, ink inside the box.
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
    std::cout << (failures ? "selftest FAILED\n" : "selftest ok\n");
    return failures ? 1 : 0;
}
