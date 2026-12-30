"""The sidebar, against the disk and Git."""

import os, unicodedata

from project import HIDDEN, names_in


def composed(text):
    return unicodedata.normalize("NFC", text)


def git_states(checker, folder):
    """Of all that is in the folder, which can be a part of a repository."""
    states = {}
    prefix = composed(checker.git_in(folder, "rev-parse", "--show-prefix").decode("utf-8", "surrogateescape").rstrip("\n"))
    order = ["same", "new", "changed", "conflict"]

    for entry in checker.git_in(folder, "status", "--porcelain=v2", "-z", "--untracked-files=all", "--no-renames", "--ignore-submodules=dirty", "--", ".").split(b"\0"):
        entry = entry.decode("utf-8", "surrogateescape")

        if entry[:1] == "?":
            state, name = "new", entry[2:]
        elif entry[:1] == "u":
            state, name = "conflict", entry.split(" ", 10)[10]
        elif entry[:1] == "1" and entry[2:4] != "AD":
            state, name = "new" if "A" in entry[2:4] else "changed", entry.split(" ", 8)[8]
        else:
            continue

        name = composed(name).rstrip("/")
        name = name[len(prefix):] if name.startswith(prefix) else ""

        while name:
            states[name] = max(states.get(name, "same"), state, key=order.index)
            name = name.rpartition("/")[0]

    return states


def rows_on_disk(folder, opened, inside=""):
    entries = [entry for entry in os.scandir(os.path.join(folder, inside)) if entry.name not in HIDDEN]

    # Swan doesn't make two letters of one, such as ss of \u00df, or i with a dot of \u0130.
    fold = lambda name: "".join(next((one for one in (letter.casefold(), letter.lower()) if len(one) == 1), letter) for letter in name)

    for entry in sorted(entries, key=lambda entry: (not entry.is_dir(), fold(entry.name), entry.name)):
        name = os.path.join(inside, entry.name)
        yield {"path": name, "folder": entry.is_dir(), "open": name in opened}

        if name in opened:
            yield from rows_on_disk(folder, opened, name)


def by_repository(checker, rows):
    """The rows that have to be asked about in each folder, because Git doesn't look into a link or another repository."""
    apart = [""] + [row["path"] for row in rows if row["open"] and (os.path.islink(checker.path(row["path"])) or os.path.lexists(checker.path(row["path"]) + "/.git"))]
    groups = {folder: [] for folder in apart}

    for row in rows:
        groups[max((folder for folder in apart if not folder or row["path"].startswith(folder + "/")), key=len)].append(row["path"])

    return groups


def tell_git(checker, rows):
    """What Git says about each row, and whether it ignores it."""
    states, ignored = {}, set()

    for folder, paths in by_repository(checker, rows).items():
        inside = {path[len(folder) + 1 if folder else 0:]: path for path in paths}

        if folder in ignored:
            states.update(dict.fromkeys(paths, "same"))
            ignored.update(paths)
            continue

        known = git_states(checker, folder)
        states.update({path: known.get(composed(name), "same") for name, path in inside.items()})
        answer = checker.git_in(folder, "check-ignore", "-z", "--stdin", data="\0".join("./" + name for name in inside).encode("utf-8", "surrogateescape"))
        ignored.update(inside[name[2:]] for name in names_in(answer))

    return states, ignored


def watch_rows(checker):
    checker.watch(["", ".git/index", ".git/HEAD"] + [row["path"] for row in checker.state["rows"]])


def compare_rows(checker, what):
    checker.about = (checker.name, what)
    rows = checker.state["rows"]
    watch_rows(checker)
    opened = {row["path"] for row in rows if row["open"]}
    expected = list(rows_on_disk(checker.project, opened))
    checker.compare(expected, [{name: row[name] for name in ("path", "folder", "open")} for row in rows], against="the disk")

    states, ignored = tell_git(checker, rows)
    checker.compare(states, {row["path"]: row["git"] for row in rows}, against="git status", coloured=sum(row["git"] != "same" for row in rows))
    checker.compare({row["path"]: row["path"] in ignored for row in rows}, {row["path"]: row["ignored"] for row in rows}, against="git check-ignore", ignored=len(ignored))


def check_sidebar(checker):
    compare_rows(checker, "when the project opens")
    changed = sorted({os.path.dirname(name) for name in checker.shared.changed[:3]} - {""})
    folders = [row["path"] for row in checker.state["rows"] if row["folder"]]
    checker.random.shuffle(folders)

    for folder in (changed + folders)[:4]:
        parts = folder.split("/")

        for i in range(1, len(parts) + 1):
            part = "/".join(parts[:i])

            if any(row["path"] == part and not row["open"] for row in checker.state["rows"]):
                checker.do({"do": "click", "row": part})

    if folders:
        compare_rows(checker, "after folders were clicked")


def check_outside_changes(checker):
    """What another program does to the files while Swan is open."""
    checker.do({"do": "write", "path": "swan-debug/ny é.txt", "text": "one\n"})
    compare_rows(checker, "after another program made a file")
    checker.do({"do": "click", "row": "swan-debug"})
    checker.do({"do": "write", "path": "swan-debug/second.txt", "text": "one\n"})
    compare_rows(checker, "after it made one in an open folder")
    checker.do({"do": "open", "path": "swan-debug/second.txt"})
    checker.do({"do": "write", "path": "swan-debug/second.txt", "text": "one\ntwo\n"})
    checker.about = ("outside changes", "the text of an open file that changed")
    checker.compare(b"one\ntwo\n", checker.bytes_of("text"), against="the disk")
    checker.do({"do": "shell", "run": "mv swan-debug/second.txt swan-debug/third.txt"})
    compare_rows(checker, "after it renamed the file")
    checker.do({"do": "shell", "run": "rm -r swan-debug"})
    compare_rows(checker, "after it deleted the folder")


def check_file_actions(checker):
    """The same by hand: a new file, undo and redo, another name, and delete."""
    before = set(os.listdir(checker.project))

    def compare_new(what, expected):
        checker.about = ("file actions", what)
        checker.compare(expected, sorted(set(os.listdir(checker.project)) - before), against="the disk")
        compare_rows(checker, "after " + what)

    checker.do({"do": "action", "name": "sidebar: new file"})
    checker.do({"do": "type", "text": "swan-debug.txt\n"})
    compare_new("a new file", ["swan-debug.txt"])
    checker.do({"do": "action", "name": "sidebar: undo"})
    compare_new("undo", [])
    checker.do({"do": "action", "name": "sidebar: redo"})
    compare_new("redo", ["swan-debug.txt"])
    checker.do({"do": "right_click", "row": "swan-debug.txt"})
    checker.do({"do": "click", "on": "Rename"})
    checker.do({"do": "command", "name": "select_all"})
    checker.do({"do": "type", "text": "swan-debug-2.txt\n"})
    compare_new("another name", ["swan-debug-2.txt"])
    checker.do({"do": "right_click", "row": "swan-debug-2.txt"})
    checker.do({"do": "click", "on": "Delete"}, ["Delete"])
    compare_new("delete", [])
