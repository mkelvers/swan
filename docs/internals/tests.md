---
title: Running tests
description: How Swan keeps checks separate and stops their children.
---

# Running tests

Use `just app` to check that Swan builds. It leaves the app closed.

`just test` runs all 1,600 app seeds in one process with the address and undefined behavior sanitizers. It waits for that process to exit before running up to three other tests at a time. The app tests use a fake platform. The benchmark opens real windows.

`just check-frameworks` compiles the main header of every framework in the SDK of macOS with clang, as C and as Objective-C, and does the same for the iPhone if Xcode has its SDK. It fails and names each framework that Swan reads in the wrong language. Run it after an update of Xcode, as Swan relies on how Apple names its macros. See [languages.md](languages.md#language-servers).

## Limits

`just test`, `just check-servers`, `just check-frameworks` and `just bench` compile `tests/guard.c` with the same compiler as Swan. The guard takes an exclusive lock in the user's macOS temporary folder. A second check in any worktree fails immediately. The lock lasts until the guard exits. Close Swan before starting a check.

The guard gives the command ten minutes, including compilation. Every 100 ms it checks the combined physical memory footprint of the process group. Above 3 GiB it stops the check. The benchmark gets 6 GiB because it opens a 1 GiB file. A spike between samples can exceed these limits.

On exit, interruption, loss of its parent or timeout the guard terminates the group. It gives remaining children one second to stop before killing them. Running a test binary directly bypasses the guard.

## Typing in a header

A header can turn out to be C or Objective-C with every letter, so the benchmark types the same text in a `.c` file and in a header. It has 45 imports: frameworks that Swan hasn't read yet and works through in the background, and headers beside it. It types in the code and inside two imports, where every letter names another file. Compare the two with each other, and not with the other files: here the time includes what the main thread has to do between two letters.

## Text tests

The text tests check every offset after the last edit, including in files with many short lines. To find a line inside a piece, `buffer_line_start` counts newlines in half the remaining text and skips the half that cannot contain the answer. Once it needs at most 32 more newlines, it finds them one at a time. This needs no extra index to maintain after edits.
