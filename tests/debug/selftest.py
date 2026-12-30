"""Whether swan-debug still knows all of Swan. What was added to Swan has to be reachable and visible here too."""

import concurrent.futures, json, os, re, shutil, subprocess

from complete import ANSWERS, INPUTS, KINDS, missing, TOLD
from session import build, CHECKED, Failed, git_is_lost, kept_copy, remove, REPOSITORY, Session

SOURCE = """#include <stdio.h>

static int twice(int number) {
    char *wrong = number;
    return number * 2;
}

int main(void) {
    printf("%d\\n", twice(21));
    return 0;
}
"""

# What nothing can show from outside, with the reason.
HIDDEN_STATE = {
    "editor/text/pieces.c next_random.state": "it only balances a tree, whose text is described",
    "editor/editor.c next_revision.revision": "every tab has the revision that it was given",
}
NEVER_SEEN = {
    "app.broken": "a part of Swan has to be missing, which ends it",
    "file.move": "only a finished download is moved, which needs the internet",
    "run.broken_line": "a crash has to come in the middle of a line",
}


def write(folder, name, text):
    os.makedirs(os.path.dirname(os.path.join(folder, name)), exist_ok=True)

    with open(os.path.join(folder, name), "w") as file:
        file.write(text)


def make_project(folder):
    write(folder, "main.c", SOURCE)
    write(folder, "notes.txt", "one two three\nfour five\nsix\n" * 40)
    write(folder, "folder/inner.c", "int inner(void) {\n    return 1;\n}\n")
    write(folder, "secret.txt", "secret\n")

    for arguments in (["init", "-q"], ["add", "-A"], ["-c", "user.name=a", "-c", "user.email=a@example.com", "commit", "-q", "-m", "first"]):
        subprocess.run(["git", "-C", folder, *arguments], check=True)

    write(folder, "main.c", SOURCE.replace("twice(21)", "twice(20 + 1)"))


def calls(state, function):
    return any(event.get("function") == function for event in state["events"])


def answered(what):
    """Whether it came with something in it."""
    of_all = {"seq", "t", "kind", "cause", "thread", "source", "in", "ok", "ms", "error"}

    return lambda state: any(event["kind"] == "answer." + what and set(event) - of_all and os.path.exists(event.get("path", "/")) for event in state["events"])


