# Host-side tests: make -C test/host
CXX ?= c++
SRC := ../../src

.PHONY: test
test: build/ics_test
	./build/ics_test

build/ics_test: ics_test.cpp $(SRC)/Ics.cpp $(SRC)/Ics.h | build
	$(CXX) -std=c++17 -O1 -Wall -I$(SRC) ics_test.cpp $(SRC)/Ics.cpp -o $@

build:
	mkdir -p build
