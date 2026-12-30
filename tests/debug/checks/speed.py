"""What the main thread does in one go, against a budget."""

import bisect, json, re
from urllib.parse import quote

from checks.search import queries_for
from checks.server import position_in
from project import character_start, MB
from session import languages_of

# What the main thread may do in one go, in instructions, as they hardly vary on a busy computer and time does. It is
# about one frame of a 60 Hz screen on an M4. A file has to be read as well when it opens.
TURN = 400_000_000
TURN_FOR_BYTE = 150
# What the list of changes may take in the background, which nothing else waits for.
LIST = 4_000_000_000
LIST_FOR_FILE = 2_000_000


class Measured:
    """How much each thing took, in as many runs of Swan as needed: the first use of a font or an icon costs the system
    more than Swan, and not every time."""

    def __init__(self):
        self.rows = {}

    def add(self, what, name, used, budget, done, **more):
        row = {"what": what, "name": name, "used": used, "budget": budget, "more": {
            "where": {"function": done["longest_block"]}, "main_cpu_ms": done["longest_block_cpu_ms"], "ran_ms": done["ms"], "settled": done["settled"],
            "all_instructions": done["all_instructions"], "memory_mb": done["memory_mb"], "peak_memory_mb": done["peak_memory_mb"], **more}}

        if what not in self.rows or used < self.rows[what]["used"]:
            self.rows[what] = row

    def too_much(self):
        return [row for row in self.rows.values() if row["used"] > row["budget"]]


def measure(checker, what, message, answers=(), budget=TURN):
    done = checker.do(message, answers)
    checker.measured.add(what, "main_instructions", done["longest_block_instructions"], budget, done)

    return done


def check_speed(checker):
    checker.measured = Measured()
    measure_everything(checker)

    if checker.measured.too_much():
        checker.living.close()
        checker.living = None
        measure_everything(checker)

    for row in checker.measured.rows.values():
        good = row["used"] <= row["budget"]
        checker.about = ("speed", row["what"])
        checker.result("passed" if good else "failed", expected={row["name"] + "_at_most": row["budget"]}, found={row["name"]: row["used"]},
                       reason=None if good else "it takes too much of the main thread in one go" if row["name"] == "main_instructions" else "it takes too much", **row["more"])


def measure_everything(checker):
    """How long the main thread is busy in one go, as that is when Swan doesn't react."""
    measure(checker, "scroll the sidebar", {"do": "scroll", "y": 200})

    if checker.shared.in_git:
        done = measure(checker, "the list of changes", {"do": "action", "name": "git: show changes", "seconds": 120})
        count = len(checker.git("status", "--porcelain", "--untracked-files=all").splitlines())
        checker.measured.add("the list of changes, in the background", "all_instructions", done["all_instructions"] if done["settled"] else float("inf"),
                             LIST + LIST_FOR_FILE * count, done, files=count)

    for name in list(dict.fromkeys(checker.shared.largest + checker.files))[:5]:
        text = checker.disk(name)
        measure(checker, "open " + name, {"do": "open", "path": name}, budget=TURN + TURN_FOR_BYTE * len(text))

        if not checker.has_opened(name):
            continue

        measure(checker, "go to the end of " + name, {"do": "command", "name": "document_end"})
        editor = checker.get("state")["editor"]
        checker.do({"do": "move", "x": editor["x"] + editor["width"] / 2, "y": editor["y"] + editor["height"] / 2})
        measure(checker, "scroll in " + name, {"do": "scroll", "y": -900})
        checker.do({"do": "leave"})
        checker.do({"do": "select", "start": character_start(text, len(text) // 2)})
        measure(checker, "type in " + name, {"do": "type", "text": "one two"})
        measure(checker, "select all of " + name, {"do": "command", "name": "select_all"})
        checker.do({"do": "command", "name": "document_start"})
        checker.do({"do": "command", "name": "find"})

        for query in queries_for(checker, text):
            checker.do({"do": "command", "name": "select_all"})
            measure(checker, "search %s in %s" % (json.dumps(query, ensure_ascii=False), name), {"do": "type", "text": query})

        checker.do({"do": "command", "name": "cancel"})
        checker.do({"do": "command", "name": "cancel"})
        measure_server(checker, name, text)
        checker.do({"do": "close_tab"}, ["Don\u2019t Save"])


def measure_server(checker, name, text, problem_count=5000, place_count=20000):
    """As much as a server can answer: problems all over the file, and a name with uses in very many places."""
    state = checker.get("state")

    # The server itself takes gigabytes for more text than this.
    if not text.isascii() or len(text) > 2 * MB or not languages_of(checker.options["source"]).get(checker.shared.language(name), {}).get("server"):
        return

    if not state["server"] or not state["server"]["ready"]:
        checker.about = ("speed", "problems and uses in " + name)
        checker.result("not_tested", reason="its language server isn't there or isn't ready")
        return

    uri = state["server"]["uri"]
    starts = [0] + [match.end() for match in re.finditer(b"\n", text)]
    problems = []

    for i in range(problem_count):
        offset = len(text) * i // problem_count
        line = bisect.bisect_right(starts, offset) - 1
        place = {"line": line, "character": offset - starts[line]}
        problems.append({"range": {"start": place, "end": place}, "severity": 2, "message": "problem %d" % i})

    measure(checker, "%d problems in %s" % (problem_count, name), {"do": "say", "method": "textDocument/publishDiagnostics", "params": {"uri": uri, "diagnostics": problems}})
    word = re.search(rb"\b[A-Za-z_]\w{3,}", text)

    if not word:
        return

    checker.about = ("speed", "uses of a name in " + name)

    at = position_in(text, word.start())
    itself = {"uri": uri, "range": {"start": at, "end": {**at, "character": at["character"] + len(word.group())}}}
    places = [itself]
    others = list(checker.shared.same_language(name, place_count // 20))

    for other in others:
        with open(checker.path(other), "rb") as file:
            lines = file.read().count(b"\n")

        for line in range(0, lines, max(1, lines * len(others) // place_count)):
            places.append({"uri": "file://" + quote(checker.path(other)), "range": {"start": {"line": line, "character": 0}, "end": {"line": line, "character": 1}}})

    places = places[:place_count]
    checker.do({"do": "stand_in", "method": "textDocument/definition", "result": [itself]})
    checker.do({"do": "stand_in", "method": "textDocument/references", "result": places})
    checker.do({"do": "select", "start": word.start() + 1})
    done = checker.do({"do": "command", "name": "define"})
    listing = checker.get("state")["listing"]
    checker.do({"do": "stand_in", "method": "textDocument/definition"})
    checker.do({"do": "stand_in", "method": "textDocument/references"})

    if listing:
        checker.measured.add("%d uses of a name in %s" % (len(places), name), "main_instructions", done["longest_block_instructions"], TURN, done)
        checker.do({"do": "close_tab"})
    else:
        checker.result("not_tested", reason="Swan showed no list of uses, which not every server offers")
