#!/bin/sh
# A debug run builds in the same checkout while tests read these files, so what is the same has to stay in place.
set -eu
made=$(mktemp -d "$TMPDIR/build_again.XXXXXX")
trap 'rm -r "$made"' EXIT
mkdir -p "$made/src/platform/mac" "$made/build"
cp -R resources "$made"
cp -R src/platform/mac/shaders "$made/src/platform/mac"
ln -s "$PWD/build/sources" "$made/build/sources"

build() { just --justfile justfile --working-directory "$made" data file-icons; }
places() { (cd "$made/build" && find icons keys recipes shaders themes -exec stat -f '%i %N' {} + | sort); }
build
places > "$made/before"
build
places | diff "$made/before" -
