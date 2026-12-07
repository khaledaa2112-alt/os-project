.RECIPEPREFIX = >
CC      := gcc
CFLAGS  := -std=gnu17 -Wall -Wextra -Wpedantic -O0 -g -Iinclude
LDFLAGS := -pthread
SRC     := $(wildcard src/*.c)
BIN     := $(patsubst src/%.c,build/%,$(SRC))

all: $(BIN)

build/%: src/%.c include/common.h | build
> $(CC) $(CFLAGS) $< -o $@ $(LDFLAGS)

build:
> mkdir -p build

tsan: CFLAGS  += -fsanitize=thread
tsan: LDFLAGS += -fsanitize=thread
tsan: clean all

asan: CFLAGS  += -fsanitize=address,undefined
asan: LDFLAGS += -fsanitize=address,undefined
asan: clean all

clean:
> rm -rf build

.PHONY: all clean tsan asan

run: all
> ./scripts/run.sh

test: all
> ./tests/run_tests.sh

.PHONY: run test
