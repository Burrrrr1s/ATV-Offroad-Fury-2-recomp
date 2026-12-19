# ATV Offroad Fury 2 recomp build (MSYS2 UCRT64 g++ + make). First time:  make gen  then  make -j16
#   make          build/atv2.exe (no console window)
#   make test     build/test/atv2.exe (console; run.ps1 test runs use it, so a rebuild never replaces the exe being played)
#   make gen      HLE name table + C++ from the game program (ELF), into gen/
#   make vu1      C++ from the game's VU1 microcode pieces (taken from the ELF), into gen_vu1/; vu1/entries.txt: entry points
CXX      := g++
CXXFLAGS := -std=c++17 -O1 -fwrapv -fno-strict-aliasing -Iruntime -Igen -w
RTFLAGS  := -std=c++17 -O2 -g -march=x86-64-v2 -fwrapv -fno-strict-aliasing -Iruntime -Igen -Wall -Wno-unused-function -Iffmpeg/include
# The game program from your own ATV Offroad Fury 2 (USA) v2.00 disc: SCUS_972.11
ELF      ?= SCUS_972.11

GEN_SRC  := $(wildcard gen/f_*.cpp) gen/functable.cpp
GEN_OBJ  := $(patsubst gen/%.cpp,build/gen/%.o,$(GEN_SRC))
VU_SRC   := $(wildcard gen_vu1/*.cpp)
VU_OBJ   := $(patsubst gen_vu1/%.cpp,build/vu/%.o,$(VU_SRC))
RT_SRC   := $(wildcard runtime/*.cpp)
RT_OBJ   := $(patsubst runtime/%.cpp,build/rt/%.o,$(RT_SRC))

all: build/atv2.exe

build/recomp.exe: tools/recomp.cpp
	@mkdir -p build
	$(CXX) -std=c++17 -O2 -o $@ $<

# regenerate (run explicitly: make gen)
gen: build/recomp.exe
	powershell -NoProfile -ExecutionPolicy Bypass -File tools/hlegen.ps1
	@mkdir -p gen
	rm -f gen/f_*.cpp
	build/recomp.exe "$(ELF)" info overrides.txt gen 48

build/gen/%.o: gen/%.cpp gen/funcs.h runtime/ps2rt.h runtime/mmi.h
	@mkdir -p build/gen
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/rt/%.o: runtime/%.cpp runtime/ps2rt.h runtime/rt.h runtime/hle_names.h runtime/gfx.h runtime/gs_hw.h runtime/vu1_core.h runtime/iso.h runtime/resfile.h runtime/g1convert.h
	@mkdir -p build/rt
	$(CXX) $(RTFLAGS) -c $< -o $@

# VU1 microcode -> C++ (run explicitly: make vu1)
build/vu1gen.exe: tools/vu1gen.cpp runtime/vu1_core.h
	@mkdir -p build
	$(CXX) -std=c++17 -O1 -march=x86-64-v2 -w -Iruntime -o $@ $< -static
vu1: build/vu1gen.exe
	@mkdir -p gen_vu1
	rm -f gen_vu1/*.cpp
	build/vu1gen.exe gen_vu1 vu1/entries.txt "$(ELF)" 3b5630 44c180
build/vu/%.o: gen_vu1/%.cpp runtime/vu1_core.h runtime/rt.h runtime/ps2rt.h runtime/gfx.h
	@mkdir -p build/vu
	$(CXX) $(RTFLAGS) -w -c $< -o $@

LIBS     := -static -lgdi32 -luser32 -lwinmm -ld3d11 -ldxgi -ld3dcompiler_47 -ldxguid -lole32 -luuid -lhid -lsetupapi -lcomdlg32 -lws2_32 -liphlpapi -lz ffmpeg/lib/libavcodec.dll.a ffmpeg/lib/libavutil.dll.a
# the exe icon (res/atv2.ico)
build/rt/icon.o: res/atv2.rc res/atv2.ico
	@mkdir -p build/rt
	windres -i res/atv2.rc -o $@ --include-dir res

build/atv2.exe: $(GEN_OBJ) $(RT_OBJ) $(VU_OBJ) build/rt/icon.o
	$(CXX) -o $@ $^ -mwindows $(LIBS)
	cp ffmpeg/bin/avcodec-*.dll ffmpeg/bin/avutil-*.dll build/

test: build/test/atv2.exe
build/test/atv2.exe: $(GEN_OBJ) $(RT_OBJ) $(VU_OBJ) build/rt/icon.o
	@mkdir -p build/test
	$(CXX) -o $@ $^ $(LIBS)
	cp ffmpeg/bin/avcodec-*.dll ffmpeg/bin/avutil-*.dll build/test/

.PHONY: all gen test vu1
