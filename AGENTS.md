# Swan

Swan is a fast code editor for the Mac, written in C. It draws its own text with Metal. Without any languages set up it is a plain text editor. Tree-sitter grammars and language servers are added on top, and typing never waits for them.

## Running and testing

- Never run two copies of Swan without permission. Before you launch it, stop the old one and check that it has exited.
- Test with `just debug` first. It runs Swan without its window and answers in JSON, so you can see what happens instead of guessing. See [debugging.md](docs/internals/debugging.md).
- Use `just app` to check that the code compiles. Apart from that, test only with `just test`, `just check-servers` and `just bench`, which limit time and memory. See the [test-swan](.agents/skills/test-swan/SKILL.md) skill.
- Give any other automated command a timeout, and stop its whole process group when it ends.

## Where code lives

Each folder in `src/` is one subject, such as `documents`. The files directly in it are the main part of that subject. A part that is useful to find by its own name gets a subfolder, such as `language/syntax`. Don't add one only to make the folders look alike.

Put a new file with the subject it is about. It goes directly in `src/` only if it works across the subjects, as `typing` and `mouse` do. `searching` is there too, because `editor` has to work without the rest of Swan. The files directly in `src/` each have one job and keep their data to themselves. Only `sides.h` has data that they share.

- `src/actions/` has everything Swan can do on request, such as from the command panel. Each section is a folder and each action is a file in it. Their names are what the command panel shows.
- `resources/` has data, such as colours, keys and the descriptions of settings, with a folder for each kind. Keep data out of the C files, and don't put it among them. Only messages, short tables that belong to an `enum` and tables that a program makes, such as `unicode_tables.h`, stay in C. Colours and keys use the format that a user would write, so that yours can come later without a second reader.
- `build/generated/` has the C files that the build makes from data. Change the data, never those.
- `src/platform/platform.h` has what Swan needs from the system. Each system has a folder beside it.
- `tests/debug/` is `swan-debug`. A new function in `platform.h` needs a line in it that records it, and a new one in `app.h` an input that leads to it. `just test` and `just debug self-test` say what is missing.
- `tests/test_includes.c` says what each folder may use. Add a new folder there and to the `justfile`. Do the same for a file in `documents` that has to work without the rest of Swan, as `document` and `recovery` do.

## Comments

Write no comment by default, whatever nearby code does. Use a name, a type or a small function, also in tests.

Comment a line only if it looks wrong or needless, so a careful person would change it and break something or slow Swan down. Say why not, in one short sentence. In `.githooks/pre-push`, the `PATH` and `unset` lines need none, but `*[!0]*` does: "Deleting a branch pushes a commit of only zeros."

Never say what code does or is. Do say what C can't: who frees it, how long it lives, what NULL means, which thread, that it blocks.

## Skills

Steps for a job that agents do often go in `.agents/skills/`. `.claude/skills` is a link to it, so all agents read the same files.

## Docs

`docs/internals/` is for what an engineer can't easily see in the code: how the parts fit together, why they work that way, and how to do things such as adding a language. Read the file about an area before you change it.

- Most code changes need no change in the docs. Leave out shortcuts, file lists, small limits and how things look.
- Open with the problem and what Swan does about it. Then be direct, in short paragraphs. Write for engineers: use technical terms where they are the clearest words, and don't explain common ones.
- When something is no longer true, rewrite it. Never add a note about what changed. Git has the history.
- Every file starts with `title` and `description` front matter.

A plan goes in `docs/plans/` and follows the same rules: the problem first, then what we do about it. Rewrite it if we change our minds. Delete it in the pull request that finishes the work, and move what is still worth knowing to the internals.
