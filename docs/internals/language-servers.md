---
title: Language servers
description: How Swan runs a language server and uses its answers.
---

# Language servers

A language server is a separate program that understands one language. Swan tells it what is in the open file, and it answers with mistakes, suggestions and definitions. All of them speak the [Language Server Protocol](https://microsoft.github.io/language-server-protocol/), so Swan needs no code for a single language.

C is the only language that Swan has for now, with [clangd](https://clangd.llvm.org).

## How it behaves

- You choose the server in `~/.swan/languages.toml`, as with the languages themselves. See [languages.md](languages.md#language-servers).
- Swan runs the server that is on your computer. On a Mac, clangd comes with Apple's developer tools, which Swan needs anyway.
- If there is none, and `languages.toml` says where to download it, Swan asks once the file is open. It asks at most once per server until it quits, and never again after Not Now. A file in the `Servers` folder, such as `clangd.declined`, remembers that until the server is installed.
- A download is checked against its checksum before it is unpacked, and moves into place last. One that was interrupted starts over. They run one at a time.
- A server from npm is installed with `--ignore-scripts`, so nothing in its packages runs before the server does. It runs with the Node that `node.c` pins, and never with yours.
- One server runs at a time. The next file keeps it if it is of the same project, or of none, such as a header of the system. Otherwise it stops, and the right one starts.
- A file without a server, such as a text file, keeps the server running for as long as another tab needs it.
- Without a server, or if it crashes, Swan stays a normal editor. It starts a crashed server again twice.
- Nothing waits for the server. Typing sends only what changed, and the answers come when they are ready.
- Files over 16 MB get no server.

## Errors

- Red is an error, orange a warning, and grey a hint. The line number gets the colour too, except for hints.
- The message of the line that the cursor is on is shown next to the code. While you type, it waits for a second.
- Rest the mouse on an underlined part, or press F8 and Shift F8 to go through all of them, to read the whole message.
- After an edit, the lines under the code move along with it until the server has looked again.

## Suggestions

- The list opens while you type a word, or after a character that the server asks for, such as `.` in C. Control Space or Option Escape opens it anywhere.
- Up and Down choose, Enter, Tab or a click takes one, and Escape closes the list. If the word is already complete, Enter starts a new line.
- Those that begin with what you typed come first, and then the order is the server's.
- A dot in front of a clangd suggestion means that it also adds the `#include` it needs. One undo takes back both.
- Swan doesn't ask in comments and strings, or in numbers.

## Information and definitions

- Rest the mouse on a word, or press Command I, to see what it is. Mistakes come first. The popup leaves a line free next to the word. The mouse can cross it to the popup, and scroll the popup if it is long. Resting on a word in that line shows that word instead, if there is anything to say about it.
- Swan asks for Markdown. It shows headings, lists, bold text and code, and leaves what it doesn't know, such as a table or a link, as it was written. Nothing is left out.
- Code gets the colours of the language of the file. A block that doesn't say which language it is in stays plain.
- clangd puts the code last. Swan moves it to the top, and what it says about types and parameters to the end. Other answers keep their order.
- Drag, double-click or triple-click to select text in the popup, and press Command C to copy it. The popup stays open while something is selected.
- Hold Command over a name to see whether it leads somewhere. It turns blue with a line under it, and the mouse becomes a hand. The name of a file, as in an `#include`, is one link.
- F12 or a Command click goes to the definition of a name and selects it. A definition in another file opens in a tab of its own, or goes to its tab if it is open already. If only a declaration is known, as with `printf`, it goes there.
- The same on a name where it is declared or defined opens a tab with every place that uses it, a few lines around each. Click a line to go there, or choose with Up and Down and press Enter. The text can be searched and copied, but not changed. Declarations aren't listed, and a name without uses is only selected.
- clangd finds uses in files that were never open only if the project has a `compile_commands.json`. It reads the whole project in the background first, so right after the first start some can be missing. Without the file, the tab says that there may be more. `just` writes the one for Swan itself.
- While the cursor is on a name, all of its uses in the file are highlighted. They come from the server, so another variable with the same name isn’t one of them. An edit hides them until the cursor has rested for a moment.
- Control minus goes back, also to a file that was closed since. It skips a closed tab with uses. Closing the workspace forgets the way.
- What is built into a language, such as `sizeof` in C, has no source to show. Then the cursor stays where it is, and a note says so.

## Structure

```text
src/language/server/
  server.h, server.c        what the rest of Swan uses, and which files are open
  connection.h, connection.c  starts the program, and handles its messages
  messages.h, messages.c    finds the messages in what the program writes
  download.h, download.c    finds the program, or downloads it
  node.h, node.c            the version of Node for servers from npm
  protocol.h, protocol.c    writes messages
  problems.h, problems.c    errors and warnings
  completion.h, completion.c  asks for suggestions, and reads them
  suggestions.h, suggestions.c  finds and sorts the suggestions that match
  questions.h, questions.c  information, definitions and uses
  references.h, references.c  the uses of a name in all files
  paths.h, paths.c          the folder of the project, and paths as the protocol writes them
  positions.h, positions.c  turns places in the text into the protocol's, and back
src/platform/mac/process.c  runs the program
src/language/markdown.c     reads the Markdown of an answer
src/language/linking.c      what Command makes a link
src/language/installing.c    asks before a download, and starts the server after it
src/language/definitions.c  goes to definitions, and back
src/language/references.c   the tab with the uses of a name in all files
src/language/uses.c         finds the uses of the name at the cursor
src/view/note.c             the text of a popup, and how each part of it looks
src/view/popup.c            draws it
```

`src/language/server/` is the only folder that uses [yyjson](https://github.com/ibireme/yyjson), a small library that reads and writes JSON. It is pinned in the `justfile`.

## Uses in all files

The tab is a normal text that nobody can edit: `Editor.read_only` stops every change. `references.c` puts it together from the lines of the files, and `ListedLine` in `src/view/draw.h` says which line of which file each one is. So scrolling, searching and copying work as in any file, and only the colours and line numbers come from elsewhere. It shows how the files were when it opened.

A server leads from a definition to its declaration and back, so the answer to where something is defined doesn't tell whether it was asked there. Swan asks for the references twice, with and without declarations. What only the first answer has is a declaration.

## Cost in a year

Node needs a new version and checksums in `node.c` now and then. Swan then asks again about each server from npm, and downloads only the new Node.

The Markdown reader is our own, so an answer that looks wrong is ours to fix. Asking for `plaintext` in `connection.c` goes back to plain answers.

The protocol is stable, and servers announce what they can do, so new versions of them should keep working. Taking it out again means deleting `src/language/server`, `src/platform/mac/process.c` and their few calls in the rest of Swan.