# Each input, the answers it needs, and what has to be true after it of the state and of the events that it caused.
EVERYTHING = [
    ({"do": "record_text", "on": True}, [], None),
    ({"do": "click", "row": "folder"}, [], lambda s: any(row["path"] == "folder/inner.c" for row in s["rows"])),
    ({"do": "open", "paths": ["folder/inner.c", "main.c"]}, [], lambda s: len(s["tabs"]) == 2 and any("text" in event for event in s["events"] if event["kind"] == "file.read")),
    ({"do": "move", "line": 9, "byte": 21}, [], None),
    ({"do": "settle", "least": 1}, [], lambda s: s["popup"] and "twice" in s["popup"]["text"]),
    ({"do": "leave"}, [], lambda s: calls(s, "app_mouse_leave")),
    ({"do": "click", "line": 9, "byte": 21, "modifiers": "command"}, [], lambda s: s["editor"]["selections"][0]["start"]["line"] == 3),
    ({"do": "click", "line": 3, "byte": 13, "modifiers": "command"}, [], lambda s: s["listing"]),
    ({"do": "close_tab"}, [], lambda s: not s["listing"]),
    ({"do": "command", "name": "document_start"}, [], None),
    ({"do": "command", "name": "next_problem"}, [], lambda s: s["editor"]["selections"][0]["start"]["line"] == 4),
    ({"do": "ask", "method": "textDocument/hover", "params": {"textDocument": {"uri": "file://$PROJECT/main.c"}, "position": {"line": 2, "character": 12}}}, [], lambda s: any(event["kind"] == "server.answered" for event in s["events"])),
    ({"do": "say", "method": "textDocument/publishDiagnostics", "params": {"uri": "file://$PROJECT/main.c", "diagnostics": []}}, [], lambda s: s["server"]["problem_count"] == 0),
    ({"do": "stand_in", "method": "textDocument/hover", "error": {"code": -1, "message": "no"}}, [], None),
    ({"do": "command", "name": "describe"}, [], lambda s: s["popup"]["text"] == "No information found."),
    ({"do": "stand_in", "method": "textDocument/hover"}, [], None),
    ({"do": "command", "name": "describe"}, [], lambda s: "number" in s["popup"]["text"]),
    ({"do": "signal", "to": "server", "name": "KILL"}, [], lambda s: s["server"]["starts"] == 2),
    ({"do": "open", "path": "notes.txt"}, [], lambda s: len(s["tabs"]) == 3),
    ({"do": "scroll", "y": 300}, [], lambda s: s["editor"]["scroll_y"] == 300),
    ({"do": "scroll", "y": -300}, [], lambda s: s["editor"]["scroll_y"] == 0),
    ({"do": "drag", "from": {"line": 1, "byte": 0}, "to": {"line": 2, "byte": 4}}, [], lambda s: s["editor"]["selections"][0]["end"]["line"] == 2),
    ({"do": "key", "key": "command+c"}, [], None),
    ({"do": "key", "key": "command+x"}, [], lambda s: s["editor"]["undo_steps"] == 1),
    ({"do": "clipboard", "text": "pasted "}, [], None),
    ({"do": "menu", "name": "Edit > Paste"}, [], lambda s: s["editor"]["undo_steps"] == 2 and s["editor"]["selections"][0]["start"]["offset"] == len("pasted ")),
    ({"do": "compose", "text": "\u00b4"}, [], lambda s: s["editor"]["composing"] == "\u00b4"),
    ({"do": "type", "text": "\u00e9"}, [], lambda s: s["editor"]["composing"] == ""),
    ({"do": "key", "key": "command+s"}, [], lambda s: not any(tab["modified"] for tab in s["tabs"])),
    ({"do": "command", "name": "save_as"}, ["$PROJECT/copy.txt"], lambda s: any(tab["name"] == "copy.txt" for tab in s["tabs"])),
    ({"do": "command", "name": "open"}, ["$PROJECT/folder"], lambda s: s["workspace"].endswith("/folder")),
    ({"do": "drop", "paths": ["."]}, [], lambda s: s["workspace"].endswith("/project")),
    ({"do": "open", "path": "notes.txt"}, [], None),
    ({"do": "drag", "from": {"sidebar_edge": True}, "to": {"x": 300, "y": 400}, "hold": 0.1}, [], lambda s: s["editor"]["x"] == 300),
    ({"do": "right_click", "row": "notes.txt"}, [], lambda s: s["private"]["sidebar/menu.c"]),
    ({"do": "key", "key": "escape"}, [], None),
    ({"do": "action", "name": "sidebar: new folder"}, [], None),
    ({"do": "type", "text": "made\n"}, [], lambda s: any(row["path"] == "made" for row in s["rows"])),
    ({"do": "action", "name": "sidebar: undo"}, [], lambda s: not any(row["path"] == "made" for row in s["rows"])),
    ({"do": "drag", "from": {"row": "copy.txt"}, "to": {"row": "folder"}, "hold": 0.8}, [], lambda s: any(row["path"] == "folder/copy.txt" for row in s["rows"])),
    ({"do": "click", "row": "main.c", "modifiers": "command"}, [], None),
    ({"do": "command", "name": "copy"}, [], None),
    ({"do": "click", "row": "folder"}, [], None),
    ({"do": "command", "name": "paste"}, [], None),
    ({"do": "key", "key": "command+d"}, [], None),
    ({"do": "action", "name": "sidebar: new file"}, [], None),
    ({"do": "type", "text": "new.txt\n"}, [], lambda s: any(row["path"].endswith("new.txt") for row in s["rows"])),
    ({"do": "right_click", "row": "folder"}, [], None),
    ({"do": "click", "on": "Delete"}, ["Delete"], lambda s: not any(row["path"] == "folder" for row in s["rows"])),
    ({"do": "shell", "run": "chmod 000 secret.txt"}, [], None),
    ({"do": "open", "path": "secret.txt"}, ["OK"], lambda s: not any(tab["name"] == "secret.txt" for tab in s["tabs"])),
    ({"do": "shell", "run": "printf 'theme = 7\\n' > $HOME/.swan/settings.toml"}, [], None),
    ({"do": "settle", "least": 0.3}, [], lambda s: s["notices"]),
    ({"do": "shell", "run": "printf 'theme = \"dark\"\\n' > $HOME/.swan/settings.toml"}, [], None),
    ({"do": "action", "name": "settings: open"}, [], None),
    ({"do": "shell", "run": "printf 'languages = [\"c\"]\\n[language.broken]\\nfiles = [\"*.broken\"]\\ngrammar = { git = \"/nowhere\", rev = \"%s\" }\\n' 1234567890123456789012345678901234567890 > $HOME/.swan/languages.toml"}, [], None),
    ({"do": "action", "name": "git: show changes"}, [], lambda s: s["listing"]),
    ({"do": "get", "what": "listing"}, [], answered("listing")),
    ({"do": "dark", "on": True}, [], lambda s: calls(s, "app_set_dark")),
    ({"do": "focus", "on": False}, [], lambda s: calls(s, "app_set_active")),
    ({"do": "focus", "on": True}, [], lambda s: calls(s, "app_set_active")),
    ({"do": "resize", "width": 900, "height": 600}, [], lambda s: s["width"] == 900),
    ({"do": "select", "start": 3, "end": 5}, [], lambda s: s["editor"]["selections"][0]["start"]["offset"] == 3),
    ({"do": "command", "name": "panel"}, [], None),
    ({"do": "key", "key": "escape"}, [], None),
    ({"do": "wait", "kind": "never.comes", "seconds": 0.1}, [], None),
    ({"do": "command", "name": "new"}, [], lambda s: any(tab["path"] is None for tab in s["tabs"])),
    ({"do": "type", "text": "not saved"}, [], None),
    ({"do": "settle", "least": 1.5}, [], lambda s: any(tab["recovery_current"] for tab in s["tabs"])),
    ({"do": "close_tab"}, ["Cancel"], lambda s: any(tab["path"] is None for tab in s["tabs"])),
    ({"do": "kill"}, ["Restore"], lambda s: any(tab["path"] is None and tab["modified"] for tab in s["tabs"])),
    ({"do": "close_tab"}, ["Don\u2019t Save"], lambda s: not s["tabs"]),
    ({"do": "action", "name": "workspace: close"}, [], None),
    ({"do": "restart", "paths": ["."]}, [], lambda s: s["rows"]),
    ({"do": "write", "path": "written.txt", "text": "one\n"}, [], lambda s: any(row["path"] == "written.txt" for row in s["rows"])),
    ({"do": "open", "path": "notes.txt"}, [], lambda s: s["tabs"]),
    ({"do": "type", "text": "saved while quitting "}, [], None),
]
# The menu items that AppKit has written, except for these two, which ask Swan.
OF_MACOS = set(re.findall(r'addItemWithTitle:@"([^"]+)"', open(REPOSITORY + "/src/platform/mac/menus.m").read())) - {"Quit Swan", "Close"}
SHORTCUTS_OF_MACOS = ["command+h", "command+option+h", "command+m", "command+option+m", "command+control+f", "command+tab", "command+space", "command+option+escape",
                      "command+control+space", "command+shift+3", "command+shift+4", "command+control+q", "command+shift+q", "command+option+d", "command+`", "command+,",
                      "command+option+shift+escape"] + ["command+option+control+shift+" + key for key in "abcdefghijklmnopqrstuvwxyz0123456789"]
