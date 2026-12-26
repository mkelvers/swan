---
title: Server downloads
description: The original plan for downloading language servers.
status: built
---

# Server downloads

Swan downloads a language server that is missing, but only after you say yes.

## Decided

- Swan asks when you open a file whose server is listed with a download and isn't on your computer. A server that you already have is used as it is, without a question.
- The question names the server, its version and the site that it comes from. Swan asks at most once per server each time it runs.
- **Download** gets it in the background. You keep typing, and the server starts by itself when it is ready.
- **Not Now** is for good. After that, only “language: install servers” in the command panel gets it.
- “language: install servers” installs every server that your languages use and that is missing. It doesn't show a list, as whatever is in `languages.toml` is there to be used.
- If a download fails or has the wrong checksum, Swan says so, runs nothing from it, and asks again the next time.

## How it works

- It uses the `download` entries in `languages.toml`, and a new setting, `program`, for where the program is inside the download.
- A download without a checksum is refused.
- Servers go in `~/Library/Application Support/Swan/Servers`, in one folder per version. Old versions stay until you delete them, as with grammars.
- It handles `.zip`, `.tar.gz` and `.gz` files, with the tools that come with macOS.

## Not included

- Servers that need Node, such as the one for JSON. They are looked into once this works.
- Updates that happen by themselves.
- Windows.

## How it is checked

Tests cover both answers, a wrong checksum, a failed download and one that was cut short. Then the real clangd is downloaded in the Swan window, with Apple's own hidden from Swan.

## Cost in a year

Changing links and checksums to get newer versions. Taking it out again means deleting `src/language/server/download.c`, `src/language/installing.c`, the action, and the `Servers` folder.

## Changes

- 2026-12-26: Swan doesn't ask, and shows nothing. “language: install servers” is the only way to download a server, and failures are written to the terminal.
- 2026-12-26: Servers that need Node were built and taken out again. npm chooses the versions of most of their packages, so an install could break without any change here.
- 2026-12-26: Servers are downloaded and updated by themselves, and also those that need Node. See [automatic-languages.md](automatic-languages.md).
