#!/bin/sh
# Keeps the folders apart: each may include only what is listed for it here.
# Shared code may not use any system's own headers.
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
check view 'text/|editor/|view/|platform\.h'
check files 'text/|files/|platform\.h'

standard='assert|inttypes|math|stdbool|stddef|stdint|stdio|stdlib|string'
found=$(find src -name '*.[ch]' -not -path 'src/mac/*' -exec grep -Hn '^#include <' {} + |
    grep -Ev "<($standard)\.h>")

if [ -n "$found" ]; then
    echo "Only standard C headers are allowed outside a system's folder:"
    echo "$found"
    status=1
fi

exit $status
