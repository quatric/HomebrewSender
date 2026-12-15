# Native tests for the portable code (the apps are built by scripts/build-macos.sh,
# scripts/build-legacy-mac.sh and scripts/build-all.sh)
CFLAGS ?= -O1 -g
WARN    = -std=gnu99 -Wall -Wextra -Wno-unused-parameter
test: build/test_core build/test_zlib build/test_updater build/test_crashreport
	./build/test_zlib
	./build/test_core
	./build/test_updater
	./build/test_crashreport
build/test_core: tests/test_core.c src/hbs_core.c src/hbs_core.h src/hbs_zlib.c src/hbs_zlib.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(WARN) -o $@ tests/test_core.c src/hbs_core.c src/hbs_zlib.c -lz -lpthread
build/test_zlib: tests/test_zlib.c src/hbs_zlib.c src/hbs_zlib.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(WARN) -o $@ tests/test_zlib.c src/hbs_zlib.c -lz
build/test_updater: tests/test_updater.c src/updater.c src/updater.h src/sha256.c src/sha256.h src/http.c src/http.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(WARN) -DAPP_VERSION=\"1.2.0\" -o $@ tests/test_updater.c src/updater.c src/sha256.c src/http.c
build/test_crashreport: tests/test_crashreport.c src/crashreport.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(WARN) -Isrc -o $@ tests/test_crashreport.c
clean:
	rm -rf build
.PHONY: test clean
