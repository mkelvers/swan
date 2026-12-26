# Agent instructions

Keep code comments rare. Add one only for a non-obvious constraint, surprising behavior, or caller obligation that the code cannot make clear. Prefer comments beside the code they explain, and do not add section labels or restate the code. Remove comments that no longer help someone maintain or use the code.

## Folders

One folder under `src/` for each subsystem, with its files directly inside it. A new feature goes in the subsystem it belongs to. If it belongs to none, it gets a new folder under `src/`, which also needs adding to the `justfile` and `tests/test_includes.c`. Add a subfolder only for a subsystem's platform-specific code, or for a part large enough to be a subsystem of its own.

Everything Swan can do on request, such as from the command panel, is in `src/actions/`. Each section is a folder and each action is a file in it. Their names are what the command panel shows.

The files directly in `src/` join the subsystems into the app. Each has one job and keeps its data to itself. Only `sides.h` has data that they share.
