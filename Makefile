BUILD := build
CFLAGS := -std=c17 -Wall -Wextra -Wshadow -Isrc
TEXT := $(wildcard src/text/*.c)
HEADERS := $(wildcard src/*.h src/*/*.h tests/*.h)

.PHONY: test test-text

test: test-text

test-text: $(BUILD)/test_text
	$(BUILD)/test_text

$(BUILD)/test_text: $(TEXT) tests/test_text.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) -O2 $(TEXT) tests/test_text.c -o $@
