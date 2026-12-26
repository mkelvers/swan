---
title: Languages
description: How to add a language, and what each setting does.
---

# Languages

Swan comes without any languages. You list the ones you want in a file, and Swan installs them the next time it starts. Without any, it is a plain text editor.

## Add one

1. Put it in `~/.swan/languages.toml`:

   ```toml
   [language.python]
   files = ["*.py"]
   line_comments = ["#"]
   grammar = { git = "https://github.com/tree-sitter/tree-sitter-python", rev = "v0.25.0" }
   ```

2. Start Swan again. It downloads and compiles the grammar in the background, and colours the open file when it's done.

This needs `git` and a C compiler. On a Mac, `xcode-select --install` gives you both.

The languages stay in `~/Library/Application Support/Swan/Languages`, so later starts don't need the internet. To update one, change its `rev`. To install one again, delete its folder there.

**Only add grammars you trust.** They are programs that run inside Swan, so a bad one can crash it or do anything that Swan can.

## Ready to copy

[`languages/`](../../languages) has C, with colour rules of our own. To use it, from this repository:

```sh
mkdir -p ~/.swan
cp -Rn languages/ ~/.swan/
```

`-n` keeps the files you already have.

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

A language server finds mistakes, suggests what to type, and knows where things are defined. Name one for the language, and say how to run it:

```toml
[language.c]
server = "clangd"

[server.clangd]
run = ["clangd"]
```

`run` is the program and then its arguments. Swan looks for the program in your `PATH`, or you can give its full path. An app that is opened from the Finder only gets a short `PATH`: `/usr/bin`, `/bin`, `/usr/sbin` and `/sbin`. 
Swan can download a server that you don't have, if you say where it is:

```toml
[server.clangd]
version = "23.1.0"
run = ["clangd"]

[server.clangd.download.mac-arm64]
url = "https://github.com/clangd/clangd/releases/download/23.1.0/clangd-mac-23.1.0.zip"
program = "clangd_23.1.0/bin/clangd"
sha256 = "1082e6638223b785ca2daf0939f13afcd0bb95c84ee9a4bbaff4745365159253"
```

- `mac-arm64` is a Mac with Apple silicon, and `mac-x64` one with an Intel processor.
- `program` is where the program is after unpacking. Leave it out if the download is only the program.
- `sha256` is what `shasum -a 256` says about the download. Without it, or without a version, Swan doesn't download anything.
- `.zip`, `.tar.gz`, `.tgz`, `.tar.xz` and `.gz` are unpacked. Anything else counts as the program itself.

Many servers are packages on npm, and run with Node. For those, give the package and its command instead of a download:

```toml
[server.json]
npm = "vscode-langservers-extracted@4.10.0"
run = ["vscode-json-language-server", "--stdio"]
```

The package needs its exact version, so `4.10` or `latest` doesn't work. Swan downloads a Node of its own for the first one, and all of them share it. The version is only that of the package itself: npm chooses those of the other packages that it needs, so they can differ from one install to the next.

Swan asks before it downloads one. After Not Now it doesn't ask about that server again, but “language: install servers” in the command panel still gets every server that is missing.

They go in `~/Library/Application Support/Swan/Servers`. For a newer version, change `version`, `url` and `sha256`, and `program` if the folder in the download has another name. For a package, change the version in `npm`. The old one stays until you delete it.

**Only add servers you trust.** They can do anything that you can. A checksum proves that you got the file you chose, and not that it is safe. For a package, npm checks that each part arrived as it was published.

For C, clangd needs to know how your project is compiled. Without a `compile_commands.json`, it guesses, and may report mistakes that aren't there. See [its guide](https://clangd.llvm.org/installation#project-setup).

## Colours

Most grammars bring colour rules, and Swan uses those. It skips the rules with conditions such as `#match?`, and some grammars leave out what they share with another, so the result can be sparse.

For your own rules, write `~/.swan/queries/python/highlights.scm`. They replace those of the grammar. Each rule is a [Tree-sitter query](https://tree-sitter.github.io/tree-sitter/using-parsers/queries/index.html) that gives a part of the code one of these names:

- `@keyword`, `@string`, `@comment`, `@number`, `@function`, `@type`, `@constant` and `@punctuation`
- `@text` for normal text, also for code inside a string
- `@code` for text that is code of the same language, but that the grammar doesn't look into
- `@constant_if_uppercase` and `@type_if_capitalized`, which look at how a name is written

The last rule that matches wins. Swan reads the rules when it starts.

## If something is missing

Start Swan from a terminal, and it says what went wrong:

```sh
/Applications/Swan.app/Contents/MacOS/Swan file.py
```

## Add one to this repository

Add the entry to `languages/languages.toml` and the rules to `languages/queries/<name>/highlights.scm`. For the tests, add two files to `tests/languages/<name>/`:

- `sample.<ending>` is code that uses many parts of the language. It has to parse without mistakes.
- `examples.txt` has pairs of lines under three headings. Under `colours`, the second line has a letter for each character: `k`eyword, `s`tring, `/` comment, `n`umber, `f`unction, `t`ype, `c`onstant, `p`unctuation or `.` for text. Under `inside a string or comment`, it has a `^` for each such place. Under `pairs`, it is what typing the first line gives.

`just test` finds them by itself. Nothing else changes.
