# Tracker Looper.
#
#   make test      the engine's host tests (g++, AddressSanitizer + UBSan, -Werror)
#   make sim       the looper in the host simulator: host/build/looper-sim
#   make device    the firmware image for the original Tracker: build-device/TrackerLooper_<version>.ptf
#                  needs the GNU Arm toolchain 10.3-2021.10: TOOLCHAIN=/path/to/bin/arm-none-eabi-
#
# The device image is platforms/mk66, unchanged, linked against the looper where it normally
# links the tracker firmware: the looper builds its own libTracker.a and hands the platform
# makefile a TRACKER_DIR that holds it.

VERSION   ?= 0.1-dev
TOOLCHAIN ?= arm-none-eabi-
ROOT      := ..
CORE      := $(ROOT)/core
DEV       := build-device
LIB_DIR   := $(DEV)/tracker/build-MK66-ORIGINAL

# The tracker firmware's perform engine modules: the looper's modulation effect is one of them.
PERFORM   := $(CORE)/AudioEngine/performEngine

include sources.mk

# -- host tests --------------------------------------------------------------------------------
test:
	@mkdir -p build-test
	$(CXX) -std=gnu++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Isource -I$(PERFORM) \
	  tests/engine_test.cpp source/engine/Engine.cpp source/engine/Fx.cpp $(PERFORM)/PerformModules.cpp -o build-test/engine_test
	./build-test/engine_test
	$(CXX) -std=gnu++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Isource -I$(PERFORM) \
	  tests/pager_test.cpp source/engine/Engine.cpp source/engine/Fx.cpp source/engine/Pager.cpp $(PERFORM)/PerformModules.cpp -o build-test/pager_test
	./build-test/pager_test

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
  -Isource -I$(CORE)/include -I$(CORE)/libs -I$(CORE)/libs/fonts -I$(PERFORM) -I$(CORE)/config
CORE_FLAGS := -std=gnu++20 $(ARM_FLAGS) -includecstdint -w -fno-builtin \
  -I$(CORE)/include -I$(CORE)/config -I$(CORE)/source -I$(CORE)/libs -I$(CORE)/libs/fonts -I$(CORE)/libs/NewDisplay -I$(PERFORM)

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
	  TARGET=TrackerLooper TARGET_POSTFIX=$(VERSION)
	cp $(DEV)/platform/TrackerLooper_$(VERSION).ptf $(DEV)/
	@ls -l $(DEV)/TrackerLooper_$(VERSION).ptf

clean:
	rm -rf build-test build-device host/build host/build-window host/build-debug

-include $(shell find $(DEV)/obj -name '*.d' 2>/dev/null)

.PHONY: test sim device clean
