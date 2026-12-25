# Zen

Zen is a small, fast, personal code editor written in C for macOS first, with Windows planned. It is early in development and there is no app to run yet.

- `src/text/` holds the text buffer, Unicode handling, and undo history.
- `src/editor/`, `src/files/`, and `src/view/` hold editing, file handling, and drawing.
- `src/app.c` connects the shared layers through the interface in `src/platform.h`.
- `tests/` holds the text tests and their fixtures.

Run `make test` once the text core and test targets are present.
