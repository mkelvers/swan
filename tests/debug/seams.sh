#!/bin/sh
# Writes the headers that put the recorder in between Swan and the system, from the code of this folder.
# Usage: seams.sh <folder for them>
set -eu

# A name in a comment isn't a function.
names() { perl -0777 -pe 's{/\*.*?\*/|//[^\n]*}{}gs' "$1" | grep -oE "\b$2_[A-Za-z0-9_]+ *\(" | tr -d ' (' | sort -u; }
grep -ohE '^([^/ ].*\b)?seen_platform_[A-Za-z0-9_]+ *\(' tests/debug/*.[cm] | grep -oE 'platform_[A-Za-z0-9_]+ *\(' | tr -d ' (' | sort -u > "$1/recorded"
names src/platform/platform.h platform > "$1/platform"
names src/app.h app > "$1/app"
grep -vxFf "$1/recorded" "$1/platform" > "$1/not_recorded" || true
{
    echo '#pragma once'
    echo '#include "platform/platform.h"'
    grep -xFf "$1/recorded" "$1/platform" | while read -r name; do echo "extern __typeof__($name) seen_$name;"; done
} > "$1/seen.h"
{
    echo '#pragma once'
    echo '#include "seen.h"'
    echo '#include "debug/events.h"'
    grep -xFf "$1/recorded" "$1/platform" | while read -r name; do
        echo "#define $name (seen_site = (Site){__FILE__, __LINE__, __func__}, seen_$name)"
    done
} > "$1/platform_seam.h"
{
    echo '#pragma once'
    echo '#include "app.h"'
    echo 'void app_called(const char *file, int line, const char *caller, const char *name);'
    while read -r name; do
        echo "#define $name (app_called(__FILE__, __LINE__, __func__, \"$name\"), $name)"
    done < "$1/app"
} > "$1/app_seam.h"
{
    grep -oE '^ *COMMAND_[A-Z_]+' src/editor/commands.h | sed 's/.*COMMAND_//' | sort -u |
        while read -r name; do echo "{\"$name\", COMMAND_$name},"; done
    for number in 2 3 4 5 6 7 8; do echo "{\"TAB_$number\", COMMAND_FIRST_TAB + $((number - 1))},"; done
} > "$1/commands.h"
grep -oE '^ *uint32_t [a-z_]+;' src/view/theme.h | sed 's/.* \(.*\);/{"\1", now->\1},/' > "$1/theme_colors.h"
