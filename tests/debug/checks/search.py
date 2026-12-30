"""The matches and their highlights, against grep."""

import collections, json, math, re, subprocess

from checker import place_now
from checks.drawing import visible_lines
from project import columns_of, is_utf8, MB

SEARCH_LIMIT = 30
MATCH = ("search_result", "match")  # The second is what older checkouts call it.


def queries_for(checker, text):
    words = re.findall(rb"[A-Za-z_]{4,20}", text[:MB])
    common = collections.Counter(word.lower() for word in words)
    queries = ["e", "  "]
    queries += [word.decode() for word, _ in common.most_common(1)]
    queries += [word.decode().upper() for word, count in reversed(common.most_common()) if count == 1][:1]
    other = re.findall("[^\x00-\x7f\udc80-\udcff]{1,3}", text[:MB].decode("utf-8", "surrogateescape"))
    queries += [word for word in other if word.lower() == word.upper()][:1]
    queries += [letter for letter, sign in (("k", "\u212a"), ("s", "\u017f")) if sign.encode() in text]

    # Words that aren't there have to be looked for in the whole text.
    return queries + ["  zebra", "\u4e2d\u6587zebra"]


def places_of(checker, path, query):
    """Where each match starts and ends. Capitals don't matter, and neither do the other signs for k and s, which grep doesn't know."""
    pattern = "".join({"k": "[k\u212a]", "s": "[s\u017f]"}.get(letter.lower(), re.sub(r"([^\w\s])", r"\\\1", letter)) for letter in query)
    done = subprocess.run(["/usr/bin/grep", "-b", "-o", "-i", "-a", "-E", "-n", "--", pattern, path], stdout=subprocess.PIPE, env={"LC_ALL": "en_US.UTF-8"}, timeout=300).stdout
    found = [line.split(b":", 2) for line in done.split(b"\n") if line.count(b":") >= 2]

    return [[int(at), int(at) + len(match)] for _, at, match in found]


def last_place(text, query, found):
    """Backwards, the last of several that overlap counts, and grep gives the first."""
    size = 3 * len(query)
    matches = [(at, re.match(re.escape(query), text[at:at + size].decode("utf-8", "replace"), re.I)) for at in range(*found)]

    return max([at, at + len(match.group().encode())] for at, match in matches if match)


def check_search(checker):
    for name in checker.files:
        if not checker.open(name):
            continue

        text = checker.bytes_of("text")
        path = checker.session.run + "/searched"
        open(path, "wb").write(text)

        if not is_utf8(text):
            checker.about = ("search", name)
            checker.result("not_tested", reason="grep can't search text that isn't UTF-8 the way Swan does")
            continue

        for query in queries_for(checker, text):
            checker.about = ("search", "%s in %s" % (json.dumps(query, ensure_ascii=False), name))
            places = places_of(checker, path, query)
            checker.do({"do": "select", "start": 0, "settle": False})
            checker.do({"do": "command", "name": "find", "settle": False})
            checker.do({"do": "command", "name": "select_all", "settle": False})
            checker.do({"do": "type", "text": query})
            found = []

            for _ in range(min(len(places), SEARCH_LIMIT)):
                found.append(place_now(checker))
                checker.do({"do": "command", "name": "find_next"})

            if places:
                checker.compare(places[:SEARCH_LIMIT], found, against="grep", matches=len(places))
                checker.do({"do": "select", "start": 0, "settle": False})
                checker.do({"do": "command", "name": "find_previous"})
                checker.about = ("search", "backwards, %s in %s" % (json.dumps(query, ensure_ascii=False), name))
                checker.compare(last_place(text, query, places[-1]), place_now(checker), against="grep")
                checker.do({"do": "select", "start": places[-1][1], "settle": False})
                checker.do({"do": "command", "name": "find_next"})
                checker.about = ("search", "on from the start, %s in %s" % (json.dumps(query, ensure_ascii=False), name))
                checker.compare(places[0], place_now(checker), against="grep")
                compare_highlights(checker, name, text, query, [at for at, _ in places])
            else:
                checker.compare(True, checker.state["private"]["searching.c"]["search"]["missing"], against="grep", matches=0)

        checker.do({"do": "command", "name": "cancel", "settle": False})
        checker.do({"do": "command", "name": "cancel"})


def ranges_of(columns):
    """Where the columns that touch begin and end, as the edges between matches can't be seen."""
    ranges = []

    for column in sorted(columns):
        if ranges and ranges[-1][1] == column:
            ranges[-1][1] += 1
        else:
            ranges.append([column, column + 1])

    return ranges


def compare_highlights(checker, name, text, query, places):
    """All that a match covers, also of those that overlap, near the first, a middle and the last one, which can be far to the right."""
    for at in dict.fromkeys([places[0], places[len(places) // 2], places[-1]]):
        checker.do({"do": "select", "start": at})
        screen = checker.get("screen")
        editor = checker.state["editor"]
        checker.about = ("highlights", "%s in %s" % (json.dumps(query, ensure_ascii=False), name))
        cell, left = editor["cell_width"], editor["text_x"] - editor["scroll_x"]
        first = math.ceil(editor["scroll_x"] / cell)  # The edges can cut a column.
        last = int((editor["x"] + editor["width"] - left) / cell)
        expected, found = {}, {}

        for line, start, end in visible_lines(checker, text):
            part = text[start:end]

            if not part.isascii():
                continue  # How wide other characters are, only Swan can say.

            columns = columns_of(part, editor["tab_width"])
            starts = [match.start() for match in re.finditer(b"(?=%s)" % re.escape(query.encode()), part, re.I)]
            covered = {column for i in starts for column in range(columns[i], columns[i + len(query)]) if first <= column < last}
            y = round((editor["first_line_y"] + line * editor["line_height"]) * 2)
            boxes = [box for box in screen["boxes"] if box["color"] in MATCH and round(box["y"] * 2) == y]
            drawn = {column for column in range(first, last) for box in boxes if box["x"] < left + (column + 0.5) * cell < box["x"] + box["width"]}

            if covered or drawn:
                expected[line + 1], found[line + 1] = ranges_of(covered), ranges_of(drawn)

        where = {"offset": at, "scroll_x": editor["scroll_x"]}

        if expected:
            checker.compare(expected, found, against="the text", where=where)
        else:
            checker.result("not_tested", reason="the matches there are beside wide characters or cut by the edge", where=where)
