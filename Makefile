BUILD := build
JOBS := 10
CFLAGS := -std=gnu17 -Wall -Wextra -Wshadow -Wno-unused-parameter -Isrc -mmacosx-version-min=14.0 -isystem $(BUILD)/include
SANITIZE := -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
FETCHED_CFLAGS := -std=gnu17 -O2 -w -mmacosx-version-min=14.0
FRAMEWORKS := -framework AppKit -framework Metal -framework QuartzCore -framework CoreText

TEXT := $(wildcard src/text/*.c)
SYNTAX := $(TEXT) $(wildcard src/syntax/*.c)
EDITOR := $(TEXT) $(wildcard src/editor/*.c)
CORE := $(EDITOR) $(wildcard src/*.c src/view/*.c src/files/*.c src/syntax/*.c)
MAC := $(filter-out src/mac/main.m,$(wildcard src/mac/*.c src/mac/*.m))
MAC_FILES := $(wildcard src/mac/*.c)
HEADERS := $(wildcard src/*.h src/*/*.h tests/*.h)
PLAIN_C := $(CORE) $(wildcard src/mac/*.c tests/*.c) $(filter-out src/mac/%,$(HEADERS))
APP := $(BUILD)/Swan.app
# The test includes syntax.c, to look at the trees that it keeps to itself.
SYNTAX_TEST := $(filter-out src/syntax/syntax.c,$(SYNTAX)) tests/test_syntax.c
TESTS := $(addprefix $(BUILD)/,text_small text editor app grammars syntax syntax_threads mac_files mac_view)

# A folder here is a language. Nothing else lists them.
LANGUAGES := $(patsubst languages/%/language.toml,%,$(wildcard languages/*/language.toml))
SAMPLES := $(wildcard languages/*/sample.*)
PARSERS := $(addprefix $(BUILD)/parsers/,tree-sitter.o $(LANGUAGES:=.o))
GENERATED := $(addprefix $(BUILD)/include/,tree_sitter/api.h language_list.h)
fetch = $$(python3 tools/grammars.py fetch $(BUILD)/sources $(1))

.DELETE_ON_ERROR:
.PHONY: app run test check check-windows bench

app: $(APP)/Contents/MacOS/Swan $(APP)/Contents/Resources/Icon.icns
	codesign --force --sign - $(APP)

run: app
	open $(APP)

$(APP)/Contents/MacOS/Swan: $(CORE) $(MAC) src/mac/main.m src/mac/Info.plist $(HEADERS) $(PARSERS) $(GENERATED)
	@mkdir -p $(dir $@)
	cp src/mac/Info.plist $(APP)/Contents/Info.plist
	clang $(CFLAGS) -O2 -fobjc-arc $(CORE) $(MAC) src/mac/main.m $(PARSERS) $(FRAMEWORKS) -o $@

$(BUILD)/parsers/tree-sitter.o: languages/tree-sitter.toml tools/grammars.py
	@mkdir -p $(dir $@)
	source=$(call fetch,languages/tree-sitter.toml) && \
		clang $(FETCHED_CFLAGS) -I$$source/lib/include -I$$source/lib/src -c $$source/lib/src/lib.c -o $@

$(BUILD)/include/tree_sitter/api.h: languages/tree-sitter.toml tools/grammars.py
	@mkdir -p $(dir $@)
	source=$(call fetch,languages/tree-sitter.toml) && cp $$source/lib/include/tree_sitter/api.h $@

$(BUILD)/include/language_list.h: tools/grammars.py Makefile $(foreach name,$(LANGUAGES),$(addprefix languages/$(name)/,language.toml highlights.scm))
	@mkdir -p $(dir $@)
	python3 tools/grammars.py list $(addprefix languages/,$(LANGUAGES)) > $@

# Some grammars add a scanner.c to their parser.c, and -r joins them into one file.
$(BUILD)/parsers/%.o: languages/%/language.toml tools/grammars.py
	@mkdir -p $(dir $@)
	source=$(call fetch,$<) && clang $(FETCHED_CFLAGS) -I$$source/src -r $$source/src/*.c -o $@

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
			echo "$(BUILD)/syntax $$seed 25"; \
			echo "$(BUILD)/syntax_threads $$seed 25"; \
		done; \
		echo "$(BUILD)/grammars $(PLAIN_C) $(SAMPLES)"; \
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

$(BUILD)/app: $(CORE) tests/test_app.c tests/fake_platform.c $(HEADERS) $(PARSERS) $(GENERATED)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 $(CORE) tests/fake_platform.c tests/test_app.c $(PARSERS) -o $@

$(BUILD)/grammars: src/syntax/languages.c tests/test_grammars.c $(HEADERS) $(PARSERS) $(GENERATED)
	clang $(CFLAGS) $(SANITIZE) src/syntax/languages.c tests/test_grammars.c $(PARSERS) -o $@

$(BUILD)/syntax: $(SYNTAX) tests/test_syntax.c $(HEADERS) $(PARSERS) $(GENERATED)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 -DSYNTAX_LIMIT=60000 -DBLOCK_BYTES=500 $(SYNTAX_TEST) $(PARSERS) -o $@

$(BUILD)/syntax_threads: $(SYNTAX) tests/test_syntax.c $(HEADERS) $(PARSERS) $(GENERATED)
	clang $(CFLAGS) -g -O1 -fsanitize=thread -DPIECE_LIMIT=64 -DSYNTAX_LIMIT=60000 -DBLOCK_BYTES=500 $(SYNTAX_TEST) \
		$(PARSERS) -o $@

$(BUILD)/mac_files: $(TEXT) $(MAC_FILES) tests/test_mac_files.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) $(TEXT) $(MAC_FILES) tests/test_mac_files.c -o $@

$(BUILD)/mac_view: $(CORE) $(MAC) tests/test_mac_view.m $(HEADERS) $(PARSERS) $(GENERATED)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -fobjc-arc $(CORE) $(MAC) tests/test_mac_view.m $(PARSERS) $(FRAMEWORKS) -framework Carbon -o $@

# Shows only that the shared code still compiles for Windows. Needs zig.
check-windows: $(GENERATED)
	@mkdir -p $(BUILD)/windows
	@printf '%s\n' $(CORE) | xargs -P $(JOBS) -I{} sh -c \
		'zig cc -target x86_64-windows-gnu -std=c17 -Wall -Wextra -Isrc -isystem $(BUILD)/include -c "$$1" -o "$(BUILD)/windows/$$(basename "$$1").o"' _ {}
	@source=$(call fetch,languages/tree-sitter.toml) && zig cc -target x86_64-windows-gnu -std=c17 -w \
		-I$$source/lib/include -I$$source/lib/src -c $$source/lib/src/lib.c -o $(BUILD)/windows/tree-sitter.o
	@set -e; for language in $(LANGUAGES); do \
		source=$(call fetch,languages/$$language/language.toml); \
		for file in $$source/src/*.c; do \
			zig cc -target x86_64-windows-gnu -std=c17 -w -I$$source/src -c $$file \
				-o $(BUILD)/windows/$$language-$$(basename $$file).o; \
		done; \
	done
	@echo "windows: the core and the parsers compile"

# Measures speed and memory. It opens real windows for a moment.
bench: app $(BUILD)/bench
	$(BUILD)/bench $(APP)/Contents/MacOS/Swan $$(mktemp -d -t swan-bench)

$(BUILD)/bench: $(CORE) $(MAC) tests/bench_mac.m $(HEADERS) $(PARSERS) $(GENERATED)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) -O2 -fobjc-arc $(CORE) $(MAC) tests/bench_mac.m $(PARSERS) $(FRAMEWORKS) -o $@
