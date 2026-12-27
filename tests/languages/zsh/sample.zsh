#!/usr/bin/env zsh
# Settings and a few functions, as in a ~/.zshrc.
autoload -Uz compinit && compinit
setopt extended_glob no_beep
zmodload zsh/datetime

export EDITOR="vim" PAGER=less
typeset -U path=(~/bin $path)
typeset -A colors=(red 1 green 2)
integer count=0
local -a files

alias ll='ls -l'
alias -g G='| grep'
bindkey -e
zstyle ':completion:*' menu select

PROMPT="%F{blue}%~%f ${VIRTUAL_ENV:t} "

greet() {
    local name=${1:-world}
    print -r -- "Hello, ${(U)name}! $(date +%s) it's $((count + 2))"
    (( count++ ))
    return 0
}

function clean {
    for file in *.log(.N) **/*.tmp; do
        rm -f -- $file 2> /dev/null
    done

    for key value in ${(kv)colors}; do
        echo "$key: $value"
    done

    files=(*.zsh)
    echo ${#files} ${files[1]:h} ${files[(r)a*]} ${name//a/b}
}

if [[ $OSTYPE == darwin* && -n $1 ]]; then
    greet "$1"
elif (( count > 10 )); then
    echo 'none' >&2
else
    while read -r line; do
        print $line
    done < <(ls)
fi

case $1 in
    start|stop) clean ;;
    (-h) greet ;;
    *) echo $'a\tb' ;;
esac

repeat 3 echo hi
cat <<EOF
Hello $name
EOF

add-zsh-hook precmd greet
[[ -f ~/.zshrc.local ]] && source ~/.zshrc.local
