# Builds the Perform starter kit (see README.md). `make` writes it to ./starter and zips it.
# Host tool: plain g++ against the real engine sources, nothing here goes into the firmware.
ROOT := ../..
ENGINE := $(ROOT)/core/AudioEngine/performEngine
CXX ?= g++
CXXFLAGS := -std=gnu++20 -O2 -Wall -Wextra -Werror -fno-exceptions -fno-rtti -I$(ENGINE) -I$(ROOT)/core/effector
SRCS := make_starter.cpp $(ENGINE)/PerformEngine.cpp $(ENGINE)/PerformModules.cpp $(ENGINE)/PerformMovesList.cpp $(ENGINE)/PerformPtfxModule.cpp

kit: build/make_starter
	rm -rf starter
	./build/make_starter starter
	cp README.md starter/README.md
	rm -f build/perform-starter.zip && cd starter && zip -qr ../build/perform-starter.zip .

build/make_starter: $(SRCS) $(wildcard $(ENGINE)/*.h)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(SRCS) -lm -o $@

clean:
	rm -rf build starter

.PHONY: kit clean
