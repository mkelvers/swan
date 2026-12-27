---
title: Language servers
description: How Swan runs a language server and uses its answers.
---

# Language servers

A language server is a separate program that understands one language. Swan tells it what is in the open file, and it answers with mistakes, suggestions and definitions. All of them speak the [Language Server Protocol](https://microsoft.github.io/language-server-protocol/), so Swan needs no code for a single language.

## How it behaves

- You choose the server in `~/.swan/languages.toml`, as with the languages themselves. See [languages.md](languages.md#language-servers).
- Swan downloads the servers of your languages by itself, and looks for newer ones once a day when it starts. Only for C does it use the one on your computer, because clangd comes with Apple's developer tools, which Swan needs anyway.
- A line under the title bar fills up while something is installed. The server starts once it is there. A failure is a red dot in the corner, which has the message when the mouse is on it and goes away with a click. One to update a server that you have only goes to the terminal, unless you asked for the update.
- A new version is started and has to answer before Swan uses it, so one that is broken changes nothing. A server that is running stays as it is until the next start.
- A download is checked against its checksum before it is unpacked, and moves into place last. One that was interrupted starts over.
- One server runs at a time. The next file keeps it if it is of the same project, or of none, such as a header of the system. Otherwise it stops, and the right one starts.
- A file without a server, such as a text file, keeps the server running for as long as another tab needs it.
- Without a server, or if it crashes, Swan stays a normal editor. It starts a crashed server again twice.
- Nothing waits for the server. Typing sends only what changed, and the answers come when they are ready.
- Files over 16 MB get no server.

## Errors

- Some servers send mistakes by themselves, and others, such as the one for TypeScript, only when they are asked. Those are asked after every change, one question at a time.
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
- This needs no `compile_commands.json`. See [Uses in all files](#uses-in-all-files).
- While the cursor is on a name, all of its uses in the file are highlighted. They come from the server, so another variable with the same name isn’t one of them. An edit hides them until the cursor has rested for a moment.
- Control minus goes back, also to a file that was closed since. It skips a closed tab with uses. Closing the workspace forgets the way.
- What is built into a language, such as `sizeof` in C, has no source to show. Then the cursor stays where it is, and a note says so.

## Structure

```text
src/language/server/
  server.h, server.c        what the rest of Swan uses, and which files are open
  connection.h, connection.c  starts the program, and handles its messages
  messages.h, messages.c    finds the messages in what the program writes
  releases.h, releases.c    finds the newest version of a server, and its checksum
  download.h, download.c    downloads it, and knows which version is used
  trial.h, trial.c          sees whether a new version works
  protocol.h, protocol.c    writes messages
  problems.h, problems.c    errors and warnings
  completion.h, completion.c  asks for suggestions, and reads them
  suggestions.h, suggestions.c  finds and sorts the suggestions that match
  questions.h, questions.c  information, definitions and uses
  references.h, references.c  the uses of a name in all files
  ahead.h, ahead.c          has clangd read the project before anybody asks
  borrowing.h, borrowing.c  gives a header the command of a file in its language
  database.h, database.c    finds that command in compile_commands.json
  paths.h, paths.c          the folder of the project, and paths as the protocol writes them
  positions.h, positions.c  turns places in the text into the protocol's, and back
src/platform/mac/process.c  runs the program
src/language/markdown.c     reads the Markdown of an answer
src/language/linking.c      what Command makes a link
src/language/installing.c    installs what is missing, and starts it
src/language/definitions.c  goes to definitions, and back
src/language/references.c   the tab with the uses of a name in all files
src/language/project.c      finds the files and headers of a project
src/language/uses.c         finds the uses of the name at the cursor
src/view/note.c             the text of a popup, and how each part of it looks
src/view/popup.c            draws it
```

`src/language/server/` is the only folder that uses [yyjson](https://github.com/ibireme/yyjson), a small library that reads and writes JSON. It is pinned in the `justfile`.

## Uses in all files

The tab is a normal text that nobody can edit: `Editor.read_only` stops every change. `references.c` puts it together from the lines of the files, and `ListedLine` in `src/view/draw.h` says which line of which file each one is. So scrolling, searching and copying work as in any file, and only the colours and line numbers come from elsewhere. It shows how the files were when it opened.

Only files in sight get colours. Whether a header is Objective-C can become known later, and then `recheck_references` makes the list ask again for each file when it is drawn. The text stays as it is, so the selection and the scroll place do too.

A server leads from a definition to its declaration and back, so the answer to where something is defined doesn't tell whether it was asked there. Swan asks for the references twice, with and without declarations. What only the first answer has is a declaration.

By itself, clangd knows only the open file, unless the project has a `compile_commands.json`. So without a project, `src/language/project.c` reads the C files of the workspace in the background, or of the repository if there is no workspace, and finds those with the name in them. The server opens these too, and knows exactly which places mean the same name. They are closed again after the answer.

Reading a file is what takes time, so three things keep it rare. Names in comments and strings don't count. `textDocument/symbolInfo`, which only clangd has, tells when a name can't be used in another file, such as a local variable, and then Swan doesn't look any further. And clangd remembers what it has read after a file is closed, so a file is read again only if it has changed since. It still tells about names that are gone from a changed file, so Swan leaves those out of the answer.

clangd also reads the project before anybody asks, which it calls its background index. It does this for every file that it gets a compile command for, so `server_read_ahead` sends them all once `project.c` has found the files. Until clangd says that it is done, or if it never does, Swan opens the files as described above. clangd keeps what it learned in its own cache folder, so the next start is faster. Above 2,000 files Swan doesn't ask for it, as 10,000 took 25 seconds and 1 GB of memory.

Those files can only be understood with their headers. `project.c` finds the folder that every `#include` counts from, and `send_command` tells clangd. This also helps with definitions, information and mistakes, and happens as soon as a file is open. Compiler options that change the code, such as `-D`, still need a `compile_commands.json`.

The command also says whether a file is C or Objective-C, which the name of a header doesn't tell. `project.c` decides that from the text while it reads the files, and `opening.c` for the open one. If an edit changes it, Swan closes the file in the server and opens it again. [languages.md](languages.md#language-servers) has the rules.

The scan resolves links and skips targets outside the project root. It visits each folder target once. It keeps the first path it saw so the server gets paths from the workspace. A link back to a parent therefore stops the scan at that link. The sidebar can still open links, including those pointing outside the workspace. A folder of headers that only a scan through such an outside link would find isn't given to clangd, so an `#include` that needs it stays unresolved without a `compile_commands.json`.

It reads up to 20,000 files, skips those over 4 MB and what begins with a dot, and shows the server no more than 300 with the name. With a `compile_commands.json`, clangd reads the project itself, and right after the first start some uses can be missing.

## Headers in a project

A `compile_commands.json` rarely has headers in it. clangd uses the command of the file with the most similar name and folder, or of an open file that includes the header. Neither looks at the language, so with C and Objective-C in one project a header can be read in the wrong one.

So in such a project, `database.c` looks for the most similar file among those in the language of the header, and `send_borrowed` sends clangd its command, unchanged except that a wrapper such as `ccache` is taken off. clangd fits it to the header itself: it takes off the file and its output, and adds the language. What the project's `.clangd` says is still applied on top. Nothing is written into the project.

- It only happens for the open header, if `objc` is in your list, and if the project has both Objective-C and C or C++. Everything else is left to clangd.
- A header with an entry of its own keeps that.
- A header without Objective-C can still be C++. Files in C++ and Objective-C++ count for it too, so only the command of a plain Objective-C file is ruled out.
- An open file that includes the header no longer decides its options in a mixed project. The most similar file does.
- The file is read in the background when the header is shown. clangd may already be reading the header with its own guess by then, so Swan closes it there and opens it again as a new version, which leaves out late mistakes from the guess. 48 MB take about 40 ms. If only one language is in it, Swan reads it again only after it has changed.
- clangd never gives up a command that it was sent. If the project changes later, Swan sends the latest one when that header is shown again.
- Swan looks for the file in the same folders as clangd, and where `CompilationDatabase` in a `.clangd` says. It leaves the header to clangd if that is said more than once or depends on an `If`, or if `run` has `--compile-commands-dir`. It doesn't read clangd's settings for your whole account.

## Cost in a year

The sites that servers come from can change how they answer, or a server can move its program. Then Swan says so and keeps the version it has, and `src/language/server/releases.c` or `languages/languages.toml` needs a fix. `just check-servers` shows whether all of them still install.

The Markdown reader is our own, so an answer that looks wrong is ours to fix. Asking for `plaintext` in `connection.c` goes back to plain answers.

Lending a header a command relies on `compilationDatabaseChanges`, which clangd [documents](https://clangd.llvm.org/extensions#compilation-commands), and on clangd fitting a command to another file, which it doesn't. `test_clangd_mixed` in `tests/test_programs.c` shows if that changes. Taking it out means deleting `borrowing.c` and `database.c` and their few calls.

The protocol is stable, and servers announce what they can do, so new versions of them should keep working. Taking it out again means deleting `src/language/server`, `src/platform/mac/process.c` and their few calls in the rest of Swan.
