"""What is drawn, against the text and the pixels."""

import collections, json, os, re, unicodedata

from checker import place_line
from checks.colors import kinds_by_byte
from checks.sidebar import tell_git, watch_rows
from project import character_start, columns_of, MB, shown

ASCII = re.compile(rb"[\t -~]*")  # Only of these is it known in which column each of them has to be.


def visible_lines(checker, text):
    editor = checker.state["editor"]
    first = max(0, int((editor["y"] - editor["first_line_y"]) / editor["line_height"]))
    last = first + int(editor["height"] / editor["line_height"]) + 1
    start, line = 0, 0

    while line < first:
        start = text.index(b"\n", start) + 1
        line += 1

    while line <= last:
        end = text.find(b"\n", start)
        stop = len(text) if end < 0 else end
        yield line, start, stop - 1 if end >= 0 and stop > start and text[stop - 1:stop] == b"\r" else stop

        if end < 0:
            return

        start = end + 1
        line += 1


def whole_lines(checker, text):
    """Those that aren't cut at the top or the bottom, with where they are."""
    editor = checker.state["editor"]

    for line, start, end in visible_lines(checker, text):
        y = editor["first_line_y"] + line * editor["line_height"]

        if y >= editor["y"] and y + editor["line_height"] <= checker.state["height"]:
            yield line, start, end, y


