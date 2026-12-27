---
title: Languages
description: How to add a language, and what each setting does.
---

# Languages

Name the languages that you want in `~/.swan/languages.toml`, and start Swan:

```toml
languages = ["c", "json", "just", "objc", "svelte", "svg", "toml", "typescript"]
```

That is the whole list of what Swan knows. It gets the colours and the language server of each one by itself and keeps the servers up to date. Without the file, Swan is a plain text editor.

This needs `git` and a C compiler. On a Mac, `xcode-select --install` gives you both.

Languages and servers go in `~/Library/Application Support/Swan`, so later starts don't need the internet. To install one again, delete its folder there.

## Add one that Swan doesn't know

Describe it in the same file, below the list:

```toml
[language.python]
files = ["*.py"]
line_comments = ["#"]
grammar = { git = "https://github.com/tree-sitter/tree-sitter-python", rev = "v0.25.0" }
```

An entry with the name of a language or server that Swan knows takes the place of Swan's. [`languages/languages.toml`](../../languages/languages.toml) has all of those, as examples.

**Only add grammars you trust.** They are programs that run inside Swan, so a bad one can crash it or do anything that Swan can.

## Settings

The name, `python` above, has to be the grammar's own: the one in `tree_sitter_python` in its `src/parser.c`. Swan doesn't check what you write. If something is wrong, the file opens as plain text.

| Setting | Meaning |
|---|---|
| `files` | Endings such as `"*.py"`, or whole names such as `"Makefile"`. The first language that matches wins. |
| `grammar` | `git` is where it is. `rev` is a commit, tag or branch, and a full commit hash is the safest. `path` is the folder in it, if it has more than one grammar. |
| `line_comments` | What starts a comment that ends with the line. Quotes and brackets don't get a partner there. |
| `unpaired` | Characters that never get a partner, such as `'` in Rust. |
| `empty_strings` | Empty quotes that the grammar takes for a mistake, such as `''` in C. |
| `code_in_strings` | What begins code inside a string, such as `${` in JavaScript. |
| `server` | The name of its language server. |
| `roots` | Files that mark the top folder of a project, such as `"go.mod"`. The nearest one above the open file wins. Without any, it is the file's own folder. |

## Language servers

To give a language a server, name it and say how to run it:

```toml
[language.c]
server = "clangd"

[server.clangd]
run = ["clangd"]
```

`run` is the program and its arguments. Use a full path if the program isn't in `/usr/bin`, `/bin`, `/usr/sbin` or `/sbin`, because apps opened from the Finder don't get your shell's `PATH`.

Swan can also download the server and keep it up to date. It does that if `run` is missing or its program isn't installed:

```toml
[server.svelte]
arguments = ["--stdio"]

[server.svelte.download]
extension = "svelte/svelte-vscode"
program = "extension/node_modules/svelte-language-server/bin/server.js"
node = true
```

Set one source:

| Source | What it downloads |
|---|---|
| `github` | The latest release of a repository. Also set `file` to the name of the file in it. |
| `npm` | The latest version of one package. Swan doesn't install its dependencies. |
| `extension` | The latest version of a VS Code extension from [open-vsx.org](https://open-vsx.org). |
| `url` | A fixed file. Also set `version` and `sha256` in `[server.<name>]`. |

Then say how to run it:

| Setting | Meaning |
|---|---|
| `program` | Path of the program inside the archive. Leave it out if the download is the program itself. |
| `node` | `true` if it runs on Node. Swan downloads its own copy of Node. |
| `arguments` | Goes in `[server.<name>]`, and is used when there is no `run`. |

`{version}` in `file` and `program` becomes the version. If Apple silicon and Intel need different downloads, use `[server.<name>.download.mac-arm64]` and `[server.<name>.download.mac-x64]`.

Swan checks for updates once a day, at startup. To check now, run `language: install servers` from the command panel.

**Only add servers you trust.** They can do anything that you can, and so can their updates.

## C and Objective-C

Both use `.h`. If `objc` is in your list, every header is Objective-C. Otherwise every header is C. Nearly all C is valid Objective-C, but not the other way around, so this is the safer guess. The downside is that a C type called `id` or `Protocol` in a header is reported as a mistake. Objective-C++ (`.mm`) isn't supported.

Swan finds your include paths by itself. If your project needs other compiler flags, such as `-D`, add a [`compile_commands.json`](https://clangd.llvm.org/installation#project-setup). clangd then also decides the language of each header.

## Colours

Swan has its own colour rules for the languages it knows, and uses the grammar's rules for the rest. To replace them, write `~/.swan/queries/<language>/highlights.scm` with [Tree-sitter queries](https://tree-sitter.github.io/tree-sitter/using-parsers/queries/index.html) and restart Swan.

Use these captures:

- `@keyword`, `@string`, `@comment`, `@number`, `@function`, `@type`, `@constant` and `@punctuation`
- `@text` for normal text, also for code inside a string
- `@code` for text that Swan should parse again as the same language, such as the body of a `#define`
- `@constant_if_uppercase` and `@type_if_capitalized`, which depend on how the name is written

The last match wins. Swan supports `#eq?`, `#any-of?` and their opposites when they compare with a text, and skips rules with any other predicate, such as `#match?`. That is why some grammars' own rules give few colours.

## If something is missing

A red dot in the corner of the window means that something failed. Rest the mouse on it to read the error. To see all errors, start Swan from a terminal:

```sh
/Applications/Swan.app/Contents/MacOS/Swan file.py
```

## Add a language to this repository

1. Add the entry to `languages/languages.toml`.
2. Write the colour rules in `languages/queries/<name>/highlights.scm`.
3. Add `tests/languages/<name>/sample.<ending>`, with code that uses many parts of the language. It has to parse without errors.
4. Add `tests/languages/<name>/examples.txt`. Copy the one from `c` and change the examples.
5. If it has a server, add a file with a mistake to `tests/check_servers.c`, and its name to `test-servers` in the `justfile`.
6. Run `just test`, and `just check-servers` if it has a server.

`examples.txt` has pairs of lines under three headings. The first line of a pair is code, and the second is what to expect:

| Heading | Second line |
|---|---|
| `colours` | A letter for each character: `k`eyword, `s`tring, `/` comment, `n`umber, `f`unction, `t`ype, `c`onstant, `p`unctuation, or `.` for text. |
| `inside a string or comment` | A `^` under each character that is inside one. |
| `pairs` | The text you get after typing the first line. |
