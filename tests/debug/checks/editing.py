"""Typing, saving, undo, the clipboard and recovery, against the same edits of the bytes."""

import os, re, shlex

from checker import place_now
from checks.colors import compare_colors
from project import character_start, text_of

WORDS = ["value", " ", "x", "\u4e2d\u6587", "\U0001f44d", "e\u0301", "; ", "-", "word word "]


def check_editing(checker):
    """Edits like a person, and does the same to the bytes of the file."""
    for name in checker.files:
        # Saving may not change who can read or run it.
        checker.do({"do": "shell", "run": "chmod 751 " + shlex.quote(name)})

        if not checker.open(name):
            continue

        checker.about = ("editing", name)

        original = checker.disk(name)
        text = text_of(original)
        first = text
        places = []
        starts = [0, len(text) // 2, len(text)] + [checker.random.randrange(len(text) + 1) for _ in range(3)]

        for i, start in enumerate(starts):
            start = character_start(text, min(start, len(text)))
            end = character_start(text, min(len(text), start + checker.random.choice([0, 0, 3, 200]))) if i > 2 else start
            keys = checker.random.sample(WORDS, 3)

            if start and end == start and (text[start - 1:start].isalnum() or text[start:start + 1].isalnum()):
                keys = ["value", " ", "x"]

            checker.do({"do": "select", "start": start, "end": end, "settle": False})
            steps = checker.state["editor"]["undo_steps"]
            checker.do({"do": "type", "text": "".join(keys)})
            places += [[start, end]] + [None] * (checker.state["editor"]["undo_steps"] - steps - 1)
            text = text[:start] + "".join(keys).encode() + text[end:]

        checker.compare(text, checker.bytes_of("text"), against="the same edits of the bytes")

        if checker.language(name):
            compare_colors(checker, name, "after typing")

        checker.about = ("saving", name)
        checker.do({"do": "command", "name": "save"})
        checker.compare(original[:len(original) - len(text_of(original))] + text, checker.disk(name), against="the same edits of the bytes")
        checker.about = ("saving", name + ", and what it leaves")
        tab = next(tab for tab in checker.state["tabs"] if tab["current"])
        checker.compare({"mode": "751", "modified": False}, {"mode": "%o" % (os.stat(checker.path(name)).st_mode & 0o777), "modified": tab["modified"]}, against="the file before it was saved")
        checker.about = ("undo", name)
        found = []

        while checker.state["editor"]["undo_steps"]:
            checker.do({"do": "command", "name": "undo", "settle": False})
            found.insert(0, place_now(checker))

        checker.compare(first, checker.bytes_of("text"), against="the file before the edits")
        checker.about = ("undo", name + ", with the cursor")
        known = [i for i, place in enumerate(places) if place]
        checker.compare([places[i] for i in known], [found[i] for i in known if i < len(found)], against="where each edit began")

        while checker.state["editor"]["redo_steps"]:
            checker.do({"do": "command", "name": "redo", "settle": False})

        checker.about = ("redo", name)
        checker.compare(text, checker.bytes_of("text"), against="the same edits of the bytes")
        checker.about = ("clipboard", name)
        checker.do({"do": "command", "name": "select_all", "settle": False})
        checker.do({"do": "command", "name": "copy", "settle": False})
        kept = re.sub("\ufffd+", "\ufffd", re.sub("[\udc80-\udcff]", "\ufffd", text.decode("utf-8", "surrogateescape")))
        checker.compare(kept.encode(), re.sub("\ufffd+", "\ufffd", checker.bytes_of("clipboard").decode()).encode(), against="the text, with a sign for what isn't UTF-8")

        if checker.language(name):
            # A quote that is too many turns the rest of the file into something else, which can take a parser minutes.
            for quote in b"\"", b"'", b"`":
                start = text.find(quote) + 1
                checker.do({"do": "select", "start": start, "settle": False})
                checker.do({"do": "type", "text": quote.decode(), "settle": False})

                if not checker.do({"do": "command", "name": "undo", "seconds": 20})["settled"]:
                    break

            compare_colors(checker, name, "after a typo that was undone")

        checker.do({"do": "select", "start": 0})
        checker.write_back(name, original)


def check_recovery(checker):
    """Text that wasn't saved, after a crash."""
    for name in checker.files[:2]:
        checker.about = ("recovery", name)

        if not checker.open(name):
            continue

        text = text_of(checker.disk(name))
        checker.do({"do": "select", "start": 0})
        checker.do({"do": "type", "text": "not saved "})
        expected = b"not saved " + text

        for _ in range(40):
            if any(tab["current"] and tab["recovery_current"] for tab in checker.state["tabs"]):
                break

            checker.do({"do": "settle", "least": 0.5})
        else:
            checker.result("failed", expected="a recovery file", found=None, reason="it was not written within 20 seconds")
            continue

        checker.do({"do": "kill"}, ["Restore"])
        checker.compare(expected, checker.bytes_of("text") if checker.state["tabs"] else b"", against="what was typed before the crash")
        checker.about = ("recovery", name + ", with its file")
        checker.compare([[checker.path(name), True]], [[tab["path"], tab["modified"]] for tab in checker.state["tabs"] if tab["current"]], against="the file before the crash")

        while checker.state["tabs"]:
            count = len(checker.state["tabs"])
            checker.do({"do": "close_tab"}, ["Don\u2019t Save"] if any(tab["current"] and tab["modified"] for tab in checker.state["tabs"]) else [])

            if len(checker.state["tabs"]) == count:
                break

        checker.do({"do": "restart", "paths": ["."]})
