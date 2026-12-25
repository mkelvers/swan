#!/bin/sh
cd "$(dirname "$0")/.." || exit 1
status=0

check() {
    found=$(grep -Hn '^#include "[^"]*/\|^#include "platform\.h\|^#include "app\.h' src/"$1"/*.[ch] |
        grep -Ev "#include \"($2)")

    if [ -n "$found" ]; then
        echo "src/$1 may not include:"
        echo "$found"
        status=1
    fi
}

check text 'text/'
check editor 'text/|editor/|platform\.h'
check view 'text/|editor/|syntax/|server/server\.h|server/suggestions\.h|view/|platform\.h'
check files 'text/|files/|platform\.h'
check syntax 'text/|syntax/|platform\.h'
check server 'text/|server/|syntax/|platform\.h'

standard='assert|inttypes|math|stdbool|stddef|stdatomic|stdint|stdio|stdlib|string'
found=$(find src -name '*.[ch]' -not -path 'src/mac/*' -exec grep -Hn '^#include <' {} + |
    grep -Ev "<($standard)\.h>|^src/syntax/syntax\.c:[0-9]+:#include <tree_sitter/api\.h>|^src/syntax/languages\.c:[0-9]+:#include <tomlc17\.h>|^src/server/server\.c:[0-9]+:#include <yyjson\.h>")

if [ -n "$found" ]; then
    echo "Only standard C headers are allowed outside a system's folder:"
    echo "$found"
    status=1
fi

exit $status
