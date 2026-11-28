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

TARGET   := opengl3ds
BUILD    := build
SOURCES  := source source/core source/shaders
INCLUDES := include source

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS   := -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -O2 -mword-relocations \
            -ffunction-sections -fdata-sections $(ARCH)
CFLAGS   += $(INCLUDE) -D__3DS__
CXXFLAGS := $(CFLAGS) -std=gnu++17 -fno-rtti -fno-exceptions
ASFLAGS  := -g $(ARCH)

LIBDIRS  := $(CTRULIB)

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT  := $(CURDIR)/lib/lib$(TARGET).a
export VPATH   := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)

CFILES       := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES     := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SHLISTFILES  := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.shlist)))

export OFILES_BIN     := $(SHLISTFILES:.shlist=.shbin.o)
export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o)
export OFILES         := $(OFILES_BIN) $(OFILES_SOURCES)
export HFILES         := $(SHLISTFILES:.shlist=_shbin.h)

export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                  -I$(CURDIR)/$(BUILD)

.PHONY: $(BUILD) clean all examples tests

all: $(BUILD)

lib:
	@[ -d $@ ] || mkdir -p $@

$(BUILD): lib
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

examples: all
	@for d in examples/*/; do if [ -f $$d/Makefile ]; then $(MAKE) --no-print-directory -C $$d || exit 1; fi; done

tests:
	@$(MAKE) --no-print-directory -C tests run

clean:
	@echo clean ...
	@rm -fr $(BUILD) lib
	@for d in examples/*/; do if [ -f $$d/Makefile ]; then $(MAKE) --no-print-directory -C $$d clean; fi; done

else

DEPENDS := $(OFILES:.o=.d)

$(OUTPUT) : $(OFILES)

$(OFILES_SOURCES) : $(HFILES)

.PRECIOUS : %.shbin

%.shbin.o %_shbin.h : %.shbin
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPENDS)

endif
