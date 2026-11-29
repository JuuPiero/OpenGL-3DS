#---------------------------------------------------------------------------------
# Shared Makefile for the Opengl3DS examples. An example's Makefile only does:
#     include ../common.mk
# Sources: source/*.c, *.cpp, *.v.pica (picasso shaders, embedded as <name>_shbin.h),
# GLSL: <name>.vert (+ <name>.frag) or <name>.glsl (both stages, #ifdef VERTEX / FRAGMENT) baked at
# build time by tools/glsl2pica into a program container, embedded as <name>_g3ps.h
# (glShaderBinary(GL_SHADER_BINARY_GLSL_PICA_3DS) / glProgramBinary).
# GL3DS_LIB=opengl3ds_noglsl links the library without the runtime GLSL compiler.
#---------------------------------------------------------------------------------
.SUFFIXES:

GL3DS := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules



TARGET   := $(notdir $(CURDIR))
BUILD    := build
SOURCES  := source
INCLUDES := include
APP_TITLE   ?= Opengl3DS $(TARGET)
APP_DESCRIPTION ?= OpenGL for the 3DS example
APP_AUTHOR  ?= Opengl3DS

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   := -g -Wall -O2 -mword-relocations -ffunction-sections $(ARCH)
CFLAGS   += $(INCLUDE) -D__3DS__
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++17
ASFLAGS  := -g $(ARCH)
LDFLAGS   = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

GL3DS_LIB ?= opengl3ds
LIBS     := -l$(GL3DS_LIB) -lcitro3d -lctru -lm
LIBDIRS  := $(GL3DS) $(CTRULIB)

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT  := $(CURDIR)/$(TARGET)
export TOPDIR  := $(CURDIR)
export VPATH   := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)

CFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES  := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
PICAFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.v.pica)))
VERTFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.vert)))
GLSLFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.glsl)))
export GLSL2PICA := $(GL3DS)/tools/bin/glsl2pica$(if $(wildcard /e/App/msys64/ucrt64/bin/g++.exe),.exe,$(if $(findstring Windows,$(OS)),.exe,))

ifeq ($(strip $(CPPFILES)),)
	export LD := $(CC)
else
	export LD := $(CXX)
endif

export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o)
export OFILES_BIN     := $(PICAFILES:.v.pica=.shbin.o) $(VERTFILES:.vert=.g3ps.o) $(GLSLFILES:.glsl=.g3ps.o)
export OFILES         := $(OFILES_BIN) $(OFILES_SOURCES)
export HFILES         := $(PICAFILES:.v.pica=_shbin.h) $(VERTFILES:.vert=_g3ps.h) $(GLSLFILES:.glsl=_g3ps.h)
export INCLUDE  := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                   -I$(GL3DS)/include $(foreach dir,$(CTRULIB),-I$(dir)/include) -I$(CURDIR)/$(BUILD)
export LIBPATHS := -L$(GL3DS)/lib $(foreach dir,$(CTRULIB),-L$(dir)/lib)
export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh
export APP_ICON := $(DEVKITPRO)/libctru/default_icon.png

.PHONY: all clean $(BUILD)

all: $(BUILD) $(GLSL2PICA)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

$(GLSL2PICA):
	@$(MAKE) --no-print-directory -C $(GL3DS)/tools/glsl2pica

clean:
	@echo clean $(TARGET) ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(OUTPUT).smdh $(TARGET).elf

else

$(OUTPUT).3dsx : $(OUTPUT).elf $(OUTPUT).smdh
$(OFILES_SOURCES) : $(HFILES)
$(OUTPUT).elf : $(OFILES) $(GL3DS)/lib/lib$(GL3DS_LIB).a

.PRECIOUS : %.shbin
%.shbin.o %_shbin.h : %.shbin
	@echo $(notdir $<)
	@$(bin2o)

# GLSL baked at build time (errors reported as file:line)
.PRECIOUS : %.g3ps
%.g3ps : %.vert %.frag $(GLSL2PICA)
	@echo $(notdir $<) + $(notdir $(word 2,$^))
	@$(GLSL2PICA) -o $@ $< $(word 2,$^)
%.g3ps : %.vert $(GLSL2PICA)
	@echo $(notdir $<)
	@$(GLSL2PICA) -o $@ $<
%.g3ps : %.glsl $(GLSL2PICA)
	@echo $(notdir $<)
	@$(GLSL2PICA) -o $@ $<
%.g3ps.o %_g3ps.h : %.g3ps
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPSDIR)/*.d

endif
