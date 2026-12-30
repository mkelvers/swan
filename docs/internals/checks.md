---
title: Checks
description: How the tests stay quick while many worktrees share one Mac.
---

# Checks

Many worktrees test on the same Mac at once. Together they could use all its memory, and next to each other their measurements would be worthless. So only one check runs at a time, and each one has to be quick.

## The line

`tests/guard.c` runs every check. It holds a lock that all worktrees share, limits time and memory, and refuses to start while Swan is open. Waiting guards start in the order they came. They find that order in the process table, where every guard that has the lock file open is in line since it was started. A killed one is then gone by itself, and guards from older branches are in the same line, although they don't keep to it.

A keeper process waits beside each check. When the guard ends for any reason, also when it is killed, the keeper stops what is left and removes the temporary files. It holds the lock until then. A check that is stopped for its time or memory lists the programs that were running, because the cause is among them.

We don't run several checks side by side. One check already uses as many processes as we allow, so sharing would make each of them slower, and would need a second limit on memory.

## Priority

Checks run with `nice -n 10`. That is below everything else, but macOS still gives them the fast cores when these are free. From about 12, or with `taskpolicy -c utility`, they stay on the slow cores and take several times longer. A `nice` inside another one adds up, so there must be only one.

## Compiling

`tests/compile.sh` keeps an object for every source and set of flags, which the test programs share. Beside it is a stamp with everything it was made from: the flags, the compiler and its environment, the names of all headers, and the text of the source, the headers it includes and those of the libraries. It compares text and not times, because a file can change twice within the time that a file system can tell apart, or get an old time back.

## Passes

`tests/unless_passed.sh` remembers a pass in `build/passed`, so that a push doesn't repeat the tests that just ran. A pass counts only for the same content: every file outside `build`, also those that Git ignores, the installed languages and libraries, the tools, the system and the environment that matters. It isn't remembered if a file was touched since the guard started, because libraries and languages are made before the tests. What the script can't see, such as the state of the display, is why a pass only lasts for the day.

Only `just test` is remembered. `just check-servers` depends on the internet and `just bench` on the moment.

## Languages

Installing the languages takes longer than all tests. A new worktree unpacks the ones that another worktree installed from the same `languages.toml` with the same compiler. They are in the user's temporary folder, which macOS empties by itself.
