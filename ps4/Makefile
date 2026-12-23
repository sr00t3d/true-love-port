# TrueLove PS4 - full VM (OpenOrbis 0.5.4 + toolchain SDL2).
# Usage: export OO_PS4_TOOLCHAIN=/path/to/PS4Toolchain && make
# Produces IV0000-TRUL00001_00-TRUELOVEPS400000.pkg and eboot.bin.
# The core (VM/render/audio/UI/save) compiles from the same src/ as
# the Linux port: in the repo SRC_INC=../src; in the lab
# SRC_INC=../linux_port/src.
# No game asset enters the package: DATE/DATG/MRS/MIDI/EFF are
# external (/data/truelove/, USB or gamefiles/ in shadPS4). The own
# PT-BR translation ships in assets/misc/Datebr (same as the Linux
# distribution), copied at build time from
# DATEBR (repo: ../lang/pt-br-propria/Datebr).
# The sce_module/*.prx modules and sce_sys/about/right.sprx are
# copied from the toolchain at build time; they do not live in the repo.

TITLE       := TrueLove PS4
VERSION     := 0.14
TITLE_ID    := TRUL00001
CONTENT_ID  := IV0000-TRUL00001_00-TRUELOVEPS400000

LIBS        := -lc -lkernel -lc++ -lc++experimental -lpthread \
               -lSceUserService -lSceVideoOut \
               -lSceAudioOut -lScePad -lSceSysmodule -lSceFreeType -lSceSystemService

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

# PkgTool.Core (.NET) without system ICU:
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT := 1
