tree_sitter_rev := "a1e07467b9bcfffe154936c496450ef0f7c0e80a" # v0.27.3
tomlc17_rev := "bfc5b9cd953daa07d095dc7e893954b2115ee8e0" # R261116
yyjson_rev := "6447536015f3d600f3d65323b10976103b337ca7" # 0.13.0
material_icons_version := "5.41.0"
material_icons_hash := "4cea1bd14637a465c01c1dcc11ffdf2b953de73e30d5e3215c3e828e0218bf6f"

tree_sitter := "build/sources/tree-sitter-" + tree_sitter_rev
tomlc17 := "build/sources/tomlc17-" + tomlc17_rev
yyjson := "build/sources/yyjson-" + yyjson_rev
libraries := tree_sitter + ".o " + tomlc17 + ".o " + yyjson + ".o"
library_headers := "-isystem " + tree_sitter + "/lib/include -isystem " + tomlc17 + "/src -isystem " + yyjson + "/src"
tree_sitter_flags := "-I" + tree_sitter + "/lib/include -I" + tree_sitter + "/lib/src"
yyjson_flags := "-DYYJSON_DISABLE_UTILS=1 -DYYJSON_DISABLE_NON_STANDARD=1 -DYYJSON_DISABLE_INCR_READER=1 -DYYJSON_DISABLE_FILE=1"

mac := "-mmacosx-version-min=14.0"
mac_libraries := "-liconv"
frameworks := "-framework AppKit -framework CoreServices -framework Metal -framework QuartzCore -framework CoreText"
own_headers := "-Isrc -Ibuild"
cflags := "-std=gnu17 -Wall -Wextra -Wshadow -Wno-unused-parameter " + own_headers + " " + mac + " " + library_headers
memory_checks := "-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all"
thread_checks := "-g -O1 -fsanitize=thread"
# Tiny pieces put a boundary almost everywhere.
small := "-DPIECE_LIMIT=64 -DINDENT_BLOCK=32 -DINDENT_GAP=8"
small_syntax := small + " -DSYNTAX_LIMIT=120000 -DBLOCK_BYTES=500 -DMANY_NODES=100"

text := "src/editor/text/*.c"
syntax := text + " src/language/syntax/*.c"
server := syntax + " src/language/server/*.c"
editor := text + " src/editor/*.c"
core := "src/*.c src/actions/*.c src/actions/*/*.c src/view/*.c src/documents/*.c src/git/*.c src/sidebar/*.c src/settings/*.c src/language/*.c src/editor/*.c " + server
mac_files := "src/platform/mac/*.c"
mac_view := mac_files + " src/platform/mac/menus.m src/platform/mac/watching.m src/platform/mac/trash.m src/platform/mac/window/*.m"
fake_platform := "src/platform/mac/system.c tests/fake_platform.c"
# tests/test_syntax.c includes the other files of syntax itself.
syntax_test := text + " src/language/syntax/languages.c src/language/syntax/rules.c src/language/syntax/coloring.c src/platform/mac/system.c tests/test_syntax.c"

app := "build/Swan.app"
# Many more make other apps stutter.
jobs := "5"
# Lower ones, such as the utility class, only get the slow cores.
low_priority := "nice -n 10"
resources := "build/icons build/recipes build/shaders build/themes build/keys"

# Build Swan.app
app: compile-libraries compile-commands (compile "swan" "-O2 -fobjc-arc" core mac_view "src/platform/mac/main.m" libraries frameworks) icon file-icons data
    rm -rf {{app}}/Contents/Resources
    mkdir -p {{app}}/Contents/MacOS {{app}}/Contents/Resources
    cp src/platform/mac/Info.plist {{app}}/Contents/Info.plist
    cp build/swan {{app}}/Contents/MacOS/Swan
    cp build/Swan.icns {{app}}/Contents/Resources/Icon.icns
    cp -R {{resources}} build/generated/settings.schema.json {{app}}/Contents/Resources/
    codesign --force --sign - {{app}}

# Build Swan and open it
run: app
    open {{app}}

# Run every test
test: guard
    tests/unless_passed.sh || exec build/guard 600 3072 {{low_priority}} just test-all

[private]
guard:
    #!/bin/sh
    set -eu
    mkdir -p build
    target=$(mktemp build/guard.XXXXXX)
    trap 'rm -f "$target"' EXIT
    clang {{cflags}} -O2 tests/guard.c -o "$target"
    mv "$target" build/guard

[private]
test-all: compile-libraries install-languages file-icons data make-settings
    tests/unless_passed.sh just run-tests

