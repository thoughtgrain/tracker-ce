# The looper in the host simulator: the looper's own code, with platforms/host standing in for
# the Tracker's hardware. Same runner, script commands and screenshots as tracker-sim.
#
#   make             builds build/looper-sim (headless: no SDL2 needed)
#   make WINDOW=1    with the window (needs SDL2)
#   make DEBUG=1     -O0 with AddressSanitizer and UBSan
#
# Nothing here is part of a firmware build.

WINDOW ?= 0
ROOT   := ../..
CORE   := $(ROOT)/core
H      := $(ROOT)/platforms/host
IMX    := $(ROOT)/platforms/imx
LOOPER := ..

# MEMORY=<bytes> builds with that much loop memory instead of the Tracker's 16 MB, so the
# long-loop tests reach the card in seconds instead of minutes.
BUILD_DIR := build$(if $(filter 1,$(WINDOW)),-window,)$(if $(DEBUG),-debug,)$(if $(MEMORY),-small,)
TARGET    := $(BUILD_DIR)/looper-sim

include $(LOOPER)/sources.mk

LOOPER_CPP := $(addprefix $(LOOPER)/,$(LOOPER_SOURCES))
CORE_CPP   := $(addprefix $(CORE)/,$(LOOPER_CORE_SOURCES))
HOST_CPP   := $(filter-out $(H)/source/Window.cpp,$(wildcard $(H)/source/*.cpp))
BORROW_FS  := $(IMX)/source/FileSystemImpl.cpp $(IMX)/source/ConfigManagerImpl.cpp \
  $(IMX)/source/CrcCalculatorImpl.cpp $(IMX)/sdmmc/sd/SD.cpp $(IMX)/sdmmc/sd/SdFile.cpp
BORROW_FS_C := $(IMX)/fatfs/source/ff.c $(IMX)/fatfs/source/ffunicode.c
BORROW_FT  := $(IMX)/source/DisplayDriverImpl.cpp $(IMX)/3rdparty/FT812/API_Layer.cpp \
  $(IMX)/3rdparty/FT812/EVE_Layer.cpp $(IMX)/3rdparty/FT812/MCU_Layer.cpp
ifeq ($(WINDOW),1)
HOST_CPP   += $(H)/source/Window.cpp
endif

obj = $(BUILD_DIR)/obj/$(subst ../,,$(basename $(1))).o
ALL_SRC := $(LOOPER_CPP) $(CORE_CPP) $(HOST_CPP) $(BORROW_FS) $(BORROW_FS_C) $(BORROW_FT)
OBJS := $(foreach f,$(ALL_SRC),$(call obj,$(f)))

ifdef DEBUG
OPT   := -O0 -g -fsanitize=address,undefined -fno-omit-frame-pointer
LDOPT := -fsanitize=address,undefined
else
OPT   := -O2 -g
LDOPT :=
endif

# The simulated hardware is a Tracker+ board (that's what platforms/host models), so the host
# and borrowed files get the defines they're written for. The looper's own code sees none of
# them: it only knows the Platform interface.
DEVICE_DEFINES := -D__NEWLIB__ -DKINETISK -D__MK66FX1M0__ -DF_CPU=180000000 -DUSB_MIDI -DTEENSYDUINO=142 \
  -DARDUINO=10805 -DLAYOUT_US_ENGLISH -DPLATFORM_IMX -DTRACKER_HOST
CORE_INC := -I$(H)/config -I$(H)/source -I$(CORE)/include -I$(CORE)/config -I$(CORE)/source -I$(CORE)/libs \
  -I$(CORE)/libs/fonts -I$(CORE)/libs/NewDisplay -I$(ROOT)/util/include -I$(CORE)/AudioEngine/performEngine -I$(CORE)/FileManager

LOOPER_CXXFLAGS := -std=gnu++17 $(OPT) -fno-rtti -fno-exceptions -Wall -Wextra -Werror -MMD -MP \
  -DLOOPER_SAMPLE_RATE=44100.0f $(if $(MEMORY),-DLOOPER_MEMORY_BYTES=$(MEMORY)u,) -I$(LOOPER)/source -I$(LOOPER)/third_party/mutable -I$(CORE)/include -I$(CORE)/libs -I$(CORE)/libs/fonts -I$(CORE)/AudioEngine/performEngine -I$(CORE)/FileManager -I$(CORE)/source
CORE_CXXFLAGS := -std=gnu++20 $(OPT) -fno-rtti -fno-exceptions -include cstdint -w -MMD -MP $(DEVICE_DEFINES) $(CORE_INC)
HOST_CXXFLAGS := -std=gnu++20 $(OPT) -fno-rtti -fno-exceptions -include cstdint -include cassert -Wall -Wextra -Werror \
  -Wno-unused-parameter -MMD -MP $(DEVICE_DEFINES) $(CORE_INC) -I$(H)/3rdparty -I$(H)/shim -I$(IMX)/source \
  -I$(IMX)/config -I$(IMX)/sdmmc/sd -I$(IMX)/fatfs/source
FS_INC := -I$(H)/config -I$(H)/shim -I$(H)/source $(filter-out -I$(H)/config -I$(H)/source,$(CORE_INC)) \
  -I$(IMX)/source -I$(IMX)/config -I$(IMX)/sdmmc/sd -I$(IMX)/fatfs/source
FS_CXXFLAGS := -std=gnu++20 $(OPT) -fno-rtti -fno-exceptions -include cstdint -include cassert -w -MMD -MP \
  $(DEVICE_DEFINES) $(FS_INC)
FS_CFLAGS := $(OPT) -w -MMD -MP $(DEVICE_DEFINES) -I$(H)/config -I$(H)/shim -I$(IMX)/config -I$(IMX)/fatfs/source
FT_INC := -I$(H)/config -I$(H)/shim -I$(IMX)/3rdparty/FT812 -I$(IMX)/source -I$(CORE)/include -I$(CORE)/config
FT_CXXFLAGS := -std=gnu++20 $(OPT) -fno-rtti -fno-exceptions -include cstdint -w -MMD -MP $(DEVICE_DEFINES) $(FT_INC)

LIBS := -lpthread -lm
ifeq ($(WINDOW),1)
HOST_CXXFLAGS += -DHOST_WINDOW $(shell pkg-config --cflags sdl2)
LIBS += $(shell pkg-config --libs sdl2)
endif

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(LDOPT) -o $@ $^ $(LIBS)

define compile
$(call obj,$(1)): $(1)
	@mkdir -p $$(dir $$@)
	@echo "  $(3)  $$<"
	@$(2) -c $$< -o $$@
endef
$(foreach f,$(LOOPER_CPP),$(eval $(call compile,$(f),$(CXX) $(LOOPER_CXXFLAGS),CXX)))
$(foreach f,$(CORE_CPP),$(eval $(call compile,$(f),$(CXX) $(CORE_CXXFLAGS),CXX)))
$(foreach f,$(HOST_CPP),$(eval $(call compile,$(f),$(CXX) $(HOST_CXXFLAGS),CXX)))
$(foreach f,$(BORROW_FS),$(eval $(call compile,$(f),$(CXX) $(FS_CXXFLAGS),CXX)))
$(foreach f,$(BORROW_FS_C),$(eval $(call compile,$(f),$(CC) $(FS_CFLAGS),CC )))
$(foreach f,$(BORROW_FT),$(eval $(call compile,$(f),$(CXX) $(FT_CXXFLAGS),CXX)))

clean:
	rm -rf $(BUILD_DIR)

-include $(shell find $(BUILD_DIR) -name '*.d' 2>/dev/null)

.PHONY: all clean
