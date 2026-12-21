# TrueLove PS4 - VM inteira (OpenOrbis 0.5.4 + SDL2 do toolchain).
# Uso: export OO_PS4_TOOLCHAIN=/caminho/PS4Toolchain && make
# Gera IV0000-TRUL00001_00-TRUELOVEPS400000.pkg e eboot.bin.
# O nucleo (VM/render/audio/UI/save) compila do mesmo src/ do port
# Linux: no repo SRC_INC=../src; no lab SRC_INC=../linux_port/src.
# Nenhum asset do jogo entra no pacote: DATE/DATG/MRS/MIDI/EFF sao
# externos (/data/truelove/, USB ou gamefiles/ no shadPS4). A
# traducao PT-BR propria acompanha em assets/misc/Datebr (igual a
# distribuicao Linux), copiada no build de
# DATEBR (repo: ../lang/pt-br-propria/Datebr).
# Os modulos sce_module/*.prx e sce_sys/about/right.sprx sao
# copiados do toolchain na hora do build, nao ficam no repo.

TITLE       := TrueLove PS4
VERSION     := 0.04
TITLE_ID    := TRUL00001
CONTENT_ID  := IV0000-TRUL00001_00-TRUELOVEPS400000

LIBS        := -lc -lkernel -lc++ -lc++experimental -lpthread \
               -lSceUserService -lSceVideoOut \
               -lSceAudioOut -lScePad -lSceSysmodule -lSceFreeType

SRC_INC     ?= ../src
DATEBR      ?= ../lang/pt-br-propria/Datebr

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
INTDIR      := build
CORE        := dat_reader script_vm save_reader save_service \
               resource_service ui_service render_service audio_service
OBJS        := $(INTDIR)/main.o $(CORE:%=$(INTDIR)/%.o)

CFLAGS      := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables \
               -mstackrealign -O2 -c -isysroot $(TOOLCHAIN) \
               -isystem $(TOOLCHAIN)/include -I$(SRC_INC)
CXXFLAGS    := $(CFLAGS) -std=c++17 -D_GNU_SOURCE \
               -D_POSIX_C_SOURCE=200809L \
               -isystem $(TOOLCHAIN)/include/c++/v1
LDFLAGS     := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x \
               --eh-frame-hdr -L$(TOOLCHAIN)/lib $(LIBS) \
               $(TOOLCHAIN)/lib/crt1.o

UNAME_S     := $(shell uname -s)
ifeq ($(UNAME_S),Linux)
	CC      := clang
	CCX     := clang++
	LD      := ld.lld
	CDIR    := linux
endif
ifeq ($(UNAME_S),Darwin)
	CC      := /usr/local/opt/llvm/bin/clang
	CCX     := /usr/local/opt/llvm/bin/clang++
	LD      := /usr/local/opt/llvm/bin/ld.lld
	CDIR    := macos
endif

LIBMODULES  := sce_module/libc.prx sce_module/libSceFios2.prx

all: $(CONTENT_ID).pkg

$(CONTENT_ID).pkg: pkg.gp4
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core pkg_build $< .

pkg.gp4: eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo \
         sce_sys/icon0.png sce_sys/pic0.png sce_sys/pic1.png \
         assets/misc/Datebr $(LIBMODULES)
	$(TOOLCHAIN)/bin/$(CDIR)/create-gp4 -out $@ \
		--content-id=$(CONTENT_ID) --files "$^"

assets/misc/Datebr: $(DATEBR)
	mkdir -p assets/misc
	cp $(DATEBR) $@

sce_module/%.prx:
	mkdir -p sce_module
	cp $(TOOLCHAIN)/samples/SDL2/sce_module/$*.prx $@

sce_sys/about/right.sprx:
	mkdir -p sce_sys/about
	cp $(TOOLCHAIN)/samples/SDL2/sce_sys/about/right.sprx $@

sce_sys/param.sfo: Makefile
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_new $@
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 0
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gd'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

eboot.bin: $(OBJS)
	$(LD) $(OBJS) -o $(INTDIR)/truelove_ps4.elf $(LDFLAGS)
	$(TOOLCHAIN)/bin/$(CDIR)/create-fself -in=$(INTDIR)/truelove_ps4.elf \
		-out=$(INTDIR)/truelove_ps4.oelf --eboot "eboot.bin" \
		--paid 0x3800000000000011

$(INTDIR)/main.o: main.cpp
	mkdir -p $(INTDIR)
	$(CCX) $(CXXFLAGS) -o $@ $<

$(INTDIR)/%.o: $(SRC_INC)/%.cpp
	mkdir -p $(INTDIR)
	$(CCX) $(CXXFLAGS) -o $@ $<

clean:
	rm -rf $(INTDIR) eboot.bin pkg.gp4 $(CONTENT_ID).pkg \
		sce_sys/param.sfo sce_sys/about sce_module assets

.PHONY: all clean

# PkgTool.Core (.NET) sem ICU do sistema:
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT := 1
