# rodeo-groovebox on the host, no board:
#   seq_test.cpp     the sequencer: clock, timing, swing, gates and ties, patterns,
#                    lengths, mutes, drum lanes, chords, recording, MIDI clock in, the TRS out;
#                    and the LFO's shapes and rates
#   render_test.cpp  the starter patterns through the sequencer, the four engines
#                    and the mix, with real DaisySP: levels, each track, MIDI out,
#                    random settings
#
#   make test     build and run both
#   make clean
#
# The render test needs DaisySP and its DaisySP-LGPL submodule (the reverb):
#   git submodule update --init rodeo-sdk/DaisySP
#   git -C rodeo-sdk/DaisySP submodule update --init DaisySP-LGPL
# `make DAISYSP=<path>` uses another checkout's. CXX is whatever make has (CI
# sets clang++, as for the SDK's tests).

DAISYSP ?= ../../../../rodeo-sdk/DaisySP
COMMON  ?= ../../../../rodeo-sdk/common
SRC      = ../src
BUILD    = build

DSP_SOURCES = $(shell find $(DAISYSP)/Source $(DAISYSP)/DaisySP-LGPL/Source -name '*.cpp' 2>/dev/null)
DSP_DIRS    = $(shell find $(DAISYSP)/Source $(DAISYSP)/DaisySP-LGPL/Source -type d 2>/dev/null)
DSP_OBJECTS = $(patsubst $(DAISYSP)/%.cpp,$(BUILD)/daisysp/%.o,$(DSP_SOURCES))

CXXFLAGS += -std=gnu++17 -O2 -g -Wall
INCLUDES  = -I stub -I $(SRC) -I $(COMMON) $(addprefix -isystem ,$(DSP_DIRS))
OURS      = seq sound lfo insert synth params store_text
HEADERS   = $(wildcard $(SRC)/*.h)

.PHONY: test clean check-submodules
test: $(BUILD)/seq_test $(BUILD)/render_test
	./$(BUILD)/seq_test
	./$(BUILD)/render_test

$(BUILD)/seq_test: seq_test.cpp $(SRC)/seq.cpp $(SRC)/seq.h $(SRC)/lfo.cpp $(SRC)/lfo.h $(SRC)/trs_out.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -Wextra -I $(SRC) seq_test.cpp $(SRC)/seq.cpp $(SRC)/lfo.cpp -o $@

check-submodules:
	@test -f $(DAISYSP)/Source/daisysp.h || { echo "render test: needs the DaisySP submodule"; exit 1; }
	@test -f $(DAISYSP)/DaisySP-LGPL/Source/daisysp-lgpl.h || { echo "render test: needs DaisySP-LGPL (git -C rodeo-sdk/DaisySP submodule update --init DaisySP-LGPL)"; exit 1; }

$(BUILD)/render_test: check-submodules $(DSP_OBJECTS) $(addprefix $(BUILD)/,$(addsuffix .o,$(OURS))) $(BUILD)/render_test.o
	$(CXX) $(DSP_OBJECTS) $(addprefix $(BUILD)/,$(addsuffix .o,$(OURS))) $(BUILD)/render_test.o -o $@

# DaisySP isn't ours: no warnings from it. DaisySP-LGPL's allpass.h uses size_t
# without <stddef.h> (macOS's libc++ doesn't bring it in), hence the -include.
$(BUILD)/daisysp/%.o: $(DAISYSP)/%.cpp
	@mkdir -p $(dir $@)
	@$(CXX) $(CXXFLAGS) -w -include stddef.h $(INCLUDES) -c $< -o $@

$(BUILD)/%.o: $(SRC)/%.cpp $(HEADERS)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/render_test.o: render_test.cpp $(HEADERS)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -rf $(BUILD)
