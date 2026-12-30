---
title: Debugging Swan
description: How swan-debug runs Swan without opening it, what it checks, and its JSON format.
---

# Debugging Swan

An agent can't see the window, and opening Swan disturbs whoever works at the computer. Its state is also spread over the drawing, the disk, Git and the language server, so a picture doesn't say what went wrong. `swan-debug` is a second program with Swan's own code and a window that never shows. It does what a script says, writes everything that happens as JSON, and compares Swan with answers that Swan has no part in.

None of it is in the app. It needs Python from the command line tools, and nothing else.

## Commands

```sh
just debug check ~/project            # every check, with the failures first
just debug check ~/project --only search,speed
just debug cases                      # projects in which Swan was wrong once
just debug run ~/project script.jsonl # what a script says, or - to type the inputs
just debug run ~/project script.jsonl --timing
just debug replay build/debug/runs/M47jIV
just debug install --languages json,python
just debug self-test
```

`--source` builds another checkout, which shows whether an older or a changed Swan does the same. `--languages` sets the languages that a run knows. `check` finds them by itself. A language whose server isn't there has its colours but no server, because Swan would download it again in every run. `install` lets Swan download it once, for all later runs. `just debug check --help` has the rest.

The exit status is 0 if all is well, 1 if a check or an input failed, 2 if Swan stopped, 3 if nothing answered a dialog, and 4 if nothing failed but some checks could not run. `replay` gives 0 if the run ended as it did before, also if that was a crash. A command that can't start says why without any JSON, whatever its status is.

`check` and `cases` keep the computer busy for longer, so they wait in [the line](checks.md) of the other checks. After about a minute they go to its end, so that nobody waits long for them.

Their Swans stay open meanwhile, and several agents that check at once could fill the memory with them. So the checks of all worktrees share 3 GB, in two places of 1.5 GB. A Swan takes one before it starts and is stopped if it uses more with its servers. That is looked at while an input is being done, and doesn't count what a script leaves in the background. When it has ended, the next Swan of the same command gets the place, but after its turn in the line another command goes first. A project with more than 3000 files, or `--memory` above 1536, takes both, and then only one Swan runs. If it is only that large because of what Git ignores, such as the files of a build, `check` leaves those out and says so in `not_tested_here`. `check.started` and the summary say how many run `at_once` and the `memory_mb` that they can use together. `seconds_waited` in the summary is how much of its `seconds` nothing ran, because of the line or of the memory. The programs that find the independent answers, such as `git`, aren't counted. clangd reads only four files at once in a run. In the app it reads one for each core, so there it is done sooner and takes more memory.

A single `run` or `replay` has two places of its own with the same size, so it never waits for a check. A run at `-` ends if nothing was typed within `--seconds`, because it would keep its place. The places are locks on files, so a killed command gives them back.

`just test` only looks whether `swan-debug` still fits the code and misses nothing that the code alone can tell, because everything else takes longer than all tests. So run `self-test` after changing `platform.h`, `app.h` or `swan-debug` itself, and `cases` after changing drawing, searching, parsing, or how Swan talks to Git or a server.

## Output

Each run has a folder in `build/debug/runs`. `events.jsonl` in it has every event, `inputs.jsonl` what was done, and `run.json` how it was started. The output only has what matters, cuts long changes of the state, and ends with `run.left_out`, which counts the rest. `--all` shows everything. A folder that nobody uses for three days goes away.

Every line has these fields, and those of its kind after them:

| Field | |
| --- | --- |
| `seq` | Its number. What the supervisor adds has a fraction. |
| `t` | Milliseconds since the start. |
| `kind` | `area.what`, as below. |
| `cause` | The `seq` of what led to it: an input, or an event that arrived by itself. |
| `thread` | `main`, `background` or `supervisor`. |
| `source`, `in` | The line and the function in Swan that asked for it. |
| `ok`, `error` | `error` is `null` or has a `code` and a `message`. |
| `ms` | How long it took, or `null` for something that takes no time. |

The codes are `missing`, `exists`, `no_permission`, `disk_full`, `too_large`, `failed` and `unknown`. The last one is for an error whose reason Swan itself drops. It then has `"reason": "not reported by platform_x"`. It doesn't mean that all went well.

The text of files and messages is only in the log after `{"do": "record_text", "on": true}`.

