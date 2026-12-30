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

Only one check can run at a time on this computer. A second one waits by itself until the first has ended, so don't start it again in a loop.
A check stops after ten minutes, or above 3 GB of memory (6 GB for the benchmark). Find out why before you run it again.
Never run the programs in `build/` directly, because then nothing limits them.