[private]
run-tests: compile-tests
    #!/bin/sh
    set -eu
    # Freed memory is held back to find late uses of it. The usual 256 MB in each program nearly doubled what the tests need.
    export ASAN_OPTIONS=quarantine_size_mb=64
    run() { xargs -P $1 -L 1 sh -c '"$@" || { echo "FAILED: $*"; exit 255; }' _; }
    # The first one needs the most memory at its end, when the second one should be done.
    {
        echo "tests/without_screen.sh build/mac_view tests/data/sample.c $(mktemp -d "$TMPDIR/view.XXXXXX")"
        echo "build/mac_files $(mktemp -d "$TMPDIR/files.XXXXXX")"
        echo "build/programs $(mktemp -d "$TMPDIR/programs.XXXXXX")"
        echo "build/languages_test $(mktemp -d "$TMPDIR/languages.XXXXXX")"
        echo "tests/debug/fits.sh '{{cflags}}'"
        echo tests/build_again.sh
    } | run 2 &
    waiting=$!
    # More than two of these at once need too much memory.
    {
        echo "tests/without_screen.sh build/mac_view characters"
        for seed in 0 25 50 75 100 125 150 175; do
            echo "build/text_small $seed 25"
            echo "build/syntax $seed 25"
        done
        for seed in $(seq 0 200 1400); do echo "build/app $seed 200"; done
    } | run 2 &
    large=$!
    {
        echo "build/tracking $(mktemp -d "$TMPDIR/tracking.XXXXXX")"
        for seed in $(seq 0 5 195); do echo "build/text $seed 5"; done
        for seed in 0 25 50 75 100 125 150 175; do
            echo "build/syntax_threads $seed 25"
            echo "build/editor $((seed * 8)) 200"
            echo "build/server $seed 25"
        done
        echo build/includes $(find src -name '*.[ch]' -not -path 'src/platform/mac/*')
        echo build/grammars $(find src -name '*.[ch]') tests/*.[ch] tests/languages/*/sample.*
        echo build/settings
        echo build/theme
        echo "build/make_settings_test $(mktemp -d "$TMPDIR/make_settings.XXXXXX")"
        echo build/lines 0 5000
        echo build/closing 0 2000
    } | run 2
    wait $large
    wait $waiting
    echo "all tests passed"

# Test Swan without opening it, with JSON as the answer (see docs/internals/debugging.md)
[no-cd, positional-arguments]
debug *arguments:
    @PYTHONDONTWRITEBYTECODE=1 /usr/bin/python3 "{{justfile_directory()}}/tests/debug/debug.py" "$@"

[private]
compile-debug code out flags: guard compile-libraries install-languages file-icons data
    @tests/debug/build.sh '{{code}}' '{{out}}' '{{cflags}}' '{{flags}}' '{{libraries}}' '{{frameworks}}' {{jobs}}

# Install every server like Swan does, and check that it finds a mistake, which needs the internet
check-servers: guard
    build/guard 600 3072 {{low_priority}} just test-servers

[private]
test-servers: install-languages (compile "check_servers" memory_checks server mac_files "tests/check_servers.c" libraries "-framework CoreFoundation")
    printf '%s\n' a.c a.css a.fish a.go a.html a.js a.json a.jsx a.md a.py a.rs a.sh a.svelte a.svg a.toml a.ts a.tsx a.yaml lone.rs | xargs -P 6 -I{} sh -c \
        'build/check_servers $(mktemp -d "$TMPDIR/servers.XXXXXX") {} || { echo "FAILED: {}"; exit 255; }'

# Measure speed and memory, without showing anything
bench: guard
    build/guard 600 6144 just measure

[private]
measure: compile-libraries install-languages file-icons data (compile "bench" "-O2 -fobjc-arc" core mac_view "tests/bench_mac.m" libraries frameworks)
    tests/without_screen.sh build/bench $(mktemp -d "$TMPDIR/bench.XXXXXX")

# Measure how long the real window takes, which opens Swan on your screen and takes the focus
bench-window: app install-languages (compile "bench_window" "-O2 -fobjc-arc" "tests/bench_window.m" mac_files text frameworks)
    @just show-window

[private]
[confirm("This opens Swan on the screen five times and takes the focus, as soon as no other check runs. Go on?")]
show-window: guard
    build/guard 600 3072 sh -c 'build/bench_window {{app}}/Contents/MacOS/Swan $(mktemp -d "$TMPDIR/bench.XXXXXX")'

