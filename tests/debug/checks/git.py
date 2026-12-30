"""The line marks and the list of changes, against Git."""

import collections, os, re, shlex

from project import is_text, lines_in, MB, names_in, shown, text_of


def old_texts(checker, objects):
    """What Git has of each of these, by the names that it has for them."""
    answer = checker.git("cat-file", "--batch", data=b"".join(name + b"\n" for name in objects))
    texts, at = [], 0

    for _ in objects:
        end = answer.index(b"\n", at)
        found = re.fullmatch(rb"[0-9a-f]+ blob (\d+)", answer[at:end])
        at = end + 1
        texts.append(answer[at:at + int(found.group(1))] if found else b"")
        at += int(found.group(1)) + 1 if found else 0

    return texts


def converted_by_git(checker, names):
    """Files that Git has another text of, in more than the line endings, with the reason."""
    asked = "\0".join(names).encode("utf-8", "surrogateescape")
    answer = names_in(checker.git("check-attr", "-z", "--stdin", "filter", "ident", "working-tree-encoding", data=asked))

    return {name: "%s=%s" % (attribute, value) for name, attribute, value in zip(answer[0::3], answer[1::3], answer[2::3])
            if value not in ("unspecified", "unset")}


def without_endings(checker, name, *texts):
    """Swan leaves out what Git would convert anyway, and only that."""
    attribute = checker.git("ls-files", "--eol", "--", name).decode("utf-8", "replace").partition("attr/")[2].split("\t")[0].strip()
    converts = attribute not in ("", "-text") or checker.git("config", "core.autocrlf").strip() in (b"true", b"input")

    return [text.replace(b"\r\n", b"\n") if converts else text for text in texts]


