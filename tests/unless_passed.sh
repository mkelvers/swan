#!/bin/sh
# Runs a check, unless it passed before with everything the same. Without a command it only says whether it did.
# Usage: unless_passed.sh [command...]
set -eu

passes=build/passed

# Everything that can change the result. What can't be seen here, such as the state of the Mac, is why a pass only lasts
# for the day.
content() {
    # A missing tool or a link to nothing is a part of the content too.
    set +e
    {
        date +%F
        pwd -P
        # Paths, kinds, permissions and links, and then the text of all files, also of those that Git doesn't know.
        find . \( -path ./build -o -path ./.git \) -prune -o -exec stat -f '%N %Sp %Y' {} +
        find . \( -path ./build -o -path ./.git \) -prune -o \( -type f -o -type l \) -print0 | xargs -0 sha256sum
        # Libraries and languages, which are only made once.
        find build/sources build/languages build/home -exec stat -f '%N %z %Fm %Y' {} +
        sw_vers
        xcrun --show-sdk-build-version
        clang --version
        clangd --version
        just --version
        git --version
        for tool in clang clangd git just; do command -v $tool; done
        env | grep -E '^(PATH|SHELL|LANG|LC_.*|TZ|.*SAN_OPTIONS|Malloc.*|DYLD_.*|CPATH|.*_INCLUDE_PATH|LIBRARY_PATH|SDKROOT|DEVELOPER_DIR|CCC_.*|CLANG.*|GIT_.*|XDG_.*|JUST_.*)=' | grep -v '^GIT_SSH_COMMAND=' | sort
    } 2>&1 | sha256sum
}

before=$(content)
if grep -qxF "$before" $passes 2> /dev/null; then
    echo "all tests passed before, and nothing has changed since (rm $passes to run them again)"
    exit
fi
[ $# -gt 0 ] || exit 1
"$@"

# A file may have changed and changed back while the check ran, or while libraries and languages were made before it.
# The guard made its temporary folder before all of that.
if [ "$(content)" = "$before" ] &&
    [ -z "$(find . \( -path ./build -o -path ./.git \) -prune -o -newercB "$TMPDIR" -print)" ]; then
    echo "$before" >> $passes
else
    echo "something changed during the tests, so this pass is not remembered"
fi
