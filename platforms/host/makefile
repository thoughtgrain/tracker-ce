# Host simulator: the real core/, synth/ and util/ built for a Mac, Linux or Windows machine,
# with platforms/host standing in for the hardware. See README.md.
#
#   make PRODUCT=PLUS            (or MINI) builds build-PLUS/tracker-sim
#   make PRODUCT=PLUS WINDOW=0   headless only: no SDL2 needed
#   make DEBUG=1                 -O0 with AddressSanitizer and UBSan
#
# Nothing here is part of the firmware build; core/makefile never sees these files.

PRODUCT ?= PLUS
WINDOW  ?= 1
ROOT    := ../..
CORE    := $(ROOT)/core
SYNTH   := $(ROOT)/synth
UTIL    := $(ROOT)/util

BUILD_DIR := build-$(PRODUCT)$(if $(filter 0,$(WINDOW)),-headless,)$(if $(DEBUG),-debug,)
TARGET    := $(BUILD_DIR)/tracker-sim

include $(ROOT)/version.mk

# -- sources -----------------------------------------------------------------------------------
# Exactly the lists core/makefile and synth/makefile compile for the firmware.
CORE_CPP  := $(shell find $(CORE)/source $(CORE)/libs $(CORE)/interface $(CORE)/effector $(CORE)/FileManager $(CORE)/Exporter $(CORE)/AudioEngine $(CORE)/synth -name '*.cpp')
CORE_C    := $(shell find $(CORE)/libs -name '*.c')
SYNTH_CPP := $(shell find $(SYNTH)/source $(SYNTH)/config -name '*.cpp') $(UTIL)/source/AudioCS.cpp
SYNTH_CC  := $(shell find $(UTIL)/3rdparty/fmt -name '*.cc')
SYNTH_C   := $(shell find $(UTIL)/3rdparty -name '*.c') $(shell find $(SYNTH)/source -name '*.c')
HOST_CPP  := $(filter-out source/Window.cpp,$(wildcard source/*.cpp))
# Borrowed unchanged from platforms/imx: the card and config code over FatFs, and the FT812
# driver. Only what's under them (SD host, SPI, GPIO) is replaced, by shim/ and source/.
IMX       := ../imx
BORROW_FS := $(IMX)/source/FileSystemImpl.cpp $(IMX)/source/ConfigManagerImpl.cpp \
  $(IMX)/source/CrcCalculatorImpl.cpp $(IMX)/sdmmc/sd/SD.cpp $(IMX)/sdmmc/sd/SdFile.cpp
BORROW_FS_C := $(IMX)/fatfs/source/ff.c $(IMX)/fatfs/source/ffunicode.c
BORROW_FT := $(IMX)/source/DisplayDriverImpl.cpp $(IMX)/3rdparty/FT812/API_Layer.cpp \
  $(IMX)/3rdparty/FT812/EVE_Layer.cpp $(IMX)/3rdparty/FT812/MCU_Layer.cpp
ifeq ($(WINDOW),1)
HOST_CPP  += source/Window.cpp
endif

obj = $(BUILD_DIR)/obj/$(subst ../,,$(basename $(1))).o
BORROW_OBJS := $(foreach f,$(BORROW_FS) $(BORROW_FS_C) $(BORROW_FT),$(call obj,$(f)))
CORE_OBJS  := $(foreach f,$(CORE_CPP) $(CORE_C),$(call obj,$(f)))
SYNTH_OBJS := $(foreach f,$(SYNTH_CPP) $(SYNTH_CC) $(SYNTH_C),$(call obj,$(f)))
HOST_OBJS  := $(foreach f,$(HOST_CPP),$(call obj,$(f)))

# -- flags -------------------------------------------------------------------------------------
ifdef DEBUG
OPT   := -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer
LDOPT := -fsanitize=address,undefined
else
OPT   := -O2 -g
LDOPT :=
endif

# The firmware's own defines (core/makefile), minus the ARM CPU flags, plus TRACKER_HOST.
# KINETISK stays: it picks the same code paths as the device, and dspinst_host.h supplies
# C versions of the ARM DSP instructions behind them.
DEVICE_DEFINES := -DAUDIO_PERFORMANCE_INFO_ENABLED -DMEMORY_USAGE_INFO_ENABLED -DAUDIO_NULL_IS_SILENCE=1 \
  -D__NEWLIB__ -DKINETISK -D__MK66FX1M0__ -DF_CPU=180000000 -DUSB_MIDI -DTEENSYDUINO=142 -DARDUINO=10805 \
  -DLAYOUT_US_ENGLISH -DPLATFORM_IMX -DFEATURE_SYNTH -DTRACKER_HOST $(FW_VERSION_DEFINES)
ifeq ($(PRODUCT),MINI)
DEVICE_DEFINES += -DTRACKER_MINI
else ifneq ($(PRODUCT),PLUS)
$(error PRODUCT must be PLUS or MINI)
endif

# config/ comes first so its config.h and cr_section_macros.h wrap core's.
CORE_INC := -Iconfig -Isource -I$(CORE)/include -I$(CORE)/config -I$(CORE)/source -I$(CORE)/synth -I$(CORE)/libs \
  -I$(CORE)/libs/Audio -I$(CORE)/libs/ElapsedMillis -I$(CORE)/libs/Audio/utility -I$(CORE)/libs/FT812 \
  -I$(CORE)/libs/fonts -I$(CORE)/libs/NewDisplay -I$(CORE)/interface -I$(CORE)/effector -I$(CORE)/FileManager \
  -I$(CORE)/Exporter -I$(CORE)/AudioEngine -I$(CORE)/libs/Audio/Polyverb -I$(CORE)/AudioEngine/ConstantValues \
  -I$(CORE)/AudioEngine/MasterEnhancer -I$(UTIL)/include -I$(UTIL)/3rdparty -I$(SYNTH)/include
SYNTH_INC := -I$(SYNTH)/include -I$(SYNTH)/config -I$(SYNTH)/source -I$(SYNTH) -I$(ROOT)/synth-plugin-sdk/include \
  -I$(UTIL)/3rdparty/nanopb -I$(SYNTH)/3rdparty -I$(UTIL)/3rdparty -I$(UTIL)/include
SYNTH_DEFINES := -DPRODUCT_TRACKER_PLUS -DNDEBUG -D__NEWLIB__ -DTRACKER_HOST -DFMT_STATIC_THOUSANDS_SEPARATOR="','"

# core/ is firmware code written for GCC 10 on ARM; its warnings are the firmware build's
# business, so they're off here. The host's own code is held to -Wall -Wextra -Werror.
CORE_CXXFLAGS  := -std=gnu++20 $(OPT) -fno-rtti -fno-exceptions -include cstdint -include cassert -include optional \
  -w -MMD -MP $(DEVICE_DEFINES) $(CORE_INC)
CORE_CFLAGS    := $(OPT) -w -MMD -MP $(DEVICE_DEFINES) $(CORE_INC)
SYNTH_CXXFLAGS := -std=c++20 $(OPT) -fno-rtti -fno-exceptions -include cstdint -w -MMD -MP -fsingle-precision-constant \
  $(SYNTH_DEFINES) $(SYNTH_INC)
SYNTH_CFLAGS   := $(OPT) -w -MMD -MP $(SYNTH_DEFINES) $(SYNTH_INC)
HOST_CXXFLAGS  := -std=gnu++20 $(OPT) -fno-rtti -fno-exceptions -include cstdint -include cassert -Wall -Wextra -Werror \
  -Wno-unused-parameter -MMD -MP $(DEVICE_DEFINES) $(CORE_INC) -I3rdparty

# The borrowed card code sees the host's shim/ headers before the IMX ones they replace.
FS_INC := -Iconfig -Ishim -Isource $(filter-out -Iconfig -Isource,$(CORE_INC)) -I$(IMX)/source -I$(IMX)/config \
  -I$(IMX)/sdmmc/sd -I$(IMX)/fatfs/source
FS_CXXFLAGS := -std=gnu++20 $(OPT) -fno-rtti -fno-exceptions -include cstdint -include cassert -w -MMD -MP \
  $(DEVICE_DEFINES) $(FS_INC)
FS_CFLAGS   := $(OPT) -w -MMD -MP $(DEVICE_DEFINES) -Iconfig -Ishim -I$(IMX)/config -I$(IMX)/fatfs/source
# The FT812 driver has to find the IMX FT812.h, not core's header of the same name.
FT_INC := -Iconfig -Ishim -I$(IMX)/3rdparty/FT812 -I$(IMX)/source -I$(CORE)/include -I$(CORE)/config
FT_CXXFLAGS := -std=gnu++20 $(OPT) -fno-rtti -fno-exceptions -include cstdint -w -MMD -MP $(DEVICE_DEFINES) $(FT_INC)
# HostDisk.cpp and HostPlatform.cpp reach into both, so the host code gets the shim and IMX dirs too.
HOST_CXXFLAGS += -Ishim -I$(IMX)/source -I$(IMX)/config -I$(IMX)/sdmmc/sd -I$(IMX)/fatfs/source

LIBS := -lpthread -lm
ifeq ($(WINDOW),1)
HOST_CXXFLAGS += -DHOST_WINDOW $(shell pkg-config --cflags sdl2)
LIBS += $(shell pkg-config --libs sdl2)
endif

# -- rules -------------------------------------------------------------------------------------
all: $(TARGET)

$(TARGET): $(CORE_OBJS) $(SYNTH_OBJS) $(BORROW_OBJS) $(HOST_OBJS)
	$(CXX) $(LDOPT) -o $@ $^ $(LIBS)

define compile
$(call obj,$(1)): $(1)
	@mkdir -p $$(dir $$@)
	@echo "  $(3)  $$<"
	@$(2) -c $$< -o $$@
endef
$(foreach f,$(CORE_CPP),$(eval $(call compile,$(f),$(CXX) $(CORE_CXXFLAGS),CXX)))
$(foreach f,$(CORE_C),$(eval $(call compile,$(f),$(CC) $(CORE_CFLAGS),CC )))
$(foreach f,$(SYNTH_CPP) $(SYNTH_CC),$(eval $(call compile,$(f),$(CXX) $(SYNTH_CXXFLAGS),CXX)))
$(foreach f,$(SYNTH_C),$(eval $(call compile,$(f),$(CC) $(SYNTH_CFLAGS),CC )))
$(foreach f,$(BORROW_FS),$(eval $(call compile,$(f),$(CXX) $(FS_CXXFLAGS),CXX)))
$(foreach f,$(BORROW_FS_C),$(eval $(call compile,$(f),$(CC) $(FS_CFLAGS),CC )))
$(foreach f,$(BORROW_FT),$(eval $(call compile,$(f),$(CXX) $(FT_CXXFLAGS),CXX)))
$(foreach f,$(HOST_CPP),$(eval $(call compile,$(f),$(CXX) $(HOST_CXXFLAGS),CXX)))

clean:
	rm -rf $(BUILD_DIR)

-include $(shell find $(BUILD_DIR) -name '*.d' 2>/dev/null)

.PHONY: all clean
