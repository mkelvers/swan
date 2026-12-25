# Swan

Swan is a small, fast, personal code editor written in C. It runs on macOS first, with Windows planned.

This is an early version: one window, one file, plain text. Syntax highlighting and language servers come next, and `languages.toml` already lists what they will use.

```sh
make        # build build/Swan.app
make run    # build and open it
make test   # run every test
make bench  # measure speed and memory
```

It needs Xcode's command line tools. `make check-windows` also needs Zig.

- `src/text/` stores text and handles Unicode and undo.
- `src/editor/` holds the cursor, commands, shortcuts and find.
- `src/view/` works out what to draw.
- `src/files/` opens and saves documents and keeps unsaved work safe.
- `src/app.c` joins those together.
- `src/mac/` holds the window, input, fonts and Metal. All other code reaches the system through `src/platform.h`.
