# Host build of the offline GLSL -> PICA compiler (tools/bin/glsl2pica[.exe]).
#   make -C tools/glsl2pica          (HOSTCXX as in tests/Makefile)
UCRT := /e/App/msys64/ucrt64/bin
ifneq ($(wildcard $(UCRT)/g++.exe),)
HOSTCXX ?= $(UCRT)/g++.exe
export PATH := $(UCRT):$(PATH)
EXE := .exe
else
HOSTCXX ?= g++
EXE :=
endif
SRC := main.cpp $(wildcard ../../source/glsl/*.cpp)
OUT := ../bin/glsl2pica$(EXE)

all: $(OUT)

$(OUT): $(SRC) $(wildcard ../../source/glsl/*.h)
	@mkdir -p ../bin
	$(HOSTCXX) -std=c++17 -O2 -Wall -Wno-unused-parameter -static -I../../source -I../../include -o $@ $(SRC)

clean:
	rm -f $(OUT)
