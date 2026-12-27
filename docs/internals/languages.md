---
title: Languages
description: How to add a language, and what each setting does.
---

# Languages

Name the languages that you want in `~/.swan/languages.toml`, and start Swan:

```toml
languages = ["c", "json", "just", "objc", "svelte", "svg", "typescript"]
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

A language server finds mistakes, suggests what to type, and knows where things are defined. Name one for the language, and say how to run it:

```toml
[language.c]
server = "clangd"

[server.clangd]
run = ["clangd"]
```

`run` is the program and then its arguments. Swan looks for the program in your `PATH`, or you can give its full path. An app that is opened from the Finder only gets a short `PATH`: `/usr/bin`, `/bin`, `/usr/sbin` and `/sbin`.

Swan can also download a server. It uses that one if `run` isn't on your computer, or if there is no `run`. In that case, `arguments` has the arguments:

```toml
[server.svelte]
arguments = ["--stdio"]

[server.svelte.download]
extension = "svelte/svelte-vscode"
program = "extension/node_modules/svelte-language-server/bin/server.js"
node = true
```

One of these says where it comes from:

| Setting | Where it comes from |
|---|---|
| `github` | The latest release of a repository. `file` is the name of the file in it. |
| `npm` | The newest version of one package from npm's website. It has to be complete by itself, as Swan doesn't get the others that it needs. |
| `extension` | The newest version of an extension for VS Code, from [open-vsx.org](https://open-vsx.org). |
| `url` | Always the same file. It needs a `version` in `[server.<name>]`, and a `sha256`. |

- `program` is where the program is after unpacking. Leave it out if the download is only the program. In `program` and `file`, `{version}` stands for the version.
- `node` says that the program needs Node. Swan downloads the newest version of Node with long-term support, and all servers share it. It never uses yours.
- If the download isn't the same for every Mac, put it in `[server.<name>.download.mac-arm64]` for Apple silicon, and `mac-x64` for Intel.
- `.zip`, `.vsix`, `.tar.gz`, `.tgz`, `.tar.xz` and `.gz` are unpacked. Anything else counts as the program itself.

When Swan starts, it looks for newer servers if it hasn't for a day. To look right away, press Command Shift P and choose “language: install servers”. A new version is only used after it has started and answered. Otherwise the one before stays.

**Only add servers you trust.** They can do anything that you can, and so can their next versions. The checksum proves that the download is complete, and not that it is safe.

`objc` is Objective-C, for `.m` files and the headers that need it. Objective-C++ (`.mm`) isn't included.

C and Objective-C share the ending `.h`, so with both in your list the text of a header decides. It is Objective-C if at least one of these is outside comments and strings:

- a word such as `@interface`, `@class` or `@protocol`, or something like `@"text"`
- an `#import` or `#include` of an Apple framework that only works in Objective-C, such as `<AppKit/AppKit.h>`
- an `#import` or `#include` of another library, such as `<Sparkle/Sparkle.h>`, if the project has it and it only works in Objective-C
- an `#import "view.h"` or `#import <view.h>`, where that header is Objective-C by these rules

Everything else is C, also with `#import`. A header for both languages, with Objective-C inside `#ifdef __OBJC__`, counts as Objective-C, because it has to work there too. The colours and clangd use the same answer. It changes as soon as the text does, so the first `@interface` in a new header makes it Objective-C, and undoing that makes it C again. Swan looks at the first 256 KB.

To know which frameworks need Objective-C, Swan reads their own headers in the SDK of macOS, or of the iPhone if macOS doesn't have the framework. It looks for `@interface` and the like in the header and in all that it imports, and leaves out what is only for Objective-C, such as inside `#ifdef __OBJC__`. Every macro with `OBJC` in its name counts as that. The SDK comes from the Xcode or Command Line Tools that `xcode-select -p` names. Swan reads a framework in the background when a header first imports it, and remembers the answer until it quits. Until then the header can be C for a moment. Without an SDK, or if the framework isn't in it, the import says nothing and the header is C unless something else in it needs Objective-C.

A header in quotes is first looked for from the folder of the one that imports it. If it isn't there, it can be anywhere in the project: the workspace, or the repository if there is no workspace. A file in neither has only its own folder. If several headers have the name, the one nearest to the top of the project counts, and then the first by the name of its folder. That is also the order in which clangd gets the folders. A library is `Sparkle.framework/Headers/Sparkle.h` or any folder that ends in `Sparkle/Sparkle.h`, and it is read like a framework of Apple. If the project doesn't have it either, the import says nothing.

Swan reads the project in the background, once a header needs it or clangd does. It does so again when files in it may have changed and a header that shows depends on them. Without a workspace, it notices the changes of other programs only when you go to a tab or come back to Swan. Swan leaves out folders that begin with a dot and what is behind links to outside the project, so a header that is only there and not beside the other one isn't found. For a library that comes as a `.framework`, clangd doesn't get its folder and can still report that it can't find the header. With a `compile_commands.json` or `.clangd`, Swan only decides the colours. clangd then guesses the language of a header from the file with the most similar name, and can be wrong in a project that has both.

For C and Objective-C, Swan tells clangd where your headers are, and that Objective-C uses automatic reference counting. If your project needs other compiler options, such as `-D`, clangd may report mistakes that aren't there without a `compile_commands.json`. See [its guide](https://clangd.llvm.org/installation#project-setup).

## Colours

Swan has rules of its own for the languages that it knows. Other grammars mostly bring theirs, and Swan uses those. It checks the conditions `#eq?`, `#any-of?` and their opposites when they compare with a text. It skips the rules with any other condition, such as `#match?`, and some grammars leave out what they share with another, so the result can be sparse.

For your own rules, write `~/.swan/queries/python/highlights.scm`. They replace all others. Each rule is a [Tree-sitter query](https://tree-sitter.github.io/tree-sitter/using-parsers/queries/index.html) that gives a part of the code one of these names:

- `@keyword`, `@string`, `@comment`, `@number`, `@function`, `@type`, `@constant` and `@punctuation`
- `@text` for normal text, also for code inside a string
- `@code` for text that is code of the same language, but that the grammar doesn't look into
- `@constant_if_uppercase` and `@type_if_capitalized`, which look at how a name is written

The last rule that matches wins. Swan reads the rules when it starts.

## If something is missing

A red dot in the corner of the window means that something went wrong. Rest the mouse on it to read what, and click it to make it go away. Started from a terminal, Swan also says it there:

```sh
/Applications/Swan.app/Contents/MacOS/Swan file.py
```

## Add one to this repository

Add the entry to `languages/languages.toml` and the rules to `languages/queries/<name>/highlights.scm`. For the tests, add two files to `tests/languages/<name>/`:

- `sample.<ending>` is code that uses many parts of the language. It has to parse without mistakes.
- `examples.txt` has pairs of lines under three headings. Under `colours`, the second line has a letter for each character: `k`eyword, `s`tring, `/` comment, `n`umber, `f`unction, `t`ype, `c`onstant, `p`unctuation or `.` for text. Under `inside a string or comment`, it has a `^` for each such place. Under `pairs`, it is what typing the first line gives.

`just test` finds them by itself. If it has a server, add a file with a mistake to `tests/check_servers.c` and its name to the `justfile`. `just check-servers` installs every server for real and sees whether it finds the mistake.
