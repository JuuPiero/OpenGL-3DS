# Host unit tests for the pure parts of Opengl3DS (no 3DS headers): matrix math, texture
# conversion / Morton tiling, glTexEnv -> TEV mapping, GL -> PICA enum mapping, LUTs,
# primitive helpers, viewport mapping.
#   make -C tests run            (HOSTCXX=<host g++/clang++>; default: g++ from PATH, or
#                                 MSYS2 ucrt64 g++ at /e/App/msys64 when present)
UCRT := /e/App/msys64/ucrt64/bin
ifneq ($(wildcard $(UCRT)/g++.exe),)
HOSTCXX ?= $(UCRT)/g++.exe
export PATH := $(UCRT):$(PATH)
else
HOSTCXX ?= g++
endif

SRC  := $(wildcard ../source/core/*.cpp) $(wildcard ../source/glsl/*.cpp) $(wildcard *.cpp)
OUT  := out/gl3ds_tests.exe

all: $(OUT)

$(OUT): $(SRC) $(wildcard ../source/core/*.h) $(wildcard ../source/glsl/*.h) $(wildcard *.h)
	@mkdir -p out
	$(HOSTCXX) -std=c++17 -O1 -g -Wall -Wextra -Wno-unused-parameter -static -I../include -I../source -o $@ $(SRC)

run: $(OUT)
	./$(OUT)

clean:
	rm -rf out
