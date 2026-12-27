set shell := ["sh", "-c"]

version := "1.0"
export name := env_var_or_default("NAME", 'swan')

alias b := build

# Builds it.
build target="all": clean
    echo "{{version}} {{target}}"

[private]
clean:
    rm -rf build

test *arguments: (build "tests")
    ./test {{arguments}}
