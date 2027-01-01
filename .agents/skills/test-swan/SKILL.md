---
name: test-swan
description: Build, test, benchmark or launch Swan. Use before running any check or opening the app.
---

# Test Swan

Use `just debug` first, for a bug and for a change. It runs Swan without a window, does what you tell it, and answers in JSON. You don't need to open Swan or to write a program of your own. [docs/internals/debugging.md](../../../docs/internals/debugging.md) has the inputs, the events and `jq` lines.

- `just debug check <folder>` compares Swan with Git, `grep`, the disk and the language server on any project. Start with this one.
- `just debug run <folder> <script.jsonl>` does what a script says and shows what happened. Reproduce a bug like this before you change code, and run the same script afterwards.
- `--timing` measures each input. `--source <checkout>` runs another version, to compare before and after.
- Start one `check` or `cases` at a time. Those of all agents share 3 GB, so more of them only wait. A `run` doesn't wait for them.
- `just debug cases` runs the projects in which Swan was wrong once. Add one when you fix a bug that `check` could see.
- A crash or a hang gives you the stacks and a command that repeats it.

It doesn't pass what it can't see: read `not_tested_here`, `known_not_tested` and `needs_the_real_app` in the summary, and tell the user about them.

## The other checks

Close Swan first, and check that it has exited. Never run two copies.

- `just app` builds Swan without opening it. Use it to check that the code compiles.
- `just test` runs every test. Run it before you call a code change done.
- `just check-servers` installs every language server for real. Run it after changing how servers are installed or started. It needs the internet.
- `just bench` measures speed and memory without showing anything. Run it after changing typing, drawing, parsing or how Swan starts.

None of these shows a window. `just run` and `just bench-window` do, and take the focus. Never start them, or Swan itself, unless the user said yes right before it, and never get past the question of `just bench-window` with `--yes`. `just bench` can't see how long macOS needs to show the window, so say that to the user if a change could affect it.

Older versions open windows in `just test`, `just bench` and every push. Before you run any of them in a worktree without `tests/without_screen.sh`, bring its branch up to date with `main`. To measure an older version, make a worktree of `main`, run `git restore --source=<version> src resources` in it and then `just bench`. That works for versions since `d7cd80b3`, which brought `app_prepare`.

Only one check can run at a time on this computer. The others wait by themselves and start in the order they came, so don't start one again: it would go to the end of the line.
`just test` ends at once if all tests passed before today with exactly the same files, and so does the push after it. Commit after the tests or before, but don't change files while they run. If a push fails after its tests passed, push again.
A check stops after ten minutes, or above 3 GB of memory (6 GB for the benchmark). Find out why before you run it again.
Never run the programs in `build/` directly, because then nothing limits them.
