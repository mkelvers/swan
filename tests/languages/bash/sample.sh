#!/usr/bin/env bash
# Written to use many parts of Bash.
set -euo pipefail

readonly LIMIT=1000
declare -a names=("one" 'two' $'three\n')
export PATH="$HOME/bin:${PATH:-/usr/bin}"
local_name=漢字

greet() {
    local name="${1:-"some \"one\""}" count=$#
    echo "It's $name, $(date +%Y) and ${names[0]} of ${#names[@]}" >&2
    printf '%s\n' "$count" 2>/dev/null | sort -u > out.txt
}

function stop {
    return 1
}

for name in "${names[@]}" *.txt; do
    if [[ $name == t* && ! -f "$name" ]]; then
        greet "$name" || stop
    elif [ "$name" = "one" ]; then
        continue
    else
        break
    fi
done

i=0

while ((i < LIMIT)); do
    i=$((i + 0x1F))
done

until test -e out.txt; do sleep 0.5; done

case "$1" in
    -h | --help) echo help ;;
    [a-z]*) shift ;;
    *) exit 2 ;;
esac

cat <<END
It isn't $name but `date`
END

cat <<'END'
a "raw" $text
END

diff <(ls a) <(ls b) && unset names
[[ $local_name =~ ^[a-z]+$ ]] && greet <<< "here"
{ cd /tmp; ls; } &
trap 'rm -f out.txt' EXIT
