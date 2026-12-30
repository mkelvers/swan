#!/bin/sh
# Whether swan-debug still fits the code that it looks into. It only reads the sources, because to build and run it takes
# longer than all other tests.
# Usage: fits.sh <flags>
set -eu
made=$(mktemp -d "$TMPDIR/fits.XXXXXX")
trap 'rm -r "$made"' EXIT
touch "$made/variables.h"
tests/debug/seams.sh "$made"

{
    for file in $(find src -name '*.c' -not -path 'src/platform/*'); do
        module=${file#src/}
        details=debug/details/$(echo "$module" | tr / _)
        [ ! -f "tests/$details" ] ||
            echo "-DMODULE=\"$module\" -DVARIABLES=\"variables.h\" -DDETAILS=\"$details\" tests/debug/module.c"
    done
    ls tests/debug/*.[cm] | grep -vE '/(module|colors)\.c$'
} | tr '\n' '\0' | xargs -0 -n 1 sh -c "clang $1 -Itests -I$made -fobjc-arc -fsyntax-only \$1 || exit 255" _
PYTHONDONTWRITEBYTECODE=1 PYTHONUTF8=1 /usr/bin/python3 tests/debug/complete.py "$made/not_recorded"
