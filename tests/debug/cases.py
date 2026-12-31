"""The cases only bring the text: the same checks as everywhere find the mistake."""

import os, random, subprocess

WORDS = "alpha beta gamma count value while return node list index".split()


def write(folder, name, data):
    path = os.path.join(folder, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)

    with open(path, "wb") as file:
        file.write(data if isinstance(data, bytes) else data.encode())


def commit(folder):
    for arguments in (["init", "-q"], ["config", "gc.auto", "0"], ["add", "-A"],
                      ["-c", "user.name=swan-debug", "-c", "user.email=debug@example.com", "commit", "-q", "-m", "first"]):
        subprocess.run(["git", "-C", folder, *arguments], check=True, stdout=subprocess.DEVNULL)


def prose(size, seed=1):
    pick = random.Random(seed)
    lines, length = [], 0

    while length < size:
        lines.append("  ".join(pick.choice(WORDS) for _ in range(9)))
        length += len(lines[-1]) + 1

    return "\n".join(lines) + "\n"


def embedded_code(folder):
    script = "".join("function name%d(a, b) {\n    return a + b * %d;\n}\n" % (i, i) for i in range(120))
    write(folder, "page.html", "<!doctype html>\n<title>Page</title>\n<script>\n%s</script>\n<p>Text</p>\n" % script)


def list_in_text(folder):
    pick = random.Random(1)
    points = ",".join("[%.6f,%.6f]" % (pick.uniform(35, 52), pick.uniform(-1, 104)) for _ in range(50_000))
    write(folder, "points.go", "package points\n\nconst name = \"points\"\n\nconst points = `\nvar route = [%s]\n`\n" % points)


def large_file(folder):
    write(folder, "large.txt", prose(10_000_000))


def long_line(folder):
    write(folder, "line.js", "let alpha=beta(gamma,1);" * 130_000)


def many_characters(folder):
    points = [chr(point) for point in range(0x4E00, 0x9FA6)]
    write(folder, "characters.txt", "\n".join("".join(points[i:i + 80]) for i in range(0, len(points), 80)) + "\n")


def other_letters(folder):
    write(folder, "letters.txt", "take a \u212aelvin and a mi\u017ftake\n" * 30)


def damaged_text(folder):
    write(folder, "damaged.txt", b"cafe\xa9 \xe4\xb8\xad\xe6\x96\x87\n\xff\xfe broken \xc3( here\nlast\n")


def hidden_characters(folder):
    write(folder, "hidden.txt", "a \u0301b\ndelete \x7f and start \x01\nnext line \x85 and separator \u2028\nno width \u200b and mark \ufeff\nad\u200cmin and ad\U000e0041min\nPDF\u200c\u0647\u0627\n")


def digits_in_emoji_font(folder):
    write(folder, "digits.txt", "first\n1\u200d2 3\ufe0f4 #\ufe0f *\ufe0f 5\ufe0f\u20e3\nflag \U0001f1e9 and sign \u2640\ufe0f\n")


def rare_neighbours(folder):
    write(folder, "rare.txt", "first\n\u1160\U0001f3fbx \u3164\U0001f3fbx \u200d\U0001f3fbx\n\ud55c\u1160x \uac00\u1160x \u1160\ud7b0x\n\u3164\u0e33x \u3164\uff9ex\n\u200b\U0001fae0x \u0600\u3164x\n\u3164\u1acfx\n")


def many_changes(folder):
    for i in range(2_000):
        write(folder, "%02d/%d.txt" % (i % 100, i), prose(30_000, i % 50))

    commit(folder)

    for i in range(2_000):
        with open("%s/%02d/%d.txt" % (folder, i % 100, i), "ab") as file:
            file.write(b"one more\n")


def mixed_line_endings(folder):
    write(folder, "mixed.txt", b"a\r\nb\r\nc\nd\r\ne\r\n")
    commit(folder)
    write(folder, "mixed.txt", b"a\r\nb\r\nchanged\r\nd\r\ne\r\n")


