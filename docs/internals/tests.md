---
title: Running tests
description: How Swan keeps checks separate and stops their children.
---

# Running tests

Use `just app` to check that Swan builds. It leaves the app closed.

`just test` runs all 1,600 app seeds in one process with the address and undefined behavior sanitizers. It waits for that process to exit before running up to three other tests at a time. The app tests use a fake platform. The benchmark opens real windows.

## Limits

`just test`, `just check-servers` and `just bench` compile `tests/guard.c` with the same compiler as Swan. The guard takes an exclusive lock in the user's macOS temporary folder. A second check in any worktree fails immediately. The lock lasts until the guard exits. Close Swan before starting a check.

The guard gives the command ten minutes, including compilation. Every 100 ms it checks the combined physical memory footprint of the process group. Above 3 GiB it stops the check. The benchmark gets 6 GiB because it opens a 1 GiB file. A spike between samples can exceed these limits.

On exit, interruption, loss of its parent or timeout the guard terminates the group. It gives remaining children one second to stop before killing them. Running a test binary directly bypasses the guard.
