# Agent instructions

Keep code comments rare. Add one only for a non-obvious constraint, surprising behavior, or caller obligation that the code cannot make clear. Prefer comments beside the code they explain, and do not add section labels or restate the code. Remove comments that no longer help someone maintain or use the code.

## Folders

One folder under `src/` for each subsystem, with its files directly inside it. A new feature goes in the subsystem it belongs to. If it belongs to none, it gets a new folder under `src/`, which also needs adding to the `justfile` and `tests/test_includes.c`. Add a subfolder only for a subsystem's platform-specific code, or for a part large enough to be a subsystem of its own.

In `src/panel/`, each section of the command panel is a folder and each option is a file in it. Their names are what the panel shows. How the panel looks belongs in `src/view/`, which only draws.

The files directly in `src/` join the subsystems into the app. Each has one job and keeps its data to itself. Only `sides.h` has data that they share.