def extra_returns(folder):
    write(folder, "windows.txt", b"one\r\ntwo\r\n")
    write(folder, "converted.txt", b"one\r\ntwo\r\n")
    write(folder, ".gitattributes", "converted.txt text\n")
    commit(folder)
    write(folder, "windows.txt", b"one\r\r\ntwo\r\n\r\r\nlast\r")
    write(folder, "converted.txt", b"one\r\r\ntwo\r\n\r\r\nlast\r")


def longer_names_in_git(folder):
    subprocess.run(["git", "-C", folder, "init", "-q", "--object-format=sha256"], check=True)
    write(folder, "notes.txt", "one\ntwo\nthree\n")
    write(folder, "same.txt", "one\n")
    commit(folder)
    write(folder, "notes.txt", "one\nchanged\nthree\n")


def saved_again(folder):
    for i in range(12):
        write(folder, "%d.txt" % i, "one\ntwo\n")

    commit(folder)
    write(folder, "0.txt", "one\nchanged\n")


def converted_by_git(folder):
    subprocess.run(["git", "-C", folder, "init", "-q"], check=True)
    subprocess.run(["git", "-C", folder, "config", "filter.letters.clean", "tr a-z A-Z"], check=True)
    subprocess.run(["git", "-C", folder, "config", "filter.letters.smudge", "tr A-Z a-z"], check=True)
    write(folder, ".gitattributes", "*.txt filter=letters\n")
    write(folder, "letters.txt", "one\ntwo\nthree\n")
    commit(folder)
    write(folder, "letters.txt", "one\ntwo\nthree\nfour\n")


def new_link(folder):
    write(folder, "notes.txt", "one\ntwo\n")
    commit(folder)
    os.symlink("notes.txt", os.path.join(folder, "link.txt"))


def many_answers(folder):
    write(folder, "comment.c", "int number; /* %s*/\n" % ("some words in a comment " * 35_000))

    for i in range(300):
        write(folder, "part%d.c" % i, "int part%d(void) {\n    return %d;\n}\n" % (i, i) * 300)


def scripts_without_ending(folder):
    write(folder, "hook", "#!/bin/sh\nset -eu\n\nfor name in a b; do\n    echo \"$name\"\ndone\n")
    write(folder, "tool", "#!/usr/bin/env -S python3.12 -u\nimport os\n\nprint(os.getcwd(), 12)\n")


CASES = {
    # What was wrong: the project, the languages, the checks that can see it, and how the reason starts if a check
    # rightly can't say anything.
    "typing in a long script inside a page": (embedded_code, "html,javascript,css", "editing,colours"),
    "a typo in a file with a long list in a text": (list_in_text, "go", "editing"),
    "scripts without an ending": (scripts_without_ending, "bash,python", "colours"),
    "searching a large file": (large_file, "c", "speed"),
    "searching a very long line": (long_line, "javascript", "search,speed"),
    "searching for letters with a second sign": (other_letters, "c", "search", "the matches there are beside wide characters"),
    "a screen full of different characters": (many_characters, "c", "drawing"),
    "an accent after a space, and characters without a picture": (hidden_characters, "c", "drawing"),
    "digits and signs that the emoji font has without a colour": (digits_in_emoji_font, "c", "drawing"),
    "invisible characters beside skin tones, syllables and unknown ones": (rare_neighbours, "c", "drawing", "Python doesn't know whether a character"),
    "copying text that isn't UTF-8": (damaged_text, "c", "editing"),
    "thousands of changed files": (many_changes, "c", "speed"),
    "restoring a line with another line ending": (mixed_line_endings, "c", "line marks"),
    "lines with an extra carriage return": (extra_returns, "c", "line marks,changes list"),
    "a repository with SHA-256 names": (longer_names_in_git, "c", "sidebar,line marks,changes list"),
    "a file that was only saved again": (saved_again, "c", "changes list"),
    "files that Git converts": (converted_by_git, "c", "line marks,changes list", "Git converts this file"),
    "a new link to a file": (new_link, "c", "sidebar,changes list"),
    "thousands of problems and uses": (many_answers, "c", "speed"),
}
