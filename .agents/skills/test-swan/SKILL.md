---
name: test-swan
description: Build, test, benchmark or launch Swan. Use before running any check or opening the app.
---

# Test Swan

Close Swan first, and check that it has exited. Never run two copies.

- `just app` builds Swan without opening it. Use it to check that the code compiles.
- `just test` runs every test. Run it before you call a code change done.
- `just check-servers` installs every language server for real. Run it after changing how servers are installed or started. It needs the internet.
- `just bench` measures speed and memory, and opens real windows. Run it after changing typing, drawing or parsing.

Only one check can run at a time on this computer. The others wait by themselves and start in the order they came, so don't start one again: it would go to the end of the line.
`just test` ends at once if all tests passed before today with exactly the same files, and so does the push after it. Commit after the tests or before, but don't change files while they run. If a push fails after its tests passed, push again.
A check stops after ten minutes, or above 3 GB of memory (6 GB for the benchmark). Find out why before you run it again.
Never run the programs in `build/` directly, because then nothing limits them.
