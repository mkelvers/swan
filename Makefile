BUILD := build
JOBS := 10
CFLAGS := -std=gnu17 -Wall -Wextra -Wshadow -Wno-unused-parameter -Isrc -mmacosx-version-min=14.0 -isystem $(BUILD)/include
SANITIZE := -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
FETCHED_CFLAGS := -std=gnu17 -O2 -w -mmacosx-version-min=14.0
FRAMEWORKS := -framework AppKit -framework Metal -framework QuartzCore -framework CoreText

TEXT := $(wildcard src/text/*.c)
SYNTAX := $(TEXT) $(wildcard src/syntax/*.c)
SERVER := $(SYNTAX) $(wildcard src/server/*.c)
EDITOR := $(TEXT) $(wildcard src/editor/*.c)
CORE := $(EDITOR) $(wildcard src/*.c src/view/*.c src/files/*.c src/syntax/*.c src/server/*.c)
MAC := $(filter-out src/mac/main.m,$(wildcard src/mac/*.c src/mac/*.m))
MAC_FILES := $(wildcard src/mac/*.c)
# The tests with a platform of their own load real languages too.
SYSTEM := src/mac/system.c
HEADERS := $(wildcard src/*.h src/*/*.h tests/*.h)
PLAIN_C := $(CORE) $(wildcard src/mac/*.c tests/*.c) $(filter-out src/mac/%,$(HEADERS))
APP := $(BUILD)/Swan.app
# The test includes syntax.c, to look at the trees that it keeps to itself.
SYNTAX_TEST := $(TEXT) src/syntax/languages.c $(SYSTEM) tests/test_syntax.c
TESTS := $(addprefix $(BUILD)/,text_small text editor app grammars languages_test syntax syntax_threads server programs mac_files mac_view)

LIBRARIES := $(BUILD)/libraries/tree-sitter.o $(BUILD)/libraries/tomlc17.o $(BUILD)/libraries/yyjson.o
LIBRARY_HEADERS := $(BUILD)/include/tree_sitter/api.h $(BUILD)/include/tomlc17.h $(BUILD)/include/yyjson.h
# The tests use the languages that Swan itself installs from languages/languages.toml.
LANGUAGES := $(BUILD)/languages/installed
SAMPLES := $(wildcard tests/languages/*/sample.*)
fetch = $$(python3 tools/fetch.py $(BUILD)/sources $(1))

.DELETE_ON_ERROR:
.PHONY: app run test check check-windows bench

app: $(APP)/Contents/MacOS/Swan $(APP)/Contents/Resources/Icon.icns
	codesign --force --sign - $(APP)

run: app
	open $(APP)

$(APP)/Contents/MacOS/Swan: $(CORE) $(MAC) src/mac/main.m src/mac/Info.plist $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	@mkdir -p $(dir $@)
	cp src/mac/Info.plist $(APP)/Contents/Info.plist
	clang $(CFLAGS) -O2 -fobjc-arc $(CORE) $(MAC) src/mac/main.m $(LIBRARIES) $(FRAMEWORKS) -o $@

$(BUILD)/libraries/tree-sitter.o: tools/libraries.toml tools/fetch.py
	@mkdir -p $(dir $@)
	source=$(call fetch,tree-sitter) && \
		clang $(FETCHED_CFLAGS) -I$$source/lib/include -I$$source/lib/src -c $$source/lib/src/lib.c -o $@

$(BUILD)/libraries/tomlc17.o: tools/libraries.toml tools/fetch.py
	@mkdir -p $(dir $@)
	source=$(call fetch,tomlc17) && clang $(FETCHED_CFLAGS) -c $$source/src/tomlc17.c -o $@

# Swan needs only standard JSON from memory.
YYJSON_CFLAGS := -DYYJSON_DISABLE_UTILS=1 -DYYJSON_DISABLE_NON_STANDARD=1 -DYYJSON_DISABLE_INCR_READER=1 -DYYJSON_DISABLE_FILE=1

$(BUILD)/libraries/yyjson.o: tools/libraries.toml tools/fetch.py
	@mkdir -p $(dir $@)
	source=$(call fetch,yyjson) && clang $(FETCHED_CFLAGS) $(YYJSON_CFLAGS) -c $$source/src/yyjson.c -o $@

$(BUILD)/include/tree_sitter/api.h: tools/libraries.toml tools/fetch.py
	@mkdir -p $(dir $@)
	source=$(call fetch,tree-sitter) && cp $$source/lib/include/tree_sitter/api.h $@

$(BUILD)/include/tomlc17.h: tools/libraries.toml tools/fetch.py
	@mkdir -p $(dir $@)
	source=$(call fetch,tomlc17) && cp $$source/src/tomlc17.h $@

$(BUILD)/include/yyjson.h: tools/libraries.toml tools/fetch.py
	@mkdir -p $(dir $@)
	source=$(call fetch,yyjson) && cp $$source/src/yyjson.h $@

$(LANGUAGES): languages/languages.toml $(BUILD)/install_languages
	$(BUILD)/install_languages $(BUILD)/home
	touch $@