# How Swan can end too early, with what makes it do so and the limits of that run.
ENDINGS = [
    ("crash", {"do": "signal", "to": "swan", "name": "SEGV"}, {}),
    ("killed", {"do": "signal", "to": "swan", "name": "KILL"}, {}),
    ("unanswered", {"do": "close_tab"}, {}),
    ("memory", {"do": "settle", "least": 1}, {"memory": 10}),
    ("time", {"do": "settle", "least": 30}, {"seconds": 5}),
]


def holds(right, state):
    try:
        return right(state)
    except (AttributeError, IndexError, KeyError, TypeError):
        return False


def ending_of(project, message, limits):
    session = Session(project, **limits)

    try:
        session.start(["main.c"])
        session.do({"do": "type", "text": "x"})
        session.do(message)
        return "no failure"
    except Failed as failed:
        code = failed.failure["error"]["code"]

        return "a crash without its place" if code == "crash" and not failed.failure["at"] else code
    finally:
        session.close()


def use_everything(folder, failures, seen, inputs):
    """Runs the whole script. Returns its session, which is over by then."""
    session = Session(folder, languages=["c"], hang=30)

    def look():
        for event in session.events:
            seen.add(event["kind"])

    def run(message, answers, right):
        inputs.update([message["do"], message.get("what")], ["answer"] if answers else [])
        done = session.do(message, answers)
        look()

        if not done["ok"] and message.get("kind") != "never.comes":
            failures.append({"what": "input", "name": message, "why": done["error"]["message"]})
        elif right and not holds(right, {**(session.state or {}), "events": session.events}):
            failures.append({"what": "input", "name": message, "why": "it doesn't have the effect that it should"})

    try:
        session.start(["."])

        for message, answers, right in EVERYTHING:
            run(message, answers, right)

            if message.get("paths") == ["folder/inner.c", "main.c"]:
                for what in sorted(ANSWERS - {"listing"}):
                    run({"do": "get", "what": what, "to": session.run + "/answer." + what}, [], answered(what))

        session.do({"do": "quit"}, ["Save"])

        if "saved while quitting" not in open(session.project + "/notes.txt").read():
            failures.append({"what": "input", "name": "quit", "why": "the file wasn't saved"})

        inputs.update(["start", "quit"])
    except Failed as failed:
        failures.append({"what": "run", "name": failed.failure["error"]["code"], "why": failed.failure["error"]["message"]})
    finally:
        session.close()

    return session


