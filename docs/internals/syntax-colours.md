---
title: Syntax colours
description: How Swan colours code with Tree-sitter.
---

# Syntax colours

To add a language, see [languages.md](languages.md).

Swan is an editor, and languages are added on top. It shows syntax colours for the languages you choose, and typing stays as fast as without them.

## Choices

- Swan's code doesn't name any language. `languages/languages.toml` describes those that it knows. You list yours in `~/.swan/languages.toml`, and Swan installs what is missing when it starts.
- Helix works in much the same way. It comes with a long list of languages, though, and installs new ones with a command.
- Swan doesn't check the list. With a wrong or broken language, the file opens as plain text.
- Grammars are native code, so a bad one can crash Swan or do anything that Swan can. WebAssembly would prevent that, but needs a much larger library than all of Swan.
- Big files get colours too, the way Zed does it.

## How it works

This follows Zed's approach:

1. **You type.** Swan moves the colours it already has to fit the edit.
2. **Swan tries for 1 ms.** Tree-sitter reuses its last result and only re-reads what changed. In files of ordinary size that is usually enough, so the new colours appear with the letter you typed.
3. **If that isn't enough, it carries on in the background.** You keep typing, and the colours catch up when it finishes. If the text changed in the meantime, it goes again.
4. **Only the part near the screen is coloured.** The whole file is parsed, but Swan looks up colours in blocks of 50 lines and remembers them.
5. **Very long lines are handled separately.** If a block of 50 lines holds more than 8 KB, Swan looks up 4 KB at a time instead of the whole block. Zed does this from 64 KB, but in Swan that made typing in a 30 KB line about 4 ms slower.

If the language of a file changes, as that of a header can, the old colours stay until the new ones are ready.

Where this is in Zed: [the 1 ms try and the background parse](https://github.com/zed-industries/zed/blob/51241d4560e98778bbf56a645655652b45993e96/crates/language/src/buffer.rs#L1868), [the 50-line blocks and 64 KB cap](https://github.com/zed-industries/zed/blob/51241d4560e98778bbf56a645655652b45993e96/crates/language/src/buffer.rs#L159-L160).

## File sizes

I measured these with Tree-sitter 0.27.3 and our pinned C grammar, in a throwaway test.

| File size | First parse | After one edit | Memory |
|---|---|---|---|
| 48 KB | 7 ms | 0.4 ms | 1 MB |
| 256 KB | 28 ms | 1.2 ms | 8 MB |
| 2 MB | 142 ms | 8.5 ms | 56 MB |
| 64 MB | 4.8 s | 287 ms | 1.9 GB |

Finding the colours for one screen takes about 0.2 ms at any size.

Source files are usually tiny. Of the 5,459 in `~/repos`, half are under 5 KB, 99% are under 130 KB, and the largest is 1.5 MB.

I found no size limit for colours in the Zed code I read; it only refuses to open files of 6 GB or more. Swan needs one safety stop, because the memory grows to about 30 times the file's size: a 1 GB file would need around 30 GB. **Files over 64 MB open and edit as normal, without colours.**

## Structure

```text
src/language/syntax/
  syntax.h, syntax.c        what the rest of Swan uses
  parsing.h, parsing.c      runs Tree-sitter, in the background if it takes long
  coloring.h, coloring.c    says which part of the text has which colour
  rules.h, rules.c          reads the colour rules of a language
  languages.h, languages.c  reads languages.toml, and loads what is installed
  headers.h, headers.c      tells Objective-C headers from those in C
  frameworks.h, .c          finds out which frameworks of Apple need Objective-C
  install.h, install.c      downloads and compiles what isn't
languages/
  languages.toml            the languages that Swan knows
  queries/<language>/       which parts of a language get which colour
tests/languages/<language>/ code and expected colours for the tests
justfile                    builds Swan, and pins the libraries that it is built with
```

- `src/language/syntax/` may use `src/editor/text/` and `platform.h`, and nothing else. `tests/test_includes.c` enforces that.
- Only this folder knows about Tree-sitter, and only `languages.c` about [tomlc17](https://github.com/cktan/tomlc17), which reads TOML. The build fetches both into `build/`, so the first one needs the internet and later ones don't.
- The tests let Swan install every language in `languages/languages.toml`, so they check that too. With `tests/fake_platform.c` nothing can be installed, because its files are only in memory and the result would be missing some.

### Installing

Swan installs one language at a time in the background. It fetches the grammar with `git` into a temporary folder, copies its colour rules if it has any, compiles it with `cc`, and moves the parser into place last. An interrupted install therefore starts over the next time, and so does one that failed. The folder has the name and the `rev` of the language, so a new `rev` is installed beside the old one, which stays until you delete it.

### Loading

Swan reads `languages.toml` once, when it starts, and loads a parser when you first open a file that needs it. It stays loaded until Swan quits, because background work may still be using it.

I measured this against the version with four languages built in:

| | Built in | Now |
|---|---|---|
| Swan itself | 3.8 MB | 0.5 MB |
| Opening the first C, Go, Rust or TypeScript file, up to 130 KB | 3 to 18 ms | 0 to 0.9 ms more |
| Typing a letter in it, at the median | up to 1.3 ms | up to 1.3 ms |

The six languages of that time took 5 MB, and installing them took about 10 seconds.

### Knowing what changed

Tree-sitter has to be told which part of the text changed. Undo swaps in a whole earlier version, so there is no edit to report.

Swan's text is stored as a tree, and an edit leaves most of that tree shared with the version before it. Swan can compare two versions by skipping every shared part, so it finds the change quickly even in a big file. One method then covers typing, pasting and undo. After one edit it takes about a microsecond, even in a 1 GB file.

## Colours

The theme is called Vivid: black or white backgrounds with strong colours, and no beige or brown. It replaced the old palette everywhere, including the cursor, selection and search matches. Code has a contrast of at least 4.5:1 on the normal background and 3:1 on selections and matches.

There are eight colours: keyword, string, comment, number, function, type, constant and punctuation. Variables keep the normal text colour. Tree-sitter reads what a `#define` stands for as plain text, so the rules mark it as `@code`, and Swan parses it again by itself. More than 4 KB of it stays uncoloured.

## Windows

The shared code compiles for Windows, which is all that `just check-windows` shows. The Windows part of `platform.h` isn't written yet, and has to decide which C compiler to use, as Windows has none of its own.

## Cost in a year

Raising the version of a grammar now and then, and checking that our colour rules still match it.

If Swan is ever signed for others to download, macOS will refuse the parsers unless Swan gets the entitlement `com.apple.security.cs.disable-library-validation`.
