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
# The tests with a platform of their own load real languages too.
LOADER := src/mac/languages.c
HEADERS := $(wildcard src/*.h src/*/*.h tests/*.h)
PLAIN_C := $(CORE) $(wildcard src/mac/*.c tests/*.c) $(filter-out src/mac/%,$(HEADERS))
APP := $(BUILD)/Swan.app
# The test includes syntax.c, to look at the trees that it keeps to itself.
SYNTAX_TEST := $(filter-out src/syntax/syntax.c,$(SYNTAX)) $(LOADER) tests/test_syntax.c
TESTS := $(addprefix $(BUILD)/,text_small text editor app grammars languages_test syntax syntax_threads mac_files mac_view)

# A folder here is a language. Nothing else lists them, and Swan itself has none of them.
LANGUAGES := $(patsubst languages/%/language.toml,%,$(wildcard languages/*/language.toml))
SAMPLES := $(wildcard languages/*/sample.*)
LANGUAGE_FILES := $(foreach name,$(LANGUAGES),$(addprefix $(BUILD)/languages/$(name)/,parser.dylib settings highlights.scm))
TREE_SITTER := $(BUILD)/tree-sitter.o
TREE_SITTER_API := $(BUILD)/include/tree_sitter/api.h
fetch = $$(python3 tools/grammars.py fetch $(BUILD)/sources $(1))

.DELETE_ON_ERROR:
.PHONY: app run languages test check check-windows bench

app: $(APP)/Contents/MacOS/Swan $(APP)/Contents/Resources/Icon.icns
	codesign --force --sign - $(APP)

run: app
	open $(APP)

$(APP)/Contents/MacOS/Swan: $(CORE) $(MAC) src/mac/main.m src/mac/Info.plist $(HEADERS) $(TREE_SITTER) $(TREE_SITTER_API)
	@mkdir -p $(dir $@)
	cp src/mac/Info.plist $(APP)/Contents/Info.plist
	clang $(CFLAGS) -O2 -fobjc-arc $(CORE) $(MAC) src/mac/main.m $(TREE_SITTER) $(FRAMEWORKS) -o $@

$(TREE_SITTER): languages/tree-sitter.toml tools/grammars.py
	@mkdir -p $(dir $@)
	source=$(call fetch,languages/tree-sitter.toml) && \
		clang $(FETCHED_CFLAGS) -I$$source/lib/include -I$$source/lib/src -c $$source/lib/src/lib.c -o $@

$(TREE_SITTER_API): languages/tree-sitter.toml tools/grammars.py
	@mkdir -p $(dir $@)
	source=$(call fetch,languages/tree-sitter.toml) && cp $$source/lib/include/tree_sitter/api.h $@

# Some grammars add a scanner.c to their parser.c.
$(BUILD)/languages/%/parser.dylib: languages/%/language.toml tools/grammars.py
	@mkdir -p $(dir $@)
	source=$(call fetch,$<) && clang $(FETCHED_CFLAGS) -fvisibility=hidden -I$$source/src -dynamiclib $$source/src/*.c -o $@

$(BUILD)/languages/%/settings: languages/%/language.toml tools/grammars.py
	@mkdir -p $(dir $@)
	python3 tools/grammars.py settings $< > $@

$(BUILD)/languages/%/highlights.scm: languages/%/highlights.scm
	@mkdir -p $(dir $@)
	cp $< $@

languages: $(LANGUAGE_FILES)

# A running Swan may be using the old parser, so it is replaced and not written over.
add-%: $(addprefix $(BUILD)/languages/%/,parser.dylib settings highlights.scm)
	@mkdir -p "$(HOME)/.swan/languages/$*"
	@for file in $(^F); do \
		cp "$(BUILD)/languages/$*/$$file" "$(HOME)/.swan/languages/$*/$$file.new" && \
		mv "$(HOME)/.swan/languages/$*/$$file.new" "$(HOME)/.swan/languages/$*/$$file" || exit 1; \
	done
	@echo "added $* to $(HOME)/.swan/languages. Restart Swan to use it."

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
test: check $(TESTS) $(LANGUAGE_FILES)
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
		echo "$(BUILD)/languages_test $$(mktemp -d -t swan-languages)"; \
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

$(BUILD)/editor: $(EDITOR) $(LOADER) tests/test_editor.c tests/fake_platform.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 $(EDITOR) $(LOADER) tests/fake_platform.c tests/test_editor.c -o $@

$(BUILD)/app: $(CORE) $(LOADER) tests/test_app.c tests/fake_platform.c $(HEADERS) $(TREE_SITTER) $(TREE_SITTER_API)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 $(CORE) $(LOADER) tests/fake_platform.c tests/test_app.c $(TREE_SITTER) -o $@

$(BUILD)/grammars: $(TEXT) $(MAC_FILES) src/syntax/languages.c tests/test_grammars.c $(HEADERS) $(TREE_SITTER) $(TREE_SITTER_API)
	clang $(CFLAGS) $(SANITIZE) $(TEXT) $(MAC_FILES) src/syntax/languages.c tests/test_grammars.c $(TREE_SITTER) -o $@

$(BUILD)/syntax: $(SYNTAX) $(LOADER) tests/test_syntax.c $(HEADERS) $(TREE_SITTER) $(TREE_SITTER_API)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 -DSYNTAX_LIMIT=60000 -DBLOCK_BYTES=500 $(SYNTAX_TEST) $(TREE_SITTER) -o $@

$(BUILD)/syntax_threads: $(SYNTAX) $(LOADER) tests/test_syntax.c $(HEADERS) $(TREE_SITTER) $(TREE_SITTER_API)
	clang $(CFLAGS) -g -O1 -fsanitize=thread -DPIECE_LIMIT=64 -DSYNTAX_LIMIT=60000 -DBLOCK_BYTES=500 $(SYNTAX_TEST) \
		$(TREE_SITTER) -o $@

$(BUILD)/languages_test: $(SYNTAX) $(MAC_FILES) tests/test_languages.c $(HEADERS) $(TREE_SITTER) $(TREE_SITTER_API) $(BUILD)/wrong_version.dylib
	clang $(CFLAGS) $(SANITIZE) $(SYNTAX) $(MAC_FILES) tests/test_languages.c $(TREE_SITTER) -o $@

$(BUILD)/wrong_version.dylib: tests/wrong_version.c
	@mkdir -p $(BUILD)
	clang $(CFLAGS) -dynamiclib $< -o $@

$(BUILD)/mac_files: $(TEXT) $(MAC_FILES) tests/test_mac_files.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) $(TEXT) $(MAC_FILES) tests/test_mac_files.c -o $@

