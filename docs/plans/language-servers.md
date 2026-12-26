---
title: Language servers
description: The original plan for language servers.
status: built
---

# Language servers

A language server is a separate program that understands one language. Swan tells it what is in the open file, and it answers with mistakes, suggestions and definitions. All of them speak the [Language Server Protocol](https://microsoft.github.io/language-server-protocol/), so Swan needs no code for a single language.

## Plan

C comes first, with [clangd](https://clangd.llvm.org). When everything works there, the other languages get tested.

1. **Connection.** Built. Swan starts the server and keeps it up to date.
2. **Errors.** Mistakes are underlined, with a message.
3. **Suggestions.** A list while you type.
4. **Extras.** Information about the code under the mouse, and going to a definition.

## Decided

- You choose the server in `~/.swan/languages.toml`, as with the languages themselves. See [languages.md](../internals/languages.md#language-servers).
- Swan runs the server that is on your computer. It doesn't download any yet. On a Mac, clangd comes with Apple's developer tools, which Swan needs anyway.
- One server runs at a time. The next file keeps it if it is of the same project. Otherwise it stops, and the right one starts.
- Without a server, or if it crashes, Swan stays a normal editor. It starts a crashed server again twice.
- Nothing waits for the server. Typing sends only what changed, and the answers come when they are ready.
- Files over 16 MB get no server.

## Structure

```text
src/server/
  server.h, server.c        starts the server, and speaks the protocol
  messages.h, messages.c    finds the messages in what the server writes
  positions.h, positions.c  turns places in the text into the protocol's, and back
src/mac/process.c           runs the program
```

`server.c` is the only file that uses [yyjson](https://github.com/ibireme/yyjson), a small library that reads and writes JSON. It is pinned in `tools/libraries.toml`.

## Cost in a year

The protocol is stable, and servers announce what they can do, so new versions of them should keep working. Taking it out again means deleting `src/server`, `src/mac/process.c` and their few calls in `src/app.c`.

## Changes

- 2026-12-26: Going to a definition in another file shows a preview, and can open the file on the right side.
- 2026-12-26: A file that belongs to no project, such as a system header, keeps the server running.
- 2026-12-26: The other languages weren't tested, as only C comes with Swan.
- 2026-12-26: Information is asked for as Markdown, with coloured code, and its text can be selected.
- 2026-12-26: The code is in `src/language/server/`, split into more files, and the `justfile` pins yyjson.
- 2026-12-26: A tab whose file has no server keeps the last server running while another tab needs it.
- 2026-12-26: The right side keeps the server too, and reloading a file that has no server leaves it running.
- 2026-12-26: Definitions in another file open in a tab. The preview and the right side are gone.
- 2026-12-26: Command shows links before a click, and the uses of the name at the cursor are highlighted.
- 2026-12-26: Command clicking a name where it is declared or defined shows its uses in all files, in a tab that can’t be edited.
- 2026-12-26: Uses in all files are found without a `compile_commands.json`, and nothing pops up if there are none.
