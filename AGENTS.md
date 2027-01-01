# Swan

Swan is a fast code editor for the Mac, written in C. It draws its own text with Metal. Without any languages set up it is a plain text editor. Tree-sitter grammars and language servers are added on top, and typing never waits for them.

## Design

Build Swan for seeing and correcting what coding agents changed. Writing code by hand comes second, but has to work well too. Keep the app minimal, and never put AI in it.

Only show what Git knows. Never add buttons that stage, commit or switch branches, because those belong in a terminal.

Show state with a shape, a colour or a position, never with a sentence that explains it.

Show what a language server or another tool reports exactly as it comes, such as when the mouse rests on a mark. Never shorten or hide it.

Never let typing, scrolling or drawing wait for slow work. Do that in the background.

## Running

Never open Swan, or anything else that shows a window or takes the focus, unless the user said yes right before it. That goes for every version of the code, and for `just run`, `just bench-window` and programs of your own. A user who works at the computer is interrupted each time.

Never run two copies of Swan without permission. Before you launch it, stop the old one and check that it has exited.

## Testing

Test with `just debug` first. It runs Swan without its window and answers in JSON, so you see what happens instead of guessing. See [debugging.md](docs/internals/debugging.md).

Check that the code compiles with `just app`. For everything else, use only `just test`, `just check-servers` and `just bench`, which limit time and memory and never show anything. See the [test-swan](.agents/skills/test-swan/SKILL.md) skill.

Start a test that uses AppKit through `tests/without_screen.sh`, and let it refuse to run if it can reach the screen, as `tests/test_mac_view.m` does.

Give any other automated command a timeout, and stop its whole process group when it ends.

## Files

Put a new file in the folder of its subject. Each folder in `src/` is one subject, such as `documents`, and the files directly in it are its main part. Give a part its own subfolder only if it is useful to find by name, such as `language/syntax`, never to make the folders look alike.

Put a file directly in `src/` only if it works across the subjects, as `typing` and `mouse` do. `searching` is there too, because `editor` has to work without the rest of Swan. Each of these files has one job and keeps its data to itself. Only `sides.h` has data that they share.

Put everything Swan can do on request, such as from the command panel, in `src/actions/`. Each section is a folder and each action is a file in it. The command panel shows their names.

Put data, such as colours, keys and the descriptions of settings, in `resources/`, with a folder for each kind. Never put it in the C files or among them. Only messages, short tables that belong to an `enum` and tables that a program makes, such as `unicode_tables.h`, stay in C. Write colours and keys in the format that a user would write, so that yours can come later without a second reader.

Never change the C files in `build/generated/`. The build makes them from data, so change the data.

Put what Swan needs from the system in `src/platform/platform.h`. Each system has a folder beside it.

When you add a function to `platform.h`, add a line that records it to `swan-debug`, in `tests/debug/`. When you add one to `app.h`, add an input that leads to it. `just test` and `just debug self-test` say what is missing.

When you add a folder, add it to the `justfile` and to `tests/test_includes.c`, which says what each folder may use. Do the same for a file in `documents` that has to work without the rest of Swan, as `document` and `recovery` do.

Put the steps for a job that agents do often in `.agents/skills/`. `.claude/skills` is a link to it, so all agents read the same files.

## Comments

Write no comment by default, whatever nearby code does. Use a name, a type or a small function, also in tests.

Comment a line only if it looks wrong or needless, so a careful person would change it and break something or slow Swan down. Say why not, in one short sentence. In `.githooks/pre-push`, the `PATH` and `unset` lines need none, but `*[!0]*` does: "Deleting a branch pushes a commit of only zeros."

Never say what code does or is. Do say what C can't: who frees it, how long it lives, what NULL means, which thread, that it blocks.

## Docs

Read the file about an area in `docs/internals/` before you change that area. These files are for what an engineer can't easily see in the code: how the parts fit together, why they work that way, and how to do things such as adding a language.

Don't change the docs for most code changes. Leave out shortcuts, file lists, small limits and how things look.

Start every file with `title` and `description` front matter. Open with the problem and what Swan does about it. Then be direct, in short paragraphs. Write for engineers: use technical terms where they are the clearest words, and don't explain common ones.

Rewrite what is no longer true. Never add a note about what changed. Git has the history.

## Plans

Put a plan in `docs/plans/` and follow the rules for docs: the problem first, then what we do about it. Rewrite it if we change our minds. Delete it in the pull request that finishes the work, and move what is still worth knowing to the internals.
