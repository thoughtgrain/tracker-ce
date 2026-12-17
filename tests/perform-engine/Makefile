# Host test for the perform engine (core/AudioEngine/performEngine).
# `make` builds and runs it; `make print-goldens` prints new hashes after an intended change.
ROOT := ../..
ENGINE := $(ROOT)/core/AudioEngine/performEngine
CXX ?= g++
CXXFLAGS := -std=gnu++20 -O1 -g -Wall -Wextra -Werror -ffp-contract=off -fno-exceptions -fno-rtti \
            -fsanitize=address,undefined -I$(ENGINE) -I$(ROOT)/core/effector
include goldens.mk
SRCS := test_perform_engine.cpp $(ENGINE)/PerformEngine.cpp $(ENGINE)/PerformModules.cpp $(ENGINE)/PerformMovesList.cpp $(ENGINE)/PerformPtfxModule.cpp

test: build/test
	./build/test

build/test: $(SRCS) $(wildcard $(ENGINE)/*.h) goldens.mk
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(GOLDENS) $(SRCS) -lm -o $@

build/test-nogoldens: $(SRCS) $(wildcard $(ENGINE)/*.h)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(SRCS) -lm -o $@

print-goldens: build/test-nogoldens
	./build/test-nogoldens --print-goldens | awk '$$2 ~ /^0x/ { printf "G_%s := %s\n", $$1, $$2 }'

clean:
	rm -rf build

.PHONY: test print-goldens clean
