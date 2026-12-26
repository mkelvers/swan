# Agent instructions

Keep code comments rare. Add one only for a non-obvious constraint, surprising behavior, or caller obligation that the code cannot make clear. Prefer comments beside the code they explain, and do not add section labels or restate the code. Remove comments that no longer help someone maintain or use the code.

## Folders

Each folder in `src/` is one subject, such as `documents`. The files directly in it are the main part of that subject. A specific part that is useful to find by its own name gets a subfolder, such as `language/syntax`. Don't add one only to make the folders look alike.

Put a new file with the subject it is about. It goes directly in `src/` only if it works across the subjects, as `typing` and `mouse` do. `searching` is there too, because `editor` has to work without the rest of Swan. The files directly in `src/` each have one job and keep their data to themselves. Only `sides.h` has data that they share.

`tests/test_includes.c` says what each folder may use. A new folder has to be added there and to the `justfile`. So does a file in `documents` that has to work without the rest of Swan, as `document` and `recovery` do.

Everything Swan can do on request, such as from the command panel, is in `src/actions/`. Each section is a folder and each action is a file in it. Their names are what the command panel shows.

A folder has a `README.md` only if its file names don't explain enough. It says how the parts work together, not what each function does. Update it when that changes.

What Swan needs from the system is in `src/platform/platform.h`, and each system has a folder beside it.
