---
title: Languages
description: How to add a language, and what each setting does.
---

# Languages

Name the languages that you want in `~/.swan/languages.toml`, and start Swan:

```toml
languages = [
    "bash", "c", "css", "editorconfig", "fish", "gitattributes", "gitignore", "go", "html",
    "javascript", "json", "just", "markdown", "objc", "python", "rust", "svelte", "svg", "toml",
    "tsx", "typescript", "yaml",
]
```

That is the whole list of what Swan knows. It gets the colours of each one by itself, and its language server if it has one. It keeps the servers up to date. Without the file, Swan is a plain text editor.

`javascript` is also for `.jsx`. `bash` is for `sh` too, but not for zsh, whose own syntax its server takes for mistakes. The code in Svelte files gets its colours from `typescript` and `css`.

This needs `git` and a C compiler. On a Mac, `xcode-select --install` gives you both.

Languages and servers go in `~/Library/Application Support/Swan`, so later starts don't need the internet. To install one again, delete its folder there.

## Add one that Swan doesn't know

Describe it in the same file, below the list:

```toml
[language.ruby]
files = ["*.rb"]
line_comments = ["#"]
grammar = { git = "https://github.com/tree-sitter/tree-sitter-ruby", rev = "v0.23.1" }
```

An entry with the name of a language or server that Swan knows takes the place of Swan's. [`resources/languages/languages.toml`](../../resources/languages/languages.toml) has all of those, as examples.

**Only add grammars you trust.** They are programs that run inside Swan, so a bad one can crash it or do anything that Swan can.

## Settings

The name, `ruby` above, has to be the grammar's own: the one in `tree_sitter_ruby` in its `src/parser.c`. Swan doesn't check what you write. If something is wrong, the file opens as plain text.

| Setting | Meaning |
|---|---|
| `files` | Endings such as `"*.rb"`, or whole names such as `"Makefile"`. The first language that matches wins. |
| `interpreters` | The programs that run its scripts, such as `sh`. Swan compares them with the first line, such as `#!/bin/sh`, if the name of the file says nothing. It leaves out the folder, `env` and the version. |
| `grammar` | `git` is where it is. `rev` is a commit, tag or branch, and a full commit hash is the safest. `path` is the folder in it, if it has more than one grammar. |
| `line_comments` | What starts a comment that ends with the line. Quotes and brackets don't get a partner there. |
| `unpaired` | Characters that never get a partner, such as `'` in Rust. |
| `empty_strings` | Empty quotes that the grammar takes for a mistake, such as `''` in C. |
| `code_in_strings` | What begins code inside a string, such as `${` in JavaScript. |
| `server` | The name of its language server. |
| `id` | What the server calls the language, such as `typescriptreact` for `tsx`. Without it, that is its name. |
| `needs` | Other languages that this one can't do without, such as `markdown_inline` for `markdown`. Swan adds them by itself. |
| `roots` | Files that mark the top folder of a project, such as `"go.mod"`. The nearest one above the open file wins. Without any, it is the file's own folder. |
| `workspaces` | Files that mark a folder with several projects that belong together, such as `"go.work"`. The nearest one wins over `roots`, so one server is enough for all of them. A `Cargo.toml` only counts if it has a `[workspace]` that doesn't exclude the open file. |

## Language servers

To give a language a server, name it and say how to run it:

```toml
[language.c]
server = "clangd"

[server.clangd]
run = ["clangd"]
```

`run` is the program and its arguments. Apps opened from the Finder don't get your shell's `PATH`, so Swan asks your shell for it when it starts. Servers wait for the answer, for five seconds at most.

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
| `go` | The latest version of a Go package, which Go builds on your computer. Swan doesn't install Go. |
| `url` | A fixed file. Also set `version` and `sha256` in `[server.<name>]`. |

Then say how to run it:

| Setting | Meaning |
|---|---|
| `program` | Path of the program inside the archive. Leave it out if the download is the program itself. |
| `node` | `true` if it runs on Node. Swan downloads its own copy of Node. |
| `arguments` | Goes in `[server.<name>]`, and is used when there is no `run`. |

These go in `[server.<name>]` too:

| Setting | Meaning |
|---|---|
| `needs` | Other entries in `[server]` that this one runs, such as `shellcheck`. Swan downloads them first. |
| `options` | What the server is told when it starts, as `initializationOptions`. `{folder}` becomes the folder of its download, `{shellcheck}` the program of that need, and `{lone_file}` the open file if it is in no project. An option is left out if there is nothing to put there. |
| `snippets` | `true` if the server only makes suggestions for editors with snippets. Swan puts the cursor in the first open place, and doesn't move through the others. |

`{version}` in `file` and `program` becomes the version. If Apple silicon and Intel need different downloads, use `[server.<name>.download.mac-arm64]` and `[server.<name>.download.mac-x64]`.

Swan checks for updates once a day, at startup. To check now, run `language: install servers` from the command panel.

**Only add servers you trust.** They can do anything that you can, and so can their updates.

## C and Objective-C

Both use `.h`. If `objc` is in your list, every header is Objective-C. Otherwise every header is C. Nearly all C is valid Objective-C, but not the other way around, so this is the safer guess. The downside is that a C type called `id` or `Protocol` in a header is reported as a mistake. Objective-C++ (`.mm`) isn't supported.

Swan finds your include paths by itself. If your project needs other compiler flags, such as `-D`, add a [`compile_commands.json`](https://clangd.llvm.org/installation#project-setup). clangd then also decides the language of each header.

## Go and Rust

Their servers use your own tools, so install Go or Rust first. In a Rust file without a `Cargo.toml`, rust-analyzer finds mistakes such as wrong types, but not those that only the compiler knows, such as borrowing.

## Colours

Swan has its own colour rules for the languages it knows, and uses the grammar's rules for the rest. To replace them, write `~/.swan/queries/<language>/highlights.scm` with [Tree-sitter queries](https://tree-sitter.github.io/tree-sitter/using-parsers/queries/index.html) and restart Swan.

Use these captures:

- `@keyword`, `@string`, `@comment`, `@number`, `@function`, `@type`, `@constant` and `@punctuation`
- `@text` for normal text, also for code inside a string
- `@code` for text that Swan should parse again as the same language, such as the body of a `#define`
- `@code.<name>` for text in another language, such as `@code.css` for what is in `<style>`
- `@language` for text that names the language of the `@code` in the same rule, such as the word after ``` in Markdown
- `@constant_if_uppercase` and `@type_if_capitalized`, which depend on how the name is written

Code in another language only gets colours if that language is in your list.

The last match wins. Swan supports `#eq?`, `#any-of?` and their opposites when they compare with a text, and skips rules with any other predicate, such as `#match?`. That is why some grammars' own rules give few colours.

## If something is missing

A red dot in the corner of the window means that something failed. Rest the mouse on it to read the error. To see all errors, start Swan from a terminal:

```sh
/Applications/Swan.app/Contents/MacOS/Swan file.c
```

## Add a language to this repository

1. Add the entry to `resources/languages/languages.toml`.
2. Write the colour rules in `resources/languages/queries/<name>/highlights.scm`.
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
