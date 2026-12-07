# rodeo-demo's synth on the host (synth_test.cpp): the real synth.cpp and the
# real DaisySP, a dense part rendered through it and the output measured for
# headroom, stability and levels. And its CC map and preset files
# (preset_cc_test.cpp): CCs there and back, presets saved and read back. No board.
#
#   make test     build and run (about a minute)
#   make clean
#
# Needs DaisySP and its DaisySP-LGPL submodule (the reverb):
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
test: $(BUILD)/synth_test $(BUILD)/preset_cc_test
	./$(BUILD)/preset_cc_test
	./$(BUILD)/synth_test

check-submodules:
	@test -f $(DAISYSP)/Source/daisysp.h || { echo "synth tests: needs the DaisySP submodule"; exit 1; }
	@test -f $(DAISYSP)/DaisySP-LGPL/Source/daisysp-lgpl.h || { echo "synth tests: needs DaisySP-LGPL (git -C rodeo-sdk/DaisySP submodule update --init DaisySP-LGPL)"; exit 1; }

$(BUILD)/synth_test: check-submodules $(DSP_OBJECTS) $(BUILD)/synth.o $(BUILD)/kit.o $(BUILD)/synth_test.o
	$(CXX) $(DSP_OBJECTS) $(BUILD)/synth.o $(BUILD)/kit.o $(BUILD)/synth_test.o -o $@

$(BUILD)/preset_cc_test: check-submodules $(DSP_OBJECTS) $(BUILD)/synth.o $(BUILD)/kit.o $(BUILD)/cc.o $(BUILD)/preset_text.o $(BUILD)/preset_cc_test.o
	$(CXX) $(DSP_OBJECTS) $(BUILD)/synth.o $(BUILD)/kit.o $(BUILD)/cc.o $(BUILD)/preset_text.o $(BUILD)/preset_cc_test.o -o $@

$(BUILD)/cc.o: $(SRC)/cc.cpp $(SRC)/cc.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/preset_text.o: $(SRC)/preset_text.cpp $(SRC)/preset_text.h $(SRC)/presets.h $(SRC)/synth.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

# DaisySP isn't ours: no warnings from it. DaisySP-LGPL's allpass.h uses size_t
# without <stddef.h>; Linux's libstdc++ brings it in through <math.h>, macOS's
# libc++ doesn't, so it's included here rather than patched in the submodule.
$(BUILD)/daisysp/%.o: $(DAISYSP)/%.cpp
	@mkdir -p $(dir $@)
	@$(CXX) $(CXXFLAGS) -w -include stddef.h $(INCLUDES) -c $< -o $@

$(BUILD)/synth.o: $(SRC)/synth.cpp $(SRC)/synth.h $(SRC)/samples.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/%.o: %.cpp $(SRC)/synth.h $(SRC)/samples.h $(SRC)/cc.h $(SRC)/preset_text.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -rf $(BUILD)
