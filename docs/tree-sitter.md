# Syntax colours with Tree-sitter

Status: steps 1 to 4 are built, and Rust, Go and TypeScript from step 5.

## Goal

Swan colours C first, because Swan is written in C and we can test it on its own code. Rust, Go, TypeScript and JavaScript follow once C works well. Typing stays as fast as it is today.

Not in this plan: language servers, code folding, symbol search, and one language inside another, such as SQL in a string.

## Decided

- Languages are built into Swan. The build fetches the versions pinned in `languages.toml` and compiles them in.
- C comes first, on its own.
- Big files get colours too, the way Zed does it.

## How it works

This follows Zed's approach:

1. **You type.** Swan moves the colours it already has to fit the edit.
2. **Swan tries for 1 ms.** Tree-sitter reuses its last result and only re-reads what changed. In files of ordinary size that is usually enough, so the new colours appear with the letter you typed.
3. **If that isn't enough, it carries on in the background.** You keep typing, and the colours catch up when it finishes. If the text changed in the meantime, it goes again.
4. **Only the part near the screen is coloured.** The whole file is parsed, but Swan looks up colours in blocks of 50 lines and remembers them.
5. **Very long lines are handled separately.** If a block of 50 lines holds more than 8 KB, Swan looks up 4 KB at a time instead of the whole block. Zed does this from 64 KB, but in Swan that made typing in a 30 KB line about 4 ms slower.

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
src/syntax/
  syntax.h, syntax.c        parses, and returns coloured ranges
  languages.h, languages.c  chooses a language from the file name
  queries/<language>.scm    which parts of a language get which colour
tools/
  grammars.py               fetches the pinned grammars and builds the language list
```

- `src/syntax/` may use `src/text/` and `platform.h`, and nothing else. `tests/check_includes.sh` will enforce that.
- Only `syntax.c` knows about Tree-sitter. The rest of Swan sees "from here to here is a string", so replacing Tree-sitter would touch one folder.
- `languages.toml` stays the only list of languages. `grammars.py` reads it while building.
- Fetched grammars go in `build/` and are not committed. The first build needs the internet; later ones don't.
- We keep our own colour rules, starting from the official ones. Tree-sitter's C library doesn't check some of the official patterns for us, and TypeScript's rules depend on JavaScript's.
- C and Tree-sitter add about 0.8 MB to the app, Rust about 1 MB more, Go about 0.2 MB, and TypeScript about 1.4 MB. All of them also compile for Windows.

### Knowing what changed

Tree-sitter has to be told which part of the text changed. Undo swaps in a whole earlier version, so there is no edit to report.

Swan's text is stored as a tree, and an edit leaves most of that tree shared with the version before it. Swan can compare two versions by skipping every shared part, so it finds the change quickly even in a big file. One method then covers typing, pasting and undo. After one edit it takes about a microsecond, even in a 1 GB file.

## Steps

Each step is one pull request that leaves Swan working.

1. **Build Tree-sitter and the C grammar.** *Done when* a test parses Swan's own source without errors, and the Windows check passes.
2. **Parse while you type.** Add `src/syntax/`, the comparison, the 1 ms try, the background parse and the 64 MB stop. Nothing visible changes. *Done when* random edits and undo give the same result as parsing from scratch whenever the code is valid, and closing a file during a parse is safe. For broken code, Tree-sitter itself may explain the mistake differently depending on the edits before it.
3. **Show the colours.** Add the theme colours, the C rules and the drawing. *Done when* Swan's own code looks right in light and dark, and `make bench` shows typing in ordinary files is no slower than an extra 1 ms.
4. **Smarter quotes.** Stop adding a closing quote or bracket inside strings and comments.
5. **More languages.** Rust, Go, TypeScript, TSX and JavaScript, one pull request each. JavaScript needs a new entry in `languages.toml`.

## Colours

The theme is called Vivid: black or white backgrounds with strong colours, and no beige or brown. It replaced the old palette everywhere, including the cursor, selection and search matches. Code has a contrast of at least 4.5:1 on the normal background and 3:1 on selections and matches.

There are eight colours: keyword, string, comment, number, function, type, constant and punctuation. Variables keep the normal text colour. Tree-sitter reads what follows a `#define` as plain text, so it stays uncoloured.

## Cost in a year

Raising a grammar's version now and then, and checking that our colour rules still match it.
