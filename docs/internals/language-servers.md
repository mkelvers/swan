---
title: Language servers
description: How Swan runs language servers without slowing down typing.
---

# Language servers

Swan needs diagnostics, completion and go to definition for many languages without slowing down typing or carrying code for each one. So it runs every language server as a separate process and talks to it over LSP, in `src/language/server/`. To set one up, see [languages.md](languages.md#language-servers).

Nothing waits for the server. Each edit sends only the changed range, and answers are used when they arrive. Diagnostics move along with edits until newer ones come. If the server crashes, Swan restarts it twice and then carries on without it.

A carriage return without a line feed doesn't end a line in Swan, but LSP says that it does. Servers disagree too: TypeScript, ty, CSS and JSON count it, gopls and Svelte don't, and clangd counts it in its answers but not in the positions that it gets. One such character would put everything below it on the wrong line. So Swan sends a space in its place, and then every server sees the lines that you see. The price is that a language can count it too. After `//`, the server then takes the next line for a part of the comment and says nothing about it, as Swan shows it. Files that a server reads from the disk by itself still have it, so a definition in one can be a line off until you open it.

Messages are handled in the order in which they came. Most are read on the main thread, but one can have 60 MB, so a large one is read in the background and those after it wait.

Servers send mistakes by themselves, answer when they are asked, or do both. rust-analyzer does both and finds different ones each way: what Cargo says only comes by itself. Swan keeps the two lists apart, so that one doesn't take the place of the other, and shows both without repeats.

Only one server runs at a time. Switching to a file in the same project keeps it running. Switching to another project or language replaces it, because servers load a whole project when they start. A file without a server leaves the last one running while another tab needs it. A file in no project joins the server that is running, but rust-analyzer has to hear about such a file when it starts, so there each one gets its own.

In a Cargo or Go workspace, each part looks like a project of its own. Going by those would restart the server at every step from one part to the next, so the top of the workspace counts instead. Some projects lie inside a workspace without belonging to it, and there the server wouldn't know their files. So Swan reads `[workspace]` like Cargo does, and doesn't go by `Cargo.lock` or the outermost `Cargo.toml`. gopls sorts this out by itself. For other languages the nearest project counts, as a nearer `tsconfig.json` has settings of its own.

A definition can lead out of the project, such as into the standard library of Go. The server that led there stays for that file, because it knows which version the project uses. As long as it runs, that is also so if you open the file from the sidebar. Any other file outside the project gets a server for its own.

## Installing

Swan installs the servers for the languages in your list and checks for updates once a day, at startup. A broken release must not take away a server that works, so a new version has to start and answer an `initialize` request before Swan switches to it. Until then, and if it fails, the old version stays.

The authors of gopls offer no program to download, so Swan has your Go build it. Go checks what it downloads by itself. A server can also need another program, such as ShellCheck for shell scripts, which Swan installs in the same way.

Downloads are checked against their checksum before they are unpacked. That catches a broken download, but not a malicious release.

Swan can quit or be killed in the middle of a download, which would leave 50 MB or more behind each time. So everything unfinished has the process that made it in its name. When Swan starts, it deletes those whose process is gone, and never one that another copy is still working on. If something else has got the same process number since, the folder stays until a later start. A process number only means something on one Mac, so two of them that share a home folder could disturb each other.

## The settings file

Nobody should have to look up which settings exist. The build makes a JSON Schema from [their descriptions](settings.md#descriptions), and the TOML server, [Tombi](https://tombi-toml.github.io/tombi/), uses it to suggest settings and their values, explain them and mark mistakes. It needs `toml` in your list, and this line at the top of `~/.swan/settings.toml`:

```toml
#:schema ./settings.schema.json
```

At startup, Swan copies the schema into `~/.swan` if there is a settings file, and replaces an older copy. The copy is there because the app can be anywhere, but the line needs a path that always works. For a number that can be whole or not, the schema lists both `integer` and `number`. With only `number`, Tombi doesn't explain `font_size = 13`.

For other TOML files, Tombi looks for a schema on [schemastore.org](https://www.schemastore.org) by the name of the file. That is why it uses the internet.

## C without a build system

clangd normally needs a `compile_commands.json` to know the include paths and which files belong together. Many C projects don't have one, so `src/language/project.c` does that job.

It scans the workspace, or the Git repository if no workspace is open, and works out the include paths from the `#include` lines. Swan sends clangd a compile command for each file, which also makes clangd index the project in the background. In projects with more than 2,000 C files, clangd reads a file only once it has a name in it that you look for, because the whole index takes too much time and memory.

Builds leave copies and generated code behind, sometimes far more than the project itself, so Swan doesn't tell clangd about files that Git ignores. Some of those are headers that the project needs, so Swan also looks for an `#include` among the ignored files, and follows what it finds there. If the project has a header of that name itself, the ignored one is usually a copy and would lead to the wrong file. It then only counts if it is at least as near to the top, as a generated `config.h` is when a bundled library or a folder for another system has its own. Every repository inside the project is asked about its own files. Without Git, everything counts as part of the project. The includes of an ignored file that you open yourself aren't searched for, so clangd can miss some of its headers.

A project can have headers by the names of the system's, mostly for other systems. Git has a `compat/win32/alloca.h`. With its folder before those of the system, the Mac's own `stdlib.h` includes that one, and nearly every file seems to be broken. So a folder comes after those of the system if it has a header that the system's own ones include, such as `string.h` or `sys/types.h`. Their names are in `system_headers` in `resources/languages/languages.toml`. The list also has `dirent.h`, `poll.h` and `strings.h`. A project's header by such a name is hardly ever what `<poll.h>` means: in Redis it belongs to a library, and in Git to Windows. A name costs something, because everything else in that folder comes later too. So names that projects use for themselves, such as `memory.h` and `regex.h`, stay out. By any other name that the system has too, Swan takes the project's own: a Mac has a `zlib.h`, but zlib needs its own. A header with an `#include_next` is made to come first, but it isn't an exception, because what it adds depends on flags that Swan doesn't know.

clang takes a folder that comes after the others for one of the system, and clangd leaves out the uses of its macros. So Swan also names each header that it found there as one that isn't the system's, unless the system has it too.

In that case clangd reads the system's header instead of the project's own. The same goes for headers that come with clang, such as `arm_neon.h`, and for those of frameworks. By a name that isn't in `system_headers`, the project can mean its own, and without its types and macros clangd can miss a use of any name. So every list of uses in such a project has its three dots. They are needless if the header is only for another system, as the `pthread.h` in Git's `compat/win32` is, but Swan can't tell. By a name that is in there, the project's own is mostly meant for another system, and only a list for a name in that header has the dots. A use that needs only its types or macros, or a header that it includes, is still missed without them. Dots are also needless where quotes, an `#include_next` or another folder still lead to the project's own. It looks in `system_folders`, `compiler_folders` and `framework_folders` of the same file to know what a Mac has.

The scan can't know about flags such as `-D`. A project that needs those still needs a `compile_commands.json`. With one of those or a `.clangd`, Swan leaves everything to clangd. The scan also ignores symlinks that lead out of the project.

clangd's index resolves links to folders, and drops without a word what it read by the name of one. So Swan resolves the folder of each file before it tells clangd about it, also if the project itself was opened through a link. A link to a single file keeps its name, as clangd takes it for a file of its own. It can include headers beside it that aren't beside what it leads to. The folders for `#include` keep the shortest name that leads to them, because a link near the top says that a header deep down matters. A folder can have more names, such as `include/own` for `src`, and `<own/a.h>` is looked for by all of them, but only after the system's headers, so that a second name doesn't hide one. The exception is a folder that is already searched before them, because clang gives each folder only one place. A file that you open through a link is known by both names, and the list of uses leaves out the other one.

## Finding uses

Command-clicking a definition lists its uses in all files. LSP doesn't say whether a place is a declaration, so Swan asks for the references twice, with and without declarations, and compares the two.

Without a build system, clangd knows only the files that it has read. So Swan searches the project for the files that contain the name and has clangd read those. clangd then decides which matches really are the same symbol. Swan asks again as more files are read, and the list grows. New uses can belong above what you look at, but its lines stay where they are in the window, and so do the cursor and the selection. Three dots at its end mean that there can be more than it has: the search goes on, was left, a file is over 4 MB or can't be read, the system's header takes the place of one of the project, or the project is too large to know all include paths.

clangd keeps the text of a file that was open, also after it is closed, and believes it more than its index. If the file changes later and no longer has the name, the search has no reason to have it read again, and an old line would show as a use. So at the end of a search, Swan looks at the files that clangd names. If it isn't sure that clangd has their present text, it doesn't show that answer, has clangd read them, and asks again. If that was tried and failed, a file that doesn't have the name isn't tried again before it changes, and its old text can show. If a file can't be read because it is gone, clangd gets an empty text, as it would keep the old one otherwise. A file that was opened through a link has a text of its own by that name, and clangd gives its uses by the real one, so Swan checks both names.

A name can be in 10,000 files, and an open file costs clangd many megabytes. Its background index reads the same files several times faster and with a fraction of the memory, so the files go there, a batch at a time. The index has two blind spots. It doesn't read a file again whose compile command or text is the same as before, even if its headers were missing then, and clangd trusts what it saw while a file was open more than its index. So the index gets each file only once. After a change, or when the include paths are others, the file is opened, a few at a time. The index is also kept on disk. What clangd missed in an earlier session, because a header wasn't there yet, stays missing until the file changes, and Swan can't tell. It can also be turned off in clangd's own settings. If it stays silent for too long, Swan opens the files instead.

clangd doesn't say which files its index is done with, only that it has nothing left to do. That can come before or after its answer to a question that Swan sends right behind the files, `workspace/symbol`. But clangd reports the new work before that answer, so by then the last thing it told says whether the files are done.

A file can change while the search goes on, because agents work next to you. Its places are then from an older text, so Swan leaves them out and doesn't call the list complete until clangd has read the file again.

clangd names at most 1,000 places unless it is told otherwise, and says nothing about the rest. Swan starts it with `--limit-references=0`. That matters in projects with a build system too.

The project is searched in parts of 20,000 files, and the include paths come from the first one alone. All of Linux would give clangd 3,800 folders to look for each header in. Without its headers, clangd can miss uses in a file and says nothing about it, so the dots always stay if a later part has files for it.

The results are a read-only tab made of lines from the files. It shows them as they were when they were read.

The colours of a line depend on everything above it in its file, so they need the whole text. A common name in a large project is in hundreds of megabytes of files, so Swan keeps only the first of those texts. When you scroll to other lines, it reads their files again in the background, and later drops those texts and their colours once they are out of sight. If a file has changed since then, its lines stay without colours, because the new text can't say what they were.

A name can be used in thousands of files, and reading those takes seconds. So Swan puts the list together in the background, with a copy of the text of the current file, as nothing else has its unsaved changes. Each version of a growing list is a whole new one, and the main thread only puts it in the place of the old one. Nothing there may take time for each use, not even letting go of the old list. The list never leaves anything out in silence, except for C files that Git ignores. Typing, moving the cursor, a click, Escape, going anywhere else, or a question to you drops it, so that it never covers what you went on with. The same goes for a definition that the server hasn't found yet. VS Code does this too, while Neovim, Helix and Zed jump whenever the answer comes. What leaves you where you are, such as copying, saving or scrolling, doesn't drop it, and neither does a change by another program. If the server hasn't answered by then, its answer would be about the old text, so Swan asks again at the place where the name went, unless its line was changed too. A list that is in sight already keeps growing until you leave its tab.