def check_changes_list(checker):
    if not checker.shared.in_git:
        return checker.result("not_tested", reason="the project isn't in Git, or has no commit")

    change_some(checker)

    if len(checker.shared.to_change) > 2:
        checker.do({"do": "shell", "run": "rm -- %s" % shlex.quote(checker.shared.to_change[-1])})

    bases = [("git: show changes", "HEAD")]
    branch = next((name for name in ("refs/remotes/origin/HEAD", "main", "master") if checker.git("rev-parse", "--verify", "-q", name)), None)
    shared = branch and checker.git("merge-base", branch, "HEAD").decode().strip()

    if shared:
        bases.append(("git: compare to main", shared))
    elif branch:
        checker.about = ("changes list", "git: compare to main")
        checker.result("not_tested", reason="%s has no commit in common with this branch" % branch)

    for i, (action, base) in enumerate(bases if shared else 2 * bases):
        checker.about = ("changes list", action)

        if i:  # Once without a new file, as only the others have an old text that Swan asks for.
            checker.do({"do": "write", "path": "swan-debug.txt", "text": "one\ntwo\n"})

        states, objects, special = {}, {}, set()
        raw = checker.git("diff", "--raw", "-z", "--no-abbrev", "--no-renames", "--ignore-submodules=dirty", base).split(b"\0")

        for header, name in zip(raw[0::2], raw[1::2]):
            old_mode, mode, old, _, kind = header[1:].split()
            name = name.decode("utf-8", "surrogateescape")

            if kind != b"U":  # Such a file comes a second time.
                states[name] = {b"A": "added", b"D": "removed"}.get(kind, "changed")

                if old.strip(b"0"):
                    objects[name] = old

            if {old_mode, mode} - {b"100644", b"100755", b"000000"}:
                special.add(name)  # A link or a repository.

        for name in names_in(checker.git("ls-files", "-zo", "--exclude-standard")):
            states[name] = "changed" if name in states else "added"

        # Git writes down that a file was only saved again, and an agent that commits at that moment finds it locked.
        same = [name for name in names_in(checker.git("ls-files", "-z")) if name not in states and not os.path.islink(checker.path(name))][:1]
        index = checker.git("rev-parse", "--git-path", "index").decode().strip()

        if same:
            checker.do({"do": "shell", "run": "touch -- %s" % shlex.quote(same[0])})

        before = checker.disk(index)
        checker.do({"do": "action", "name": action, "seconds": 120})
        checker.about = ("index of git", action)

        if same:
            checker.compare(before, checker.disk(index), against="the index before Swan looked")

        checker.about = ("changes list", action)
        answer = checker.get("listing")

        if not states:
            checker.compare(True, not answer or not answer["listing"] or answer["listing"]["files"] == 0, against="git diff")
            continue

        if not answer or not answer["listing"]:
            checker.result("failed", expected=len(states), found=None, reason="there is no list")
            continue

        files = collections.OrderedDict()

        for line in answer["listing"]["lines"]:
            if line["file"]:
                files[line["text"]] = (line["state"], [])
                lines = files[line["text"]][1]
            elif line["text"] or line["number"] or line["state"] != "same":
                lines.append(line)

        # A name can have a line break, for which there is no room in the list.
        in_list = lambda name: re.sub("[\r\n]", " ", name)
        checker.compare({in_list(name): state for name, state in states.items()}, {name: state for name, (state, _) in files.items()}, against="git diff --raw")
        old = dict(zip(objects, old_texts(checker, list(objects.values()))))
        converted = converted_by_git(checker, [name for name in states if name in objects])
        wrong, without = {}, {}
        old_total = total = 0  # Swan leaves out what comes after 64 MB of texts, and what it leaves out doesn't count.

        for name in sorted(states, key=os.fsencode):
            state, lines = files.get(in_list(name), (None, []))
            before, now = old.get(name, b""), b""
            path = checker.path(name)
            too_large = name not in special and (len(before) > 16 * MB or old_total + len(before) > 64 * MB)
            old_total += 0 if too_large or name in special else len(before)

            if name in special or os.path.islink(path) or os.path.isdir(path):
                reason = "a link or a repository"
            elif name in converted:
                reason = "converted by git"
            elif os.path.exists(path) and not os.access(path, os.R_OK):
                reason = "not readable"
            else:
                now = checker.disk(name) if os.path.exists(path) else b""
                size = len(before) + len(now)
                too_large |= len(now) > 16 * MB or total + size > 64 * MB
                reason = "too large" if too_large else None if is_text(before) and is_text(now) else "no text"
                total += 0 if reason else size

            if reason and not lines:
                without[reason] = without.get(reason, 0) + 1
            elif reason:
                wrong[name] = "it shows lines, but the file is %s" % reason
            elif state:
                old_text, text = without_endings(checker, name, text_of(before), text_of(now))
                problem = "it shows no lines" if text != old_text and not lines else compare_listed(lines, lines_in(now), lines_in(before)) if lines else None
                wrong.update({name: problem} if problem else {})

        checker.compare({}, wrong, against="the old text in git, from putting the listed lines back", files=len(states) - sum(without.values()), without_lines=without)


def compare_listed(lines, new, old):
    """Takes the listed lines back out of the new text, which has to give the old one."""
    result, at = [], 0

    for line in lines:
        text, number = line["text"], line["number"]

        if line["state"] == "removed":
            result.append(text)
        elif number:
            if number - 1 < at or number > len(new):
                return "line %d is out of order" % number

            if shown(new[number - 1]) != "".join(chr(0x2400 + ord(c)) if ord(c) < 32 and c != "\t" else c for c in text):
                return "line %d has another text" % number

            result += [shown_plain(line) for line in new[at:number - 1]]
            at = number

            if line["state"] == "same":
                result.append(text)

    result += [shown_plain(line) for line in new[at:]]

    return None if result == [shown_plain(line) for line in old] else "the lines don't lead back to the old text"


def shown_plain(data):
    return re.sub("[\udc80-\udcff]", "\ufffd", data.decode("utf-8", "surrogateescape"))


