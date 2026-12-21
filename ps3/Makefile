# TrueLove PS3 — VM inteira (PSL1GHT, sem SDL).
# Uso: export PS3DEV=~/ps3dev PSL1GHT=~/ps3dev && make
# Gera truelove-ps3.pkg (RPCS3) e truelove-ps3.gnpdrm.pkg (HEN/CFW).
# O núcleo (VM/render/audio/UI/save) compila do mesmo src/ do port
# Linux: no repo SRC_INC=../src; no lab SRC_INC=../linux_port/src.
# Nenhum asset do jogo entra no pacote: DATE/DATG/MRS/MIDI/EFF são
# externos (USRDIR/gamefiles/ ou USB). A tradução PT-BR própria
# acompanha em USRDIR/Datebr (igual à
# distribuição Linux), copiada no build de DATEBR.

TITLE       := TrueLove PS3
APPID       := TRUL00001
CONTENTID   := UP0001-TRUL00001_00-0000000000000000
TARGET      := truelove-ps3
PKGFILES    := pkgfiles

SRC_INC     ?= ../src
DATEBR      ?= ../lang/pt-br-propria/Datebr

# Arte do jogo (art/): ICON0 320x176, PIC1 1920x1080, PIC0 1000x560.
ICON0       := art/ICON0.PNG

include $(PS3DEV)/ppu_rules

CORE        := dat_reader script_vm save_reader save_service \
               resource_service ui_service render_service audio_service
OFILES      := main.o $(CORE:%=%.o)

INCLUDES    := -I$(SRC_INC) $(LIBPSL1GHT_INC)
CXXFLAGS    := -O2 -std=gnu++17 -DTRUELOVE_PSL1GHT -include std_thread_shim.hpp -Wall -Wno-unused-parameter \
               -fno-exceptions -fno-rtti $(MACHDEP) $(INCLUDES)
# O núcleo usa exceções (try/catch nos loaders): compila com elas.
CXXFLAGS    := -O2 -std=gnu++17 -DTRUELOVE_PSL1GHT -include std_thread_shim.hpp -Wall -Wno-unused-parameter \
               $(MACHDEP) $(INCLUDES)
CFLAGS      := -O2 -Wall $(MACHDEP) $(INCLUDES)
LDFLAGS     := $(MACHDEP)
LD          := $(PREFIX)g++
LIBPATHS    := $(LIBPSL1GHT_LIB)
LIBS        := -lrsx -lgcm_sys -lio -laudio -lsysutil -lpthread -lm -lrt -llv2

all: $(TARGET).pkg

pkgfiles/USRDIR/Datebr: $(DATEBR)
	mkdir -p pkgfiles/USRDIR
	cp $(DATEBR) $@

$(TARGET).pkg: $(TARGET).self pkgfiles/USRDIR/Datebr \
               pkgfiles/PIC0.PNG pkgfiles/PIC1.PNG

pkgfiles/PIC0.PNG: art/PIC0.PNG
	mkdir -p pkgfiles
	cp art/PIC0.PNG $@

pkgfiles/PIC1.PNG: art/PIC1.PNG
	mkdir -p pkgfiles
	cp art/PIC1.PNG $@

$(TARGET).elf: $(OFILES)

main.o: main.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

%.o: $(SRC_INC)/%.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf build $(OFILES) $(TARGET).elf $(TARGET).self \
		$(TARGET).fake.self $(TARGET).pkg $(TARGET).gnpdrm.pkg pkgfiles

.PHONY: all clean
