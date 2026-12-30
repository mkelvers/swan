"""Problems, descriptions, definitions, uses and suggestions, against the language server itself."""

import collections, html, os, re
from urllib.parse import unquote

from checker import place_now
from checks.drawing import ASCII, whole_lines
from project import columns_of


def offsets_of(text, position):
    """A place from the server, which counts UTF-16 units."""
    lines = text.split(b"\n")
    before = sum(len(line) + 1 for line in lines[:position["line"]])
    line = lines[position["line"]].decode("utf-8", "replace") if position["line"] < len(lines) else ""

    return before + len(line.encode("utf-16-le")[:position["character"] * 2].decode("utf-16-le", "replace").encode())


def position_in(text, offset):
    start = text.rfind(b"\n", 0, offset) + 1

    return {"line": text.count(b"\n", 0, offset), "character": len(text[start:offset].decode("utf-8", "replace").encode("utf-16-le")) // 2}


def ask_directly(checker, method, name, text, offset, **more):
    uri = checker.state["server"]["uri"]
    checker.do({"do": "ask", "method": method, "params": {"textDocument": {"uri": uri}, "position": position_in(text, offset), **more}})
    event = next((event for event in checker.session.events if event["kind"] == "server.answered"), None)

    return event and event.get("result")


def words_in(text):
    return re.findall(r"\w+", text)


def contents_of(hover):
    contents = (hover or {}).get("contents")
    parts = contents if isinstance(contents, list) else [contents]

    return "\n".join(part.get("value", "") if isinstance(part, dict) else part or "" for part in parts)


def check_server(checker):
    languages = {}

    for name in checker.files:
        languages.setdefault(checker.language(name), name)

    for language, name in languages.items():
        wanted = language and checker.shared.languages[language]["server"]

        if not wanted:
            continue

        checker.about = ("server", "%s for %s" % (wanted, name))

        if language not in checker.options["languages"]:
            checker.result("not_tested", reason="its language isn't set up")
            continue

        if not checker.open(name):
            continue

        checker.about = ("server", "%s for %s" % (wanted, name))
        server = checker.state["server"]
        # The one of the last file goes on while nothing takes its place.
        server = server if server and unquote(server["uri"] or "").endswith("/" + name) else None
        status = "not started" if not server else "running" if server["ready"] else "starting" if server["running"] else "stopped"

        if status == "not started" and language in checker.options.get("without_server", []):
            checker.result("not_tested", reason="the server isn't installed here: just debug install --languages %s" % language)
            continue

        started = [event for event in checker.session.log.servers if event["kind"].startswith("process.")]
        checker.compare("running", status, against="the process and its first answer", starts=server and server["starts"], notices=checker.state["notices"],
                        process=started[-1]["error"] if started else None)

        if status == "running":
            compare_answers(checker, name)
            checker.open(name)
            compare_damaged(checker, name)


def compare_problems(checker, target):
    """Returns those that Swan has, or None if the server says nothing about them."""
    uri = checker.state["server"]["uri"]
    checker.do({"do": "settle", "least": 1})
    text = checker.bytes_of("text")
    problems = checker.get("problems")["problems"]
    said = checker.session.diagnostics.get(uri)
    checker.about = ("problems", target)

    if said is None:  # Others wait until they are asked.
        checker.do({"do": "ask", "method": "textDocument/diagnostic", "params": {"textDocument": {"uri": uri}}})
        answer = next((event for event in checker.session.events if event["kind"] == "server.answered"), {})
        said = (answer.get("result") or {}).get("items")

    if said is None:
        checker.result("not_tested", reason="the server has no answer about problems")
        return problems

    names = {1: "error", 2: "warning", 3: "information", 4: "hint"}
    expected = sorted([*(offsets_of(text, item["range"][side]) for side in ("start", "end")), names[item.get("severity", 1)], item["message"].strip()] for item in said)
    found = sorted([item["start"]["offset"], item["end"]["offset"], item["severity"], item["message"].strip()] for item in problems)

    if expected or found:
        checker.compare(expected, found, against="what the server sent")

    if expected:
        compare_underlines(checker, target, text, [item[:2] for item in expected])

    return problems


def compare_underlines(checker, target, text, places):
    checker.do({"do": "select", "start": places[0][0]})
    screen, editor = checker.get("screen"), checker.state["editor"]
    cell, left, right = editor["cell_width"], editor["text_x"], editor["x"] + editor["width"]
    in_sight = lambda column: left <= left + column * cell - editor["scroll_x"] and left + (column + 1) * cell - editor["scroll_x"] <= right
    waves = {}

    for box in screen["boxes"]:
        if box["height"] == 1 and box["width"] < 1:
            line = int((box["y"] - editor["first_line_y"]) / editor["line_height"]) + 1
            waves.setdefault(line, set()).add(int((box["x"] - left + editor["scroll_x"]) / cell + 0.01))

    expected, found = {}, {}

    for line, start, end, _ in whole_lines(checker, text):
        if ASCII.fullmatch(text, start, end):
            columns = columns_of(text[start:end], editor["tab_width"])
            wanted = set()

            for first, last in places:
                if first <= end and last >= start and not (first < start and last == start) and not (first < start and start == end):
                    one, other = columns[max(first, start) - start], columns[min(last, end) - start]
                    wanted.update(range(one, max(other, one + 1)))

            expected[line + 1] = sorted(filter(in_sight, wanted))
            found[line + 1] = sorted(filter(in_sight, waves.get(line + 1, ())))

    checker.about = ("underlines", target)

    if any(expected.values()) or any(found.values()):
        checker.compare(expected, found, against="what the server sent", where={"offset": places[0][0]})


def compare_damaged(checker, name):
    """A file without problems shows nothing about them, so this one gets some."""
    text = checker.bytes_of("text")
    line = checker.random.choice([match.end() for match in re.finditer(rb"^|\n", text)][:200])
    checker.do({"do": "select", "start": line})
    uri = checker.state["server"]["uri"]
    before = checker.session.diagnostics.get(uri)
    checker.do({"do": "type", "text": "swan debug )( \n"})

    for _ in range(10):
        checker.do({"do": "settle", "least": 0.5})

        if checker.session.diagnostics.get(uri) is not before:
            break

    target = name + ", damaged"

    if compare_problems(checker, target) == []:
        checker.about = ("problems", target)
        checker.result("not_tested", reason="the server finds nothing wrong with it")

    checker.do({"do": "close_tab"}, ["Don\u2019t Save"])


def compare_answers(checker, name):
    text = checker.bytes_of("text")
    problems = compare_problems(checker, name)
    names = [match for match in re.finditer(rb"\b[A-Za-z_][A-Za-z0-9_]{3,}\b", text)]
    checker.random.shuffle(names)
    asked = 0

    for match in names[:40]:
        offset = match.start() + 1
        hover = ask_directly(checker, "textDocument/hover", name, text, offset)

        if not hover or not words_in(contents_of(hover)):
            continue

        checker.do({"do": "select", "start": offset, "settle": False})
        checker.do({"do": "command", "name": "describe"})
        popup = checker.state["popup"]
        where = {"offset": offset, "text": match.group().decode()}
        checker.about = ("information", name)
        on_problem = any(item["start"]["offset"] <= offset <= item["end"]["offset"] for item in problems)
        found = words_in(popup["text"]) if popup else []
        expected = words_in(html.unescape(re.sub(r"\]\([^)]*\)|^```.*$", "", contents_of(hover), flags=re.M)))
        # Swan puts the declaration first, and problems in front of it all.
        extra = collections.Counter(found) - collections.Counter(expected) if on_problem else None
        checker.compare(sorted(expected), sorted((collections.Counter(found) - extra).elements()) if extra else sorted(found), against="the server, asked directly", where=where)
        checker.do({"do": "command", "name": "cancel", "settle": False})
        compare_definition(checker, name, text, offset, where)
        asked += 1

        if asked == 3:
            break

    if not asked:
        checker.about = ("information", name)
        checker.result("not_tested", reason="the server describes none of %d names" % len(names[:40]))

    checker.open(name)
    checker.about = ("suggestions", name)

    if not names:
        return checker.result("not_tested", reason="the file has no names")

    if not checker.session.offered.get("completionProvider"):
        return checker.result("not_tested", reason="the server doesn't offer any to Swan")

    for match in names[:10]:
        end = match.start() + 2
        listed = ask_directly(checker, "textDocument/completion", name, text, end, context={"triggerKind": 1})
        items = (listed.get("items") if isinstance(listed, dict) else listed) or []

        if items:
            break
    else:
        return checker.result("not_tested", reason="the server suggests nothing at %d places" % len(names[:10]))

    checker.do({"do": "select", "start": end, "settle": False})
    checker.do({"do": "command", "name": "suggest"})
    found = checker.get("suggestions")["suggestions"]
    checker.compare(sorted(item["label"].strip() for item in items), sorted(label.strip() for label in found), against="the server, asked directly", where={"offset": end})

    # Those that begin with what is there come first, in the order of the server.
    typed = text[match.start():end].decode()
    fitting = [item for item in items if item.get("filterText", item["label"]).strip(" \"'").startswith(typed)]
    fitting.sort(key=lambda item: item.get("sortText", item["label"]))
    shown_ones = checker.state["suggestion_list"]
    count = min(len(fitting), 20)
    checker.compare([item["label"].strip() for item in fitting[:count]], [label.strip() for label in shown_ones["labels"][:count]], against="the server, asked directly", where={"offset": end, "text": typed})
    checker.compare(True, len(fitting) <= shown_ones["count"] <= len(items), against="the server, asked directly", where={"offset": end, "text": typed}, listed=shown_ones["count"], fitting=len(fitting))
    checker.do({"do": "command", "name": "cancel"})


def compare_definition(checker, name, text, offset, where):
    target = ask_directly(checker, "textDocument/definition", name, text, offset)
    target = target[0] if isinstance(target, list) and target else target
    checker.about = ("definition", name)

    if not target:
        return checker.result("not_tested", reason="the server knows no definition of %s" % where["text"])

    uri, span = target.get("uri") or target.get("targetUri"), target.get("range") or target.get("targetSelectionRange")

    here, line = checker.state["server"]["uri"], position_in(text, offset)["line"]
    uses, all_places = (ask_directly(checker, "textDocument/references", name, text, offset, context={"includeDeclaration": also}) or [] for also in (False, True))
    declared = [place for place in all_places if place not in uses and place["uri"] == here]

    # At the definition or a declaration, Swan lists the uses instead.
    if (uri == here and span["start"]["line"] == line) or any(offsets_of(text, place["range"]["start"]) <= offset <= offsets_of(text, place["range"]["end"]) for place in declared):
        return compare_uses(checker, name, offset, where, uses)

    checker.do({"do": "select", "start": offset, "settle": False})
    checker.do({"do": "command", "name": "define"})
    tab = next(tab for tab in checker.state["tabs"] if tab["current"])
    path = os.path.realpath(unquote(uri[7:]))
    start = offsets_of(checker.bytes_of("text"), span["start"])
    checker.compare([path, start], [os.path.realpath(tab["path"] or ""), place_now(checker)[0]],
                    against="the server, asked directly", where=where)
    checker.do({"do": "command", "name": "go_back"})

    return None


def compare_uses(checker, name, offset, where, places):
    checker.about = ("uses", name)
    path_of = lambda uri: os.path.relpath(os.path.realpath(unquote(uri[7:])), checker.project)
    expected = sorted({(path_of(place["uri"]), place["range"]["start"]["line"] + 1) for place in places})

    if len(expected) < 1:
        return checker.result("not_tested", reason="the server knows no other use of %s" % where["text"])

    checker.do({"do": "select", "start": offset, "settle": False})
    checker.do({"do": "command", "name": "define"})
    listing = (checker.get("listing") or {}).get("listing")

    found, path = set(), None

    for line in listing["lines"] if listing else ():
        path = line["text"] if line["file"] else path

        if line["use"]:
            found.add((path, line["number"]))

    # Swan can know more uses, as it also looks through the project.
    checker.compare(expected, [place for place in expected if place in found], against="the server, asked directly", where=where, listed=len(found))
    checker.open(name)

    return None
