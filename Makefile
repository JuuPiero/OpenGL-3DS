#---------------------------------------------------------------------------------
# Opengl3DS - static library libopengl3ds.a for 3DS homebrew (devkitARM + libctru + citro3d)
#
#   make            build lib/libopengl3ds.a
#   make examples   build every examples/*/ as a .3dsx
#   make tests      build and run the host unit tests (needs a host g++, see tests/Makefile)
#   make clean
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

include $(DEVKITARM)/3ds_rules

# GLSL_COMPILER=0: lib/libopengl3ds_noglsl.a without the runtime GLSL compiler (programs baked by
# tools/glsl2pica still load); default: lib/libopengl3ds.a with it.
GLSL_COMPILER ?= 1
ifeq ($(GLSL_COMPILER),0)
TARGET   := opengl3ds_noglsl
BUILD    := build_noglsl
GLSL_EXCLUDE := common.cpp front.cpp vs.cpp fs.cpp build.cpp pica_asm.cpp
GLSL_DEFS := -DGL3DS_NO_GLSL_COMPILER
else
TARGET   := opengl3ds
BUILD    := build
GLSL_EXCLUDE :=
GLSL_DEFS :=
endif
SOURCES  := source source/core source/shaders source/glsl
INCLUDES := include source

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS   := -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -O2 -mword-relocations \
            -ffunction-sections -fdata-sections $(ARCH)
CFLAGS   += $(INCLUDE) -D__3DS__ $(GLSL_DEFS)
CXXFLAGS := $(CFLAGS) -std=gnu++17 -fno-rtti -fno-exceptions
ASFLAGS  := -g $(ARCH)

LIBDIRS  := $(CTRULIB)

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT  := $(CURDIR)/lib/lib$(TARGET).a
export VPATH   := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)

CFILES       := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES     := $(filter-out $(GLSL_EXCLUDE),$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp))))
SHLISTFILES  := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.shlist)))
VERTFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.vert)))
export GLSL2PICA := $(CURDIR)/tools/bin/glsl2pica$(if $(findstring Windows,$(OS)),.exe,$(if $(wildcard $(CURDIR)/tools/bin/glsl2pica.exe),.exe,))

export OFILES_BIN     := $(SHLISTFILES:.shlist=.shbin.o) $(VERTFILES:.vert=.shbin.o)
export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o)
export OFILES         := $(OFILES_BIN) $(OFILES_SOURCES)
export HFILES         := $(SHLISTFILES:.shlist=_shbin.h) $(VERTFILES:.vert=_shbin.h)

export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                  -I$(CURDIR)/$(BUILD)

.PHONY: $(BUILD) clean all examples tests tools noglsl

all: $(BUILD)

lib:
	@[ -d $@ ] || mkdir -p $@

$(BUILD): lib tools
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

examples: all tools
	@for d in examples/*/; do if [ -f $$d/Makefile ]; then $(MAKE) --no-print-directory -C $$d || exit 1; fi; done

tools:
	@$(MAKE) --no-print-directory -C tools/glsl2pica

noglsl:
	@$(MAKE) --no-print-directory GLSL_COMPILER=0

tests:
	@$(MAKE) --no-print-directory -C tests run

clean:
	@echo clean ...
	@rm -fr build build_noglsl lib tools/bin
	@for d in examples/*/; do if [ -f $$d/Makefile ]; then $(MAKE) --no-print-directory -C $$d clean; fi; done

else

DEPENDS := $(OFILES:.o=.d)

$(OUTPUT) : $(OFILES)

$(OFILES_SOURCES) : $(HFILES)

# the GLSL compiler runs once per shader: optimized for size
common.o front.o vs.o fs.o build.o pica_asm.o container.o : CXXFLAGS := $(subst -O2,-Os,$(CXXFLAGS))

.PRECIOUS : %.shbin

%.shbin.o %_shbin.h : %.shbin
	@echo $(notdir $<)
	@$(bin2o)

# fixed-function shader variants written in GLSL (baked by the host tool)
%.shbin : %.vert $(GLSL2PICA)
	@echo $(notdir $<)
	@$(GLSL2PICA) --shbin $@ $<

-include $(DEPENDS)

endif