def check_drawing(checker):
    checker.do({"do": "resize", "width": 1728, "height": 1084})  # A full screen has the most to draw.

    for name in checker.files:
        if not checker.open(name):
            continue

        text = checker.bytes_of("text")
        frames = []

        for at in dict.fromkeys([0, len(text) // 2, len(text)]):
            at = character_start(text, at)
            checker.do({"do": "select", "start": at})
            screen = compare_cursor(checker, name, text, at)
            compare_drawn(checker, screen, name, text)
            compare_numbers(checker, screen, name, text)
            frames.append((place_line(checker), screen["kinds"], drawn_colors(checker, screen, text)))

        # Only now, because Swan parses all short code to answer this, also what the frames would have waited for.
        colors = checker.get("colors") if len(text) <= 2 * MB else {}

        if colors.get("status") == "parsed":
            compare_text_colors(checker, name, frames, kinds_by_byte(colors["kinds"], len(text)))

        compare_selection(checker, name, text)


def cells_of(items, editor):
    """The letter and the colour in each column."""
    cells = {}

    for item in items:
        start = round((item["x"] - editor["text_x"] + editor["scroll_x"]) / editor["cell_width"])
        cells.update((start + i, (letter, item["color"])) for i, letter in enumerate(item["text"]) if not letter.isspace())

    return cells


def in_columns(part, items, editor, first, last):
    """The line as it should be and as it is drawn, with spaces between."""
    wanted = {column: (chr(byte),) for byte, column in zip(part, columns_of(part, editor["tab_width"])) if byte not in b"\t "}

    return tuple("".join(cells.get(i, " ")[0] for i in range(first, last)).rstrip() for cells in (wanted, cells_of(items, editor)))


def texts_by_line(screen, editor):
    """Without the line numbers. The edge can cut the first character of a line that is scrolled."""
    rows = collections.defaultdict(list)

    for item in screen["texts"]:
        if item["x"] > editor["text_x"] - 2 * editor["cell_width"]:
            rows[round(item["y"] * 2)].append(item)

    return rows


def number_at(ends, row, right):
    """Swan draws the digits of a number one by one, from the right."""
    number = ""

    while (row, round(right)) in ends:
        item = ends[row, round(right)]
        number, right = item["text"] + number, item["x"]

    return number


def compare_numbers(checker, screen, name, text):
    editor = checker.state["editor"]
    checker.about = ("line numbers", name)
    right = editor["text_x"] - 2 * editor["cell_width"]
    ends = {(round(item["y"] * 2), round(item["x"] + item["width"])): item for item in screen["texts"] if item["x"] >= editor["x"]}
    lines = [(line + 1, y) for line, _, _, y in whole_lines(checker, text)]
    checker.compare({line: str(line) for line, _ in lines}, {line: number_at(ends, round(y * 2), right) for line, y in lines}, against="the lines of the text")


def drawn_colors(checker, screen, text):
    """The place in the text of each character on the screen, and its colour, by line."""
    editor = checker.state["editor"]
    rows = texts_by_line(screen, editor)
    drawn = {}

    for line, start, end, y in whole_lines(checker, text):
        if ASCII.fullmatch(text, start, end):
            cells = cells_of(rows.get(round(y * 2), []), editor)
            columns = columns_of(text[start:end], editor["tab_width"])
            drawn[line + 1] = [(start + i, cells[columns[i]][1]) for i in range(end - start) if text[start + i] not in b"\t " and columns[i] in cells]

    return drawn


def compare_text_colors(checker, name, frames, kinds):
    """Which colour each character has to have is compared by itself."""
    checker.about = ("text colours", name)

    for at, colors, drawn in frames:
        expected = {line: [colors[kinds[offset]] for offset, _ in characters] for line, characters in drawn.items()}
        found = {line: [color for _, color in characters] for line, characters in drawn.items()}

        if any(expected.values()):
            checker.compare(expected, found, against="the parse of the text", where={"line": at})


def compare_cursor(checker, name, text, at):
    """Returns the screen with it."""
    for _ in range(5):
        screen = checker.get("screen")
        seen = checker.state["private"]["blinking.c"]["cursor"]["blinks"] % 2 == 0

        if seen:
            break

        # It is visible again right after this. To wait would take long while another program writes files.
        checker.do({"do": "select", "start": at, "settle": False})

    editor = checker.state["editor"]
    checker.about = ("cursor", name)
    start = text.rfind(b"\n", 0, at) + 1

    if not seen:
        checker.result("not_tested", reason="it was in the hidden half of its blinking each time", where={"offset": at})

    if not seen or not ASCII.fullmatch(text, start, at):
        return screen

    column = columns_of(text[start:at], editor["tab_width"])[-1]
    expected = [editor["text_x"] + column * editor["cell_width"] - editor["scroll_x"] - 1, editor["first_line_y"] + text.count(b"\n", 0, at) * editor["line_height"]]
    found = [[box["x"], box["y"]] for box in screen["boxes"] if box["color"] == "accent" and box["width"] == 2 and box["x"] >= editor["x"]]
    near = found[0] if len(found) == 1 and all(abs(one - other) <= 1 for one, other in zip(expected, found[0])) else None
    checker.compare([expected], [expected] if near else found, against="the text", where={"offset": at})

    return screen


def compare_selection(checker, name, text):
    """A part from the middle on, over a few lines."""
    first = character_start(text, len(text) // 2)
    last = character_start(text, min(len(text), first + 300))

    if first == last:
        return

    checker.do({"do": "select", "start": first, "end": last})
    screen = checker.get("screen")
    editor = checker.state["editor"]
    checker.about = ("selection", name)
    left, right = editor["text_x"], editor["x"] + editor["width"]
    boxes = {round(box["y"] * 2): [round(box["x"]), round(box["x"] + box["width"])] for box in screen["boxes"] if box["color"] == "selection"}
    expected, found = {}, {}

    for line, start, end, y in whole_lines(checker, text):
        if not ASCII.fullmatch(text, start, end):
            continue

        found[line + 1] = boxes.get(round(y * 2))
        goes_on = last > end and end < len(text)  # Then the line break is selected too.

        if last > start and (first < end or first == end and goes_on):
            columns = columns_of(text[start:end], editor["tab_width"])
            sides = columns[max(first, start) - start], columns[min(last, end) - start] + goes_on
            sides = [round(min(max(left + column * editor["cell_width"] - editor["scroll_x"], left), right)) for column in sides]
            expected[line + 1] = sides if sides[1] > sides[0] else None

    if any(expected.values()):
        checker.compare({line: expected.get(line) for line in found}, found, against="the text", where={"offset": first})


def compare_drawn(checker, screen, name, text):
    editor = checker.state["editor"]
    checker.about = ("drawing", name)
    rows = texts_by_line(screen, editor)
    problems = (checker.get("problems") or {}).get("problems", []) if checker.state["server"] else []

    expected, found = {}, {}

    for line, start, end, y in whole_lines(checker, text):
        columns = int((editor["x"] + editor["width"] - editor["text_x"]) / editor["cell_width"]) + 1
        first = int(editor["scroll_x"] / editor["cell_width"])
        part = text[start:min(end, start + first + 4 * columns)]
        items = sorted(rows.get(round(y * 2), []), key=lambda item: item["x"])
        note = any(problem["start"]["line"] <= line + 1 <= problem["end"]["line"] for problem in problems)

        if ASCII.fullmatch(part):
            wanted, got = in_columns(part, items, editor, first + (first > 0), first + columns - 2)
            expected[line + 1], found[line + 1] = wanted, got[:len(wanted)] if note else got
            continue

        if first:
            continue

        wanted = "".join(shown(part).split())
        got = "".join("".join(item["text"].split()) for item in items)
        same = min(len(wanted), len(got))
        # The rest of a long line doesn't fit.
        full = bool(items) and items[-1]["x"] + items[-1]["width"] > editor["x"] + editor["width"] - 4 * editor["cell_width"]
        whole = full or len(got) == len(wanted) or (note and len(got) > len(wanted))
        expected[line + 1] = wanted[:same] if whole else wanted
        found[line + 1] = got[:same] if whole else got

    if any(expected.values()) or any(found.values()):
        checker.compare(expected, found, against="the text", where={"line": place_line(checker)})
    elif text.strip():
        checker.result("not_tested", reason="no line there has text, except for wide characters, and in which column they are only Swan can say", where={"line": place_line(checker)})

    checker.about = ("blank characters", name)
    answer = checker.get("blank")
    blank = [item for item in answer["blank"] if not (item["text"].isspace() or unicodedata.category(item["text"][0]) in ("Cf", "Zs", "Mn", "Cn", "Co"))]

    if not answer["checked"]:
        checker.result("not_tested", reason="nothing was drawn")
    else:
        checker.compare(0, answer["blank_count"] if blank else 0, against="the pixels", characters=answer["checked"], examples=[item["text"] for item in blank[:10]],
                        where={"line": place_line(checker)})


def icon_of(name, theme):
    """What the icon theme says: the whole name, then its longest ending, and then the same without its last part."""
    lower = lambda text: "".join(letter.lower() if letter.isascii() else letter for letter in text)
    name = lower(name)

    while name:
        endings = (theme["endings"].get(name[i + 1:]) for i, letter in enumerate(name) if letter == ".")
        icon = theme["files"].get(theme["names"].get(name) or next(filter(None, endings), None))

        if icon:
            return icon

        name = name[:max(name.rfind("."), name.rfind("-"), 0)]

    return "file.svg"


def icon_theme(folder):
    known, more = (json.load(open(folder + "/" + name)) for name in ("material-icons.json", "more.json"))
    lower = lambda table: {name.lower(): icon for name, icon in reversed(table.items())}

    return {"names": {**lower(more["fileNames"]), **lower(known["fileNames"])}, "endings": {**lower(more["fileExtensions"]), **lower(known["fileExtensions"])},
            "files": {name: os.path.basename(icon["iconPath"]) for name, icon in known["iconDefinitions"].items()}}


def name_in_row(name, depth, room):
    """The columns that a row of the sidebar has to show. Swan keeps very deep names in sight."""
    column = min(2 * depth, room - 11) + 3
    name = re.sub("[\udc80-\udcff]", "\ufffd", re.sub("[\0- ]", " ", name))

    return " " * column + (name if column + len(name) <= room or not name.isascii() else name[:room - column - 1] + "\u2026")


def compare_sidebar(checker, when, clicked):
    """Its rows from the top, as far as they fit."""
    screen = checker.get("screen")
    width = next(box["width"] for box in screen["boxes"] if box["x"] == 0 and box["y"] == 0 and box["color"] == "panel")
    icons = {icon["y"]: icon["name"] for icon in screen["icons"] if icon["x"] < width}
    rows = [{**row, "y": y} for row, y in zip(checker.state["rows"], sorted(icons))]
    texts = collections.defaultdict(list)

    for item in sorted(screen["texts"], key=lambda item: item["x"]):
        if item["x"] < width:
            texts[item["y"]].append(item)

    cell = screen["sidebar_cell_width"]
    room = int((width - 24) / cell)
    names, drawn = {}, {}

    for row in rows:
        name = name_in_row(os.path.basename(row["path"]), row["depth"], room)
        line = ""

        for item in texts[row["y"]]:
            line = line.ljust(round((item["x"] - 12) / cell)) + item["text"]

        name, line = name.rstrip(" "), line.rstrip(" ")  # A blank at the end can't be seen.

        if not name.isascii() and not row["path"].isascii():
            # Only Swan can say how wide the other characters are.
            place = lambda text: [len(text) - len(text.lstrip()), "".join(text.split())]
            name, line = place(name), place(line)
            last = texts[row["y"]][-1:]

            if line[1].endswith("\u2026") and last[0]["x"] + last[0]["width"] > width - 12 - 3 * cell:
                name[1] = name[1][:len(line[1]) - 1] + "\u2026"

        names[row["path"]], drawn[row["path"]] = name, line

    checker.about = ("names", "the sidebar, " + when)
    all_fit = len(rows) == len(checker.state["rows"]) or rows[-1]["y"] > checker.state["height"] - 60
    checker.compare({**names, "all rows that fit": True}, {**drawn, "all rows that fit": all_fit}, against="the disk")

    states, ignored = tell_git(checker, rows)
    of_state = {"new": "added", "changed": "changed", "conflict": "error"}
    checker.about = ("name colours", "the sidebar, " + when)
    checker.compare({row["path"]: of_state.get(states[row["path"]]) or ("muted" if row["path"] in ignored else "text" if row["path"] == clicked else "file_name") for row in rows},
                    {row["path"]: texts[row["y"]][0]["color"] if texts[row["y"]] else None for row in rows}, against="git status", coloured=sum(state != "same" for state in states.values()))

    folder = checker.session.program + "/icons"
    theme = icon_theme(folder)
    checker.about = ("icons", "the sidebar, " + when)
    checker.compare({row["path"]: ("arrow_down.svg" if row["open"] else "arrow_right.svg") if row["folder"] else icon_of(os.path.basename(row["path"]), theme) for row in rows},
                    {row["path"]: icons[row["y"]] for row in rows}, against="the icon theme")
    checker.compare([], sorted(name for name in set(icons.values()) if not os.path.exists(folder + "/" + name)), against="the icons on the disk", icons=len(icons))


def check_icons(checker):
    if not checker.state["rows"]:
        checker.about = ("names", "the sidebar")
        return checker.result("not_tested", reason="the project is empty")

    watch_rows(checker)
    compare_sidebar(checker, "when the project opens", None)
    clicked = None

    # Those with a change in them show more colours.
    for _ in range(2):
        closed = [row for row in checker.state["rows"][:15] if row["folder"] and not row["open"] and row["git"] != "ignored"]

        if closed:
            clicked = min(closed, key=lambda row: row["git"] == "same")["path"]
            checker.do({"do": "click", "row": clicked})

    if clicked:
        compare_sidebar(checker, "after folders were clicked", clicked)