# Check that the shared code still compiles for Windows, which needs zig
check-windows: make-settings
    #!/bin/sh
    set -eu
    mkdir -p build/windows
    zig="zig cc -target x86_64-windows-gnu -std=c17"
    printf '%s\n' {{core}} | xargs -P {{num_cpus()}} -I{} sh -c \
        "$zig -Wall -Wextra -Wno-unused-parameter {{own_headers}} {{library_headers}} -c \$1 -o build/windows/\$(echo \$1 | tr / _).o" _ {}
    $zig -w {{tree_sitter_flags}} -c {{tree_sitter}}/lib/src/lib.c -o build/windows/tree-sitter.o
    $zig -w -c {{tomlc17}}/src/tomlc17.c -o build/windows/tomlc17.o
    $zig -w {{yyjson_flags}} -c {{yyjson}}/src/yyjson.c -o build/windows/yyjson.o
    echo "windows: the core and its libraries compile"

# Write src/editor/text/unicode_tables.h again, from https://www.unicode.org/Public/17.0.0/ucd/
unicode: (compile "make_unicode_tables" memory_checks "tests/make_unicode_tables.c")
    #!/bin/sh
    set -eu
    mkdir -p build/unicode
    cd build/unicode
    curl -fsS --remote-name-all https://www.unicode.org/Public/17.0.0/ucd/{auxiliary/GraphemeBreakProperty,emoji/emoji-data,DerivedCoreProperties,EastAsianWidth,CaseFolding}.txt
    ../make_unicode_tables . > unicode_tables.h
    mv unicode_tables.h ../../src/editor/text/

[private]
compile name flags +files: make-settings
    @echo '{{name}} | {{flags}} | {{files}}' | tests/compile.sh '{{cflags}}' '{{mac_libraries}}' {{jobs}}

