BUILD := build
JOBS := 8
CFLAGS := -std=gnu17 -Wall -Wextra -Wshadow -Wno-unused-parameter -Isrc -mmacosx-version-min=14.0
SANITIZE := -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all

TEXT := $(wildcard src/text/*.c)
EDITOR := $(TEXT) $(wildcard src/editor/*.c)
CORE := $(EDITOR) $(wildcard src/*.c src/view/*.c src/files/*.c)
HEADERS := $(wildcard src/*.h src/*/*.h tests/*.h)
TESTS := $(addprefix $(BUILD)/,text_small text editor app)

.PHONY: test check check-windows

# Every line of the list is one process. They don't depend on each other, so they
# all share the same pool.
test: check $(TESTS)
	@mkdir -p $(BUILD)/scratch
	@{ \
		for seed in 0 25 50 75 100 125 150 175; do \
			echo "$(BUILD)/text_small $$seed 25"; \
			echo "$(BUILD)/text $$seed 25"; \
			echo "$(BUILD)/editor $$((seed * 8)) 200"; \
			echo "$(BUILD)/app $$((seed * 8)) 200"; \
		done; \
	} | xargs -P $(JOBS) -L 1 sh -c '"$$@" || { echo "FAILED: $$*"; exit 255; }' _
	@echo "all tests passed"

check:
	sh tests/check_includes.sh

# Tiny pieces put a boundary almost everywhere, with memory checks on. The other
# build runs the same tests at the real size, where memory checks are too slow.
$(BUILD)/text_small: $(TEXT) tests/test_text.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 $(TEXT) tests/test_text.c -o $@

$(BUILD)/text: $(TEXT) tests/test_text.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) -O2 $(TEXT) tests/test_text.c -o $@

$(BUILD)/editor: $(EDITOR) tests/test_editor.c tests/fake_platform.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 $(EDITOR) tests/fake_platform.c tests/test_editor.c -o $@

$(BUILD)/app: $(CORE) tests/test_app.c tests/fake_platform.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 $(CORE) tests/fake_platform.c tests/test_app.c -o $@

# Shows only that the shared code still compiles for Windows. Needs zig.
check-windows:
	@mkdir -p $(BUILD)/windows
	@printf '%s\n' $(CORE) | xargs -P $(JOBS) -I{} sh -c \
		'zig cc -target x86_64-windows-gnu -std=c17 -Wall -Wextra -Isrc -c "$$1" -o "$(BUILD)/windows/$$(basename "$$1").o"' _ {}
	@echo "windows: the core compiles"