$(BUILD)/mac_view: $(CORE) $(MAC) tests/test_mac_view.m $(HEADERS) $(TREE_SITTER) $(TREE_SITTER_API)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -fobjc-arc $(CORE) $(MAC) tests/test_mac_view.m $(TREE_SITTER) $(FRAMEWORKS) -framework Carbon -o $@

# Shows only that the shared code still compiles for Windows. Needs zig.
check-windows: $(TREE_SITTER_API)
	@mkdir -p $(BUILD)/windows
	@printf '%s\n' $(CORE) | xargs -P $(JOBS) -I{} sh -c \
		'zig cc -target x86_64-windows-gnu -std=c17 -Wall -Wextra -Isrc -isystem $(BUILD)/include -c "$$1" -o "$(BUILD)/windows/$$(basename "$$1").o"' _ {}
	@source=$(call fetch,languages/tree-sitter.toml) && zig cc -target x86_64-windows-gnu -std=c17 -w \
		-I$$source/lib/include -I$$source/lib/src -c $$source/lib/src/lib.c -o $(BUILD)/windows/tree-sitter.o
	@set -e; for language in $(LANGUAGES); do \
		source=$(call fetch,languages/$$language/language.toml); \
		mkdir -p $(BUILD)/windows/languages/$$language; \
		zig cc -target x86_64-windows-gnu -std=c17 -O2 -s -w -shared -I$$source/src $$source/src/*.c \
			-o $(BUILD)/windows/languages/$$language/parser.dll; \
	done
	@echo "windows: the core and the parsers compile"

# Measures speed and memory. It opens real windows for a moment.
bench: app $(BUILD)/bench $(LANGUAGE_FILES)
	$(BUILD)/bench $(APP)/Contents/MacOS/Swan $$(mktemp -d -t swan-bench)

$(BUILD)/bench: $(CORE) $(MAC) tests/bench_mac.m $(HEADERS) $(TREE_SITTER) $(TREE_SITTER_API)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) -O2 -fobjc-arc $(CORE) $(MAC) tests/bench_mac.m $(TREE_SITTER) $(FRAMEWORKS) -o $@