[private]
compile-tests: compile-libraries make-settings
    #!/bin/sh
    tests/compile.sh '{{cflags}}' '{{mac_libraries}}' {{jobs}} <<'END'
    text | -O2 | {{text}} tests/test_text.c
    text_small | {{memory_checks}} {{small}} | {{text}} tests/test_text.c
    editor | {{memory_checks}} {{small}} | {{editor}} {{fake_platform}} tests/test_editor.c {{libraries}}
    app | {{memory_checks}} {{small}} -DSEARCH_PART=400 -DKEPT_LIMIT=100 -DREAD_AGAIN_LIMIT=100 | {{core}} {{fake_platform}} tests/test_app.c {{libraries}}
    closing | {{memory_checks}} {{small}} | {{core}} {{fake_platform}} tests/test_closing.c {{libraries}}
    includes | {{memory_checks}} | tests/test_includes.c
    grammars | {{memory_checks}} | {{text}} {{mac_files}} src/language/syntax/languages.c tests/test_grammars.c {{libraries}}
    syntax | {{memory_checks}} {{small_syntax}} | {{syntax_test}} {{libraries}}
    syntax_threads | {{thread_checks}} {{small_syntax}} | {{syntax_test}} {{libraries}}
    languages_test | {{memory_checks}} | {{syntax}} {{mac_files}} tests/test_languages.c {{libraries}}
    settings | {{memory_checks}} | {{text}} src/settings/settings.c tests/test_settings.c {{libraries}}
    make_settings_test | {{memory_checks}} | tests/test_make_settings.c {{libraries}}
    theme | {{memory_checks}} | {{text}} {{mac_files}} src/view/theme.c tests/test_theme.c {{libraries}}
    server | {{memory_checks}} {{small}} | {{server}} {{fake_platform}} tests/test_server.c {{libraries}}
    programs | {{memory_checks}} | {{server}} {{mac_files}} tests/test_programs.c {{libraries}} -framework CoreFoundation
    mac_files | {{memory_checks}} | {{text}} {{mac_files}} tests/test_mac_files.c
    lines | {{memory_checks}} | src/git/lines.c tests/test_lines.c
    tracking | {{memory_checks}} | {{text}} {{mac_files}} src/git/*.c src/sidebar/tree.c src/sidebar/tracking.c tests/test_tracking.c
    mac_view | {{memory_checks}} -fobjc-arc | {{core}} {{mac_view}} tests/test_mac_view.m {{libraries}} {{frameworks}} -framework Carbon
    END

# Without this file, Swan and other editors can't know which warnings the build turns on.
[private]
compile-commands:
    #!/bin/sh
    set -eu
    mkdir -p build
    made=$(mktemp build/compile_commands.XXXXXX)
    trap 'rm -f "$made"' EXIT
    {
        echo '['
        find src tests -name '*.[cm]' -not -path 'tests/data/*' -not -path 'tests/languages/*' | sort |
            sed "s|.*|{\"directory\": \"$PWD\", \"file\": \"&\", \"command\": \"clang {{cflags}} -fobjc-arc -c &\"}|; \$!s/\$/,/"
        echo ']'
    } > "$made"
    mv "$made" compile_commands.json

[private]
install-languages: data compile-libraries (compile "install_languages" memory_checks syntax mac_files "tests/install_languages.c" libraries)
    #!/bin/sh
    set -eu
    # Making them takes much longer than all tests.
    made_from=$({ cat resources/languages/languages.toml src/language/syntax/install.c; clang --version; } | md5)
    shared="$(getconf DARWIN_USER_TEMP_DIR)swan-languages-$made_from.tar"
    if [ ! -d build/languages ] && [ -f "$shared" ]; then
        tar -xf "$shared" -C "$TMPDIR" && mv "$TMPDIR/languages" build/languages
    fi
    build/install_languages build/home
    if [ ! -f "$shared" ]; then
        tar -cf "$TMPDIR/languages.tar" -C build languages
        mv "$TMPDIR/languages.tar" "$shared"
    fi

[private, parallel]
compile-libraries: \
    (library "https://github.com/tree-sitter/tree-sitter" tree_sitter_rev "lib/src/lib.c" tree_sitter_flags) \
    (library "https://github.com/cktan/tomlc17" tomlc17_rev "src/tomlc17.c") \
    (library "https://github.com/ibireme/yyjson" yyjson_rev "src/yyjson.c" yyjson_flags)

[private]
library url rev file flags="":
    #!/bin/sh
    set -eu
    source=build/sources/{{file_name(url)}}-{{rev}}
    if [ ! -d $source ]; then
        # Inside a hook, GIT_DIR and others would point these commands at Swan.
        unset $(git rev-parse --local-env-vars)
        mkdir -p build/sources
        fetched=$(mktemp -d build/sources/fetching-XXXXXX)
        trap 'rm -rf "$fetched"' EXIT
        git -C "$fetched" init --quiet
        git -C "$fetched" fetch --quiet --depth=1 {{url}} {{rev}}
        git -C "$fetched" checkout --quiet --detach FETCH_HEAD
        # A branch or tag could move, so only a full hash will do.
        [ "$(git -C "$fetched" rev-parse HEAD)" = {{rev}} ]
        mv "$fetched" $source
    fi
    if [ ! -f $source.o ]; then
        clang -std=gnu17 -O2 -w {{mac}} {{flags}} -c $source/{{file}} -o $source.o
    fi

# Another run may be reading these files, so each one is replaced at once.
[private]
make-settings: compile-libraries
    #!/bin/sh
    set -eu
    mkdir -p build/generated
    made=$(mktemp -d build/settings-XXXXXX)
    trap 'rm -rf "$made"' EXIT
    echo 'make_settings | {{memory_checks}} | src/settings/building/make_settings.c {{tomlc17}}.o' | tests/compile.sh '{{cflags}}' '' {{jobs}}
    build/make_settings "$made" resources/settings/*.toml
    rsync -rc --delete "$made/" build/generated/

# Apple's command line tools can't compile the shaders, so Swan does it when it starts.
[private]
data:
    #!/bin/sh
    set -eu
    mkdir -p build
    # A test may be reading them, and rsync replaces only what differs, each file in one step.
    rsync -rc --delete resources/keys resources/themes build/
    rsync -rc --delete resources/languages/ build/recipes/
    rsync -rc --delete src/platform/mac/shaders/ build/shaders/

[private]
file-icons:
    #!/bin/sh
    set -eu
    source=build/sources/material-icon-theme-{{material_icons_version}}
    if [ ! -d $source ]; then
        mkdir -p build/sources
        fetched=$(mktemp -d build/sources/fetching-XXXXXX)
        trap 'rm -rf "$fetched"' EXIT
        curl -fsS https://registry.npmjs.org/material-icon-theme/-/material-icon-theme-{{material_icons_version}}.tgz -o "$fetched/icons.tgz"
        echo "{{material_icons_hash}}  $fetched/icons.tgz" | shasum -a 256 -c --quiet
        tar xzf "$fetched/icons.tgz" -C "$fetched"
        mv "$fetched/package" $source
    fi
    rsync -rc --delete --delete-excluded --exclude='folder*.svg' \
        $source/LICENSE $source/dist/material-icons.json $source/icons/ resources/icons/ build/icons/

# Given sizes below 128, macOS frames them in grey.
[private]
icon:
    #!/bin/sh
    set -eu
    [ build/Swan.icns -nt resources/icons/swan.svg ] && exit
    mkdir -p build/swan.iconset
    for size in 128 256 512; do
        sips -s format png -z $size $size resources/icons/swan.svg --out build/swan.iconset/icon_${size}x$size.png
        sips -s format png -z $((size * 2)) $((size * 2)) resources/icons/swan.svg --out build/swan.iconset/icon_${size}x$size@2x.png
    done > /dev/null
    iconutil --convert icns build/swan.iconset --output build/Swan.icns
