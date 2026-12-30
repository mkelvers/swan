#!/bin/sh
# Compiles programs, and compiles only what changed since the last time.
# Usage: compile.sh flags link_flags jobs < programs, where each line is: name | flags | files
set -eu

objects=build/objects
mkdir -p $objects

if [ "$1" != locked ]; then
    # Two at once would write the same objects.
    exec lockf -k $objects/lock "$0" locked "$@"
fi

work=build/compiling
rm -rf $work
mkdir -p $work/linked

while IFS='|' read -r name flags files; do
    flags=$(echo $2 $flags)
    place=$objects/$(echo "$flags" | md5)
    linked=
    for file in $files; do
        case $file in
        *.c | *.m)
            echo "$place/$file.o|$file|$flags" >> "$work/all"
            linked="$linked $place/$file.o" ;;
        *) linked="$linked $file" ;;
        esac
    done
    name=$(echo $name)
    # Clang removes the old program before it writes the new one, and another run may be starting it.
    echo "clang $flags $3 $linked -o $work/linked/$name && mv $work/linked/$name build/$name" >> "$work/programs"
done

# The stamp of an object says what it is made from: its flags, the compiler with its environment, and the source with every
# header that Clang listed for it. A new header can hide another of the same name, so the names of all headers count too,
# and so does the text of those of the libraries, which Clang leaves out.
touch "$work/started"
find src tests build/generated -name '*.[chm]' | sort | xargs sha256sum > "$work/sums"
compiler=$({
    clang --version; xcrun --show-sdk-build-version; sw_vers -buildVersion
    env | grep -E '^(SDKROOT|DEVELOPER_DIR|CPATH|.*_INCLUDE_PATH|CCC_.*)=' | sort
    find src tests build/generated -name '*.h' | sort
    find build/sources -name '*.h' | sort | xargs sha256sum
} | md5)

stamps() {
    awk -F '|' -v sums="$work/sums" -v compiler="$compiler" -v write="$1" '
        BEGIN { while ((getline line < sums) > 0) sum[substr(line, 67)] = substr(line, 1, 64) }
        {
            stamp = compiler " " $3
            while ((getline line < ($1 ".d")) > 0) {
                count = split(line, words, " ")
                for (i = 1; i <= count; i++) if (words[i] in sum) stamp = stamp " " words[i] "=" sum[words[i]]
            }
            close($1 ".d")
            old = ""
            getline old < ($1 ".stamp")
            close($1 ".stamp")
            if (write) print stamp > ($1 ".stamp")
            else if (stamp != old) print
            close($1 ".stamp")
        }' "$2"
}

# Programs with the same flags share objects.
sort -u "$work/all" > "$work/objects"
stamps "" "$work/objects" > "$work/stale"
cut -d '|' -f 1 "$work/stale" | sed 's/$/.stamp/' | xargs rm -f
tr '|\n' '\0\0' < "$work/stale" | xargs -0 -n 3 -P "$4" sh -c '
    mkdir -p "$(dirname "$1")"
    clang $3 -MMD -MF "$1.d" -c "$2" -o "$1" 2> "$1.warnings" || failed=true
    cat "$1.warnings" >&2
    # 255 stops xargs.
    [ -z "${failed-}" ] || exit 255
    # Without a stamp it is compiled again next time, which shows its warnings again.
    [ -s "$1.warnings" ] || echo "$1|$2|$3" >> "$0/compiled"' "$work"

# What changed in the meantime may not be what was compiled.
if [ -f "$work/compiled" ] && [ -z "$(find src tests build/generated build/sources -cnewer "$work/started")" ]; then
    stamps true "$work/compiled"
fi

tr '\n' '\0' < "$work/programs" | xargs -0 -n 1 -P "$4" sh -c