def stays_inside(folder):
    """Nothing that a run does may reach macOS or the user. The inputs that would, in the real app, have to be refused, and nothing here tries one that isn't harmless."""
    session = Session(folder, languages=[])
    wrong = []
    outside = REPOSITORY + "/build/debug/outside-%d" % os.getpid()

    def refused(message, unless=""):
        done = session.do(message)

        if done["ok"]:
            wrong.append({"what": "outside", "name": message, "why": "a run may not reach macOS, but this was taken" + unless})

    try:
        session.start(["main.c"])
        session.do({"do": "get", "what": "menus"})
        names = [item["name"] for event in session.events if event["kind"] == "answer.menus" for item in event["menus"]]
        wrong += [{"what": "outside", "name": name, "why": "the menu doesn't have it any more"} for name in OF_MACOS if not any(full.endswith("> " + name) for full in names)]

        for name in names:
            if name.partition(" > ")[2] in OF_MACOS:
                refused({"do": "menu", "name": name}, ". If the item is Swan's own, leave it out of OF_MACOS in tests/debug/selftest.py")

        for key in SHORTCUTS_OF_MACOS + ["cmd+z", "option+k", "control+left", "control+up", "command+option+1", "command+option+="]:
            refused({"do": "key", "key": key}, ". If Swan uses this shortcut itself, leave it out of SHORTCUTS_OF_MACOS in tests/debug/selftest.py")

        for place in ({"x": 3000, "y": 400}, {"x": 20, "y": -15}):
            refused({"do": "click", **place})

        session.do({"do": "compose", "text": "ab"})
        refused({"do": "key", "key": "command+j"})

        recorded = [json.loads(line) for line in open(session.run + "/events.jsonl") if '"system.refused"' in line]
        calls = {event["call"] for event in recorded if event["kind"] == "system.refused"} - {"keyDown:", "interpretKeyEvents:"}
        wrong += [{"what": "outside", "name": call, "why": "only the stand-in stopped it, because the input wasn't refused before"} for call in calls]

        # Signal 0 only asks. A file there would be one of this test.
        for script in ("kill -0 %d" % os.getpid(), "echo x > '%s'" % outside, "echo x > /tmp/swan-debug-outside", "test -n \"$(pbpaste)\""):
            refused({"do": "shell", "run": script})

        # Without the walls it has to stop before it does anything.
        alone = subprocess.run([session.program + "/swan-debug", session.home, session.program, "0", "all", "15"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                               preexec_fn=lambda: os.dup2(1, 3), pass_fds=[3], env={"HOME": session.home, "CFFIXED_USER_HOME": session.home}, timeout=20)

        if alone.returncode != 2 or b"nothing keeps it" not in alone.stdout:
            wrong.append({"what": "outside", "name": "no walls", "why": "it ran without anything that keeps it from the rest of the computer"})
    except Failed as failed:
        wrong.append({"what": "outside", "name": failed.failure["error"]["code"], "why": failed.failure["error"]["message"]})
    finally:
        session.close()

        for path in (outside, "/tmp/swan-debug-outside"):
            if os.path.exists(path):
                os.unlink(path)

    return wrong


def leaves_the_rest_alone(folder):
    """A script can put a link in the place of a folder of the run, and Swan can name a process that isn't its own. Neither may be touched."""
    session = Session(folder, languages=[])
    decoy = session.run + "-decoy"
    write(decoy, "kept/a.txt", "not of the run\n")
    process = subprocess.Popen(["/bin/sleep", "60"])
    copies = set()
    wrong = []

    try:
        session.start(["main.c"])
        session.hear(json.dumps({"seq": 0, "kind": "process.started", "ok": True, "error": None, "process": 1, "pid": process.pid}).encode())
        # The same place as $HOME, but outside the walls, which would let a script do this too.
        os.rename(session.home, session.home + ".old")
        os.symlink(decoy, session.home)
        session.close()

        for _ in range(2):
            copy, lock = kept_copy(folder)
            copies.add(os.path.dirname(copy))
            shutil.rmtree(copy)
            os.symlink(decoy, copy)
            lock.close()

        # A worktree whose settings of Git are kept elsewhere, as some keep theirs.
        repository, tree = decoy + "-git", decoy + "-tree"
        shutil.copytree(folder, repository)
        shutil.move(repository + "/.git/config", decoy + "/kept/a.txt")
        os.symlink(decoy + "/kept/a.txt", repository + "/.git/config")
        settings = open(decoy + "/kept/a.txt").read()
        subprocess.run(["git", "-C", repository, "worktree", "add", "-q", tree], check=True)
        os.makedirs(tree + "/closed/inside")
        os.chmod(tree + "/closed", 0)
        os.symlink(repository + "/folder", tree + "/link")
        os.symlink(repository + "/folder", tree + "/closed_link")
        os.chmod(tree + "/link", 0o644, follow_symlinks=False)
        os.chmod(tree + "/closed_link", 0, follow_symlinks=False)
        mode = os.stat(repository + "/folder").st_mode
        copy, lock = kept_copy(tree)
        copies.add(os.path.dirname(copy))
        lock.close()

        if os.stat(repository + "/folder").st_mode != mode:
            wrong.append({"what": "outside", "name": "a folder behind a link", "why": "copying changed who may open it"})

        if open(decoy + "/kept/a.txt").read() != settings or git_is_lost(tree, copy):
            wrong.append({"what": "outside", "name": "the settings of Git", "why": "copying a worktree changed them, or its copy has none"})

        if os.listdir(decoy) != ["kept"] or os.listdir(decoy + "/kept") != ["a.txt"]:
            wrong.append({"what": "outside", "name": "a folder behind a link", "why": "cleaning up or copying went into it"})

        if process.poll() is not None:
            wrong.append({"what": "outside", "name": "a process of someone else", "why": "it was stopped with the run"})
    except (Failed, OSError) as error:
        wrong.append({"what": "outside", "name": "links", "why": str(error)})
    finally:
        process.kill()
        process.wait()

        for made in [decoy, decoy + "-git", decoy + "-tree", *copies]:
            remove(made)

            if os.path.lexists(made):
                wrong.append({"what": "outside", "name": made, "why": "it can't be removed"})

    return wrong


def report(failures, log, session):
    for failure in failures:
        log.add("check.failed", {"code": "incomplete", "message": failure["why"]}, show=True, check="self-test", target=failure["name"], what=failure["what"], log=session.run + "/events.jsonl")

    return failures


def selftest(folder, log):
    failures, seen, functions, inputs = [], set(), set(), set()
    wrong = lambda what, names, why: failures.extend({"what": what, "name": name, "why": why} for name in sorted(names))

    with concurrent.futures.ThreadPoolExecutor(2) as pool:
        make_project(folder)
        build(REPOSITORY, CHECKED)
        endings = [(code, pool.submit(ending_of, folder, message, limits)) for code, message, limits in ENDINGS]
        inside = [pool.submit(stays_inside, folder), pool.submit(leaves_the_rest_alone, folder)]
        session = use_everything(folder, failures, seen, inputs)
        failures += [failure for one in inside for failure in one.result()]

        for code, found in endings:
            if found.result() != code:
                failures.append({"what": "ending", "name": code, "why": "it was reported as: %s" % found.result()})

    if any(failure["what"] == "run" for failure in failures):
        return report(failures, log, session), {"log": session.run + "/events.jsonl"}

    # What the program recorded by itself, such as the calls of the Mac code.
    for line in open(session.run + "/events.jsonl"):
        event = json.loads(line)
        seen.add(event["kind"])

        if event["kind"] == "app.call":
            functions.add(event["function"])

    for what, name, why in missing(session.program + "/not_recorded"):
        failures.append({"what": what, "name": name, "why": why})

    wrong("app function", set(open(session.program + "/app").read().split()) - functions, "no input leads to it, so add one to EVERYTHING in tests/debug/selftest.py")
    hidden = set(open(session.program + "/hidden").read().splitlines())
    wrong("state", hidden - set(HIDDEN_STATE), "it is inside a function, so nothing describes it. Move it out, or say in HIDDEN_STATE in tests/debug/selftest.py why nobody needs it")
    wrong("state", set(HIDDEN_STATE) - hidden, "it is gone, so its reason can go too")
    elsewhere = {"system.refused", "run.failed", "run.replayed", "run.left_out", "run.result", "state.full"} | {kind for kind in KINDS if kind.startswith("check.")}
    wrong("event", KINDS - seen - set(NEVER_SEEN) - elsewhere, "no input leads to it, so add one to EVERYTHING in tests/debug/selftest.py, or say in NEVER_SEEN why not")
    wrong("event", seen - TOLD - KINDS, "docs/internals/debugging.md doesn't have it")
    wrong("event", set(NEVER_SEEN) & seen, "it was seen, so its reason can go")
    wrong("input", (INPUTS | ANSWERS) - inputs, "nothing here uses it, so add it to EVERYTHING in tests/debug/selftest.py")

    return report(failures, log, session), {"events": len(seen), "app_functions": len(functions), "inputs": len(INPUTS), "log": session.run + "/events.jsonl"}
