#!/bin/sh
# Compiles the shared code so that it reaches the platform only through the recorder. A module that keeps data is
# compiled as a part of module.c, which can then describe that data.
# Usage: build.sh <checkout to build> <new folder> <flags of all programs> <flags of this one> <libraries> <frameworks> <jobs>
set -eu
code=$(cd "$1" && pwd) out=$(cd "$2" && pwd) shared=$3 flags=$4 libraries=$5 frameworks=$6 jobs=$7
repository=$PWD

# compile.sh works on one folder with src, tests and build. Each checkout has its own, so that it keeps its objects.
place=$repository/build/debug/compiling/$(echo "$code" | md5)
mkdir -p "$place/tests/generated" "$place/build/sources"
for library in $libraries; do
    [ -e "$place/$library" ] || cp -cR "$repository/${library%.o}" "$repository/$library" "$place/build/sources"
done
cd "$place"
rm -rf src tests build/generated
mkdir -p tests/generated build/generated
cp -cR "$code/src" src
cp -cR "$repository/tests/debug" "$repository/tests/compile.sh" tests
if [ -d "$code/resources/settings" ]; then
    (cd "$code" && just make-settings)
    cp -c "$code"/build/generated/* build/generated
else
    # An older checkout keeps its settings in another way.
    rm tests/debug/details/settings_applying.c
fi
tests/debug/seams.sh tests/generated
# An older checkout doesn't have every function that the recorder knows.
grep -vxFf tests/generated/platform tests/generated/recorded | while read -r name; do
    perl -0777 -i -pe "s/^(\w[^\n;{}()]*\n)?([^\s\/][^\n]*\b)?seen_$name *\(.*?^}\n//ms" tests/debug/*.[cm]
done
cp tests/generated/commands.h tests/generated/not_recorded tests/generated/app "$out"

compile() { tests/compile.sh "$shared -Itests -Itests/generated" -liconv "$jobs"; }
# The program that makes code for the build isn't a part of Swan.
modules=$(find src -name '*.c' -not -path 'src/platform/*' -not -path 'src/settings/building/*')

# The compiler knows the variables of each module, also those that nothing outside it can name.
echo "names | -O0 -w -Qunused-arguments -dynamiclib -undefined dynamic_lookup |" $modules | compile
cut -d '|' -f 1 build/compiling/all | xargs nm -mA | awk -v hidden="$out/hidden" '
    { sub(/^build\/objects\/[^\/]*\/src\//, "") }
    {
        module = $1
        sub(/\.o:$/, "", module)
    }
    /\(__DATA,__(bss|data|common|thread_vars)\)/ && $NF ~ /^_[A-Za-z_0-9]+$/ {
        list = module
        gsub(/\//, "_", list)
        sub(/\.c$/, "_variables.h", list)
        print "VARIABLE(" substr($NF, 2) ")" > ("tests/generated/" list)
    }
    # Inside a function, where nothing can read them.
    /\(__DATA,__(thread_)?(bss|data|common|vars)\)/ && $NF ~ /^_[A-Za-z_0-9]+[.]/ && $NF !~ /[$]init$/ { print module, substr($NF, 2) > hidden }'
touch "$out/hidden"

wrap() { # <new source> <header that comes first> <source>
    printf '#include "%s"\n#include "%s"\n' "$2" "$3" > "tests/generated/$1"
}
for file in $modules; do
    module=${file#src/}
    name=$(echo "${module%.c}" | tr / _)
    if [ -f "tests/generated/${name}_variables.h" ] || [ -f "tests/debug/details/$name.c" ]; then
        touch "tests/generated/${name}_variables.h"
        wrap "shared_$name.c" platform_seam.h debug/module.c
        {
            echo "#define MODULE \"$module\""
            echo "#define VARIABLES \"${name}_variables.h\""
            [ ! -f "tests/debug/details/$name.c" ] || echo "#define DETAILS \"debug/details/$name.c\""
        } | cat - "tests/generated/shared_$name.c" > "tests/generated/made"
        mv tests/generated/made "tests/generated/shared_$name.c"
    else
        wrap "shared_$name.c" platform_seam.h "$module"
    fi
done
for file in src/platform/mac/*.c; do
    wrap "mac_$(basename "$file")" debug/children.h "${file#src/}"
done
for file in $(find src/platform/mac -name '*.m' -not -name main.m); do
    wrap "mac_$(basename "$file")" app_seam.h "${file#src/}"
done
for file in tests/debug/*.m; do
    wrap "debug_$(basename "$file")" app_seam.h "${file#tests/}"
done

own=$(ls tests/debug/*.c | grep -vE '/(module|colors)\.c$')
compile <<END_OF_PROGRAMS
swan-debug | $flags -fobjc-arc | $(echo tests/generated/*.[cm]) $(echo $own) $libraries $frameworks
colors | -O2 | tests/debug/colors.c ${libraries%% *}
END_OF_PROGRAMS
# The objects are compiled again later, and these would no longer fit.
dsymutil build/swan-debug -o "$out/swan-debug.dSYM"
cp -c build/swan-debug build/colors "$out"
