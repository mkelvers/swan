---
title: Automatic languages
description: The plan for languages and servers that need one line of settings.
status: built
---

# Automatic languages

You name the languages you want, and everything about them works.

## Decided

- `languages = ["c", "typescript"]` in `~/.swan/languages.toml` is enough. Swan touches no language that isn't listed there.
- Swan has the settings and colours for the languages that it knows. An entry of your own still takes their place.
- Swan installs and updates their servers by itself. This replaces the decision in [server-downloads.md](server-downloads.md) that only a command downloads anything.
- Every server is one download with a checksum. Swan doesn't run npm, because it can pick other versions of packages from one day to the next.
- Servers that need Node come from their VS Code extensions, which are complete. TypeScript 7 is a program that needs no Node.
- A new version has to start and answer before it is used.
- The window shows that something is being installed, and what failed.

## Not included

- Colours for one language inside another, such as TypeScript in a Svelte file.
- Updates of the grammars. They come with Swan, because its colour rules have to match them.

## Cost in a year

Now and then a site or a server changes where something is, and needs a small fix. A new version can do anything that you can as soon as it is published, as with the extensions of other editors.

## Changes

- 2026-12-26: The window doesn't explain itself in sentences. A line under the title bar shows progress, and a red dot marks a failure, which has its message when the mouse is on it.
