"""The colours, against a separate parse of the whole text."""

import json, os, subprocess

from project import MB, shown


def expected_colors(checker, name, text):
    language = checker.language(name)
    path = checker.session.run + "/colours"
    queries = os.path.join(checker.session.program, "recipes/queries")
    grammars = checker.session.home + "/Library/Application Support/Swan/Languages"
    table = []

    for folder in sorted(os.listdir(grammars)):
        found = folder.rpartition("-")[0]

        if os.path.exists("%s/%s/highlights.scm" % (queries, found)):
            files = [found, "%s/%s/parser.so" % (grammars, folder), "%s/%s/highlights.scm" % (queries, found)]

            # Code in a document is also called after the ending of its files.
            for called in [found] + [pattern[2:] for pattern in checker.shared.languages[found]["files"] if pattern.startswith("*.")]:
                table += [called, *files]

    with open(path, "wb") as file:
        file.write(text)

    done = subprocess.run([checker.session.program + "/colors", path, language, *table], stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=300)

    if done.returncode != 0:
        return None, "the separate parser stopped with %d" % done.returncode

    answer = json.loads(done.stdout)

    return answer.get("kinds"), answer["error"]


def compare_colors(checker, name, when):
    checker.about = ("colours", "%s, %s" % (name, when))
    text = checker.bytes_of("text")
    language = checker.language(name)

    if len(text) > 2 * MB:
        return checker.result("not_tested", reason="it is larger than 2 MB, which takes the separate parser too long")

    if language not in checker.options["languages"]:
        return checker.result("not_tested", reason="its language isn't set up: %s" % language)

    answer = checker.get("colors")
    expected, error = expected_colors(checker, name, text)

    if error:
        return checker.result("not_tested", reason=error)

    if answer["status"] != "parsed":
        return checker.result("failed", expected="parsed", found=answer["status"], reason={
            "grammar_failed": "the grammar can't be loaded", "rules_failed": "its highlights.scm can't be used", "parsing": "it is still being parsed",
        }.get(answer["status"], answer["status"]), language=language)

    if expected == answer["kinds"]:
        return checker.result("passed", expected={"count": len(expected)}, found={"count": len(expected)}, language=language, against="a separate parse of the whole text")

    wanted, got = kinds_by_byte(expected, len(text)), kinds_by_byte(answer["kinds"], len(text))
    wrong = [i for i in range(len(text)) if wanted[i] != got[i]]
    at = wrong[0] if wrong else 0
    line = text[:at].count(b"\n") + 1

    return checker.differs(expected=wanted[at], found=got[at], where={"offset": at, "line": line, "text": shown(text[max(0, at - 20):at + 40])},
                           language=language, wrong_bytes=len(wrong), missing=sum(got[i] == "text" for i in wrong), against="a separate parse of the whole text")


def kinds_by_byte(runs, length):
    kinds = ["text"] * length

    for start, end, kind in runs:
        kinds[start:end] = [kind] * (end - start)

    return kinds


def check_colors(checker):
    for name in checker.files:
        if checker.language(name) and checker.open(name):
            compare_colors(checker, name, "as opened")
