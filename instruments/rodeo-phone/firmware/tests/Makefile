# rodeo-phone on the host, no board:
#   arp_test.cpp     the arpeggiator: patterns, latch, the riff, gate, MIDI clock
#   render_test.cpp  the arp's riff through the real synth.cpp and DaisySP: every
#                    shape stays finite, sounds, and leaves headroom
#
#   make test     build and run both
#   make clean
#
# Needs DaisySP and its DaisySP-LGPL submodule (the synth's reverb):
#   git submodule update --init rodeo-sdk/DaisySP
#   git -C rodeo-sdk/DaisySP submodule update --init DaisySP-LGPL
# CXX is whatever make has (CI sets clang++, as for the SDK's tests).

DAISYSP = ../../../../rodeo-sdk/DaisySP
SRC     = ../src
BUILD   = build

DSP_SOURCES = $(shell find $(DAISYSP)/Source $(DAISYSP)/DaisySP-LGPL/Source -name '*.cpp' 2>/dev/null)
DSP_DIRS    = $(shell find $(DAISYSP)/Source $(DAISYSP)/DaisySP-LGPL/Source -type d 2>/dev/null)
DSP_OBJECTS = $(patsubst $(DAISYSP)/%.cpp,$(BUILD)/daisysp/%.o,$(DSP_SOURCES))

CXXFLAGS += -std=gnu++17 -O2 -g -Wall
INCLUDES  = -I stub -I $(SRC) $(addprefix -isystem ,$(DSP_DIRS)) # DaisySP: its warnings aren't ours

.PHONY: test clean check-submodules
test: $(BUILD)/arp_test $(BUILD)/render_test
	./$(BUILD)/arp_test
	./$(BUILD)/render_test

$(BUILD)/arp_test: arp_test.cpp $(SRC)/arp.cpp $(SRC)/arp.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -Wextra -I $(SRC) arp_test.cpp $(SRC)/arp.cpp -o $@

check-submodules:
	@test -f $(DAISYSP)/Source/daisysp.h || { echo "render test: needs the DaisySP submodule"; exit 1; }
	@test -f $(DAISYSP)/DaisySP-LGPL/Source/daisysp-lgpl.h || { echo "render test: needs DaisySP-LGPL (git -C rodeo-sdk/DaisySP submodule update --init DaisySP-LGPL)"; exit 1; }

$(BUILD)/render_test: check-submodules $(DSP_OBJECTS) $(BUILD)/synth.o $(BUILD)/arp.o $(BUILD)/render_test.o
	$(CXX) $(DSP_OBJECTS) $(BUILD)/synth.o $(BUILD)/arp.o $(BUILD)/render_test.o -o $@

# DaisySP isn't ours: no warnings from it. DaisySP-LGPL's allpass.h uses size_t
# without <stddef.h>; Linux's libstdc++ brings it in through <math.h>, macOS's
# libc++ doesn't, so it's included here rather than patched in the submodule.
$(BUILD)/daisysp/%.o: $(DAISYSP)/%.cpp
	@mkdir -p $(dir $@)
	@$(CXX) $(CXXFLAGS) -w -include stddef.h $(INCLUDES) -c $< -o $@

$(BUILD)/%.o: $(SRC)/%.cpp $(SRC)/synth.h $(SRC)/arp.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/render_test.o: render_test.cpp $(SRC)/synth.h $(SRC)/arp.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -rf $(BUILD)
