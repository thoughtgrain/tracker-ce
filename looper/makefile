# Loopsie (the Tracker looper firmware).
#
#   make test      the engine's host tests (g++, AddressSanitizer + UBSan, -Werror)
#   make sim       the looper in the host simulator: host/build/looper-sim
#   make cost      estimate the audio load on the original Tracker: the engine's ARM code in a
#                  Cortex-M4 emulator (tools/cost; needs the toolchain and pip's unicorn,
#                  capstone and pyelftools)
#   make device    the firmware image for the original Tracker: build-device/PolyendTracker_Loopsie.ptf
#                  needs the GNU Arm toolchain 10.3-2021.10: TOOLCHAIN=/path/to/bin/arm-none-eabi-
#
# The device image is platforms/mk66, unchanged, linked against the looper where it normally
# links the tracker firmware: the looper builds its own libTracker.a and hands the platform
# makefile a TRACKER_DIR that holds it.

VERSION   ?= 0.1-dev
# The image is PolyendTracker_<IMAGE_TAG>.ptf. The prefix has to stay: the tracker firmware's
# Config page only lists names that start with PolyendTracker. And the tag has to stay short:
# the update bootloader reads the name into 32 bytes, so 32 characters or more and it can't
# find the file (it flashed another firmware from the card instead). "Loopsie" makes the name
# 26 characters. (It was Loop1, 24 characters, the same as the stock PolyendTracker_1.6.0.ptf.)
IMAGE_TAG ?= Loopsie
TOOLCHAIN ?= arm-none-eabi-
ROOT      := ..
CORE      := $(ROOT)/core
DEV       := build-device
LIB_DIR   := $(DEV)/tracker/build-MK66-ORIGINAL

# The tracker firmware's perform engine modules: the looper's modulation effect is one of them.
PERFORM   := $(CORE)/AudioEngine/performEngine
# Mutable Instruments' Clouds and the parts of stmlib it needs, as they came (MIT).
MUTABLE   := third_party/mutable

include sources.mk

# -- host tests --------------------------------------------------------------------------------
test:
	@mkdir -p build-test
	$(CXX) -std=gnu++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Isource -I$(MUTABLE) -I$(PERFORM) \
	  tests/engine_test.cpp source/engine/Engine.cpp source/engine/Fx.cpp source/engine/Clouds.cpp $(PERFORM)/PerformModules.cpp -o build-test/engine_test
	./build-test/engine_test
	$(CXX) -std=gnu++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Isource -I$(MUTABLE) -I$(PERFORM) \
	  tests/pager_test.cpp source/engine/Engine.cpp source/engine/Fx.cpp source/engine/Clouds.cpp source/engine/Pager.cpp $(PERFORM)/PerformModules.cpp -o build-test/pager_test
	./build-test/pager_test
	$(CXX) -std=gnu++20 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined -Isource \
	  -I$(CORE)/include -I$(CORE)/config -I$(CORE)/source -I$(CORE)/FileManager -I$(ROOT)/platforms/host/config \
	  tests/sample_test.cpp source/ui/SampleFile.cpp $(CORE)/FileManager/AudioDataUtilities.cpp -o build-test/sample_test
	./build-test/sample_test
	$(CXX) -std=gnu++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Isource \
	  tests/import_test.cpp source/import/TrackerRender.cpp -o build-test/import_test
	./build-test/import_test

sim:
	$(MAKE) -C host

# -- device ------------------------------------------------------------------------------------
# The same CPU and code-generation flags core/makefile uses for the MK66, so the library is
# built the way the platform expects. No double anywhere: this FPU is single precision, and
# -Wdouble-promotion with -Werror keeps a stray 0.5 from turning into a library call.
ARM_FLAGS := -MMD -MP -fno-common -g -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -specs=nano.specs \
  -c -ffunction-sections -fdata-sections -ffreestanding -O2 -DNDEBUG -fno-rtti -fno-exceptions -felide-constructors \
  -D__NEWLIB__ -DKINETISK -D__MK66FX1M0__ -DF_CPU=180000000
LOOPER_FLAGS := -std=gnu++17 $(ARM_FLAGS) -Wall -Wextra -Werror -Wdouble-promotion -fsingle-precision-constant \
  -DLOOPER_SAMPLE_RATE=44117.647f -DLOOPER_VERSION=\"$(VERSION)\" \
  -Isource -I$(MUTABLE) -I$(CORE)/include -I$(CORE)/libs -I$(CORE)/libs/fonts -I$(PERFORM) -I$(CORE)/config \
  -I$(CORE)/FileManager -I$(CORE)/source
CORE_FLAGS := -std=gnu++20 $(ARM_FLAGS) -includecstdint -w -fno-builtin \
  -I$(CORE)/include -I$(CORE)/config -I$(CORE)/source -I$(CORE)/libs -I$(CORE)/libs/fonts -I$(CORE)/libs/NewDisplay -I$(PERFORM) -I$(CORE)/FileManager

