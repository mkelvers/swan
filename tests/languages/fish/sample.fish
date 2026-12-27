#!/usr/bin/env fish
# Settings and a few functions, as in config.fish.
status is-interactive; or exit
set -gx EDITOR vim
set --global fish_greeting ''
fish_add_path ~/bin "$HOME/.cargo/bin"
abbr --add gs git status
alias ll 'ls -l'
bind \cr history-pager

function greet --argument-names name --description "Says hello"
    set -l count (count $argv)
    test -n "$name"; or set name world
    echo "Hello, $name! It's $(date +%s) \$5 $argv[1..-1]"
    printf '%s\n' $count {a,b}.txt a\ b
    return 0
end

function clean -e fish_exit
    for file in *.log **.tmp
        rm -f -- $file 2>/dev/null
    end

    while read -l line
        test $line = done; and break
        echo $line >>out.txt; or continue
    end <in.txt
end

if test (uname) = Darwin; and not set -q argv[1]
    greet "you"
else if [ $status -gt 10 ]
    echo none >&2
else
    begin
        set -l x (math "1 + 2" | string trim)
        echo $x[1]
    end
end

switch $argv[1]
    case start stop
        clean
    case '-*'
        echo (status filename) &
    case '*'
        echo 1.5 && echo 2 || ! true
end

type -q starship && starship init fish | source
