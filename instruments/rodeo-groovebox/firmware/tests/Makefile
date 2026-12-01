# rodeo-groovebox on the host, no board:
#   seq_test.cpp   the sequencer: clock, timing, swing, gates and ties, patterns,
#                  lengths, mutes, drum lanes, chords, recording, MIDI clock in
#
#   make test     build and run
#   make clean
# CXX is whatever make has (CI sets clang++, as for the SDK's tests).

SRC   = ../src
BUILD = build

CXXFLAGS += -std=gnu++17 -O2 -g -Wall -Wextra

.PHONY: test clean
test: $(BUILD)/seq_test
	./$(BUILD)/seq_test

$(BUILD)/seq_test: seq_test.cpp $(SRC)/seq.cpp $(SRC)/seq.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -I $(SRC) seq_test.cpp $(SRC)/seq.cpp -o $@

clean:
	rm -rf $(BUILD)