```sh
log=build/debug/runs/M47jIV/events.jsonl
jq -c 'select(.ok | not) | {seq, kind, source, error}' $log     # what failed
jq -c 'select(.cause == 246)' $log                              # all that one input led to
jq -c 'select(.kind == "main.busy" and .cpu_ms > 8)' $log       # what blocked the window
jq -c 'select(.kind | startswith("server."))' $log
jq -c 'select(.kind == "state.changed") | .changes[]' $log
```

### Events

| Kind | |
| --- | --- |
| `input.received`, `input.done` | An input, and what it took. See [Speed](#speed). |
| `answer.` with the `what` of a `get` | What was asked for. |
| `outside.ran`, `wait.failed` | What `shell`, `write` or `signal` did, and an event that didn't come. |
| `state.first`, `state.changed`, `state.private` | What is on the screen, in the tabs and in the sidebar, then only what an input changed: `path`, `from` and `to`. The private part has every variable of every module. `state.full` is how the supervisor gets it. |
| `app.call`, `action.run`, `app.quit`, `app.broken` | The Mac code calls Swan, an action runs, Swan ends itself, or it can't work without a file of its own. |
| `window.drawn`, `window.title`, `window.appearance`, `window.font`, `window.start_shown`, `window.start_hidden` | What the window is told. |
| `clipboard.copy`, `clipboard.paste`, `clipboard.copy_files`, `clipboard.paste_files`, `clipboard.has_files` | `stored_bytes` is what other programs would get. The clipboard belongs to the run. |
| `dialog.ask`, `dialog.answered`, `dialog.told` | A question with its `buttons`, its answer, and a dialog that only tells something. |
| `file.read`, `file.write`, `file.list`, `file.stamp`, `file.is_folder`, `file.is_link`, `file.is_missing`, `file.resolve`, `file.compose` | |
| `file.new`, `file.new_folder`, `file.make_folder`, `file.move`, `file.rename`, `file.duplicate`, `file.copy`, `file.delete`, `file.delete_folder`, `file.delete_leftovers`, `file.erase`, `file.trash` | |
| `recovery.new`, `recovery.orphan` | The files that keep unsaved text. |
| `place.config`, `place.data`, `place.resource`, `place.temporary` | Where Swan's own files are. |
| `system.refused` | What Swan would have passed on to macOS, as `call`. See [What a run can reach](#what-a-run-can-reach). |
| `watch.started`, `watch.changed`, `watch.stopped` | What the system says about changes on the disk. |
| `job.started`, `job.done`, `job.split`, `timer.set`, `timer.fired` | Work in the background, with `worked_ms`, one with many `parts` at once, and what happens later. |
| `main.busy` | The main thread worked for more than a millisecond in one go. |
| `program.run`, `program.filter`, `program.look`, `program.find_path`, `program.path_found`, `library.load` | Git, installers and grammars, with their arguments and exit status. |
| `process.started`, `process.ended`, `process.stopped` | A language server, with how it ended. |
| `server.sent`, `server.received` | Its messages. `answers` is the question, and `ms` how long the answer took. |
| `server.answered` | The answer to a question of the script itself. |
| `server.printed`, `server.last_words` | Its standard error, and the end of that if it stopped. |
| `log.printed` | What Swan or a memory check printed. |
| `run.created` | Its folder and options, and `git` if the copy of the project has no Git that is whole. A folder inside a repository has no Git in its copy, submodules of a worktree are lost, and so is what a link in its folder of Git leads to. |
| `run.started`, `run.stopped`, `run.ended`, `run.result`, `run.left_out` | |
| `run.failed` | Swan stopped, with the `stacks` of all threads, the `last_input` and the `recent_events`. |
| `run.replayed` | Whether the same inputs made it fail again, and the command to do so. |
| `run.broken_line`, `run.killed_on_purpose` | Half an event before a crash, and the input `kill`. |
| `check.started`, `check.passed`, `check.failed`, `check.not_tested`, `check.summary` | See [Checks](#checks). |

`run.failed` says why with its code: `crash`, `hang`, `exit`, `killed`, `memory`, `time`, `unanswered` or `not_isolated`. A failed assertion or memory check is a `crash`, with its message.

## Scripts

A script has one input on each line. The next one starts when Swan is done with the last: no work in the background, no answer to come, no timer, nothing to draw. Typed at `-`, an input also waits for the line after it, which could be its answer. `"settle": false` doesn't wait, and `"seconds"` is how long it waits at most, which is 20 by default. `settled` and `waiting_for` in `input.done` say how that went.

```jsonl
{"do": "open", "path": "src/main.c"}
{"do": "move", "line": 12, "byte": 8}
{"do": "settle", "least": 1}
{"do": "type", "text": "x"}
{"do": "close_tab"}
{"do": "answer", "text": "Don’t Save"}
```

| Input | |
| --- | --- |
| `start` | Only as the first line: `paths` and `environment`. Otherwise Swan starts with the project. |
| `open`, `drop` | `path` or `paths`, from the project on. `$PROJECT`, `$HOME` and `$RUN` work too. |
| `type`, `compose` | `text`, one key at a time or `at_once`. `compose` is what an input method shows before the character is done. |
| `key`, `command`, `action`, `menu` | `"key": "command+shift+z"`, `"name": "find_next"`, `"name": "git: show changes"`, `"name": "File > Save"`. |
| `click`, `right_click`, `move`, `leave` | A place, and `clicks` and `modifiers`. |
| `drag`, `scroll` | `from`, `to` and `hold`, or `x` and `y`. |
| `select` | `start` and `end` in bytes. |
| `resize`, `dark`, `focus` | `width` and `height`, or `on`. |
| `clipboard`, `close_tab`, `quit` | `text` for the first. |
| `answer` | Belongs to the input before it: the button of a dialog, or the path. Without one, the run ends, because a guess could lose files. |
| `get` | `what`: `state`, `screen`, `blank`, `menus`, `colors`, `problems`, `suggestions`, `listing`, `languages`, `uses`, or with `to` also `text`, `clipboard` and `picture`. |
| `ask`, `say`, `stand_in` | Asks the server directly, gives Swan a message as if from the server, or answers such a question in its place with `result` or `error`. |
| `shell`, `write` | Another program: `run`, or `path` and `text` or `base64`. What it leaves in the background ends with the run. |
| `signal` | Sends one with a `name` such as `KILL` `to` `swan` or `server`, because a script can't reach them. |
| `wait`, `settle` | Until an event of a `kind` comes, `with` such fields. Or for at least so many seconds. |
| `kill`, `restart` | Ends Swan like a crash or a quit, and starts it again. |
| `record_text` | `on`. |

A place is `x` and `y`, `on` with words that are on the screen, where the topmost ones count, `row` with a path in the sidebar, `line` and `byte`, or `sidebar_edge`. Swan scrolls to a row or a line first.

## Checks

| Check | Compares with |
| --- | --- |
| sidebar, outside changes, file actions | The disk, `git status` and `git check-ignore` |
| line marks, changes list | `git`: putting the listed changes back has to give the old text. The bars have to be beside those lines |
| colours | A separate parse of the whole text, in a program without Swan's code |
| drawing | The text of the file: every character with its colour, the line numbers, the cursor and the selection, and the pixels of every character |
| search | `grep`, also on from the start and backwards, with the highlights where they should be on the screen |
| editing | The same edits of the bytes, with saving, undo, redo, the clipboard, who may read and run the file, and where the cursor is after an undo, but not what Return, Tab and Backspace do |
| server | The server, asked directly, and what it sent, also about a file that the check damages, with the underlines |
| recovery | What was typed before Swan was killed, and in which file |
| speed | A budget |
| icons | The sidebar from its top, as far as it fits: whole names in their place, the colours that `git status` leads to, and the icon that the icon theme has for each name |
| commands | Only that nothing crashes |

A result has what was `expected`, what was `found` and `where`. A check that finds nothing to look at is `not_tested` with a `reason`, and never passed. The summary also lists what needs the real app in every run, so a pass doesn't seem to cover it. A case can say what it can't compare and why. That is under `known_not_tested`, and doesn't change the exit status.

Swan parses short code in Markdown and HTML for a moment in each frame and leaves the rest to the background, so what is still plain depends on how busy the computer is. The same goes for a long script or code block that wasn't in sight yet. `get colors` therefore answers only when all of it is parsed. Whether it arrives in the window too is seen by the drawing check, which looks at the frames before it asks for the colours. For that, `get screen` describes the frame that is in the window, and doesn't draw another one that could hide a missing redraw.

If something else changes a file of the project while a check reads it, a difference in it is `not_tested`.

The checks look at a few files that are likely to be hard: the largest, the longest line, damaged text, mixed line endings, and some of each language. `--files` and `--seed` choose others.

A mistake that was fixed goes in `cases.py` as a small project. It has only the text that Swan got wrong. A mistake that nothing in `check` compares, such as one in an animation, needs an ordinary test instead. If the checks don't see it, make a check better instead of adding one for that mistake.

### Speed

Another program can make everything slow, so time is no measure. The main thread is what makes Swan feel slow, and the number of its instructions in one go hardly varies. `check` fails above 400 million, about one frame on an M4. Opening a file may take more for each byte. The list of changes is made in the background, so there it is the instructions of the whole process, for each changed file. A result has the budget and what was used.

`--timing` builds Swan as fast as the app and only records what each input took. `effect` is the input itself, `main` everything on the main thread until Swan was done, `longest_block` the longest turn with its function, and `all_instructions` also has the background. This adds about 3% to a scan of Linux and nothing that can be measured to typing. The usual run is for finding mistakes, not for speed: with every event and the memory checks, the scan takes twice as many instructions and typing six times.

## What a run can reach

A key such as Command-Option-H hides the apps of the user, and a project can start programs of its own. So two rules keep a run in its own Swan. They are against mistakes. A script or project that means harm could still get out, as it could from `just test`, so use only those that you trust. The same goes for a program that a script puts into a session of its own: it isn't ended with the run.

The first is held up by the system, for Swan and for every program that it, Git, a server or a script starts. These can write only into the folder of the run and the temporary files of Swan, send signals only to what they started, and ask only three services of macOS: the one that compiles shaders, the one that reports changed files, and the list of users. `install` also gets the certificates and the settings of the network. There is no internet except for `install`. The window server, the clipboard, the Dock, other apps, and the settings are out of reach. Swan checks this before it does anything else, and ends if it can still find one of them.

The second is about the inputs, and lists what is allowed, so that one that can't work says so. Each goes to code of Swan, and never through macOS:

| Input | Where it goes |
| --- | --- |
| `key` | To the menu item with that shortcut, or to the `keyDown:` of Swan's view. What the view leaves over would go to macOS and is refused. |
| `menu` | To the method of the item, if Swan has written it. Quit asks Swan. The others, such as Hide, Minimize and Zoom, are refused. |
| `type`, `compose` | To the methods that an input method calls. No input method of the user takes part. |
| `click`, `right_click`, `move`, `leave`, `drag`, `scroll` | To the methods of Swan's view, as an event that nobody posts. |
| `drop`, `clipboard` | To the view, with a clipboard in the memory of the run. |
| Everything else | To the functions in `app.h` and `platform.h`. |

`self-test` tries the items and shortcuts of macOS, and expects each to be refused before a stand-in for the call into macOS has to stop it.

## When Swan changes

`just test` compiles the recorder against the headers of Swan, and fails with the name of what is missing. `just app` doesn't, because the debug mode isn't a part of the app.

A new function in `platform.h` needs one function in `tests/debug`, with the same arguments and `seen_` before its name. It goes beside those like it: `files.c` for files, `programs.c` for programs, `work.c` for jobs, timers and watching, and `window.m` for what the user sees. Nothing has to list it, because the build finds it by its name. This is a whole one:

```c
bool seen_platform_copy_file(const char *from, const char *to) {
    Event event = event_begin("file.copy");
    bool ok = platform_copy_file(from, to);
    json_text(&event.fields, "from", from);
    json_text(&event.fields, "to", to);
    event_lost(&event, ok, "platform_copy_file");
    event_end(&event);

    return ok;
}
```

If it would touch something of the user, such as the clipboard, it answers from the run instead of calling the real one. A new kind of event also needs a line under [Events](#events). A function that got other arguments, or is gone, is a compile error at its recorder, which then changes or goes as well.

`just debug self-test` sees what only a run can show: an event, an input or a function of `app.h` that nothing in `EVERYTHING` in `selftest.py` leads to. It names each one. Run it after such a change, because it isn't a part of `just test`.

## How it works

Swan's shared code only reaches the system through `platform.h`. So `build.sh` writes a small source around each file, with a header that turns every such call into one of the recorder, which notes it and calls the real Mac code. The Mac code is compiled the same way for `app.h`, and for the two system calls that start and collect a program, because it doesn't tell why one failed. A function that the recorder doesn't know is called directly. `run.created` lists it as `not_recorded`. `tests/compile.sh` then compiles only what changed, in a folder for each checkout, as it does for the tests.

A module keeps its data to itself, so each one with data is compiled as a part of `module.c`, which the compiler can then describe. `details/` has what a list of variables doesn't say well, such as the rows of the sidebar.

A crashed program can't be trusted to say how it crashed. Python runs Swan in a process of its own, watches its memory and time, and writes the log. A crash or a main thread that doesn't come back stops the process where it is, and `sample` reads every stack from outside.

Checks that only read use the project where it is. The others get a copy, or a few of its files if it is large. `run` always gets a copy. That of a large project is kept, and only files with another size or time are copied the next time.
