CC      ?= gcc
CFLAGS  ?= -std=c99 -O2 -Wall -Wextra -Iinclude
LDFLAGS ?=

BIN   = bin/rvsim
SRCS  = $(wildcard src/*.c)
OBJS  = $(patsubst src/%.c,build/%.o,$(SRCS))

all: $(BIN)

$(BIN): $(OBJS)
	@mkdir -p bin
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDFLAGS)

build/%.o: src/%.c include/sim.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c -o $@ $<

test: $(BIN)
	@sh tests/run_tests.sh

run: $(BIN)
	@./$(BIN) asm/01_sum100.s --diagram 20

clean:
	rm -rf build bin

.PHONY: all test run clean