LOOPER_OBJS := $(patsubst %.cpp,$(DEV)/obj/looper/%.o,$(LOOPER_SOURCES))
CORE_OBJS   := $(patsubst %.cpp,$(DEV)/obj/core/%.o,$(LOOPER_CORE_SOURCES))

$(DEV)/obj/looper/%.o: %.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX  $<"
	@$(TOOLCHAIN)c++ $(LOOPER_FLAGS) -o $@ $<

$(DEV)/obj/core/%.o: $(CORE)/%.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX  $<"
	@$(TOOLCHAIN)c++ $(CORE_FLAGS) -o $@ $<

$(LIB_DIR)/libTracker.a: $(LOOPER_OBJS) $(CORE_OBJS)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(TOOLCHAIN)ar -rc $@ $^
	@ln -sfn ../../$(CORE)/include $(DEV)/tracker/include

device: $(LIB_DIR)/libTracker.a
	$(MAKE) -C $(ROOT)/platforms/mk66 PRODUCT=ORIGINAL TOOLCHAIN=$(TOOLCHAIN) \
	  TRACKER_DIR=../../looper/$(DEV)/tracker BUILD_DIR=../../looper/$(DEV)/platform \
	  TARGET=PolyendTracker TARGET_POSTFIX=$(IMAGE_TAG) BUILD_ID_STR=$(VERSION)
	cp $(DEV)/platform/PolyendTracker_$(IMAGE_TAG).ptf $(DEV)/
	@ls -l $(DEV)/PolyendTracker_$(IMAGE_TAG).ptf

clean:
	rm -rf build-test build-device host/build host/build-window host/build-debug

-include $(shell find $(DEV)/obj -name '*.d' 2>/dev/null)

.PHONY: cost test sim device clean

# -- cost estimate -----------------------------------------------------------------------------
# The engine alone, compiled the way the device build compiles it, for tools/cost/cost.py to
# run in an emulator. Linked without --gc-sections: nothing calls the harness's functions but
# the script.
COST := build-cost
COST_CPU := -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb
COST_FLAGS := -fno-common -g $(COST_CPU) -c -ffunction-sections -fdata-sections -ffreestanding -O2 -DNDEBUG \
  -fno-rtti -fno-exceptions -felide-constructors -fno-use-cxa-atexit -D__NEWLIB__ -DKINETISK -D__MK66FX1M0__ \
  -DF_CPU=180000000 -DLOOPER_SAMPLE_RATE=44117.647f -Isource -I$(MUTABLE) -I$(CORE)/include -I$(PERFORM) -I$(CORE)/config
COST_ARGS ?= --profile

$(COST)/cost.elf: tools/cost/harness.cpp tools/cost/cost.ld source/engine/Engine.cpp source/engine/Fx.cpp source/engine/Clouds.cpp \
  $(PERFORM)/PerformModules.cpp $(wildcard source/engine/*.h)
	@mkdir -p $(COST)
	$(TOOLCHAIN)c++ -std=gnu++17 $(COST_FLAGS) -Wall -Wextra -Werror -Wdouble-promotion -fsingle-precision-constant \
	  tools/cost/harness.cpp -o $(COST)/harness.o
	$(TOOLCHAIN)c++ -std=gnu++17 $(COST_FLAGS) -Wall -Wextra -Werror -Wdouble-promotion -fsingle-precision-constant \
	  source/engine/Engine.cpp -o $(COST)/Engine.o
	$(TOOLCHAIN)c++ -std=gnu++17 $(COST_FLAGS) -Wall -Wextra -Werror -Wdouble-promotion -fsingle-precision-constant \
	  source/engine/Fx.cpp -o $(COST)/Fx.o
	$(TOOLCHAIN)c++ -std=gnu++17 $(COST_FLAGS) -Wall -Wextra -Werror -Wdouble-promotion -fsingle-precision-constant \
	  source/engine/Clouds.cpp -o $(COST)/Clouds.o
	$(TOOLCHAIN)c++ -std=gnu++20 $(COST_FLAGS) -includecstdint -w -fno-builtin -I$(CORE)/source \
	  $(PERFORM)/PerformModules.cpp -o $(COST)/PerformModules.o
	$(TOOLCHAIN)c++ $(COST_CPU) -specs=nano.specs -specs=nosys.specs -nostartfiles -T tools/cost/cost.ld \
	  $(COST)/harness.o $(COST)/Engine.o $(COST)/Fx.o $(COST)/Clouds.o $(COST)/PerformModules.o -o $@

cost: $(COST)/cost.elf
	python3 tools/cost/cost.py $(COST)/cost.elf --csv $(COST)/cost.csv $(COST_ARGS)
