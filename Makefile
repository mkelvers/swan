BUILD := build
CFLAGS := -std=c17 -Wall -Wextra -Wshadow -Isrc
SANITIZE := -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
JOBS := 8

TEXT := $(wildcard src/text/*.c)
CORE := $(wildcard src/*.c) $(TEXT) $(wildcard src/editor/*.c src/view/*.c src/files/*.c)
HEADERS := $(wildcard src/*.h src/*/*.h tests/*.h)

.PHONY: test test-text check check-windows

test: check test-text

check:
	sh tests/check_includes.sh

# Tiny pieces put a boundary almost everywhere, with memory checks on. The other
# build runs the same tests at the real size, where memory checks are too slow.
test-text: $(BUILD)/test_text_small $(BUILD)/test_text
	seq 0 25 175 | xargs -P $(JOBS) -I{} $(BUILD)/test_text_small {} 25
	seq 0 25 175 | xargs -P $(JOBS) -I{} $(BUILD)/test_text {} 25

$(BUILD)/test_text_small: $(TEXT) tests/test_text.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 $(TEXT) tests/test_text.c -o $@

$(BUILD)/test_text: $(TEXT) tests/test_text.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) -O2 $(TEXT) tests/test_text.c -o $@

# Shows only that the shared code still compiles for Windows. Needs zig.
check-windows:
	@mkdir -p $(BUILD)/windows
	@printf '%s\n' $(CORE) | xargs -P $(JOBS) -I{} sh -c \
		'zig cc -target x86_64-windows-gnu $(CFLAGS) -c "$$1" -o "$(BUILD)/windows/$$(basename "$$1").o"' _ {}
	@echo "windows: the core compiles"
