BUILD := build
JOBS := 10
CFLAGS := -std=gnu17 -Wall -Wextra -Wshadow -Wno-unused-parameter -Isrc -mmacosx-version-min=14.0
SANITIZE := -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
FRAMEWORKS := -framework AppKit -framework Metal -framework QuartzCore -framework CoreText

TEXT := $(wildcard src/text/*.c)
EDITOR := $(TEXT) $(wildcard src/editor/*.c)
CORE := $(EDITOR) $(wildcard src/*.c src/view/*.c src/files/*.c)
MAC := $(filter-out src/mac/main.m,$(wildcard src/mac/*.c src/mac/*.m))
HEADERS := $(wildcard src/*.h src/*/*.h tests/*.h)
APP := $(BUILD)/Swan.app
TESTS := $(addprefix $(BUILD)/,text_small text editor app mac_files mac_view)

.PHONY: app run test check check-windows bench

app: $(APP)/Contents/MacOS/Swan $(APP)/Contents/Resources/Icon.icns
	codesign --force --sign - $(APP)

run: app
	open $(APP)

$(APP)/Contents/MacOS/Swan: $(CORE) $(MAC) src/mac/main.m src/mac/Info.plist $(HEADERS)
	@mkdir -p $(dir $@)
	cp src/mac/Info.plist $(APP)/Contents/Info.plist
	clang $(CFLAGS) -O2 -fobjc-arc $(CORE) $(MAC) src/mac/main.m $(FRAMEWORKS) -o $@

# macOS scales these down itself. Given its own small sizes, it frames them in grey.
$(APP)/Contents/Resources/Icon.icns: src/mac/icon.svg
	@mkdir -p $(dir $@) $(BUILD)/swan.iconset
	@for size in 128 256 512; do \
		sips -s format png -z $$size $$size $< --out $(BUILD)/swan.iconset/icon_$${size}x$${size}.png; \
		sips -s format png -z $$((size * 2)) $$((size * 2)) $< --out $(BUILD)/swan.iconset/icon_$${size}x$${size}@2x.png; \
	done > /dev/null
	iconutil --convert icns $(BUILD)/swan.iconset --output $@

# Every line of the list is one process. They don't depend on each other, so they
# all share the same pool.
test: check $(TESTS)
	@{ \
		for seed in $$(seq 0 5 195); do echo "$(BUILD)/text $$seed 5"; done; \
		for seed in 0 25 50 75 100 125 150 175; do \
			echo "$(BUILD)/text_small $$seed 25"; \
			echo "$(BUILD)/editor $$((seed * 8)) 200"; \
			echo "$(BUILD)/app $$((seed * 8)) 200"; \
		done; \
		echo "$(BUILD)/mac_files $$(mktemp -d -t swan-files)"; \
		echo "$(BUILD)/mac_view tests/data/sample.c $$(mktemp -d -t swan-view)"; \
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

$(BUILD)/mac_files: $(TEXT) src/mac/files.c tests/test_mac_files.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) $(TEXT) src/mac/files.c tests/test_mac_files.c -o $@

$(BUILD)/mac_view: $(CORE) $(MAC) tests/test_mac_view.m $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -fobjc-arc $(CORE) $(MAC) tests/test_mac_view.m $(FRAMEWORKS) -framework Carbon -o $@

# Shows only that the shared code still compiles for Windows. Needs zig.
check-windows:
	@mkdir -p $(BUILD)/windows
	@printf '%s\n' $(CORE) | xargs -P $(JOBS) -I{} sh -c \
		'zig cc -target x86_64-windows-gnu -std=c17 -Wall -Wextra -Isrc -c "$$1" -o "$(BUILD)/windows/$$(basename "$$1").o"' _ {}
	@echo "windows: the core compiles"

# Measures speed and memory. It opens real windows for a moment.
bench: app $(BUILD)/bench
	$(BUILD)/bench $(APP)/Contents/MacOS/Swan $$(mktemp -d -t swan-bench)

$(BUILD)/bench: $(CORE) $(MAC) tests/bench_mac.m $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) -O2 -fobjc-arc $(CORE) $(MAC) tests/bench_mac.m $(FRAMEWORKS) -o $@