def change_some(checker):
    """What an agent does to a file: takes out a line, changes one, and adds one."""
    names = [name for name in checker.shared.to_change if os.path.basename(name) != ".gitattributes"]  # It says how the others are read.

    for name in names:
        lines = checker.disk(name).split(b"\n")

        for change in ("remove", "change", "add"):
            at = checker.random.randrange(max(1, len(lines) - (not lines[-1])))  # Without the last line break, half of a \r\n would be left.
            end = b"\r" if lines[at].endswith(b"\r") else b""

            if change == "remove" and len(lines) > 2:
                del lines[at]
            elif change == "change":
                lines[at] = b"changed " + lines[at]
            else:
                lines.insert(at, b"added" + end)

        checker.write(name, b"\n".join(lines))

    return checker.shared.changed + names


def compare_bars(checker, name, disk, changes):
    """The bars beside the line numbers, where one of the changes is."""
    start = sum(len(line) + 1 for line in text_of(disk).split(b"\n")[:changes[0]["line"] - 1])
    checker.do({"do": "select", "start": min(start, len(text_of(disk)))})
    screen, editor = checker.get("screen"), checker.state["editor"]
    top, bottom, height = editor["y"], checker.state["height"], editor["line_height"]
    expected = []

    for change in changes:
        y = editor["first_line_y"] + (change["line"] - 1) * height
        color = "deleted" if not change["lines"] else "changed" if change["old_lines"] else "added"
        sides = (max(y, top), min(y + change["lines"] * height, bottom)) if change["lines"] else (y - 2, y + 2)

        if sides[1] > top and sides[0] < bottom:
            expected.append([color, *sides])

    # What was deleted has the colour of an error, and a colour is called after the first that has it.
    colors = {"added": "added", "changed": "changed", "deleted": "deleted", "error": "deleted"}
    found = [[colors[box["color"]], box["y"], box["y"] + box["height"]] for box in screen["boxes"] if box["color"] in colors and box["x"] == editor["x"] and box["width"] in (4, 10)]
    checker.about = ("change bars", name)
    checker.compare(sorted(expected), sorted(found), against="the line marks")


def check_marks(checker):
    if not checker.shared.in_git:
        return checker.result("not_tested", reason="the project isn't in Git, or has no commit")

    names = change_some(checker)
    converted = converted_by_git(checker, names)

    for name in names:
        if not checker.open(name):
            continue

        checker.about = ("line marks", name)
        disk = checker.disk(name)
        old = checker.git("cat-file", "--filters", "HEAD:" + name)
        old_text, text = without_endings(checker, name, text_of(old), text_of(disk))
        new_lines, old_lines = (re.findall(rb"[^\n]*\n|[^\n]+", side) for side in (text, old_text))
        marks = checker.state["marks"]
        result, at = [], 0

        for change in marks["changes"]:
            result += new_lines[at:change["line"] - 1] + old_lines[change["old_line"] - 1:change["old_line"] - 1 + change["old_lines"]]
            at = change["line"] - 1 + change["lines"]

        # Swan has only the text in Git, and leaves alone what it can't compare with it.
        if name in converted and not marks["changes"]:
            checker.result("not_tested", reason="Git converts this file, so Swan doesn't compare it: %s" % converted[name])
        else:
            checker.compare(old_text, b"".join(result + new_lines[at:]), against="git cat-file --filters, from putting the marks back", marks=len(marks["changes"]))

        if marks["changes"]:
            compare_bars(checker, name, disk, marks["changes"])

        checker.about = ("restoring", name)
        checker.do({"do": "command", "name": "select_all"})
        checker.do({"do": "action", "name": "git: restore"})
        restored = checker.bytes_of("text")

        if name in converted and restored == text_of(disk):
            checker.result("not_tested", reason="Git converts this file, so Swan doesn't restore it: %s" % converted[name])
            continue

        # Line endings that Git would convert anyway are no change.
        checker.compare(*without_endings(checker, name, text_of(old), restored), against="git cat-file --filters")
        checker.compare([], checker.state["marks"]["changes"], against="git, which has the same text again")
        checker.do({"do": "command", "name": "undo"})
        checker.about = ("restoring", name + ", undone")
        checker.compare(text_of(disk), checker.bytes_of("text"), against="the disk")
