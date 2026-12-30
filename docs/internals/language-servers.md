---
title: Language servers
description: How Swan runs language servers without slowing down typing.
---

# Language servers

Swan needs diagnostics, completion and go to definition for many languages without slowing down typing or carrying code for each one. So it runs every language server as a separate process and talks to it over LSP, in `src/language/server/`. To set one up, see [languages.md](languages.md#language-servers).

Nothing waits for the server. Each edit sends only the changed range, and answers are used when they arrive. Diagnostics move along with edits until newer ones come. If the server crashes, Swan restarts it twice and then carries on without it.

Servers send mistakes by themselves, answer when they are asked, or do both. rust-analyzer does both and finds different ones each way: what Cargo says only comes by itself. Swan keeps the two lists apart, so that one doesn't take the place of the other, and shows both without repeats.

Only one server runs at a time. Switching to a file in the same project keeps it running. Switching to another project or language replaces it, because servers load a whole project when they start. A file without a server leaves the last one running while another tab needs it. A file in no project joins the server that is running, but rust-analyzer has to hear about such a file when it starts, so there each one gets its own.

In a Cargo or Go workspace, each part looks like a project of its own. Going by those would restart the server at every step from one part to the next, so the top of the workspace counts instead. Some projects lie inside a workspace without belonging to it, and there the server wouldn't know their files. So Swan reads `[workspace]` like Cargo does, and doesn't go by `Cargo.lock` or the outermost `Cargo.toml`. gopls sorts this out by itself. For other languages the nearest project counts, as a nearer `tsconfig.json` has settings of its own.

A definition can lead out of the project, such as into the standard library of Go. The server that led there stays for that file, because it knows which version the project uses. As long as it runs, that is also so if you open the file from the sidebar. Any other file outside the project gets a server for its own.

## Installing

Swan installs the servers for the languages in your list and checks for updates once a day, at startup. A broken release must not take away a server that works, so a new version has to start and answer an `initialize` request before Swan switches to it. Until then, and if it fails, the old version stays.

The authors of gopls offer no program to download, so Swan has your Go build it. Go checks what it downloads by itself. A server can also need another program, such as ShellCheck for shell scripts, which Swan installs in the same way.

Downloads are checked against their checksum before they are unpacked. That catches a broken download, but not a malicious release.

## The settings file

Nobody should have to look up which settings exist. [`src/settings.schema.json`](../../src/settings.schema.json) describes them as a JSON Schema, and the TOML server, [Tombi](https://tombi-toml.github.io/tombi/), uses it to suggest settings and their values, explain them and mark mistakes. It needs `toml` in your list, and this line at the top of `~/.swan/settings.toml`:

```toml
#:schema ./settings.schema.json
```

At startup, Swan copies the schema into `~/.swan` if there is a settings file, and replaces an older copy. The copy is there because the app can be anywhere, but the line needs a path that always works. For a number that can be whole or not, the schema lists both `integer` and `number`. With only `number`, Tombi doesn't explain `font_size = 13`.

For other TOML files, Tombi looks for a schema on [schemastore.org](https://www.schemastore.org) by the name of the file. That is why it uses the internet.

## C without a build system

clangd normally needs a `compile_commands.json` to know the include paths and which files belong together. Many C projects don't have one, so `src/language/project.c` does that job.

It scans the workspace, or the Git repository if no workspace is open, and works out the include paths from the `#include` lines. Swan sends clangd a compile command for each file, which also makes clangd index the project in the background. Projects with more than 2,000 C files skip the index, because it takes too much time and memory.

The scan can't know about flags such as `-D`. A project that needs those still needs a `compile_commands.json`. With one of those or a `.clangd`, Swan leaves everything to clangd. The scan also ignores symlinks that lead out of the project.

## Finding uses

Command-clicking a definition lists its uses in all files. LSP doesn't say whether a place is a declaration, so Swan asks for the references twice, with and without declarations, and compares the two.

If clangd hasn't finished indexing, Swan searches the project for files that contain the name and opens those in clangd first. clangd then decides which matches really are the same symbol.

The results are a read-only tab made of lines from the files. It shows them as they were when it opened.

A name can be used in thousands of files, and reading those takes seconds. So Swan puts the list together in the background, with a copy of the text of the current file, as nothing else has its unsaved changes. The list never leaves anything out. Typing, moving the cursor, a click, Escape, going anywhere else, or a question to you drops it, so that it never covers what you went on with. The same goes for a definition that the server hasn't found yet. VS Code does this too, while Neovim, Helix and Zed jump whenever the answer comes. What leaves you where you are, such as copying, saving or scrolling, doesn't drop it, and once the server has answered, neither does a change by another program.