$(BUILD)/install_languages: $(SYNTAX) $(MAC_FILES) tests/install_languages.c $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	clang $(CFLAGS) $(SANITIZE) $(SYNTAX) $(MAC_FILES) tests/install_languages.c $(LIBRARIES) -o $@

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
test: check $(TESTS) $(LANGUAGES)
	@{ \
		for seed in $$(seq 0 5 195); do echo "$(BUILD)/text $$seed 5"; done; \
		for seed in 0 25 50 75 100 125 150 175; do \
			echo "$(BUILD)/text_small $$seed 25"; \
			echo "$(BUILD)/editor $$((seed * 8)) 200"; \
			echo "$(BUILD)/app $$((seed * 8)) 200"; \
			echo "$(BUILD)/syntax $$seed 25"; \
			echo "$(BUILD)/syntax_threads $$seed 25"; \
			echo "$(BUILD)/server $$seed 25"; \
		done; \
		echo "$(BUILD)/grammars $(PLAIN_C) $(SAMPLES)"; \
		echo "$(BUILD)/languages_test $$(mktemp -d -t swan-languages)"; \
		echo "$(BUILD)/programs $$(mktemp -d -t swan-programs)"; \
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

$(BUILD)/editor: $(EDITOR) $(SYSTEM) tests/test_editor.c tests/fake_platform.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 $(EDITOR) $(SYSTEM) tests/fake_platform.c tests/test_editor.c -o $@

$(BUILD)/app: $(CORE) $(SYSTEM) tests/test_app.c tests/fake_platform.c $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 $(CORE) $(SYSTEM) tests/fake_platform.c tests/test_app.c $(LIBRARIES) -o $@

$(BUILD)/grammars: $(TEXT) $(MAC_FILES) src/syntax/languages.c tests/test_grammars.c $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	clang $(CFLAGS) $(SANITIZE) $(TEXT) $(MAC_FILES) src/syntax/languages.c tests/test_grammars.c $(LIBRARIES) -o $@

$(BUILD)/syntax: $(SYNTAX) $(SYSTEM) tests/test_syntax.c $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 -DSYNTAX_LIMIT=120000 -DBLOCK_BYTES=500 $(SYNTAX_TEST) $(LIBRARIES) -o $@

$(BUILD)/syntax_threads: $(SYNTAX) $(SYSTEM) tests/test_syntax.c $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	clang $(CFLAGS) -g -O1 -fsanitize=thread -DPIECE_LIMIT=64 -DSYNTAX_LIMIT=120000 -DBLOCK_BYTES=500 $(SYNTAX_TEST) \
		$(LIBRARIES) -o $@

$(BUILD)/languages_test: $(SYNTAX) $(MAC_FILES) tests/test_languages.c $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	clang $(CFLAGS) $(SANITIZE) $(SYNTAX) $(MAC_FILES) tests/test_languages.c $(LIBRARIES) -o $@

$(BUILD)/server: $(SERVER) $(SYSTEM) tests/test_server.c tests/fake_platform.c $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	clang $(CFLAGS) $(SANITIZE) -DPIECE_LIMIT=64 $(SERVER) $(SYSTEM) tests/fake_platform.c tests/test_server.c $(LIBRARIES) -o $@

$(BUILD)/programs: $(SERVER) $(MAC_FILES) tests/test_programs.c $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	clang $(CFLAGS) $(SANITIZE) $(SERVER) $(MAC_FILES) tests/test_programs.c $(LIBRARIES) -framework CoreFoundation -o $@

$(BUILD)/mac_files: $(TEXT) $(MAC_FILES) tests/test_mac_files.c $(HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) $(TEXT) $(MAC_FILES) tests/test_mac_files.c -o $@

$(BUILD)/mac_view: $(CORE) $(MAC) tests/test_mac_view.m $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) $(SANITIZE) -fobjc-arc $(CORE) $(MAC) tests/test_mac_view.m $(LIBRARIES) $(FRAMEWORKS) -framework Carbon -o $@

# Shows only that the shared code still compiles for Windows. Needs zig.
check-windows: $(LIBRARY_HEADERS)
	@mkdir -p $(BUILD)/windows
	@printf '%s\n' $(CORE) | xargs -P $(JOBS) -I{} sh -c \
		'zig cc -target x86_64-windows-gnu -std=c17 -Wall -Wextra -Isrc -isystem $(BUILD)/include -c "$$1" -o "$(BUILD)/windows/$$(basename "$$1").o"' _ {}
	@source=$(call fetch,tree-sitter) && zig cc -target x86_64-windows-gnu -std=c17 -w \
		-I$$source/lib/include -I$$source/lib/src -c $$source/lib/src/lib.c -o $(BUILD)/windows/tree-sitter.o
	@source=$(call fetch,tomlc17) && zig cc -target x86_64-windows-gnu -std=c17 -w \
		-c $$source/src/tomlc17.c -o $(BUILD)/windows/tomlc17.o
	@source=$(call fetch,yyjson) && zig cc -target x86_64-windows-gnu -std=c17 -w $(YYJSON_CFLAGS) \
		-c $$source/src/yyjson.c -o $(BUILD)/windows/yyjson.o
	@echo "windows: the core and its libraries compile"

# Measures speed and memory. It opens real windows for a moment.
bench: app $(BUILD)/bench $(LANGUAGES)
	$(BUILD)/bench $(APP)/Contents/MacOS/Swan $$(mktemp -d -t swan-bench)

$(BUILD)/bench: $(CORE) $(MAC) tests/bench_mac.m $(HEADERS) $(LIBRARIES) $(LIBRARY_HEADERS)
	@mkdir -p $(BUILD)
	clang $(CFLAGS) -O2 -fobjc-arc $(CORE) $(MAC) tests/bench_mac.m $(LIBRARIES) $(FRAMEWORKS) -o $@
