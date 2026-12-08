# Native tests for the protocol core (the app itself is built by scripts/build-legacy-mac.sh)
CFLAGS ?= -O1 -g
test: build/test_core
	./build/test_core
build/test_core: tests/test_core.c src/hbs_core.c src/hbs_core.h
	@mkdir -p build
	$(CC) $(CFLAGS) -std=gnu99 -Wall -Wextra -Wno-unused-parameter -o $@ tests/test_core.c src/hbs_core.c -lz -lpthread
clean:
	rm -rf build
.PHONY: test clean
